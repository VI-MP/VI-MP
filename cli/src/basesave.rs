//! A server-selected base save, fetched over HTTPS before freeroam data is prepared.

use std::collections::HashSet;
use std::io::{Read, Write};
use std::net::{Ipv4Addr, Ipv6Addr};
use std::path::Path;
use std::process::Stdio;
use std::time::Duration;

use vimp_proto::sha256;

use crate::update::Json;

const MAX_INFO: u64 = 1 << 20;
const MAX_MANIFEST: u64 = 64 << 10;
const MAX_FILE: u64 = 4 << 20;
const MAX_FILES: usize = 64;
const MAX_TOTAL: u64 = 16 << 20;
const TRIES: usize = 4;

struct SaveFile {
    path: String,
    hash: [u8; 32],
    size: u64,
}

/// Fetches and verifies the advertised base save. No save data is written to the destination here.
pub fn fetch(
    addr: &str,
    password: Option<&str>,
    cache: &Path,
) -> Result<Option<Vec<(String, Vec<u8>)>>, String> {
    fetch_with(addr, password, cache, get)
}

fn fetch_with(
    addr: &str,
    password: Option<&str>,
    cache: &Path,
    mut get: impl FnMut(&str, &str, Option<&str>, u64) -> Result<(u16, Vec<u8>), String>,
) -> Result<Option<Vec<(String, Vec<u8>)>>, String> {
    let (status, info) = get(addr, "/info.json", None, MAX_INFO)?;
    if status != 200 {
        return Err(format!("{addr}: server info answered {status}"));
    }
    let info = std::str::from_utf8(&info).map_err(|_| "base save: server info is not UTF-8")?;
    let info = Json::parse(info).ok_or("base save: invalid server info")?;
    let advertised = unique_field(&info, "vimpBaseSave")?;
    match advertised {
        None | Some(Json::Bool(false)) => return Ok(None),
        Some(Json::Bool(true)) => {}
        Some(_) => return Err("base save: invalid server advertisement".into()),
    }

    let (status, manifest) = get(addr, "/vimp/base-save.json", password, MAX_MANIFEST)?;
    if status != 200 {
        return Err(format!("{addr}: base save manifest answered {status}"));
    }
    let manifest =
        std::str::from_utf8(&manifest).map_err(|_| "base save: manifest is not UTF-8")?;
    let files = parse_manifest(manifest)?;
    let mut result = Vec::with_capacity(files.len());
    for file in files {
        let cached = cached_file(cache, &file.hash, file.size);
        let bytes = match cached {
            Some(bytes) => bytes,
            None => {
                let path = format!("/vimp/base-save/{}", sha256::hex(&file.hash));
                let mut last = String::new();
                let mut downloaded = None;
                for attempt in 0..TRIES {
                    if attempt > 0 {
                        std::thread::sleep(Duration::from_millis(300 * attempt as u64));
                    }
                    match get(addr, &path, password, MAX_FILE) {
                        Ok((200, bytes))
                            if bytes.len() as u64 == file.size
                                && sha256::sha256(&bytes) == file.hash =>
                        {
                            downloaded = Some(bytes);
                            break;
                        }
                        Ok((200, _)) => last = "size or hash mismatch".into(),
                        Ok((status, _)) => last = format!("HTTP {status}"),
                        Err(error) => last = error,
                    }
                }
                let bytes = downloaded.ok_or_else(|| format!("base save {}: {last}", file.path))?;
                crate::rescache::put(cache, &file.hash, &bytes)
                    .map_err(|e| format!("base save: cannot write cache: {e}"))?;
                bytes
            }
        };
        result.push((file.path, bytes));
    }
    Ok(Some(result))
}

fn unique_field<'a>(value: &'a Json, name: &str) -> Result<Option<&'a Json>, String> {
    let Json::Obj(fields) = value else {
        return Err("base save: invalid server info".into());
    };
    let mut found = None;
    for (key, value) in fields {
        if key == name {
            if found.is_some() {
                return Err("base save: duplicate server advertisement".into());
            }
            found = Some(value);
        }
    }
    Ok(found)
}

