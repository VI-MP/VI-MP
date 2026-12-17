//! Signing in with a server owner's portal (docs/IDENTITY-PROVIDER.md). A server that wants to know who its players
//! are says where in info.json (`sets vimp_identity_url`). The player signs in once in the browser (on the portal,
//! with Discord); the launcher keeps a token for that portal, and before each game asks it for a single-use ticket,
//! which vimp.asi says to that server. The launcher never sees a Discord password or secret.
//!
//! The token is kept in `signins.txt` beside config.ini, encrypted for this Windows user (DPAPI), one line per
//! portal: `<portal address> TAB <account name> TAB <hex>`.

use std::io::{Read, Write};
use std::net::{SocketAddr, TcpListener, TcpStream, ToSocketAddrs};
use std::path::Path;
use std::process::Stdio;
use std::time::{Duration, Instant};

use crate::update::{self, Json, Sha256};

const WAIT: Duration = Duration::from_secs(180);
const FILE: &str = "signins.txt";

/// What a server says of its sign-in.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Provider {
    /// The portal's address, without a trailing `/`.
    pub url: String,
    pub required: bool,
}

/// A portal address the launcher takes: https, or http on this PC only, with nothing odd in it.
pub fn portal_url(url: &str) -> Option<String> {
    let url = url.trim().trim_end_matches('/');
    let (scheme, rest) = url.split_once("://")?;
    let authority = rest.split('/').next().unwrap_or("");
    let host = authority.rsplit_once(':').map_or(authority, |(h, p)| if p.parse::<u16>().is_ok() { h } else { authority });
    let plain = !rest.is_empty()
        && url.len() <= 200
        && !host.is_empty()
        && host.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'.' || b == b'-')
        && url.bytes().all(|b| b.is_ascii_graphic() && !b"\"'\\?#@<>`{}|^".contains(&b));
    let safe = scheme == "https" || (scheme == "http" && (host == "localhost" || host == "127.0.0.1"));
    (plain && safe).then(|| url.to_string())
}

/// The host of a portal address, as shown to the player.
pub fn host(url: &str) -> &str {
    url.split_once("://").map_or(url, |(_, r)| r.split('/').next().unwrap_or(r))
}

/// The sign-in of a server's info.json, if it has one the launcher takes.
pub fn provider_of(info: &Json) -> Option<Provider> {
    let var = |k: &str| info.get("vars").and_then(|v| v.str(k)).unwrap_or("");
    let url = portal_url(var("vimp_identity_url"))?;
    Some(Provider { url, required: var("vimp_identity") == "required" })
}

/// Asks the server at `addr` (host:port) for its sign-in. `Ok(None)`: it has none, or does not answer.
pub fn server_provider(addr: &str) -> Option<Provider> {
    let a: SocketAddr = addr.to_socket_addrs().ok()?.find(SocketAddr::is_ipv4)?;
    let mut s = TcpStream::connect_timeout(&a, Duration::from_secs(2)).ok()?;
    s.set_read_timeout(Some(Duration::from_secs(2))).ok()?;
    s.write_all(b"GET /info.json HTTP/1.0\r\nHost: vimp\r\nConnection: close\r\n\r\n").ok()?;
    let mut answer = Vec::new();
    let _ = s.take(64 * 1024).read_to_end(&mut answer);
    let text = String::from_utf8_lossy(&answer);
    let (head, body) = text.split_once("\r\n\r\n")?;
    if head.split_whitespace().nth(1) != Some("200") {
        return None;
    }
    provider_of(&Json::parse(body.trim())?)
}

// ---- the kept tokens ----------------------------------------------------------------------------

#[derive(Debug, Clone)]
struct Kept {
    url: String,
    name: String,
    token: String,
}

fn hex(b: &[u8]) -> String {
    b.iter().map(|b| format!("{b:02x}")).collect()
}

fn unhex(s: &str) -> Option<Vec<u8>> {
    if s.len() % 2 != 0 || !s.bytes().all(|c| c.is_ascii_hexdigit()) {
        return None;
    }
    (0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).ok()).collect()
}

fn load(dir: &Path) -> Vec<Kept> {
    let text = std::fs::read_to_string(dir.join(FILE)).unwrap_or_default();
    text.lines()
        .filter_map(|l| {
            let mut w = l.split('\t');
            let (url, name, sealed) = (w.next()?, w.next()?, w.next()?);
            let token = String::from_utf8(win::unprotect(&unhex(sealed)?)?).ok()?;
            Some(Kept { url: url.into(), name: name.into(), token })
        })
        .collect()
}

