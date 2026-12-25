//! Updates of VI:MP: updates.vimp.app says which releases there are (VI-MP/web, updates/), and GitHub does when it
//! does not answer (github.com/VI-MP/VI-MP, which was github.com/bcortezf/VI-MP).
//!
//! vimp.exe asks for the latest release, and when it is newer than itself, downloads its
//! `*-windows-x64.zip` and puts the files beside vimp.exe. A running vimp.exe (or vimp-server.exe) cannot be
//! overwritten on Windows but can be renamed: the old file becomes `<name>.old`, the new one takes its
//! place, and the `.old` files go at the next start. What the user made is never touched: config.ini,
//! vimp.ini, and the server folder's files that are already there (server.cfg, resources).
//!
//! Windows' own curl.exe and tar.exe download and unzip (HTTPS only). Whoever runs updates.vimp.app does not decide
//! what is installed: a file comes from the releases of github.com/VI-MP/VI-MP (or of the names it had), or its
//! SHA256SUMS.txt carries a signature by one of RELEASE_KEYS (`origin`, `signed`). Nothing is installed unless its SHA-256 (worked out here, `Sha256`) matches what
//! the release publishes: GitHub's digest of the asset and the release's SHA256SUMS.txt, which must agree
//! when both are there; a release with neither is refused. `auto_update` in config.ini: auto (default: install
//! on opening the window), notify (only say so) or off. See docs/SECURITY.md.
//!
//! Two channels (`update_channel` in config.ini, docs/UPDATES.md): stable (default) takes GitHub's latest
//! release, which is never a pre-release (built from main); beta takes the newest release of all,
//! pre-releases included (built from develop, tagged like v0.2.3-beta.1).

use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

/// The repo this version asks for its releases: the VI-MP organization's, where it has lived since the move.
pub const REPO: &str = "VI-MP/VI-MP";
/// Where the repo was before (github.com/bcortezf/VI-MP). GitHub sends that name's API and release files to REPO,
/// and versions made before the move still ask there: its release files stay trusted, so that a release page that
/// still gives the old name, or a redirect, never stops an update. Never create a new repo with this name: it
/// would take the redirect over (AGENTS.md).
pub const REPO_OLD: &str = "bcortezf/VI-MP";
/// Where the repo moved (the VI-MP organization): the same as REPO since the move. Versions made before it trust
/// this name to keep updating once their old address redirects here.
pub const REPO_MOVED: &str = "VI-MP/VI-MP";
/// A name the repo was going to take in the organization (VI-MP/vimp). It kept VI-MP/VI-MP, but versions out
/// there trust this one too, so it stays trusted here: the list only grows.
pub const REPO_FINAL: &str = "VI-MP/vimp";

/// Where VI:MP asks first which releases there are. Released versions call it, so it never changes.
const HOST: &str = "https://updates.vimp.app";
/// The public keys (Ed25519, hex) that sign a release's SHA256SUMS.txt (docs/UPDATES.md, "The release key"). A release
/// file that is not on GitHub is installed only with a signature by one of them. To change keys, a release signed with
/// the old one adds the new one here.
const RELEASE_KEYS: &[&str] = &["1a580cfa5da30432e79d58a92c3f0f53ec328f2563d3cac3a9ad005685750943"];

/// The version of this vimp.exe. VIMP_FAKE_VERSION pretends another one (to test updates).
pub fn current() -> String {
    std::env::var("VIMP_FAKE_VERSION").ok().filter(|v| !v.trim().is_empty()).unwrap_or_else(|| env!("CARGO_PKG_VERSION").to_string())
}

/// What `update_channel` says: "stable" or "beta".
pub fn channel(value: Option<String>) -> &'static str {
    match value.unwrap_or_default().trim().to_ascii_lowercase().as_str() {
        "beta" | "staging" | "pre" | "prerelease" | "develop" => "beta",
        _ => "stable",
    }
}

/// What `auto_update` says: "auto", "notify" or "off".
pub fn mode(value: Option<String>) -> &'static str {
    match value.unwrap_or_default().trim().to_ascii_lowercase().as_str() {
        "off" | "0" | "no" | "false" => "off",
        "notify" | "ask" => "notify",
        _ => "auto",
    }
}

/// A vimp.exe built from the repo (in target\release or target\debug): updates would mix a release into a
/// working copy, so they are off there.
pub fn dev_build(exe_dir: &Path) -> bool {
    let in_target = exe_dir.parent().and_then(|p| p.file_name()).is_some_and(|n| n.eq_ignore_ascii_case("target"));
    in_target && exe_dir.join("../../Cargo.toml").is_file()
}

// ---- versions -----------------------------------------------------------------------------------

/// A version as semver orders it: "v0.2.3-beta.1" -> ([0, 2, 3], ["beta", "1"]). Build metadata (+...) does
/// not count.
fn parse_version(v: &str) -> (Vec<u64>, Vec<String>) {
    let v = v.trim().trim_start_matches(['v', 'V']);
    let v = v.split('+').next().unwrap_or("");
    let (core, pre) = v.split_once('-').unwrap_or((v, ""));
    let mut nums: Vec<u64> = core.split('.').map(|p| p.trim().parse().unwrap_or(0)).collect();
    while nums.len() > 1 && nums.last() == Some(&0) {
        nums.pop();
    }
    let pre = if pre.is_empty() { Vec::new() } else { pre.split('.').map(|s| s.trim().to_ascii_lowercase()).collect() };
    (nums, pre)
}

fn cmp_pre_part(a: &str, b: &str) -> std::cmp::Ordering {
    match (a.parse::<u64>(), b.parse::<u64>()) {
        (Ok(x), Ok(y)) => x.cmp(&y),
        (Ok(_), Err(_)) => std::cmp::Ordering::Less,
        (Err(_), Ok(_)) => std::cmp::Ordering::Greater,
        (Err(_), Err(_)) => a.cmp(b),
    }
}

/// Semver order: 0.2.3-beta.1 < 0.2.3-beta.2 < 0.2.3-rc.1 < 0.2.3 < 0.2.4-beta.1.
pub fn compare(a: &str, b: &str) -> std::cmp::Ordering {
    use std::cmp::Ordering::*;
    let ((mut an, ap), (mut bn, bp)) = (parse_version(a), parse_version(b));
    let n = an.len().max(bn.len());
    an.resize(n, 0);
    bn.resize(n, 0);
    match an.cmp(&bn) {
        Equal => {}
        o => return o,
    }
    match (ap.is_empty(), bp.is_empty()) {
        (true, true) => return Equal,
        (true, false) => return Greater,
        (false, true) => return Less,
        _ => {}
    }
    for (x, y) in ap.iter().zip(&bp) {
        match cmp_pre_part(x, y) {
            Equal => {}
            o => return o,
        }
    }
    ap.len().cmp(&bp.len())
}

/// Is `latest` newer than `current`?
pub fn newer(latest: &str, current: &str) -> bool {
    compare(latest, current) == std::cmp::Ordering::Greater
}

// ---- a small JSON reader (the release from GitHub's API) ------------------------------------------

#[derive(Debug, Clone, PartialEq)]
pub enum Json {
    Null,
    Bool(bool),
    Num(f64),
    Str(String),
    Arr(Vec<Json>),
    Obj(Vec<(String, Json)>),
}

impl Json {
    pub fn parse(s: &str) -> Option<Json> {
        let mut p = Parser { s: s.as_bytes(), i: 0 };
        let v = p.value(0)?;
        p.ws();
        (p.i == p.s.len()).then_some(v)
    }

    pub fn get(&self, key: &str) -> Option<&Json> {
        match self {
            Json::Obj(o) => o.iter().find(|(k, _)| k == key).map(|(_, v)| v),
            _ => None,
        }
    }

    pub fn str(&self, key: &str) -> Option<&str> {
        match self.get(key)? {
            Json::Str(s) => Some(s),
            _ => None,
        }
    }

    pub fn num(&self, key: &str) -> Option<f64> {
        match self.get(key)? {
            Json::Num(n) => Some(*n),
            _ => None,
        }
    }

    pub fn truthy(&self, key: &str) -> bool {
        matches!(self.get(key), Some(Json::Bool(true)))
    }
}

struct Parser<'a> {
    s: &'a [u8],
    i: usize,
}