fn exact_fields<'a>(value: &'a Json, names: &[&str]) -> Result<Vec<&'a Json>, String> {
    let Json::Obj(fields) = value else {
        return Err("base save: invalid manifest".into());
    };
    if fields.len() != names.len() {
        return Err("base save: invalid manifest fields".into());
    }
    names
        .iter()
        .map(|name| {
            let mut matching = fields.iter().filter(|(key, _)| key == name);
            let value = matching
                .next()
                .map(|(_, value)| value)
                .ok_or_else(|| "base save: invalid manifest fields".to_string())?;
            if matching.next().is_some() {
                return Err("base save: duplicate manifest field".into());
            }
            Ok(value)
        })
        .collect()
}

fn parse_manifest(text: &str) -> Result<Vec<SaveFile>, String> {
    let json = Json::parse(text).ok_or("base save: invalid manifest")?;
    let fields = exact_fields(&json, &["version", "files"])?;
    if fields[0].num_value() != Some(1.0) {
        return Err("base save: unsupported manifest version".into());
    }
    let Json::Arr(files) = fields[1] else {
        return Err("base save: missing files".into());
    };
    if files.is_empty() || files.len() > MAX_FILES {
        return Err("base save: invalid file count".into());
    }

    let mut result = Vec::with_capacity(files.len());
    let mut paths = HashSet::new();
    let mut total = 0u64;
    for entry in files {
        let fields = exact_fields(entry, &["path", "sha256", "size"])?;
        let path = fields[0].as_str().ok_or("base save: missing path")?;
        if !valid_path(path) || !paths.insert(path.to_ascii_lowercase()) {
            return Err(format!("base save: invalid or duplicate path {path}"));
        }
        let hash = fields[1]
            .as_str()
            .and_then(sha256::from_hex)
            .ok_or("base save: invalid hash")?;
        let size = fields[2]
            .num_value()
            .ok_or("base save: missing file size")?;
        if !size.is_finite() || size.fract() != 0.0 || !(0.0..=MAX_FILE as f64).contains(&size) {
            return Err("base save: invalid file size".into());
        }
        let size = size as u64;
        total = total.checked_add(size).ok_or("base save: size overflow")?;
        if total > MAX_TOTAL {
            return Err("base save: total size limit exceeded".into());
        }
        result.push(SaveFile {
            path: path.to_string(),
            hash,
            size,
        });
    }
    Ok(result)
}

fn valid_component(part: &str) -> bool {
    if part.is_empty()
        || part.len() > 96
        || !part
            .bytes()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, b'_' | b'-' | b'~'))
    {
        return false;
    }
    !matches!(
        part.to_ascii_uppercase().as_str(),
        "CON"
            | "PRN"
            | "AUX"
            | "NUL"
            | "COM1"
            | "COM2"
            | "COM3"
            | "COM4"
            | "COM5"
            | "COM6"
            | "COM7"
            | "COM8"
            | "COM9"
            | "LPT1"
            | "LPT2"
            | "LPT3"
            | "LPT4"
            | "LPT5"
            | "LPT6"
            | "LPT7"
            | "LPT8"
            | "LPT9"
    )
}

pub fn valid_path(path: &str) -> bool {
    let parts: Vec<_> = path.split('/').collect();
    (2..=4).contains(&parts.len())
        && parts[0].starts_with("SARC")
        && parts.iter().all(|part| valid_component(part))
}

fn cached_file(cache: &Path, hash: &[u8; 32], size: u64) -> Option<Vec<u8>> {
    let path = crate::rescache::path_of(cache, hash);
    let metadata = std::fs::symlink_metadata(&path).ok()?;
    if !metadata.file_type().is_file() || metadata.len() != size {
        if metadata.file_type().is_symlink() || metadata.file_type().is_file() {
            let _ = std::fs::remove_file(path);
        }
        return None;
    }
    match std::fs::read(&path) {
        Ok(bytes) if sha256::sha256(&bytes) == *hash => Some(bytes),
        _ => {
            let _ = std::fs::remove_file(path);
            None
        }
    }
}

