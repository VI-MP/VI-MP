//! A bounded snapshot of the server operator's opted-in save slots.

use std::collections::HashMap;
use std::io::Read;
use std::path::Path;
use std::sync::Arc;

use vimp_proto::sha256;

const MAX_FILES: usize = 64;
const MAX_FILE: u64 = 4 << 20;
const MAX_TOTAL: u64 = 16 << 20;

#[derive(Debug)]
pub struct BaseSave {
    pub manifest: String,
    pub files: HashMap<[u8; 32], Arc<Vec<u8>>>,
}

impl BaseSave {
    pub fn load(root: &Path) -> Result<Self, String> {
        let metadata =
            std::fs::symlink_metadata(root).map_err(|e| format!("{}: {e}", root.display()))?;
        if metadata.file_type().is_symlink() || !metadata.is_dir() {
            return Err("base save: configured path is not a real directory".into());
        }

        fn walk(
            root: &Path,
            relative: &str,
            depth: usize,
            entries: &mut Vec<(String, Vec<u8>)>,
            total: &mut u64,
        ) -> Result<(), String> {
            if depth > 3 {
                return Err("base save: directory nesting is too deep".into());
            }
            let dir = if relative.is_empty() {
                root.to_path_buf()
            } else {
                root.join(relative)
            };
            for entry in std::fs::read_dir(&dir).map_err(|e| format!("{}: {e}", dir.display()))? {
                let entry = entry.map_err(|e| format!("{}: {e}", dir.display()))?;
                let name = entry
                    .file_name()
                    .into_string()
                    .map_err(|_| "base save: non-UTF-8 filename")?;
                if relative.is_empty() && !name.starts_with("SARC") {
                    continue;
                }
                if !valid_component(&name) {
                    return Err(format!("base save: invalid name {name}"));
                }
                let path = if relative.is_empty() {
                    name.clone()
                } else {
                    format!("{relative}/{name}")
                };
                let kind = entry.file_type().map_err(|e| format!("{path}: {e}"))?;
                if kind.is_symlink() {
                    return Err(format!("base save: symlink not allowed: {path}"));
                }
                if kind.is_dir() {
                    walk(root, &path, depth + 1, entries, total)?;
                } else if kind.is_file() && depth > 0 {
                    if entries.len() >= MAX_FILES {
                        return Err("base save: too many files".into());
                    }
                    let metadata = entry.metadata().map_err(|e| format!("{path}: {e}"))?;
                    if metadata.len() > MAX_FILE {
                        return Err(format!("base save: file too large: {path}"));
                    }
                    let mut bytes = Vec::new();
                    std::fs::File::open(entry.path())
                        .map_err(|e| format!("{path}: {e}"))?
                        .take(MAX_FILE + 1)
                        .read_to_end(&mut bytes)
                        .map_err(|e| format!("{path}: {e}"))?;
                    *total = total.saturating_add(bytes.len() as u64);
                    if bytes.len() as u64 > MAX_FILE || *total > MAX_TOTAL {
                        return Err("base save: total size limit exceeded".into());
                    }
                    entries.push((path, bytes));
                } else {
                    return Err(format!("base save: unsupported entry {path}"));
                }
            }
            Ok(())
        }

        let mut entries = Vec::new();
        let mut total = 0u64;
        walk(root, "", 0, &mut entries, &mut total)?;
        if entries.is_empty() {
            return Err("base save: no slot files found".into());
        }
        entries.sort_by(|a, b| a.0.cmp(&b.0));

        let mut files = HashMap::new();
        let mut manifest = String::from(r#"{"version":1,"files":["#);
        for (index, (path, bytes)) in entries.into_iter().enumerate() {
            let hash = sha256::sha256(&bytes);
            if index > 0 {
                manifest.push(',');
            }
            manifest.push_str(&format!(
                r#"{{"path":"{path}","sha256":"{}","size":{}}}"#,
                sha256::hex(&hash),
                bytes.len()
            ));
            files.insert(hash, Arc::new(bytes));
        }
        manifest.push_str("]}");
        Ok(BaseSave { manifest, files })
    }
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

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    #[test]
    fn snapshots_only_synthetic_slot_files_and_emits_their_hashes() {
        let root = std::env::temp_dir().join(format!(
            "vimp-server-base-save-{}-{}",
            std::process::id(),
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let slot = root.join("SARC0000~test").join("v5");
        std::fs::create_dir_all(&slot).unwrap();
        std::fs::write(slot.join("0"), b"synthetic integration save").unwrap();
        std::fs::write(root.join("README.md"), b"not distributed").unwrap();
        std::fs::create_dir(root.join("other")).unwrap();

        let save = BaseSave::load(&root).unwrap();
        let hash = sha256::sha256(b"synthetic integration save");
        assert!(save.manifest.contains(&sha256::hex(&hash)));
        assert!(save.manifest.contains(r#""path":"SARC0000~test/v5/0""#));
        assert_eq!(
            &**save.files.get(&hash).unwrap(),
            b"synthetic integration save"
        );
        assert_eq!(save.files.len(), 1);
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn rejects_invalid_names_and_oversized_slot_files() {
        assert!(!valid_component(".."));
        assert!(!valid_component("CON"));
        assert!(valid_component("SARC0000~test"));

        let root = std::env::temp_dir().join(format!(
            "vimp-server-base-save-large-{}-{}",
            std::process::id(),
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let slot = root.join("SARC0000~test").join("v5");
        std::fs::create_dir_all(&slot).unwrap();
        std::fs::write(slot.join("0"), vec![0; MAX_FILE as usize + 1]).unwrap();
        assert!(BaseSave::load(&root)
            .unwrap_err()
            .contains("file too large"));
        std::fs::remove_dir_all(root).unwrap();
    }

    #[cfg(unix)]
    #[test]
    fn rejects_symlinks_in_slot_directories() {
        let root = std::env::temp_dir().join(format!(
            "vimp-server-base-save-symlink-{}-{}",
            std::process::id(),
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        let slot = root.join("SARC0000~test").join("v5");
        std::fs::create_dir_all(&slot).unwrap();
        let target = root.join("outside");
        std::fs::write(&target, b"synthetic").unwrap();
        std::os::unix::fs::symlink(&target, slot.join("0")).unwrap();
        assert!(BaseSave::load(&root)
            .unwrap_err()
            .contains("symlink not allowed"));
        std::fs::remove_dir_all(root).unwrap();
    }
}