impl Parser<'_> {
    fn ws(&mut self) {
        while self.i < self.s.len() && self.s[self.i].is_ascii_whitespace() {
            self.i += 1;
        }
    }

    fn eat(&mut self, word: &str) -> bool {
        if self.s[self.i..].starts_with(word.as_bytes()) {
            self.i += word.len();
            true
        } else {
            false
        }
    }

    fn value(&mut self, depth: u32) -> Option<Json> {
        if depth > 64 {
            return None;
        }
        self.ws();
        match *self.s.get(self.i)? {
            b'{' => {
                self.i += 1;
                let mut o = Vec::new();
                self.ws();
                if self.eat("}") {
                    return Some(Json::Obj(o));
                }
                loop {
                    self.ws();
                    let k = self.string()?;
                    self.ws();
                    if !self.eat(":") {
                        return None;
                    }
                    o.push((k, self.value(depth + 1)?));
                    self.ws();
                    if self.eat(",") {
                        continue;
                    }
                    return self.eat("}").then_some(Json::Obj(o));
                }
            }
            b'[' => {
                self.i += 1;
                let mut a = Vec::new();
                self.ws();
                if self.eat("]") {
                    return Some(Json::Arr(a));
                }
                loop {
                    a.push(self.value(depth + 1)?);
                    self.ws();
                    if self.eat(",") {
                        continue;
                    }
                    return self.eat("]").then_some(Json::Arr(a));
                }
            }
            b'"' => self.string().map(Json::Str),
            b't' if self.eat("true") => Some(Json::Bool(true)),
            b'f' if self.eat("false") => Some(Json::Bool(false)),
            b'n' if self.eat("null") => Some(Json::Null),
            _ => {
                let start = self.i;
                while self.i < self.s.len() && matches!(self.s[self.i], b'-' | b'+' | b'.' | b'e' | b'E' | b'0'..=b'9') {
                    self.i += 1;
                }
                std::str::from_utf8(&self.s[start..self.i]).ok()?.parse().ok().map(Json::Num)
            }
        }
    }

    fn hex4(&mut self) -> Option<u32> {
        let h = std::str::from_utf8(self.s.get(self.i..self.i + 4)?).ok()?;
        self.i += 4;
        u32::from_str_radix(h, 16).ok()
    }

    fn string(&mut self) -> Option<String> {
        if !self.eat("\"") {
            return None;
        }
        let mut out = Vec::new();
        loop {
            let c = *self.s.get(self.i)?;
            self.i += 1;
            match c {
                b'"' => return String::from_utf8(out).ok(),
                b'\\' => {
                    let e = *self.s.get(self.i)?;
                    self.i += 1;
                    let ch = match e {
                        b'n' => '\n',
                        b't' => '\t',
                        b'r' => '\r',
                        b'b' => '\u{8}',
                        b'f' => '\u{c}',
                        b'u' => {
                            let hi = self.hex4()?;
                            let cp = if (0xD800..0xDC00).contains(&hi) && self.eat("\\u") {
                                let lo = self.hex4()?;
                                0x10000 + ((hi - 0xD800) << 10) + (lo.wrapping_sub(0xDC00) & 0x3FF)
                            } else {
                                hi
                            };
                            char::from_u32(cp).unwrap_or('\u{FFFD}')
                        }
                        other => other as char,
                    };
                    let mut buf = [0u8; 4];
                    out.extend_from_slice(ch.encode_utf8(&mut buf).as_bytes());
                }
                c => out.push(c),
            }
        }
    }
}

// ---- the latest release -------------------------------------------------------------------------

#[derive(Debug, Clone, PartialEq)]
pub struct Release {
    pub tag: String,
    /// The release's page on GitHub.
    pub page: String,
    pub notes: String,
    pub asset: String,
    pub url: String,
    pub size: u64,
    /// Lowercase hex, when GitHub gives it.
    pub sha256: Option<String>,
    /// The release's SHA256SUMS.txt (tools/package-release.ps1), when it has one.
    pub sums_url: Option<String>,
    /// A GitHub pre-release (the beta channel's).
    pub prerelease: bool,
    /// When it came out (YYYY-MM-DD), "" when GitHub did not say.
    pub date: String,
}

/// The release to install from GitHub's answer: one release (/releases/latest) or a list (/releases), for
/// a channel. Stable never takes a pre-release; beta takes the newest version of all. Err if there is none
/// with a Windows zip.
/// Which release file this program takes: the Windows zip, or the Linux client archive.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Target {
    Windows,
    Linux,
}

impl Target {
    pub const NATIVE: Target = if cfg!(windows) { Target::Windows } else { Target::Linux };

    fn wants(self, name: &str) -> bool {
        let n = name.to_ascii_lowercase();
        match self {
            Target::Windows => n.ends_with("-windows-x64.zip"),
            Target::Linux => n.starts_with("vi-mp-client-") && n.ends_with("-linux-x64.tar.gz"),
        }
    }

    fn missing(self) -> &'static str {
        match self {
            Target::Windows => "Windows zip",
            Target::Linux => "Linux client archive",
        }
    }

    fn program(self) -> &'static str {
        match self {
            Target::Windows => "vimp.exe",
            Target::Linux => "vimp",
        }
    }
}

pub fn release_from(json: &str, channel: &str) -> Result<Release, String> {
    release_from_for(Target::NATIVE, json, channel)
}

pub fn release_from_for(target: Target, json: &str, channel: &str) -> Result<Release, String> {
    let j = Json::parse(json).ok_or("GitHub's answer is not JSON")?;
    if let Some(m) = j.str("message") {
        return Err(format!("GitHub: {m}"));
    }
    let list = match &j {
        Json::Arr(a) => a.iter().collect::<Vec<_>>(),
        one => vec![one],
    };
    let mut first_err = None;
    let mut best: Option<Release> = None;
    for r in list {
        if channel != "beta" && r.truthy("prerelease") {
            continue;
        }
        match release_of(r, target) {
            Ok(rel) => {
                if best.as_ref().map_or(true, |b| newer(&rel.tag, &b.tag)) {
                    best = Some(rel);
                }
            }
            Err(e) => {
                first_err.get_or_insert(e);
            }
        }
    }
    best.ok_or_else(|| first_err.unwrap_or_else(|| format!("{REPO} has no {channel} release yet")))
}

fn release_of(j: &Json, target: Target) -> Result<Release, String> {
    let tag = j.str("tag_name").ok_or("the release has no tag")?.to_string();
    if j.truthy("draft") {
        return Err(format!("{tag} is a draft"));
    }
    let assets = match j.get("assets") {
        Some(Json::Arr(a)) => a.as_slice(),
        _ => &[],
    };
    let mut zip = assets.iter().find(|a| a.str("name").is_some_and(|n| target.wants(n)));
    if target == Target::Windows {
        zip = zip.or_else(|| assets.iter().find(|a| a.str("name").is_some_and(|n| n.to_ascii_lowercase().ends_with(".zip"))));
    }
    let zip = zip.ok_or_else(|| format!("{tag} has no {} yet", target.missing()))?;
    let sha256 = zip
        .str("digest")
        .and_then(|d| d.strip_prefix("sha256:"))
        .map(str::to_ascii_lowercase)
        .filter(|h| is_hex64(h));
    let sums_url = assets
        .iter()
        .find(|a| a.str("name").is_some_and(|n| n.eq_ignore_ascii_case(SUMS)))
        .and_then(|a| a.str("browser_download_url"))
        .map(str::to_string);
    Ok(Release {
        page: j.str("html_url").unwrap_or_default().to_string(),
        notes: j.str("body").unwrap_or_default().to_string(),
        asset: zip.str("name").unwrap_or_default().to_string(),
        url: zip.str("browser_download_url").ok_or("the zip has no download link")?.to_string(),
        size: zip.num("size").unwrap_or(0.0) as u64,
        sha256,
        sums_url,
        prerelease: j.truthy("prerelease"),
        date: j.str("published_at").map(|d| d.chars().take(10).collect()).unwrap_or_default(),
        tag,
    })
}

/// The checksum list a release carries beside its zip.
pub const SUMS: &str = "SHA256SUMS.txt";

fn is_hex64(h: &str) -> bool {
    h.len() == 64 && h.bytes().all(|b| b.is_ascii_hexdigit())
}

/// VIMP_UPDATE_URL is set: a test (docs/UPDATES.md), where file:// and other hosts are allowed.
fn test_mode() -> bool {
    std::env::var("VIMP_UPDATE_URL").is_ok_and(|u| !u.trim().is_empty())
}

/// Whether `url` is a file of this repo's releases on github.com, over HTTPS (GitHub then redirects to its own
/// download host, HTTPS too: curl is told to refuse anything else).
fn on_github(url: &str) -> bool {
    [REPO, REPO_OLD, REPO_MOVED, REPO_FINAL].iter().any(|repo| under(url, &format!("https://github.com/{repo}/releases/download/")))
}

fn under(url: &str, prefix: &str) -> bool {
    !url.contains("..") && !url.contains('@') && url.len() > prefix.len() && url.get(..prefix.len()).is_some_and(|p| p.eq_ignore_ascii_case(prefix))
}

/// What makes a release's files acceptable.
#[derive(Debug, Clone, Copy, PartialEq)]
enum Origin {
    /// They are on this repo's GitHub releases.
    GitHub,
    /// They are on updates.vimp.app: SHA256SUMS.txt must be signed.
    Signed,
    /// A test (`test_mode`): any address.
    Test,
}

/// Where a release's files are, or why they are refused. Its addresses must be those of the version it says it is:
/// otherwise an old release could be passed off as a new one.
fn origin(rel: &Release, test: bool) -> Result<Origin, String> {
    if test {
        return Ok(Origin::Test);
    }
    let refused = |what: &str| Err(format!("{what}: not installed"));
    if !matches!(want(&rel.tag), Ok(Want::Exact(_))) {
        return refused(&format!("\"{}\" is not a version", rel.tag));
    }
    let files = [(Some(rel.url.as_str()), rel.asset.as_str()), (rel.sums_url.as_deref(), SUMS)];
    let files = || files.iter().filter_map(|(url, name)| url.map(|u| (u, *name)));
    if let Some((url, name)) = files().find(|(u, name)| !u.ends_with(&format!("/{}/{name}", rel.tag))) {
        return refused(&format!("{url} is not {name} of {}", rel.tag));
    }
    if files().all(|(u, _)| on_github(u)) {
        return Ok(Origin::GitHub);
    }
    if let Some((url, name)) = files().find(|(u, _)| !under(u, &format!("{HOST}/download/"))) {
        return refused(&format!("{name} is not on {REPO}'s releases or on {HOST} ({url})"));
    }
    // The signature covers the zip's name and hash, so the version in the name is what makes it this version's.
    if rel.asset != format!("VI-MP-{}-windows-x64.zip", rel.tag) {
        return refused(&format!("{} is not the Windows zip of {}", rel.asset, rel.tag));
    }
    Ok(Origin::Signed)
}