fn save(dir: &Path, kept: &[Kept]) -> Result<(), String> {
    let mut text = String::new();
    for k in kept {
        let sealed = win::protect(k.token.as_bytes()).ok_or("Windows could not encrypt the sign-in")?;
        text.push_str(&format!("{}\t{}\t{}\n", k.url, k.name, hex(&sealed)));
    }
    std::fs::create_dir_all(dir).and_then(|_| std::fs::write(dir.join(FILE), text)).map_err(|e| format!("cannot keep the sign-in: {e}"))
}

/// The account name kept for this portal.
pub fn signed_in(dir: &Path, url: &str) -> Option<String> {
    load(dir).into_iter().find(|k| k.url == url).map(|k| k.name)
}

// ---- talking to the portal ----------------------------------------------------------------------

fn quoted(s: &str) -> String {
    format!("\"{}\"", s.replace('\\', "\\\\").replace('"', "\\\""))
}

/// POSTs JSON; the token and the body go on stdin, out of other programs' sight. The status and the answer.
fn post(url: &str, token: Option<&str>, body: &str) -> Result<(u16, Json), String> {
    let mut config = format!("url = {}\nheader = \"Content-Type: application/json\"\ndata = {}\n", quoted(url), quoted(body));
    if let Some(t) = token {
        config.push_str(&format!("header = {}\n", quoted(&format!("Authorization: Bearer {t}"))));
    }
    let mut c = update::tool("curl");
    c.args(["-q", "-sS", "--max-time", "15", "--proto", "=http,https", "-w", "\n%{http_code}", "-K", "-"]);
    c.stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped());
    let mut child = c.spawn().map_err(|e| format!("cannot run curl.exe ({e})"))?;
    child.stdin.take().expect("piped").write_all(config.as_bytes()).map_err(|e| format!("curl.exe: {e}"))?;
    let out = child.wait_with_output().map_err(|e| format!("curl.exe: {e}"))?;
    if !out.status.success() {
        return Err(format!("{} did not answer: {}", host(url), String::from_utf8_lossy(&out.stderr).trim()));
    }
    let text = String::from_utf8_lossy(&out.stdout);
    let (body, code) = text.rsplit_once('\n').ok_or("no answer")?;
    let code = code.trim().parse().unwrap_or(0);
    let json = Json::parse(body.trim()).ok_or_else(|| format!("{} answered HTTP {code}", host(url)))?;
    Ok((code, json))
}

fn refusal(json: &Json, code: u16) -> String {
    let said: String = json.str("error").unwrap_or("").chars().filter(|c| !c.is_control()).take(200).collect();
    if said.is_empty() {
        format!("the portal answered HTTP {code}")
    } else {
        said
    }
}

fn base64url(data: &[u8]) -> String {
    const A: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    let mut out = String::new();
    for c in data.chunks(3) {
        let n = c.iter().enumerate().fold(0u32, |n, (i, b)| n | (u32::from(*b) << (16 - 8 * i)));
        for i in 0..=c.len() {
            out.push(A[((n >> (18 - 6 * i)) & 63) as usize] as char);
        }
    }
    out
}

/// The S256 challenge of a PKCE verifier.
fn challenge(verifier: &str) -> String {
    let mut h = Sha256::default();
    h.update(verifier.as_bytes());
    base64url(&unhex(&h.hex()).unwrap_or_default())
}

/// The value of `name` in the request line's query.
fn query_value<'a>(request: &'a str, name: &str) -> Option<&'a str> {
    let target = request.lines().next()?.split_whitespace().nth(1)?;
    let query = target.strip_prefix("/?")?;
    query.split('&').find_map(|p| p.split_once('=').filter(|(k, _)| *k == name).map(|(_, v)| v))
}