fn https_url(addr: &str, path: &str) -> Result<String, String> {
    let default_port = vimp_proto::DEFAULT_PORT.to_string();
    let (host, port) = if addr.starts_with('[') {
        let end = addr.find(']').ok_or("invalid HTTPS server address")?;
        let host = &addr[..=end];
        if addr[1..end].parse::<Ipv6Addr>().is_err() {
            return Err("invalid HTTPS server address".into());
        }
        let rest = &addr[end + 1..];
        let port = if rest.is_empty() {
            default_port.as_str()
        } else {
            rest.strip_prefix(':')
                .ok_or("invalid HTTPS server address")?
        };
        (host, port)
    } else {
        match addr.rsplit_once(':') {
            Some((host, port)) if !host.contains(':') => (host, port),
            Some(_) => return Err("IPv6 server addresses must be bracketed".into()),
            None => (addr, default_port.as_str()),
        }
    };
    let valid_dns = !host.is_empty()
        && host.len() <= 253
        && host.split('.').all(|label| {
            !label.is_empty()
                && label.len() <= 63
                && label.as_bytes()[0].is_ascii_alphanumeric()
                && label.as_bytes()[label.len() - 1].is_ascii_alphanumeric()
                && label
                    .bytes()
                    .all(|c| c.is_ascii_alphanumeric() || c == b'-')
        });
    let valid_ip = host.parse::<Ipv4Addr>().is_ok() || host.starts_with('[');
    if !(valid_dns || valid_ip)
        || port.parse::<u16>().ok().filter(|port| *port != 0).is_none()
        || !path.starts_with('/')
        || !path
            .bytes()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, b'/' | b'-' | b'_' | b'.'))
    {
        return Err("invalid HTTPS server address or path".into());
    }
    Ok(format!("https://{host}:{port}{path}"))
}

fn get(addr: &str, path: &str, password: Option<&str>, max: u64) -> Result<(u16, Vec<u8>), String> {
    get_with_ca(addr, path, password, max, None)
}

fn get_with_ca(
    addr: &str,
    path: &str,
    password: Option<&str>,
    max: u64,
    ca: Option<&Path>,
) -> Result<(u16, Vec<u8>), String> {
    let url = https_url(addr, path)?;
    let password = password.filter(|password| !password.is_empty());
    if password.is_some_and(|password| password.bytes().any(|byte| byte.is_ascii_control())) {
        return Err("server password contains an invalid header character".into());
    }

    let mut command = crate::update::tool("curl");
    command
        .args([
            "--disable",
            "--silent",
            "--proto",
            "=https",
            "--noproxy",
            "*",
            "--connect-timeout",
            "3",
            "--max-time",
            "20",
            "--max-filesize",
        ])
        .arg(max.to_string())
        .args(["--output", "-", "--write-out", "%{http_code}"]);
    if let Some(ca) = ca {
        command.arg("--cacert").arg(ca);
    }
    if password.is_some() {
        command.args(["--header", "@-"]);
    }
    command
        .arg("--url")
        .arg(url)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x08000000);
    }
    let mut child = command
        .spawn()
        .map_err(|e| format!("cannot start HTTPS client: {e}"))?;
    if let Some(mut stdin) = child.stdin.take() {
        if let Some(password) = password {
            if let Err(error) = writeln!(stdin, "X-VIMP-Password: {password}") {
                let _ = child.kill();
                let _ = child.wait();
                return Err(format!("cannot send HTTPS request: {error}"));
            }
        }
    }

    let cap = max.saturating_add(4);
    let mut output = Vec::new();
    let read = child
        .stdout
        .take()
        .ok_or("cannot read HTTPS response")?
        .take(cap)
        .read_to_end(&mut output);
    if read.is_err() || output.len() as u64 >= cap {
        let _ = child.kill();
        let _ = child.wait();
        return Err("HTTPS response could not be read or exceeds its size limit".into());
    }
    let status = child
        .wait()
        .map_err(|e| format!("HTTPS client failed: {e}"))?;
    if !status.success() {
        return Err(format!(
            "HTTPS request to {addr} failed (curl exit {}); check the TLS certificate and hostname",
            status.code().unwrap_or(-1)
        ));
    }
    if output.len() < 3 {
        return Err("invalid HTTPS response status".into());
    }
    let body_len = output.len() - 3;
    if body_len as u64 > max {
        return Err("HTTPS response exceeds its size limit".into());
    }
    let code = std::str::from_utf8(&output[body_len..])
        .ok()
        .and_then(|code| code.parse::<u16>().ok())
        .ok_or("invalid HTTPS response status")?;
    output.truncate(body_len);
    Ok((code, output))
}