fn unhex<const N: usize>(h: &str) -> Option<[u8; N]> {
    let h = h.trim();
    if h.len() != N * 2 || !h.bytes().all(|b| b.is_ascii_hexdigit()) {
        return None;
    }
    let mut out = [0; N];
    for (i, b) in out.iter_mut().enumerate() {
        *b = u8::from_str_radix(&h[i * 2..i * 2 + 2], 16).ok()?;
    }
    Some(out)
}

/// Whether `sig` (hex, what SHA256SUMS.txt.sig holds) is a signature of `sums` by one of `keys`.
fn signed(sums: &[u8], sig: &str, keys: &[&str]) -> bool {
    let Some(sig) = unhex::<64>(sig).map(|s| ed25519_dalek::Signature::from_bytes(&s)) else { return false };
    keys.iter()
        .filter_map(|k| ed25519_dalek::VerifyingKey::from_bytes(&unhex(k)?).ok())
        .any(|k| k.verify_strict(sums, &sig).is_ok())
}

/// The SHA-256 for `asset` in a SHA256SUMS.txt (`<hex>  <name>`, or `<hex> *<name>`), lowercase.
pub fn sum_for(sums: &str, asset: &str) -> Option<String> {
    sums.lines().find_map(|l| {
        let (hash, name) = l.trim().split_once(char::is_whitespace)?;
        let name = name.trim_start().trim_start_matches('*');
        (is_hex64(hash) && name == asset).then(|| hash.to_ascii_lowercase())
    })
}

/// The SHA-256 the download must have: GitHub's digest of the asset and the line for it in SHA256SUMS.txt.
/// Both must agree when both are there; at least one must be. `sums` is the text of SHA256SUMS.txt if the
/// release has one.
pub fn expected_sha256(digest: Option<&str>, sums: Option<&str>, asset: &str) -> Result<String, String> {
    let listed = match sums {
        Some(text) => Some(sum_for(text, asset).ok_or_else(|| format!("{SUMS} does not list {asset}: not installed"))?),
        None => None,
    };
    match (digest.map(str::to_ascii_lowercase), listed) {
        (Some(d), Some(l)) if d != l => Err(format!("GitHub says {asset} has SHA-256 {d}, {SUMS} says {l}: not installed")),
        (Some(d), _) => Ok(d),
        (None, Some(l)) => Ok(l),
        (None, None) => Err(format!("the release publishes no SHA-256 for {asset}, so it cannot be checked: not installed")),
    }
}

/// Whether the downloaded file's SHA-256 (`have`) is the published one (`want`).
pub fn verify(have: &str, want: &str, asset: &str) -> Result<(), String> {
    if have.eq_ignore_ascii_case(want) {
        Ok(())
    } else {
        Err(format!("the download's SHA-256 is {have}, the release says {want} for {asset}: not installed"))
    }
}

/// The releases at `path` of updates.vimp.app, read by `parse`; when it does not answer with any, the ones at `github`
/// of the repo's API. VIMP_UPDATE_URL (another repo, or a file:// to test) is asked instead of both.
fn ask<T>(path: &str, github: &str, none: &str, parse: impl Fn(&str) -> Result<T, String>) -> Result<T, String> {
    if test_mode() {
        return parse(&api_get(&std::env::var("VIMP_UPDATE_URL").unwrap_or_default(), none)?);
    }
    first_of(&[format!("{HOST}{path}"), format!("https://api.github.com/repos/{REPO}{github}")], |url| parse(&api_get(url, none)?))
}

/// The first answer of `urls`, else what went wrong with the last one.
fn first_of<T>(urls: &[String], get: impl Fn(&str) -> Result<T, String>) -> Result<T, String> {
    let mut last = Err("nowhere to ask".to_string());
    for url in urls {
        last = get(url);
        if last.is_ok() {
            break;
        }
    }
    last
}

pub(crate) fn tool(name: &str) -> Command {
    // System32's own, not one that happens to be first in PATH.
    let path = std::env::var_os("SystemRoot")
        .map(|r| PathBuf::from(r).join("System32").join(format!("{name}.exe")))
        .filter(|p| p.is_file())
        .unwrap_or_else(|| PathBuf::from(name));
    let mut c = Command::new(path);
    c.stdin(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    c
}

/// curl.exe for one address: HTTPS only (redirects too), unless a test points elsewhere.
fn curl(url: &str) -> Command {
    let proto = if test_mode() { "=https,file" } else { "=https" };
    let mut c = tool("curl");
    c.args(["-fsSL", "--proto", proto, "--proto-redir", proto, "--retry", "2", "-A"]).arg(format!("VI-MP-updater/{}", current())).arg(url);
    c
}

/// The answer of updates.vimp.app or GitHub's API at `url` (10 s at most). `none`: what to say when it is a 404.
fn api_get(url: &str, none: &str) -> Result<String, String> {
    let out = curl(url)
        .args(["-H", "Accept: application/vnd.github+json", "--connect-timeout", "5", "--max-time", "10"])
        // GitHub is asked next: no waiting for updates.vimp.app to come back.
        .args(if url.starts_with(HOST) { &["--retry", "0"][..] } else { &[] })
        .output()
        .map_err(|e| format!("cannot run curl.exe ({e}); it comes with Windows 10 and 11"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr);
        let err = err.trim();
        return Err(if err.contains("404") {
            none.to_string()
        } else if err.contains("403") || err.contains("429") {
            "GitHub said too many checks from this network; try again in an hour".into()
        } else {
            format!("cannot reach GitHub: {}", if err.is_empty() { "no answer" } else { err })
        });
    }
    Ok(String::from_utf8_lossy(&out.stdout).into_owned())
}

/// The latest release of a channel (10 s at most for each place asked).
pub fn latest(channel: &str) -> Result<Release, String> {
    crate::update_health::observe(&crate::config_path(), channel, crate::now_ms, || {
        let (path, github) = match channel {
            "beta" => ("/v1/latest/beta", "/releases?per_page=30"),
            // /releases/latest skips pre-releases: 404 there can mean "only betas so far".
            _ => ("/v1/latest/stable", "/releases/latest"),
        };
        ask(path, github, &format!("{REPO} has no {channel} release yet"), |body| release_from(body, channel))
    })
}

// ---- picking a version (Settings > Updates > Version to play, `vimp update --to`) ------------------
//
// Unlike the updates above, a pick may go back: Stable after a beta, or the exact version a server runs.

/// The oldest release that can be picked: the first one that updates itself, so VI:MP can always come
/// back from it.
pub const OLDEST_PICK: &str = "0.2.2";

/// What a pick asks for.
#[derive(Debug, Clone, PartialEq)]
pub enum Want {
    /// The newest release of a channel ("stable" or "beta"), older than this one or not.
    Latest(&'static str),
    /// One version, without the v ("0.2.7", "0.2.8-beta.3").
    Exact(String),
}

/// `stable`, `staging` (or `beta`), or a version such as `0.2.7` / `v0.2.8-beta.3`.
pub fn want(s: &str) -> Result<Want, String> {
    let t = s.trim();
    match t.to_ascii_lowercase().as_str() {
        "stable" | "main" => return Ok(Want::Latest("stable")),
        "beta" | "staging" | "pre" | "prerelease" | "develop" => return Ok(Want::Latest("beta")),
        _ => {}
    }
    let v = t.trim_start_matches(['v', 'V']);
    let ok = v.len() <= 32
        && v.as_bytes().first().is_some_and(u8::is_ascii_digit)
        && v.chars().all(|c| c.is_ascii_alphanumeric() || ".-+".contains(c));
    if ok {
        Ok(Want::Exact(v.to_string()))
    } else {
        Err(format!("\"{t}\" is not a version: stable, staging (beta) or a number such as 0.2.7"))
    }
}

/// The releases in GitHub's answer that can be picked, the newest version first: no drafts, none without a
/// Windows zip, none older than OLDEST_PICK.
pub fn releases_from(json: &str) -> Result<Vec<Release>, String> {
    releases_from_for(Target::NATIVE, json)
}

pub fn releases_from_for(target: Target, json: &str) -> Result<Vec<Release>, String> {
    let j = Json::parse(json).ok_or("GitHub's answer is not JSON")?;
    if let Some(m) = j.str("message") {
        return Err(format!("GitHub: {m}"));
    }
    let list = match &j {
        Json::Arr(a) => a.iter().collect::<Vec<_>>(),
        one => vec![one],
    };
    let mut out: Vec<Release> = list
        .into_iter()
        .filter_map(|r| release_of(r, target).ok())
        .filter(|r| compare(&r.tag, OLDEST_PICK) != std::cmp::Ordering::Less)
        .collect();
    out.sort_by(|a, b| compare(&b.tag, &a.tag));
    out.dedup_by(|a, b| compare(&a.tag, &b.tag) == std::cmp::Ordering::Equal);
    Ok(out)
}

/// The release `want` names in a list from `releases_from` (newest first).
pub fn pick<'a>(list: &'a [Release], want: &Want) -> Result<&'a Release, String> {
    match want {
        Want::Latest(ch) => list
            .iter()
            .find(|r| *ch == "beta" || !r.prerelease)
            .ok_or_else(|| format!("{REPO} has no {} release yet", if *ch == "beta" { "staging (beta)" } else { "stable" })),
        Want::Exact(v) => list.iter().find(|r| compare(&r.tag, v) == std::cmp::Ordering::Equal).ok_or_else(|| {
            if compare(v, OLDEST_PICK) == std::cmp::Ordering::Less {
                format!("VI:MP {v} is older than {OLDEST_PICK}, the first that updates itself: it cannot be picked")
            } else {
                format!("VI:MP {v} is not among the releases on GitHub (a build that was never published?)")
            }
        }),
    }
}