/// Waits for the browser to come back with the code for `state`.
fn wait_for_code(listener: &TcpListener, state: &str) -> Result<String, String> {
    listener.set_nonblocking(true).map_err(|e| e.to_string())?;
    let until = Instant::now() + WAIT;
    while Instant::now() < until {
        let Ok((mut s, _)) = listener.accept() else {
            std::thread::sleep(Duration::from_millis(100));
            continue;
        };
        let _ = s.set_nonblocking(false);
        let _ = s.set_read_timeout(Some(Duration::from_secs(2)));
        let mut buf = [0u8; 4096];
        let n = s.read(&mut buf).unwrap_or(0);
        let request = String::from_utf8_lossy(&buf[..n]);
        let code = (query_value(&request, "state") == Some(state))
            .then(|| query_value(&request, "code"))
            .flatten()
            .filter(|c| !c.is_empty() && c.len() <= 128 && c.bytes().all(|b| b.is_ascii_alphanumeric()));
        let (status, text) = match code {
            Some(_) => ("200 OK", "Signed in. You can close this tab and go back to VI:MP."),
            None => ("404 Not Found", "Nothing here."),
        };
        let page = format!("<!doctype html><meta charset=\"utf-8\"><title>VI:MP</title><p>{text}</p>");
        let _ = write!(s, "HTTP/1.1 {status}\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{page}", page.len());
        if let Some(c) = code {
            return Ok(c.to_string());
        }
    }
    Err("the sign-in was not finished in the browser".into())
}

/// Signs in with the portal at `url` (already through `portal_url`): opens the browser, waits, keeps the token.
/// The account's name.
pub fn sign_in(dir: &Path, url: &str, open: impl Fn(&str) -> bool) -> Result<String, String> {
    let random = || win::random().ok_or_else(|| "Windows gave no random numbers".to_string());
    let verifier = base64url(&random()?);
    let state = hex(&random()?[..16]);
    let listener = TcpListener::bind("127.0.0.1:0").map_err(|e| format!("cannot listen on this PC: {e}"))?;
    let port = listener.local_addr().map_err(|e| e.to_string())?.port();
    let page = format!("{url}/launcher/connect?port={port}&state={state}&challenge={}", challenge(&verifier));
    if !open(&page) {
        return Err(format!("could not open {page}"));
    }
    let code = wait_for_code(&listener, &state)?;
    let body = format!("{{\"code\":\"{code}\",\"verifier\":\"{verifier}\"}}");
    let (status, json) = post(&format!("{url}/launcher/api/token"), None, &body)?;
    let token = json.str("token").filter(|t| status == 200 && t.len() <= 128 && t.bytes().all(|b| b.is_ascii_alphanumeric()));
    let Some(token) = token else { return Err(refusal(&json, status)) };
    let name: String = json.str("name").unwrap_or("").chars().filter(|c| !c.is_control()).take(40).collect();
    let mut kept = load(dir);
    kept.retain(|k| k.url != url);
    kept.push(Kept { url: url.into(), name: name.clone(), token: token.into() });
    save(dir, &kept)?;
    Ok(name)
}

/// Takes the token back at the portal and forgets it here (also when the portal does not answer).
pub fn sign_out(dir: &Path, url: &str) -> Result<(), String> {
    let mut kept = load(dir);
    if let Some(k) = kept.iter().find(|k| k.url == url) {
        let _ = post(&format!("{url}/launcher/api/logout"), Some(&k.token), "{}");
    }
    kept.retain(|k| k.url != url);
    save(dir, &kept)
}

/// A ticket for one join of `server` (host:port). An error says what the player has to do.
pub fn ticket(dir: &Path, url: &str, server: &str) -> Result<String, String> {
    let Some(k) = load(dir).into_iter().find(|k| k.url == url) else {
        return Err(format!("this server asks you to sign in with Discord ({}): sign in first", host(url)));
    };
    let body = format!("{{\"server\":{}}}", quoted(&server.to_ascii_lowercase()));
    let (status, json) = post(&format!("{url}/launcher/api/ticket"), Some(&k.token), &body)?;
    match json.str("ticket").filter(|t| status == 200 && (16..=64).contains(&t.len()) && t.bytes().all(|b| b.is_ascii_alphanumeric())) {
        Some(t) => Ok(t.to_string()),
        None => {
            if status == 401 {
                let mut kept = load(dir);
                kept.retain(|x| x.url != url);
                let _ = save(dir, &kept);
            }
            Err(refusal(&json, status))
        }
    }
}

mod win {
    use std::ffi::c_void;

    #[repr(C)]
    struct Blob {
        len: u32,
        data: *mut u8,
    }

    const UI_FORBIDDEN: u32 = 1;