trait JsonValue {
    fn num_value(&self) -> Option<f64>;
    fn as_str(&self) -> Option<&str>;
}

impl JsonValue for Json {
    fn num_value(&self) -> Option<f64> {
        match self {
            Json::Num(number) => Some(*number),
            _ => None,
        }
    }

    fn as_str(&self) -> Option<&str> {
        match self {
            Json::Str(value) => Some(value),
            _ => None,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    fn temp() -> std::path::PathBuf {
        std::env::temp_dir().join(format!(
            "vimp-base-save-{}-{}",
            std::process::id(),
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ))
    }

    #[test]
    fn https_keeps_the_server_hostname_for_tls_identity() {
        assert_eq!(
            https_url("example.test:7788", "/info.json").unwrap(),
            "https://example.test:7788/info.json"
        );
        assert_eq!(
            https_url("[::1]:7788", "/info.json").unwrap(),
            "https://[::1]:7788/info.json"
        );
        for invalid in [
            "http://example.test:7788",
            "user@example.test:7788",
            "example.test:0",
            "2001:db8::1:7788",
        ] {
            assert!(https_url(invalid, "/info.json").is_err());
        }
    }

    #[test]
    fn advertised_base_save_is_downloaded_and_hash_checked() {
        let cache = temp();
        let bytes = b"synthetic save";
        let hash = sha256::hex(&sha256::sha256(bytes));
        let manifest = format!(
            r#"{{"version":1,"files":[{{"path":"SARC0000~test/v5/0","sha256":"{hash}","size":{}}}]}}"#,
            bytes.len()
        );
        let mut paths = Vec::new();
        let saved = fetch_with("example.test:7788", None, &cache, |_, path, _, _| {
            paths.push(path.to_string());
            Ok(match path {
                "/info.json" => (200, br#"{"vimpBaseSave":true}"#.to_vec()),
                "/vimp/base-save.json" => (200, manifest.as_bytes().to_vec()),
                _ => (200, bytes.to_vec()),
            })
        })
        .unwrap()
        .unwrap();
        assert_eq!(saved, vec![("SARC0000~test/v5/0".into(), bytes.to_vec())]);
        assert_eq!(
            paths,
            vec![
                "/info.json".to_string(),
                "/vimp/base-save.json".to_string(),
                format!("/vimp/base-save/{hash}")
            ]
        );
        let _ = std::fs::remove_dir_all(cache);
    }

    #[test]
    fn malformed_advertised_manifest_fails_before_any_save_file_is_cached() {
        let cache = temp();
        let mut file_requested = false;
        let result = fetch_with("example.test:7788", None, &cache, |_, path, _, _| {
            Ok(match path {
                "/info.json" => (200, br#"{"vimpBaseSave":true}"#.to_vec()),
                "/vimp/base-save.json" => (200, br#"{"version":1,"files":[{"path":"SARC0000/../escape","sha256":"00","size":1}]}"#.to_vec()),
                _ => {
                    file_requested = true;
                    (200, b"synthetic".to_vec())
                }
            })
        });
        assert!(result.unwrap_err().contains("invalid or duplicate path"));
        assert!(!file_requested);
        assert!(!cache.exists());
    }

    #[test]
    fn info_not_found_is_an_error_not_an_implicit_opt_out() {
        let result = fetch_with("example.test:7788", None, &temp(), |_, path, _, _| {
            assert_eq!(path, "/info.json");
            Ok((404, Vec::new()))
        });
        assert!(result.unwrap_err().contains("server info answered 404"));
    }
}