/// How to pick version `v` to play on a server that runs it: by its channel when it is the newest there, so VI:MP
/// keeps following that channel; else that exact version, pinned. As the window's "Play vX.Y.Z" does.
pub fn pick_for(list: &[Release], v: &str) -> Want {
    ["stable", "beta"]
        .into_iter()
        .map(Want::Latest)
        .find(|w| pick(list, w).is_ok_and(|r| compare(&r.tag, v) == std::cmp::Ordering::Equal))
        .unwrap_or_else(|| Want::Exact(v.trim_start_matches(['v', 'V']).to_string()))
}

/// The releases that can be picked (GitHub's last 100), newest first.
pub fn releases() -> Result<Vec<Release>, String> {
    ask("/v1/releases", "/releases?per_page=100", &format!("{REPO} has no releases yet"), |body| {
        releases_from(body).and_then(|l| if l.is_empty() { Err(format!("{REPO} has no releases yet")) } else { Ok(l) })
    })
}

// ---- download -----------------------------------------------------------------------------------

fn work_dir(tag: &str) -> PathBuf {
    let tag: String = tag.chars().filter(|c| c.is_ascii_alphanumeric() || ".-_".contains(*c)).collect();
    std::env::temp_dir().join("vimp-update").join(tag)
}

/// The release's SHA256SUMS.txt, if it has one, with its signature checked when `origin` asks for it.
fn fetch_sums(rel: &Release, origin: Origin) -> Result<Option<String>, String> {
    let Some(url) = &rel.sums_url else {
        return if origin == Origin::Signed { Err(format!("{} has no {SUMS}: not installed", rel.tag)) } else { Ok(None) };
    };
    let sums = fetch_small(url, SUMS)?;
    if origin == Origin::Signed {
        let sig = fetch_small(&format!("{url}.sig"), &format!("{SUMS}.sig"))?;
        if !signed(&sums, &String::from_utf8_lossy(&sig), RELEASE_KEYS) {
            return Err(format!("{SUMS} of {} is not signed by VI:MP's release key: not installed", rel.tag));
        }
    }
    Ok(Some(String::from_utf8_lossy(&sums).into_owned()))
}

/// A text file of a release (1 MB at most).
fn fetch_small(url: &str, name: &str) -> Result<Vec<u8>, String> {
    let out = curl(url)
        .args(["--max-time", "30", "--max-filesize", "1048576"])
        .output()
        .map_err(|e| format!("cannot run curl.exe: {e}"))?;
    if !out.status.success() {
        return Err(format!("cannot download {name}: {}", String::from_utf8_lossy(&out.stderr).trim()));
    }
    Ok(out.stdout)
}

/// Downloads the release's zip; `progress(done, total)` while it comes. Refuses an address that `origin`
/// does, then checks size and SHA-256 (`expected_sha256`): a file that does not match is deleted.
pub fn download(rel: &Release, mut progress: impl FnMut(u64, u64)) -> Result<PathBuf, String> {
    let sums = fetch_sums(rel, origin(rel, test_mode())?)?;
    let want = expected_sha256(rel.sha256.as_deref(), sums.as_deref(), &rel.asset)?;
    let dir = work_dir(&rel.tag);
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).map_err(|e| format!("cannot make {}: {e}", dir.display()))?;
    let zip = dir.join("release.zip");
    let mut child = curl(&rel.url)
        .args(["--max-time", "900", "-o"])
        .arg(&zip)
        .stdout(Stdio::null())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| format!("cannot run curl.exe: {e}"))?;
    let mut last = Instant::now();
    let status = loop {
        match child.try_wait() {
            Ok(Some(s)) => break s,
            Ok(None) => {
                if last.elapsed() >= Duration::from_millis(250) {
                    last = Instant::now();
                    progress(std::fs::metadata(&zip).map(|m| m.len()).unwrap_or(0), rel.size);
                }
                std::thread::sleep(Duration::from_millis(50));
            }
            Err(e) => return Err(format!("cannot watch curl.exe: {e}")),
        }
    };
    if !status.success() {
        let mut err = String::new();
        if let Some(mut e) = child.stderr.take() {
            let _ = std::io::Read::read_to_string(&mut e, &mut err);
        }
        return Err(format!("the download failed: {}", err.trim()));
    }
    let got = std::fs::metadata(&zip).map(|m| m.len()).unwrap_or(0);
    progress(got, rel.size.max(got));
    if rel.size > 0 && got != rel.size {
        let _ = std::fs::remove_dir_all(&dir);
        return Err(format!("the download is {got} bytes, the release says {}", rel.size));
    }
    let checked = sha256_file(&zip).and_then(|have| verify(&have, &want, &rel.asset));
    if checked.is_err() {
        let _ = std::fs::remove_dir_all(&dir);
    }
    checked.map(|()| zip)
}

// ---- SHA-256 (FIPS 180-4), so the check needs no other program ---------------------------------------

pub struct Sha256 {
    h: [u32; 8],
    buf: [u8; 64],
    len: usize,
    total: u64,
}

const K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

impl Default for Sha256 {
    fn default() -> Self {
        Sha256 {
            h: [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19],
            buf: [0; 64],
            len: 0,
            total: 0,
        }
    }
}

impl Sha256 {
    fn block(&mut self, b: &[u8; 64]) {
        let mut w = [0u32; 64];
        for (i, c) in b.chunks_exact(4).enumerate() {
            w[i] = u32::from_be_bytes([c[0], c[1], c[2], c[3]]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut h] = self.h;
        for i in 0..64 {
            let t1 = h
                .wrapping_add(e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25))
                .wrapping_add((e & f) ^ (!e & g))
                .wrapping_add(K[i])
                .wrapping_add(w[i]);
            let t2 = (a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22)).wrapping_add((a & b) ^ (a & c) ^ (b & c));
            (h, g, f, e, d, c, b, a) = (g, f, e, d.wrapping_add(t1), c, b, a, t1.wrapping_add(t2));
        }
        for (s, v) in self.h.iter_mut().zip([a, b, c, d, e, f, g, h]) {
            *s = s.wrapping_add(v);
        }
    }

    pub fn update(&mut self, mut data: &[u8]) {
        self.total = self.total.wrapping_add(data.len() as u64);
        while !data.is_empty() {
            let n = (64 - self.len).min(data.len());
            self.buf[self.len..self.len + n].copy_from_slice(&data[..n]);
            self.len += n;
            data = &data[n..];
            if self.len == 64 {
                let b = self.buf;
                self.block(&b);
                self.len = 0;
            }
        }
    }

    /// The digest, lowercase hex.
    pub fn hex(mut self) -> String {
        let bits = self.total.wrapping_mul(8);
        self.update(&[0x80]);
        while self.len != 56 {
            self.update(&[0]);
        }
        self.update(&bits.to_be_bytes());
        self.h.iter().map(|w| format!("{w:08x}")).collect()
    }
}

/// The SHA-256 of a file, lowercase hex.
pub fn sha256_file(path: &Path) -> Result<String, String> {
    use std::io::Read;
    let mut f = std::fs::File::open(path).map_err(|e| format!("cannot read {}: {e}", path.display()))?;
    let mut h = Sha256::default();
    let mut buf = vec![0u8; 1 << 16];
    loop {
        match f.read(&mut buf) {
            Ok(0) => break,
            Ok(n) => h.update(&buf[..n]),
            Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
            Err(e) => return Err(format!("cannot read {}: {e}", path.display())),
        }
    }
    Ok(h.hex())
}

/// Unzips (tar.exe reads zips) and finds the folder with vimp.exe: the zip's root or its one folder.
pub fn extract(zip: &Path) -> Result<PathBuf, String> {
    let dir = zip.with_file_name("files");
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).map_err(|e| format!("cannot make {}: {e}", dir.display()))?;
    let out = tool("tar").arg("-xf").arg(zip).arg("-C").arg(&dir).output().map_err(|e| format!("cannot run tar: {e}"))?;
    if !out.status.success() {
        return Err(format!("cannot unzip the release: {}", String::from_utf8_lossy(&out.stderr).trim()));
    }
    release_root(&dir)
}