    #[link(name = "crypt32")]
    extern "system" {
        fn CryptProtectData(input: *const Blob, desc: *const u16, entropy: *const Blob, res: *const c_void, prompt: *const c_void, flags: u32, out: *mut Blob) -> i32;
        fn CryptUnprotectData(input: *const Blob, desc: *mut *mut u16, entropy: *const Blob, res: *const c_void, prompt: *const c_void, flags: u32, out: *mut Blob) -> i32;
    }

    #[link(name = "kernel32")]
    extern "system" {
        fn LocalFree(p: *mut c_void) -> *mut c_void;
    }

    #[link(name = "advapi32")]
    extern "system" {
        #[link_name = "SystemFunction036"]
        fn RtlGenRandom(buf: *mut u8, len: u32) -> u8;
    }

    fn taken(out: Blob) -> Vec<u8> {
        // SAFETY: the API gave `len` bytes at `data`, ours to free once copied.
        unsafe {
            let v = std::slice::from_raw_parts(out.data, out.len as usize).to_vec();
            LocalFree(out.data.cast());
            v
        }
    }

    fn crypt(data: &[u8], seal: bool) -> Option<Vec<u8>> {
        let input = Blob { len: data.len() as u32, data: data.as_ptr() as *mut u8 };
        let mut out = Blob { len: 0, data: std::ptr::null_mut() };
        let null = std::ptr::null();
        // SAFETY: the input outlives the call, which only reads it, and `out` is ours.
        let ok = unsafe {
            if seal {
                CryptProtectData(&input, std::ptr::null(), std::ptr::null(), null, null, UI_FORBIDDEN, &mut out)
            } else {
                CryptUnprotectData(&input, std::ptr::null_mut(), std::ptr::null(), null, null, UI_FORBIDDEN, &mut out)
            }
        };
        (ok != 0).then(|| taken(out))
    }

    pub fn protect(data: &[u8]) -> Option<Vec<u8>> {
        crypt(data, true)
    }

    pub fn unprotect(data: &[u8]) -> Option<Vec<u8>> {
        crypt(data, false)
    }

    pub fn random() -> Option<[u8; 32]> {
        let mut b = [0u8; 32];
        // SAFETY: fills exactly the buffer given.
        (unsafe { RtlGenRandom(b.as_mut_ptr(), b.len() as u32) } != 0).then_some(b)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn portal_addresses() {
        assert_eq!(portal_url("https://portal.example.org/").as_deref(), Some("https://portal.example.org"));
        assert_eq!(portal_url("http://localhost:3000").as_deref(), Some("http://localhost:3000"));
        for bad in ["http://portal.example.org", "https://a.b/?x=1", "file:///c:/x", "https://u@evil", "https://a b", "ftp://x", "https://", "http://localhost.evil.example"] {
            assert_eq!(portal_url(bad), None, "{bad}");
        }
        assert_eq!(host("https://portal.example.org/x"), "portal.example.org");
    }

    #[test]
    fn a_server_says_its_sign_in() {
        let info = |s: &str| provider_of(&Json::parse(s).unwrap());
        assert_eq!(
            info(r#"{"vars":{"vimp_identity_url":"https://p.example","vimp_identity":"required"}}"#),
            Some(Provider { url: "https://p.example".into(), required: true })
        );
        assert_eq!(info(r#"{"vars":{}}"#), None);
    }

    #[test]
    fn pkce_and_the_return() {
        // RFC 7636, appendix B.
        assert_eq!(challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"), "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
        let r = "GET /?code=abc&state=12 HTTP/1.1\r\n\r\n";
        assert_eq!((query_value(r, "code"), query_value(r, "state")), (Some("abc"), Some("12")));
        assert_eq!(query_value("GET /favicon.ico HTTP/1.1", "code"), None);
    }

    #[test]
    fn tokens_are_kept_encrypted() {
        let dir = std::env::temp_dir().join(format!("vimp-signins-{}", std::process::id()));
        let kept = [Kept { url: "https://p.example".into(), name: "Lisa".into(), token: "topsecret".into() }];
        save(&dir, &kept).unwrap();
        assert!(!std::fs::read_to_string(dir.join(FILE)).unwrap().contains("topsecret"));
        assert_eq!(signed_in(&dir, "https://p.example").as_deref(), Some("Lisa"));
        assert_eq!(load(&dir)[0].token, "topsecret");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