fn release_root(dir: &Path) -> Result<PathBuf, String> {
    release_root_for(Target::NATIVE, dir)
}

fn release_root_for(target: Target, dir: &Path) -> Result<PathBuf, String> {
    let program = target.program();
    if dir.join(program).is_file() {
        return Ok(dir.to_path_buf());
    }
    let subs: Vec<PathBuf> = std::fs::read_dir(dir).map_err(|e| e.to_string())?.flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect();
    match subs.as_slice() {
        [one] if one.join(program).is_file() => Ok(one.clone()),
        _ => Err(format!("the release has no {program}")),
    }
}

// ---- install ------------------------------------------------------------------------------------

/// Never written by an update, wherever they are.
const USER_FILES: [&str; 2] = ["config.ini", "vimp.ini"];

/// Every file under `root`, relative to it.
fn files(root: &Path) -> Vec<PathBuf> {
    let mut out = Vec::new();
    let mut todo = vec![PathBuf::new()];
    while let Some(rel) = todo.pop() {
        let Ok(rd) = std::fs::read_dir(root.join(&rel)) else { continue };
        for e in rd.flatten() {
            let r = rel.join(e.file_name());
            match e.file_type() {
                Ok(t) if t.is_dir() => todo.push(r),
                Ok(t) if t.is_file() => out.push(r),
                _ => {}
            }
        }
    }
    out.sort();
    out
}

fn is_old(name: &str) -> bool {
    let n = name.to_ascii_lowercase();
    n.ends_with(".old") || n.contains(".old-")
}

/// Windows ERROR_SHARING_VIOLATION (32): another process (or our own hold) has the file open.
fn file_in_use(err: &std::io::Error) -> bool {
    err.raw_os_error() == Some(32)
}

const MOVE_ASIDE_TRIES: u32 = 25;
const MOVE_ASIDE_WAIT: Duration = Duration::from_millis(100);

fn move_aside_hint(path: &Path) -> Option<&'static str> {
    let name = path.file_name()?.to_string_lossy();
    let n = name.as_ref();
    if n.eq_ignore_ascii_case("ViceHook.dll") || n.eq_ignore_ascii_case("vimp.asi") || n.eq_ignore_ascii_case("xinput1_4.dll") {
        Some("Close GTA VI if it is open, then try the update again.")
    } else if n.eq_ignore_ascii_case("vimp.exe") {
        Some("Only one VI:MP window should run during an update.")
    } else {
        None
    }
}

fn move_aside(dst: &Path) -> Result<Option<PathBuf>, String> {
    if !dst.exists() {
        return Ok(None);
    }
    let old = old_name(dst);
    let mut last = None;
    for attempt in 0..MOVE_ASIDE_TRIES {
        match std::fs::rename(dst, &old) {
            Ok(()) => return Ok(Some(old)),
            Err(e) if file_in_use(&e) && attempt + 1 < MOVE_ASIDE_TRIES => {
                last = Some(e);
                std::thread::sleep(MOVE_ASIDE_WAIT);
            }
            Err(e) => return Err(move_aside_err(dst, &e)),
        }
    }
    Err(move_aside_err(dst, last.as_ref().expect("last error after retries")))
}

fn move_aside_err(dst: &Path, err: &std::io::Error) -> String {
    let mut msg = format!("cannot move {} aside: {err}", dst.display());
    if file_in_use(err) {
        if let Some(hint) = move_aside_hint(dst) {
            msg.push_str(" ");
            msg.push_str(hint);
        }
    }
    msg
}

/// The name the file in use moves to: `<name>.old`, or `<name>.old-<n>` while an older one is still held.
fn old_name(dst: &Path) -> PathBuf {
    let base = dst.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
    let first = dst.with_file_name(format!("{base}.old"));
    if !first.exists() || std::fs::remove_file(&first).is_ok() {
        return first;
    }
    (1..1000).map(|n| dst.with_file_name(format!("{base}.old-{n}"))).find(|p| !p.exists() || std::fs::remove_file(p).is_ok()).unwrap_or(first)
}

#[derive(Debug, Default, PartialEq)]
pub struct Installed {
    pub replaced: Vec<String>,
    pub added: Vec<String>,
    /// The user's files that stayed as they are.
    pub kept: Vec<String>,
}

/// Puts the release's files (`from`) into `to`. All or nothing: if one cannot be written, the ones done
/// already go back as they were.
pub fn install(from: &Path, to: &Path) -> Result<Installed, String> {
    let mut done = Installed::default();
    // (new file, the old one moved aside or None if there was none)
    let mut undo: Vec<(PathBuf, Option<PathBuf>)> = Vec::new();
    let mut result = Ok(());
    for rel in files(from) {
        let name = rel.display().to_string();
        let file = rel.file_name().map(|n| n.to_string_lossy().to_ascii_lowercase()).unwrap_or_default();
        let dst = to.join(&rel);
        let in_server = rel.components().next().is_some_and(|c| c.as_os_str().eq_ignore_ascii_case("server"));
        if USER_FILES.contains(&file.as_str()) || is_old(&file) || (in_server && dst.exists()) {
            if dst.exists() {
                done.kept.push(name);
            }
            continue;
        }
        let src = from.join(&rel);
        if dst.is_file() && std::fs::read(&src).ok() == std::fs::read(&dst).ok() {
            continue;
        }
        let step = (|| -> Result<Option<PathBuf>, String> {
            if let Some(dir) = dst.parent() {
                std::fs::create_dir_all(dir).map_err(|e| format!("cannot make {}: {e}", dir.display()))?;
            }
            let old = move_aside(&dst)?;
            if let Err(e) = std::fs::copy(&src, &dst) {
                if let Some(o) = &old {
                    let _ = std::fs::rename(o, &dst);
                }
                return Err(format!("cannot write {}: {e}", dst.display()));
            }
            Ok(old)
        })();
        match step {
            Ok(old) => {
                if old.is_some() { &mut done.replaced } else { &mut done.added }.push(name);
                undo.push((dst, old));
            }
            Err(e) => {
                result = Err(e);
                break;
            }
        }
    }
    if let Err(e) = result {
        for (dst, old) in undo.into_iter().rev() {
            let _ = std::fs::remove_file(&dst);
            if let Some(o) = old {
                let _ = std::fs::rename(&o, &dst);
            }
        }
        return Err(format!("{e}. Nothing was changed."));
    }
    if let Err(e) = crate::client_digest::write_digest(to) {
        for (dst, old) in undo.into_iter().rev() {
            let _ = std::fs::remove_file(&dst);
            if let Some(o) = old {
                let _ = std::fs::rename(o, &dst);
            }
        }
        return Err(format!("{e}. Nothing was changed."));
    }
    Ok(done)
}

/// The `.old` files a past update left beside vimp.exe and one folder down (the ones still held stay for
/// next time).
pub fn clean_old(dir: &Path) {
    let mut dirs = vec![dir.to_path_buf()];
    if let Ok(rd) = std::fs::read_dir(dir) {
        dirs.extend(rd.flatten().map(|e| e.path()).filter(|p| p.is_dir()));
    }
    for d in dirs {
        let Ok(rd) = std::fs::read_dir(&d) else { continue };
        for e in rd.flatten() {
            if e.file_type().is_ok_and(|t| t.is_file()) && is_old(&e.file_name().to_string_lossy()) {
                let _ = std::fs::remove_file(e.path());
            }
        }
    }
}

pub fn clean_downloads() {
    let _ = std::fs::remove_dir_all(std::env::temp_dir().join("vimp-update"));
}

/// The whole update: download, check, unzip, install into `to`. `progress` gets a line for each step and
/// (done, total) bytes while downloading.
pub fn update(rel: &Release, to: &Path, mut step: impl FnMut(&str), progress: impl FnMut(u64, u64)) -> Result<Installed, String> {
    step(&format!("Downloading {} ({:.1} MB)...", rel.asset, rel.size as f64 / 1e6));
    let zip = download(rel, progress)?;
    step("Checked (SHA-256). Unzipping...");
    let root = extract(&zip)?;
    step("Installing...");
    let done = install(&root, to)?;
    clean_downloads();
    Ok(done)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn release_from(json: &str, channel: &str) -> Result<Release, String> {
        release_from_for(Target::Windows, json, channel)
    }

    fn releases_from(json: &str) -> Result<Vec<Release>, String> {
        releases_from_for(Target::Windows, json)
    }

    fn release_root(dir: &Path) -> Result<PathBuf, String> {
        release_root_for(Target::Windows, dir)
    }

    #[test]
    fn linux_takes_the_client_archive_and_not_the_server_one() {
        let api = r#"{"tag_name":"v0.9.0","assets":[
            {"name":"VI-MP-server-v0.9.0-linux-x64.tar.gz","size":1,"browser_download_url":"https://x/s.tgz"},
            {"name":"VI-MP-v0.9.0-windows-x64.zip","size":1,"browser_download_url":"https://x/w.zip"},
            {"name":"VI-MP-client-v0.9.0-linux-x64.tar.gz","size":2,"browser_download_url":"https://x/c.tgz"}]}"#;
        assert_eq!(release_from_for(Target::Linux, api, "stable").unwrap().asset, "VI-MP-client-v0.9.0-linux-x64.tar.gz");
        assert_eq!(release_from_for(Target::Windows, api, "stable").unwrap().asset, "VI-MP-v0.9.0-windows-x64.zip");
        let only_win = r#"{"tag_name":"v0.9.0","assets":[{"name":"VI-MP-v0.9.0-windows-x64.zip","size":1,"browser_download_url":"https://x/w.zip"}]}"#;
        assert!(release_from_for(Target::Linux, only_win, "stable").unwrap_err().contains("no Linux client archive"));
        let only_server = r#"{"tag_name":"v0.9.0","assets":[{"name":"VI-MP-server-v0.9.0-linux-x64.tar.gz","size":1,"browser_download_url":"https://x/s.tgz"}]}"#;
        assert!(release_from_for(Target::Linux, only_server, "stable").is_err());
    }

    #[cfg(unix)]
    #[test]
    fn a_linux_client_archive_is_unpacked_and_installed_beside_vimp() {
        use std::os::unix::fs::PermissionsExt;
        let root = std::env::temp_dir().join(format!("vimp-linux-update-{}-{}", std::process::id(), now_ms_for_test()));
        let (pack, to) = (root.join("pack"), root.join("install"));
        let top = pack.join("VI-MP-client-v9.9.9-linux-x64");
        std::fs::create_dir_all(top.join("base-save")).unwrap();
        std::fs::write(top.join("vimp"), "new vimp").unwrap();
        std::fs::set_permissions(top.join("vimp"), std::fs::Permissions::from_mode(0o755)).unwrap();
        std::fs::write(top.join("mod.toml"), "new").unwrap();
        std::fs::write(top.join("base-save").join("README.md"), "b").unwrap();
        std::fs::write(top.join("config.ini"), "from the archive").unwrap();
        let tgz = root.join("VI-MP-client-v9.9.9-linux-x64.tar.gz");
        let made = Command::new("tar").arg("-czf").arg(&tgz).arg("-C").arg(&pack).arg("VI-MP-client-v9.9.9-linux-x64").status().unwrap();
        assert!(made.success());

        std::fs::create_dir_all(&to).unwrap();
        std::fs::write(to.join("vimp"), "old vimp").unwrap();
        std::fs::write(to.join("config.ini"), "mine").unwrap();

        let unpacked = extract(&tgz).unwrap();
        assert_eq!(unpacked.file_name().unwrap(), "VI-MP-client-v9.9.9-linux-x64");
        let done = install(&unpacked, &to).unwrap();
        assert_eq!(std::fs::read_to_string(to.join("vimp")).unwrap(), "new vimp");
        assert!(std::fs::metadata(to.join("vimp")).unwrap().permissions().mode() & 0o111 != 0);
        assert_eq!(std::fs::read_to_string(to.join("config.ini")).unwrap(), "mine");
        assert!(to.join("base-save").join("README.md").is_file());
        assert!(done.replaced.contains(&"vimp".to_string()) && done.kept.contains(&"config.ini".to_string()));
        assert!(to.join("vimp.old").is_file());
        let _ = std::fs::remove_dir_all(&root);
    }

    #[cfg(unix)]
    fn now_ms_for_test() -> u128 {
        std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_nanos()).unwrap_or(0)
    }

    #[test]
    fn versions() {
        assert!(newer("v0.2.2", "0.2.1"));
        assert!(newer("v0.10.0", "0.9.9"));
        assert!(newer("1.0", "0.99.99"));
        assert!(!newer("v0.2.1", "0.2.1"));
        assert!(!newer("v0.2.1", "0.2.1.0"));
        assert!(!newer("v0.2.0", "0.2.1"));
        assert!(!newer("v0.2.1-beta", "0.2.1"));
        assert!(newer("v0.2.3-beta.1", "0.2.2"));
        assert!(newer("v0.2.3-beta.2", "0.2.3-beta.1"));
        assert!(newer("v0.2.3-beta.10", "0.2.3-beta.9"));
        assert!(newer("v0.2.3-rc.1", "0.2.3-beta.5"));
        assert!(newer("v0.2.3", "0.2.3-beta.5"));
        assert!(!newer("v0.2.3-beta.5", "0.2.3"));
        assert!(newer("v0.2.3-beta.1.1", "0.2.3-beta.1"));
        assert!(!newer("v0.2.3+build7", "0.2.3"));
        assert_eq!(channel(None), "stable");
        assert_eq!(channel(Some(" Beta ".into())), "beta");
        assert_eq!(channel(Some("staging".into())), "beta");
        assert_eq!(mode(None), "auto");
        assert_eq!(mode(Some(" Off ".into())), "off");
        assert_eq!(mode(Some("0".into())), "off");
        assert_eq!(mode(Some("notify".into())), "notify");
    }

    #[test]
    fn json() {
        let j = Json::parse(r#" {"a":[1,-2.5e1,true,null],"s":"x\"y\\z\n\u00e1\ud83d\ude00","o":{}} "#).unwrap();
        assert_eq!(j.get("a"), Some(&Json::Arr(vec![Json::Num(1.0), Json::Num(-25.0), Json::Bool(true), Json::Null])));
        assert_eq!(j.str("s"), Some("x\"y\\z\ná😀"));
        assert_eq!(j.get("o"), Some(&Json::Obj(vec![])));
        assert!(Json::parse("{\"a\":1,}").is_none());
        assert!(Json::parse("[1] 2").is_none());
        assert!(Json::parse(&"[".repeat(500)).is_none());
    }

    #[test]
    fn release_from_github() {
        let api = r###"{"url":"x","html_url":"https://github.com/bcortezf/VI-MP/releases/tag/v0.2.2","tag_name":"v0.2.2",
          "draft":false,"prerelease":false,"body":"## What's new\r\n- auto-update",
          "assets":[{"name":"notes.txt","size":3,"browser_download_url":"https://x/notes.txt"},
            {"name":"VI-MP-v0.2.2-windows-x64.zip","size":4020616,"digest":"sha256:ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789",
             "browser_download_url":"https://github.com/bcortezf/VI-MP/releases/download/v0.2.2/VI-MP-v0.2.2-windows-x64.zip"}]}"###;
        let r = release_from(api, "stable").unwrap();
        assert_eq!(r.tag, "v0.2.2");
        assert_eq!(r.asset, "VI-MP-v0.2.2-windows-x64.zip");
        assert_eq!(r.size, 4020616);
        assert_eq!(r.sha256.as_deref(), Some("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
        assert!(r.notes.starts_with("## What's new"));
        assert!(!r.prerelease);
        assert!(release_from(r#"{"tag_name":"v1","assets":[]}"#, "stable").unwrap_err().contains("no Windows zip"));
        assert!(release_from(r#"{"message":"Not Found"}"#, "stable").unwrap_err().contains("Not Found"));
    }

    #[test]
    fn channels_pick_their_release() {
        let rel = |tag: &str, pre: bool| {
            format!(
                r#"{{"tag_name":"{tag}","prerelease":{pre},"draft":false,"html_url":"h","body":"",
                "assets":[{{"name":"VI-MP-{tag}-windows-x64.zip","size":1,"browser_download_url":"https://x/{tag}.zip"}}]}}"#
            )
        };
        // GitHub lists the newest first, but do not count on it.
        let list = format!(
            "[{},{},{},{},{}]",
            rel("v0.2.3-beta.1", true),
            rel("v0.2.3-beta.2", true),
            rel("v0.2.2", false),
            r#"{"tag_name":"v0.2.4-beta.1","prerelease":true,"draft":true,"assets":[]}"#,
            rel("v0.2.1", false)
        );
        assert_eq!(release_from(&list, "beta").unwrap().tag, "v0.2.3-beta.2");
        assert!(release_from(&list, "beta").unwrap().prerelease);
        assert_eq!(release_from(&list, "stable").unwrap().tag, "v0.2.2");
        // Beta also takes a stable release once it is the newest.
        let list = format!("[{},{}]", rel("v0.2.3", false), rel("v0.2.3-beta.2", true));
        assert_eq!(release_from(&list, "beta").unwrap().tag, "v0.2.3");
        // A list with only pre-releases has nothing for stable.
        let list = format!("[{}]", rel("v0.2.3-beta.1", true));
        assert!(release_from(&list, "stable").unwrap_err().contains("no stable release"));
        assert_eq!(release_from("[]", "beta").unwrap_err(), format!("{REPO} has no beta release yet"));
        // 0.2.5-beta.1 after 0.2.4: Beta moves up to it, Stable stays on 0.2.4 (nothing newer for it).
        let list = format!("[{},{}]", rel("v0.2.5-beta.1", true), rel("v0.2.4", false));
        assert!(newer("v0.2.5-beta.1", "0.2.4"));
        assert_eq!(release_from(&list, "beta").unwrap().tag, "v0.2.5-beta.1");
        assert_eq!(release_from(&list, "stable").unwrap().tag, "v0.2.4");
        assert!(!newer(&release_from(&list, "stable").unwrap().tag, "0.2.4"));
        assert!(!newer("v0.2.4", "0.2.5-beta.1"));
    }

    #[test]
    fn wants() {
        assert_eq!(want("stable"), Ok(Want::Latest("stable")));
        assert_eq!(want(" Staging "), Ok(Want::Latest("beta")));
        assert_eq!(want("beta"), Ok(Want::Latest("beta")));
        assert_eq!(want("v0.2.7"), Ok(Want::Exact("0.2.7".into())));
        assert_eq!(want("0.2.8-beta.3"), Ok(Want::Exact("0.2.8-beta.3".into())));
        assert!(want("").is_err());
        assert!(want("nightly").is_err());
        assert!(want("0.2.7; del x").is_err());
    }

    #[test]
    fn picks_go_back_too() {
        let rel = |tag: &str, pre: bool| {
            format!(
                r#"{{"tag_name":"{tag}","prerelease":{pre},"draft":false,"html_url":"h","body":"","published_at":"2026-12-12T10:00:00Z",
                "assets":[{{"name":"VI-MP-{tag}-windows-x64.zip","size":1,"browser_download_url":"https://x/{tag}.zip"}}]}}"#
            )
        };
        // As GitHub lists them: by date, not by version (beta.10 after beta.2), a draft, and ones too old.
        let list = format!(
            "[{},{},{},{},{},{},{},{}]",
            rel("v0.2.8-beta.2", true),
            rel("v0.2.8-beta.10", true),
            rel("v0.2.7", false),
            r#"{"tag_name":"v0.2.9-beta.1","prerelease":true,"draft":true,"assets":[]}"#,
            rel("v0.2.7-beta.9", true),
            rel("v0.2.6", false),
            rel("v0.2.1", true),
            rel("v0.1.0", true)
        );
        let l = releases_from(&list).unwrap();
        let tags: Vec<&str> = l.iter().map(|r| r.tag.as_str()).collect();
        assert_eq!(tags, ["v0.2.8-beta.10", "v0.2.8-beta.2", "v0.2.7", "v0.2.7-beta.9", "v0.2.6"]);
        assert_eq!(l[0].date, "2026-12-12");
        // Stable from a newer beta: back to the newest stable release.
        assert_eq!(pick(&l, &Want::Latest("stable")).unwrap().tag, "v0.2.7");
        assert_eq!(pick(&l, &Want::Latest("beta")).unwrap().tag, "v0.2.8-beta.10");
        assert_eq!(pick(&l, &want("0.2.7-beta.9").unwrap()).unwrap().tag, "v0.2.7-beta.9");
        assert_eq!(pick(&l, &want("v0.2.6").unwrap()).unwrap().tag, "v0.2.6");
        // A server's version: the channel it is the newest of, else pinned.
        assert_eq!(pick_for(&l, "0.2.7"), Want::Latest("stable"));
        assert_eq!(pick_for(&l, "v0.2.8-beta.10"), Want::Latest("beta"));
        assert_eq!(pick_for(&l, "v0.2.8-beta.2"), Want::Exact("0.2.8-beta.2".into()));
        assert!(pick(&l, &want("0.2.1").unwrap()).unwrap_err().contains("older than 0.2.2"));
        assert!(pick(&l, &want("0.2.8-beta.7").unwrap()).unwrap_err().contains("not among the releases"));
        // Only betas: Stable has nothing.
        let l = releases_from(&format!("[{}]", rel("v0.2.8-beta.1", true))).unwrap();
        assert!(pick(&l, &Want::Latest("stable")).unwrap_err().contains("no stable release"));
        assert!(releases_from(r#"{"message":"API rate limit exceeded"}"#).unwrap_err().contains("rate limit"));
    }

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-update-test-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    fn put(dir: &Path, rel: &str, text: &str) {
        let p = dir.join(rel);
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(p, text).unwrap();
    }

    fn read(dir: &Path, rel: &str) -> String {
        std::fs::read_to_string(dir.join(rel)).unwrap_or_else(|_| "<none>".into())
    }

    #[test]
    fn install_keeps_the_users_files() {
        let (from, to) = (tmp("from"), tmp("to"));
        for (f, t) in [
            ("vimp.exe", "new exe"),
            ("vimp.asi", "new asi"),
            ("ViceHook.dll", "same"),
            ("licenses/LICENSE-new.txt", "lic"),
            ("server/server.cfg", "release cfg"),
            ("server/resources/hello/fxmanifest.lua", "hello"),
            ("server/resources/extra/fxmanifest.lua", "extra"),
            ("config.ini", "release config"),
        ] {
            put(&from, f, t);
        }
        for (f, t) in [
            ("vimp.exe", "old exe"),
            ("vimp.asi", "old asi"),
            ("ViceHook.dll", "same"),
            ("config.ini", "mine"),
            ("server/server.cfg", "my cfg"),
            ("server/resources/hello/fxmanifest.lua", "my hello"),
        ] {
            put(&to, f, t);
        }
        let done = install(&from, &to).unwrap();
        assert_eq!(read(&to, "vimp.exe"), "new exe");
        assert_eq!(read(&to, "vimp.exe.old"), "old exe");
        assert_eq!(read(&to, "vimp.asi"), "new asi");
        assert_eq!(read(&to, "ViceHook.dll.old"), "<none>");
        assert_eq!(read(&to, "licenses/LICENSE-new.txt"), "lic");
        assert_eq!(read(&to, "config.ini"), "mine");
        assert_eq!(read(&to, "server/server.cfg"), "my cfg");
        assert_eq!(read(&to, "server/resources/hello/fxmanifest.lua"), "my hello");
        assert_eq!(read(&to, "server/resources/extra/fxmanifest.lua"), "extra");
        assert_eq!(done.replaced.len(), 2, "{done:?}");
        assert!(done.kept.iter().any(|k| k.ends_with("server.cfg")));
        // Again: an old .old is replaced, nothing else changes.
        put(&from, "vimp.exe", "newer exe");
        install(&from, &to).unwrap();
        assert_eq!(read(&to, "vimp.exe.old"), "new exe");
        clean_old(&to);
        assert_eq!(read(&to, "vimp.exe.old"), "<none>");
        assert_eq!(read(&to, "vimp.exe"), "newer exe");
        let _ = std::fs::remove_dir_all(&from);
        let _ = std::fs::remove_dir_all(&to);
    }

    #[test]
    fn install_undoes_on_failure() {
        let (from, to) = (tmp("from2"), tmp("to2"));
        put(&from, "a.txt", "new a");
        put(&from, "b/c.txt", "new c");
        put(&to, "a.txt", "old a");
        // "b" is a file where the release needs a folder: the second file cannot be written.
        put(&to, "b", "in the way");
        assert!(install(&from, &to).unwrap_err().contains("Nothing was changed"));
        assert_eq!(read(&to, "a.txt"), "old a");
        assert_eq!(read(&to, "a.txt.old"), "<none>");
        let _ = std::fs::remove_dir_all(&from);
        let _ = std::fs::remove_dir_all(&to);
    }

    #[test]
    fn finds_the_release_folder() {
        let d = tmp("root");
        put(&d, "VI-MP-v0.2.2-windows-x64/vimp.exe", "x");
        assert_eq!(release_root(&d).unwrap(), d.join("VI-MP-v0.2.2-windows-x64"));
        put(&d, "vimp.exe", "x");
        assert_eq!(release_root(&d).unwrap(), d);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn sha256_known_answers() {
        let hex = |d: &[u8]| {
            let mut h = Sha256::default();
            h.update(d);
            h.hex()
        };
        // FIPS 180-4 / NIST examples.
        assert_eq!(hex(b""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        assert_eq!(hex(b"abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        assert_eq!(
            hex(b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
        );
        assert_eq!(hex(&vec![b'a'; 1_000_000]), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
        // Any split of the input gives the same digest (lengths around the 55/56/64-byte padding edges).
        for n in [55usize, 56, 63, 64, 65, 119, 120, 200] {
            let data: Vec<u8> = (0..n).map(|i| (i * 7 + 3) as u8).collect();
            let whole = hex(&data);
            for cut in [0, 1, n / 2, n.saturating_sub(1), n] {
                let mut h = Sha256::default();
                h.update(&data[..cut]);
                h.update(&data[cut..]);
                assert_eq!(h.hex(), whole, "n {n} cut {cut}");
            }
        }
        let d = tmp("sha");
        put(&d, "f.bin", "abc");
        assert_eq!(sha256_file(&d.join("f.bin")).unwrap(), hex(b"abc"));
        assert!(sha256_file(&d.join("missing")).is_err());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn checksums_must_be_published_and_agree() {
        let a = "a".repeat(64);
        let b = "b".repeat(64);
        let zip = "VI-MP-v0.2.5-windows-x64.zip";
        let sums = format!("{a}  {zip}\n\nFiles in the zip (VI-MP-v0.2.5-windows-x64/):\n\n{b}  vimp.exe\n");
        assert_eq!(sum_for(&sums, zip).as_deref(), Some(a.as_str()));
        assert_eq!(sum_for(&sums, "vimp.exe").as_deref(), Some(b.as_str()));
        assert_eq!(sum_for(&format!("{}  {zip}", a.to_uppercase()), zip).as_deref(), Some(a.as_str()));
        assert_eq!(sum_for(&format!("{a} *{zip}"), zip).as_deref(), Some(a.as_str()), "binary-mode marker");
        assert_eq!(sum_for(&sums, "other.zip"), None);
        assert_eq!(sum_for("xyz  VI-MP.zip", "VI-MP.zip"), None, "not a SHA-256");
        // Both there and equal, or only one of them: that one.
        assert_eq!(expected_sha256(Some(&a.to_uppercase()), Some(&sums), zip).unwrap(), a);
        assert_eq!(expected_sha256(Some(&a), None, zip).unwrap(), a);
        assert_eq!(expected_sha256(None, Some(&sums), zip).unwrap(), a);
        // They disagree, the list leaves the zip out, or nothing is published: refused.
        assert!(expected_sha256(Some(&b), Some(&sums), zip).unwrap_err().contains("not installed"));
        assert!(expected_sha256(Some(&a), Some("nothing here"), zip).unwrap_err().contains("does not list"));
        assert!(expected_sha256(None, None, zip).unwrap_err().contains("publishes no SHA-256"));
        assert!(verify(&a, &a.to_uppercase(), zip).is_ok());
        assert!(verify(&a, &b, zip).unwrap_err().contains("not installed"));
    }

    #[test]
    fn downloads_only_from_the_repos_releases() {
        assert_eq!(REPO, "VI-MP/VI-MP", "the organization's repo is the one asked");
        let at = |repo: &str| format!("https://github.com/{repo}/releases/download/v0.2.5/VI-MP-v0.2.5-windows-x64.zip");
        assert!(on_github(&at(REPO)));
        assert!(on_github(&at("vi-mp/vi-mp")), "GitHub names ignore case");
        // The name it had before the move: GitHub redirects it, and older release pages still give it.
        assert!(on_github(&at("bcortezf/VI-MP")), "the old name");
        assert!(on_github(&at("BCortezF/vi-mp")), "the old name, any case");
        // A name it was going to take in the organization stays trusted: the list only grows.
        assert!(on_github(&at("VI-MP/vimp")), "VI-MP/vimp");
        assert!(on_github(&at("vi-mp/VIMP")), "VI-MP/vimp, any case");
        for bad in [
            "https://github.com/VI-MP/resources/releases/download/v0.2.5/x.zip",
            "https://github.com/VI-MP/VI-MP-fork/releases/download/v0.2.5/x.zip",
            "https://github.com/VI-MP/vimp-fork/releases/download/v0.2.5/x.zip",
            "https://github.com/VI-MP/hook/releases/download/v0.2.5/x.zip",
            "https://github.com/someone/vimp/releases/download/v0.2.5/x.zip",
            "https://github.com/VI-MP/VI-MP/releases/download/../../../other/x.zip",
            "http://github.com/bcortezf/VI-MP/releases/download/v0.2.5/x.zip",
            "https://github.com/someone/VI-MP/releases/download/v0.2.5/x.zip",
            "https://github.com/bcortezf/VI-MP-fork/releases/download/v0.2.5/x.zip",
            "https://github.com.evil.example/bcortezf/VI-MP/releases/download/v0.2.5/x.zip",
            "https://github.com/bcortezf/VI-MP/releases/download/../../../other/x.zip",
            "https://github.com/bcortezf/VI-MP/releases/download/",
            "https://evil.example/x.zip",
            "file:///C:/test/x.zip",
        ] {
            assert!(!on_github(bad), "{bad}");
        }
    }

    /// A release as updates.vimp.app gives it, with its files under `base`.
    fn hosted(base: &str, tag: &str) -> Release {
        let api = format!(
            r#"{{"tag_name":"{tag}","assets":[
            {{"name":"VI-MP-{tag}-windows-x64.zip","size":1,"browser_download_url":"{base}/{tag}/VI-MP-{tag}-windows-x64.zip"}},
            {{"name":"SHA256SUMS.txt","size":1,"browser_download_url":"{base}/{tag}/SHA256SUMS.txt"}}]}}"#
        );
        release_from(&api, "stable").unwrap()
    }

    #[test]
    fn files_off_github_need_a_signature() {
        let (github, ours) = ("https://github.com/VI-MP/VI-MP/releases/download", "https://updates.vimp.app/download");
        assert_eq!(origin(&hosted(github, "v0.4.0"), false), Ok(Origin::GitHub));
        assert_eq!(origin(&hosted(ours, "v0.4.0"), false), Ok(Origin::Signed));
        // A zip on GitHub does not vouch for a list from elsewhere, nor the other way round.
        let mixed = Release { sums_url: hosted(ours, "v0.4.0").sums_url, ..hosted(github, "v0.4.0") };
        assert!(origin(&mixed, false).unwrap_err().contains("not installed"));
        for bad in ["https://evil.example/download", "http://updates.vimp.app/download", "https://updates.vimp.app.evil.example/download", "https://updates.vimp.app/download/.."] {
            assert!(origin(&hosted(bad, "v0.4.0"), false).unwrap_err().contains("not installed"), "{bad}");
        }
        // Without its list there is nothing signed.
        let bare = Release { sums_url: None, ..hosted(ours, "v0.4.0") };
        assert_eq!(origin(&bare, false), Ok(Origin::Signed));
        assert!(fetch_sums(&bare, Origin::Signed).unwrap_err().contains("not installed"));
        // A test (VIMP_UPDATE_URL) may use file:// and its own server.
        assert_eq!(origin(&hosted("file:///C:/test", "v0.4.0"), true), Ok(Origin::Test));
    }

    #[test]
    fn an_old_release_is_not_passed_off_as_a_new_one() {
        for base in ["https://github.com/VI-MP/VI-MP/releases/download", "https://updates.vimp.app/download"] {
            let old = hosted(base, "v0.2.5");
            assert!(origin(&Release { tag: "v9.9.9".into(), ..old.clone() }, false).unwrap_err().contains("not installed"));
            // The tag names the folder the download goes to.
            assert!(origin(&Release { tag: "..".into(), ..old }, false).unwrap_err().contains("not a version"));
        }
        // The signed list names the zip with its version: another name for it is refused.
        let mut r = hosted("https://updates.vimp.app/download", "v9.9.9");
        r.asset = "VI-MP-v0.2.5-windows-x64.zip".into();
        r.url = "https://updates.vimp.app/download/v9.9.9/VI-MP-v0.2.5-windows-x64.zip".into();
        assert!(origin(&r, false).unwrap_err().contains("not the Windows zip"));
    }

    #[test]
    fn signatures() {
        // Made as the release does (docs/UPDATES.md), with a key made for this test: openssl pkeyutl -sign -rawin.
        let key = "fe62eaee306de9e946f5cb121069357d2446e5c6c7d0f12dc63554ad97a622e4";
        let sig = "ceae747c2e9a89d1e116e99e4ea9daf07fa4b3a2d8b50c144e4e15552cbf8ddeebb683935cfdd86049a143165a802d10a22e9aa80d582ca0d7bc267c11d94507\n";
        let sums = b"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  VI-MP-v0.4.0-windows-x64.zip\r\n";
        let other = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
        assert!(signed(sums, sig, &[key]));
        assert!(signed(sums, sig, &[other, key]), "any of the keys");
        assert!(!signed(sums, sig, &[other]));
        assert!(!signed(sums, sig, &[]), "no key yet: nothing is signed");
        assert!(!signed(b"another list", sig, &[key]));
        assert!(!signed(sums, "", &[key]));
        assert!(!signed(sums, &sig.replacen(&sig[..1], if sig.starts_with('0') { "1" } else { "0" }, 1), &[key]));
        assert!(RELEASE_KEYS.iter().all(|k| unhex(k).is_some_and(|k| ed25519_dalek::VerifyingKey::from_bytes(&k).is_ok())), "RELEASE_KEYS");
    }

    #[test]
    fn github_answers_when_updates_vimp_app_does_not() {
        let urls = ["ours".to_string(), "github".to_string()];
        assert_eq!(first_of(&urls, |u| Ok(u.to_string())), Ok("ours".into()));
        assert_eq!(first_of(&urls, |u| if u == "ours" { Err("down".into()) } else { Ok(u.to_string()) }), Ok("github".into()));
        assert_eq!(first_of(&urls, |u| Err::<(), _>(u.to_string())), Err("github".into()));
    }

    #[test]
    fn a_release_lists_its_checksums_file() {
        let api = r#"{"tag_name":"v0.2.5","assets":[
            {"name":"VI-MP-v0.2.5-windows-x64.zip","size":1,"browser_download_url":"https://github.com/bcortezf/VI-MP/releases/download/v0.2.5/VI-MP-v0.2.5-windows-x64.zip"},
            {"name":"SHA256SUMS.txt","size":1,"browser_download_url":"https://github.com/bcortezf/VI-MP/releases/download/v0.2.5/SHA256SUMS.txt"}]}"#;
        let r = release_from(api, "stable").unwrap();
        assert_eq!(r.sums_url.as_deref(), Some("https://github.com/bcortezf/VI-MP/releases/download/v0.2.5/SHA256SUMS.txt"));
        assert_eq!(r.sha256, None);
        assert_eq!(release_from(r#"{"tag_name":"v1","assets":[{"name":"a-windows-x64.zip","browser_download_url":"u"}]}"#, "stable").unwrap().sums_url, None);
    }

    #[test]
    fn dev_builds_are_left_alone() {
        let d = tmp("dev");
        put(&d, "Cargo.toml", "[workspace]");
        std::fs::create_dir_all(d.join("target").join("release")).unwrap();
        assert!(dev_build(&d.join("target").join("release")));
        assert!(!dev_build(&d));
        let _ = std::fs::remove_dir_all(&d);
    }
}
