//! The server's information over HTTP, in the shape FXServer gives it: `/info.json`,
//! `/players.json` and `/dynamic.json`, on the TCP port of the same number as the game's UDP port.
//! Server lists, launchers and bots written for FiveM read these.
//!
//! VI:MP's own: `/vimp/files.json`, every client file of the started resources by its SHA-256, and
//! `/vimp/file/<sha256>`, one of them: the launcher downloads them into its cache before the game starts. On a
//! server with a password (sv_password) both need it, in an `X-VIMP-Password` header: 401 without it.
//!
//! Std only and polled from the server's one thread, never waiting on a connection: a request is answered
//! and closed as soon as it has all come. A file goes out on a thread of its own (a few at once), so a slow
//! download never holds the game's tick.

use std::io::{ErrorKind, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

use crate::FileIndex;
use vimp_proto::sha256;

/// What the answers are made of, taken from the server when a request comes.
#[derive(Debug, Default, Clone)]
pub struct Info {
    pub version: String,
    pub max: usize,
    /// (id, name)
    pub players: Vec<(u16, String)>,
    pub resources: Vec<String>,
    /// The convars set with `sets` (public by definition), in order.
    pub vars: Vec<(String, String)>,
    /// The chat commands the server answers (Core::chat_commands): "vimpChat".
    pub chat_commands: Vec<String>,
    /// The client files (Core::file_index), for `/vimp/files.json` and `/vimp/file/<sha256>`.
    pub files: Arc<FileIndex>,
    /// sv_password: the client files are given only to a request that says it (`X-VIMP-Password`).
    pub password: Option<String>,
    /// `load_server_icon`: the PNG in base64 (see `load_icon`), info.json's "icon" as FXServer has it.
    pub icon: Option<Arc<str>>,
}

/// The largest icon file taken.
pub const ICON_MAX_BYTES: usize = 64 * 1024;
/// An icon's sides, in pixels: square, as FXServer asks (96 there), from 16 to 256.
pub const ICON_SIDES: std::ops::RangeInclusive<u32> = 16..=256;

/// Standard base64, padded.
pub fn base64(bytes: &[u8]) -> String {
    const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for c in bytes.chunks(3) {
        let n = (c[0] as u32) << 16 | (*c.get(1).unwrap_or(&0) as u32) << 8 | *c.get(2).unwrap_or(&0) as u32;
        out.push(T[(n >> 18) as usize & 63] as char);
        out.push(T[(n >> 12) as usize & 63] as char);
        out.push(if c.len() > 1 { T[(n >> 6) as usize & 63] as char } else { '=' });
        out.push(if c.len() > 2 { T[n as usize & 63] as char } else { '=' });
    }
    out
}

/// A server icon's bytes as info.json carries them (base64), or why they are refused: it must be a PNG, square,
/// with sides in `ICON_SIDES` and no larger than `ICON_MAX_BYTES`.
pub fn icon_base64(png: &[u8]) -> Result<String, String> {
    if png.len() > ICON_MAX_BYTES {
        return Err(format!("{} bytes: the most is {ICON_MAX_BYTES}", png.len()));
    }
    // The signature, then the first chunk: its length (13), "IHDR", width and height.
    if png.len() < 24 || png[..8] != [0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A] || &png[12..16] != b"IHDR" {
        return Err("not a PNG image".into());
    }
    let side = |at: usize| u32::from_be_bytes([png[at], png[at + 1], png[at + 2], png[at + 3]]);
    let (w, h) = (side(16), side(20));
    if w != h || !ICON_SIDES.contains(&w) {
        return Err(format!("{w}x{h}: it must be square, {} to {} pixels a side (96x96 is the usual)", ICON_SIDES.start(), ICON_SIDES.end()));
    }
    Ok(base64(png))
}

/// Reads the file `load_server_icon` names.
pub fn load_icon(path: &std::path::Path) -> Result<String, String> {
    let len = std::fs::metadata(path).map_err(|e| e.to_string())?.len();
    if len > ICON_MAX_BYTES as u64 {
        return Err(format!("{len} bytes: the most is {ICON_MAX_BYTES}"));
    }
    icon_base64(&std::fs::read(path).map_err(|e| e.to_string())?)
}

/// The value of header `name` in a request (its first line skipped), trimmed.
fn header<'a>(req: &'a str, name: &str) -> Option<&'a str> {
    req.lines().skip(1).find_map(|l| l.split_once(':').filter(|(k, _)| k.trim().eq_ignore_ascii_case(name)).map(|(_, v)| v.trim()))
}

/// Whether two strings are the same, taking as long whichever byte differs (a password compared byte by byte must not
/// say how much of it was right by how fast it answers).
fn same(a: &str, b: &str) -> bool {
    a.len() == b.len() && a.bytes().zip(b.bytes()).fold(0u8, |d, (x, y)| d | (x ^ y)) == 0
}

pub(crate) fn esc(s: &str) -> String {
    let mut o = String::with_capacity(s.len() + 2);
    o.push('"');
    for c in s.chars() {
        match c {
            '"' => o.push_str("\\\""),
            '\\' => o.push_str("\\\\"),
            '\n' => o.push_str("\\n"),
            '\r' => o.push_str("\\r"),
            '\t' => o.push_str("\\t"),
            c if (c as u32) < 0x20 => o.push_str(&format!("\\u{:04x}", c as u32)),
            c => o.push(c),
        }
    }
    o.push('"');
    o
}

impl Info {
    fn var(&self, name: &str) -> Option<&str> {
        self.vars.iter().find(|(k, _)| k == name).map(|(_, v)| v.as_str())
    }

    /// The JSON for a request path, or None (404).
    pub fn respond(&self, path: &str) -> Option<String> {
        let path = path.split('?').next().unwrap_or("");
        match path {
            "/info.json" => {
                let res: Vec<String> = self.resources.iter().map(|r| esc(r)).collect();
                let mut vars: Vec<String> = self.vars.iter().map(|(k, v)| format!("{}:{}", esc(k), esc(v))).collect();
                if self.var("sv_maxClients").is_none() {
                    vars.push(format!("\"sv_maxClients\":{}", esc(&self.max.to_string())));
                }
                let cmds: Vec<String> = self.chat_commands.iter().map(|c| esc(c)).collect();
                // base64 has nothing to escape
                let icon = self.icon.as_deref().map(|i| format!("\"icon\":\"{i}\",")).unwrap_or_default();
                // FXServer's fields, then VI:MP's chat: the clients' /help lists these commands and sends them here.
                Some(format!(
                    "{{\"enhancedHostSupport\":false,{icon}\"resources\":[{}],\"server\":{},\"vars\":{{{}}},\"version\":0,\"vimpChat\":{{\"commands\":[{}]}}}}",
                    res.join(","),
                    esc(&format!("VI:MP {}", self.version)),
                    vars.join(","),
                    cmds.join(",")
                ))
            }
            // The players' addresses are not given out: FXServer also answers a fixed one.
            "/players.json" => {
                let p: Vec<String> = self
                    .players
                    .iter()
                    .map(|(id, name)| {
                        format!(
                            "{{\"endpoint\":\"127.0.0.1\",\"id\":{id},\"identifiers\":[{}],\"name\":{},\"ping\":0}}",
                            esc(&format!("vimp:{name}")),
                            esc(name)
                        )
                    })
                    .collect();
                Some(format!("[{}]", p.join(",")))
            }
            "/vimp/files.json" => Some(self.files.list.clone()),
            "/dynamic.json" => Some(format!(
                "{{\"clients\":{},\"gametype\":{},\"hostname\":{},\"iv\":\"0\",\"mapname\":{},\"sv_maxclients\":{}}}",
                self.players.len(),
                esc(self.var("gametype").unwrap_or("")),
                esc(self.var("sv_hostname").unwrap_or("VI:MP")),
                esc(self.var("mapname").unwrap_or("")),
                esc(&self.max.to_string())
            )),
            _ => None,
        }
    }
}

/// How long a connection may take to send its request. The request often comes well after the connection:
/// through a TCP proxy or tunnel, or a filter in front of the server, the bytes follow it by a round trip or more.
const REQUEST_WAIT: Duration = Duration::from_secs(2);
/// The most of a request that is read: the request line and the headers.
const MAX_REQUEST: usize = 1024;
/// Connections waiting for their request at once; past it the oldest is dropped (a flood of idle
/// connections can cost answers, never the game's tick or memory).
const MAX_PENDING: usize = 32;
/// New connections taken per poll.
const ACCEPT_PER_POLL: usize = 4;
/// Files going out at once (`/vimp/file/`); past it a request is answered 503 and the launcher tries again.
const MAX_SENDING: usize = 8;
/// How long writing one file may wait on a reader that does not read.
const FILE_WRITE_WAIT: Duration = Duration::from_secs(20);
static SENDING: AtomicUsize = AtomicUsize::new(0);

/// A connection whose request has not all come yet.
struct Pending {
    s: TcpStream,
    buf: Vec<u8>,
    at: Instant,
}

/// What a connection has sent so far.
enum Request {
    /// Not all of it yet: wait for more.
    Partial,
    /// All of it (or as much as is read), with the request line.
    Done,
    /// Closed or broken before saying anything useful: drop it.
    Gone,
}

impl Pending {
    /// Reads what has come, without waiting.
    fn read(&mut self) -> Request {
        let mut chunk = [0u8; MAX_REQUEST];
        loop {
            let room = MAX_REQUEST - self.buf.len();
            match self.s.read(&mut chunk[..room]) {
                Ok(0) => return if has_line(&self.buf) { Request::Done } else { Request::Gone },
                Ok(n) => {
                    self.buf.extend_from_slice(&chunk[..n]);
                    if headers_end(&self.buf) || self.buf.len() >= MAX_REQUEST {
                        return Request::Done;
                    }
                }
                Err(e) if e.kind() == ErrorKind::WouldBlock => return Request::Partial,
                Err(e) if e.kind() == ErrorKind::Interrupted => continue,
                Err(_) => return Request::Gone,
            }
        }
    }
}

/// The end of the headers (a blank line) has come.
fn headers_end(b: &[u8]) -> bool {
    b.windows(4).any(|w| w == b"\r\n\r\n") || b.windows(2).any(|w| w == b"\n\n")
}

/// The request line has come.
fn has_line(b: &[u8]) -> bool {
    b.contains(&b'\n')
}

/// The method and path of a request's first line.
fn request_line(b: &[u8]) -> (String, String) {
    let req = String::from_utf8_lossy(b);
    let mut first = req.lines().next().unwrap_or("").split_whitespace();
    (first.next().unwrap_or("").to_string(), first.next().unwrap_or("").to_string())
}

pub struct Http {
    listener: TcpListener,
    pending: Vec<Pending>,
}

impl Http {
    pub fn bind(addr: &str) -> std::io::Result<Http> {
        let listener = TcpListener::bind(addr)?;
        listener.set_nonblocking(true)?;
        Ok(Http { listener, pending: Vec::new() })
    }

    /// Takes the new connections and answers those whose request has all come, without ever waiting on one:
    /// a request still on its way is read again on the next polls, for REQUEST_WAIT at most. `info` is
    /// asked once per poll at most, and only when there is something to answer.
    pub fn poll(&mut self, info: impl Fn() -> Info) {
        self.poll_at(Instant::now(), info);
    }

    fn poll_at(&mut self, now: Instant, info: impl Fn() -> Info) {
        for _ in 0..ACCEPT_PER_POLL {
            let Ok((s, _)) = self.listener.accept() else { break };
            // Accepted sockets do not take the listener's non-blocking mode everywhere.
            if s.set_nonblocking(true).is_err() {
                continue;
            }
            if self.pending.len() >= MAX_PENDING {
                self.pending.remove(0);
            }
            self.pending.push(Pending { s, buf: Vec::new(), at: now });
        }
        if self.pending.is_empty() {
            return;
        }
        let mut info_now: Option<Info> = None;
        let mut i = 0;
        while i < self.pending.len() {
            let p = &mut self.pending[i];
            let late = now.duration_since(p.at) >= REQUEST_WAIT;
            match p.read() {
                Request::Partial if !late => i += 1,
                // Out of time: answer what has come if the request line is there, else give up on it.
                Request::Partial if has_line(&p.buf) => answer(self.pending.remove(i), &mut info_now, &info),
                Request::Partial | Request::Gone => drop(self.pending.remove(i)),
                Request::Done => answer(self.pending.remove(i), &mut info_now, &info),
            }
        }
    }
}

/// Answers a request and closes its connection.
fn answer(p: Pending, info_now: &mut Option<Info>, info: &impl Fn() -> Info) {
    let Pending { mut s, buf, .. } = p;
    let (method, path) = request_line(&buf);
    let bare = path.split('?').next().unwrap_or("");
    if method == "GET" && bare.starts_with("/vimp/") {
        let need = info_now.get_or_insert_with(info).password.clone().filter(|p| !p.is_empty());
        if let Some(pw) = need {
            let req = String::from_utf8_lossy(&buf);
            if !header(&req, "x-vimp-password").is_some_and(|got| same(got, &pw)) {
                let body = "{\"error\":\"password\"}";
                let _ = s.set_nonblocking(false);
                let _ = s.set_write_timeout(Some(Duration::from_millis(30)));
                let _ = s.write_all(
                    format!(
                        "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
                        body.len()
                    )
                    .as_bytes(),
                );
                return;
            }
        }
    }
    if method == "GET" {
        if let Some(hex) = bare.strip_prefix("/vimp/file/") {
            let file = sha256::from_hex(hex).and_then(|h| info_now.get_or_insert_with(info).files.by_hash.get(&h).cloned());
            return send_file(s, file);
        }
    }
    let body = if method == "GET" { info_now.get_or_insert_with(info).respond(&path) } else { None };
    let (status, body) = match body {
        Some(b) => ("200 OK", b),
        None => ("404 Not Found", "{\"error\":\"not found\"}".to_string()),
    };
    // A short wait to write, as before: an answer is small, and a reader that does not read loses it.
    let _ = s.set_nonblocking(false);
    let _ = s.set_write_timeout(Some(Duration::from_millis(30)));
    let _ = s.write_all(
        format!(
            "HTTP/1.1 {status}\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: {}\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n{body}",
            body.len()
        )
        .as_bytes(),
    );
}

/// Sends one client file (404 if there is no such file, 503 when MAX_SENDING are going out), on a thread of its own.
fn send_file(mut s: TcpStream, file: Option<Arc<Vec<u8>>>) {
    let head = |status: &str, len: usize, kind: &str| {
        format!(
            "HTTP/1.1 {status}\r\nContent-Type: {kind}\r\nContent-Length: {len}\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n"
        )
    };
    let _ = s.set_nonblocking(false);
    let _ = s.set_write_timeout(Some(Duration::from_millis(30)));
    let Some(bytes) = file else {
        let body = "{\"error\":\"not found\"}";
        let _ = s.write_all(format!("{}{body}", head("404 Not Found", body.len(), "application/json")).as_bytes());
        return;
    };
    if SENDING.fetch_add(1, Ordering::SeqCst) >= MAX_SENDING {
        SENDING.fetch_sub(1, Ordering::SeqCst);
        let _ = s.write_all(head("503 Service Unavailable", 0, "text/plain").as_bytes());
        return;
    }
    let spawned = std::thread::Builder::new().name("http-file".into()).spawn(move || {
        let _ = s.set_write_timeout(Some(FILE_WRITE_WAIT));
        if s.write_all(head("200 OK", bytes.len(), "application/octet-stream").as_bytes()).is_ok() {
            let _ = s.write_all(&bytes);
        }
        SENDING.fetch_sub(1, Ordering::SeqCst);
    });
    if spawned.is_err() {
        SENDING.fetch_sub(1, Ordering::SeqCst);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn server_icon() {
        assert_eq!(base64(b""), "");
        assert_eq!(base64(b"f"), "Zg==");
        assert_eq!(base64(b"fo"), "Zm8=");
        assert_eq!(base64(b"foobar"), "Zm9vYmFy");
        // A PNG's first 24 bytes are all the check reads.
        let png = |w: u32, h: u32| {
            let mut b = vec![0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, b'I', b'H', b'D', b'R'];
            b.extend(w.to_be_bytes());
            b.extend(h.to_be_bytes());
            b
        };
        assert_eq!(icon_base64(&png(96, 96)), Ok(base64(&png(96, 96))));
        assert!(icon_base64(&png(96, 64)).unwrap_err().contains("square"));
        assert!(icon_base64(&png(8, 8)).is_err() && icon_base64(&png(512, 512)).is_err());
        assert_eq!(icon_base64(b"GIF89a.................."), Err("not a PNG image".into()));
        let mut big = png(96, 96);
        big.resize(ICON_MAX_BYTES + 1, 0);
        assert!(icon_base64(&big).is_err());

        let with = Info { version: "0.3.0".into(), max: 8, icon: Some("QUJD".into()), ..Default::default() };
        assert!(with.respond("/info.json").unwrap().starts_with(r#"{"enhancedHostSupport":false,"icon":"QUJD","resources":[]"#));
        assert!(!Info::default().respond("/info.json").unwrap().contains("icon"));
    }

    #[test]
    fn the_three_documents() {
        let i = Info {
            version: "0.1.0".into(),
            max: 32,
            players: vec![(1, "Ana".into()), (2, "Eva \"the boss\"".into())],
            resources: vec!["pma-voice".into(), "hello".into()],
            vars: vec![("sv_hostname".into(), "My server".into()), ("tags".into(), "rp, en".into())],
            chat_commands: vec!["passive".into(), "kick".into(), "car".into()],
            ..Default::default()
        };
        assert_eq!(
            i.respond("/info.json").unwrap(),
            r#"{"enhancedHostSupport":false,"resources":["pma-voice","hello"],"server":"VI:MP 0.1.0","vars":{"sv_hostname":"My server","tags":"rp, en","sv_maxClients":"32"},"version":0,"vimpChat":{"commands":["passive","kick","car"]}}"#
        );
        assert_eq!(
            i.respond("/players.json?x=1").unwrap(),
            r#"[{"endpoint":"127.0.0.1","id":1,"identifiers":["vimp:Ana"],"name":"Ana","ping":0},{"endpoint":"127.0.0.1","id":2,"identifiers":["vimp:Eva \"the boss\""],"name":"Eva \"the boss\"","ping":0}]"#
        );
        assert_eq!(
            i.respond("/dynamic.json").unwrap(),
            r#"{"clients":2,"gametype":"","hostname":"My server","iv":"0","mapname":"","sv_maxclients":"32"}"#
        );
        assert!(i.respond("/server.cfg").is_none());
    }

    /// Sends `parts` to a fresh server, `gap` apart, after waiting `first` from the connection, polling it
    /// meanwhile as the server's loop does: the answer.
    #[test]
    fn client_files_by_hash() {
        let cr = crate::ClientResource {
            name: "hud".into(),
            files: vec![("hud".into(), "c.lua".into(), b"print(1)".to_vec().into())],
            scripts: vec!["c.lua".into()],
            cached: vec![(sha256::sha256(b"print(1)"), Arc::new(b"print(1)".to_vec()))],
        };
        let files = Arc::new(FileIndex::of(&[cr]));
        let hex = sha256::hex(&sha256::sha256(b"print(1)"));
        assert_eq!(
            Info { files: files.clone(), ..Default::default() }.respond("/vimp/files.json").unwrap(),
            format!(r#"{{"files":[{{"resource":"hud","path":"c.lua","sha256":"{hex}","size":8}}]}}"#)
        );
        let get = |path: String| {
            let mut h = Http::bind("127.0.0.1:0").unwrap();
            let addr = h.listener.local_addr().unwrap();
            let t = std::thread::spawn(move || {
                let mut s = TcpStream::connect(addr).unwrap();
                s.write_all(format!("GET {path} HTTP/1.1\r\nHost: x\r\n\r\n").as_bytes()).unwrap();
                let mut out = String::new();
                s.read_to_string(&mut out).unwrap();
                out
            });
            for _ in 0..400 {
                h.poll(|| Info { files: files.clone(), ..Default::default() });
                if t.is_finished() {
                    return t.join().unwrap();
                }
                std::thread::sleep(Duration::from_millis(5));
            }
            panic!("no answer");
        };
        let ok = get(format!("/vimp/file/{hex}"));
        assert!(
            ok.starts_with("HTTP/1.1 200 OK") && ok.contains("application/octet-stream") && ok.ends_with("\r\n\r\nprint(1)"),
            "{ok}"
        );
        assert!(get(format!("/vimp/file/{}", "0".repeat(64))).starts_with("HTTP/1.1 404"));
        assert!(get("/vimp/file/nothex".into()).starts_with("HTTP/1.1 404"));
    }

    #[test]
    fn a_locked_server_gives_its_files_only_with_the_password() {
        let ask = |path: &'static str, pw: Option<&'static str>| {
            let mut h = Http::bind("127.0.0.1:0").unwrap();
            let addr = h.listener.local_addr().unwrap();
            let t = std::thread::spawn(move || {
                let mut s = TcpStream::connect(addr).unwrap();
                let extra = pw.map(|p| format!("X-VIMP-Password: {p}\r\n")).unwrap_or_default();
                s.write_all(format!("GET {path} HTTP/1.1\r\nHost: x\r\n{extra}\r\n").as_bytes()).unwrap();
                let mut out = String::new();
                s.read_to_string(&mut out).unwrap();
                out
            });
            for _ in 0..400 {
                h.poll(|| Info { password: Some("secreto".into()), ..Default::default() });
                if t.is_finished() {
                    return t.join().unwrap();
                }
                std::thread::sleep(Duration::from_millis(5));
            }
            panic!("no answer");
        };
        assert!(ask("/vimp/files.json", None).starts_with("HTTP/1.1 401"));
        assert!(ask("/vimp/files.json", Some("otro")).starts_with("HTTP/1.1 401"));
        assert!(ask(&*Box::leak(format!("/vimp/file/{}", "0".repeat(64)).into_boxed_str()), None).starts_with("HTTP/1.1 401"));
        assert!(ask("/vimp/files.json", Some("secreto")).starts_with("HTTP/1.1 200"));
        // FiveM's documents stay open: the server lists show a locked server too.
        assert!(ask("/info.json", None).starts_with("HTTP/1.1 200"));
    }

    fn ask(first: Duration, gap: Duration, parts: &'static [&'static [u8]]) -> String {
        let mut h = Http::bind("127.0.0.1:0").unwrap();
        let addr = h.listener.local_addr().unwrap();
        let t = std::thread::spawn(move || {
            let mut s = TcpStream::connect(addr).unwrap();
            std::thread::sleep(first);
            for (k, p) in parts.iter().enumerate() {
                if k > 0 {
                    std::thread::sleep(gap);
                }
                s.write_all(p).unwrap();
            }
            let mut out = String::new();
            s.read_to_string(&mut out).unwrap();
            out
        });
        for _ in 0..400 {
            h.poll(|| Info { max: 8, players: vec![(1, "Ana".into())], ..Default::default() });
            if t.is_finished() {
                return t.join().unwrap();
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        panic!("no answer");
    }

    #[test]
    fn over_a_socket() {
        let out = ask(Duration::ZERO, Duration::ZERO, &[b"GET /dynamic.json HTTP/1.1\r\nHost: x\r\n\r\n"]);
        assert!(out.starts_with("HTTP/1.1 200 OK"), "{out}");
        assert!(out.ends_with(r#""sv_maxclients":"8"}"#), "{out}");
    }

    /// Through a proxy or a tunnel the request follows the connection by a round trip or more: it used to get
    /// a 404 (one read, 30 ms), so launchers showed the player count and no names.
    #[test]
    fn a_request_that_comes_late() {
        let out = ask(Duration::from_millis(300), Duration::ZERO, &[b"GET /players.json HTTP/1.1\r\nHost: x\r\n\r\n"]);
        assert!(out.starts_with("HTTP/1.1 200 OK"), "{out}");
        assert!(out.ends_with(r#""name":"Ana","ping":0}]"#), "{out}");
    }

    #[test]
    fn a_request_in_pieces() {
        let out = ask(Duration::ZERO, Duration::from_millis(100), &[b"GET /play", b"ers.json HTTP/1.0\r\n", b"Host: x\r\n\r\n"]);
        assert!(out.starts_with("HTTP/1.1 200 OK"), "{out}");
        assert!(out.contains(r#""name":"Ana""#), "{out}");
    }

    #[test]
    fn unknown_paths_and_methods_still_404() {
        let out = ask(Duration::ZERO, Duration::ZERO, &[b"GET /server.cfg HTTP/1.1\r\n\r\n"]);
        assert!(out.starts_with("HTTP/1.1 404 Not Found"), "{out}");
        let out = ask(Duration::ZERO, Duration::ZERO, &[b"POST /players.json HTTP/1.1\r\n\r\n"]);
        assert!(out.starts_with("HTTP/1.1 404 Not Found"), "{out}");
    }

    /// Polls until `n` connections are pending (they reach accept() a moment after connect()).
    fn wait_pending(h: &mut Http, now: Instant, n: usize) {
        for _ in 0..200 {
            h.poll_at(now, || panic!("nothing to answer"));
            if h.pending.len() >= n {
                return;
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        panic!("{} pending, not {n}", h.pending.len());
    }

    #[test]
    fn a_silent_connection_is_dropped_in_time() {
        let mut h = Http::bind("127.0.0.1:0").unwrap();
        let addr = h.listener.local_addr().unwrap();
        let mut c = TcpStream::connect(addr).unwrap();
        let t0 = Instant::now();
        wait_pending(&mut h, t0, 1);
        h.poll_at(t0 + REQUEST_WAIT - Duration::from_millis(1), || panic!("nothing to answer"));
        assert_eq!(h.pending.len(), 1);
        h.poll_at(t0 + REQUEST_WAIT, || panic!("nothing to answer"));
        assert_eq!(h.pending.len(), 0);
        // Closed without an answer.
        c.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
        let mut out = Vec::new();
        let _ = c.read_to_end(&mut out);
        assert!(out.is_empty());
    }

    #[test]
    fn idle_connections_are_capped() {
        let mut h = Http::bind("127.0.0.1:0").unwrap();
        let addr = h.listener.local_addr().unwrap();
        let t0 = Instant::now();
        let _idle: Vec<TcpStream> = (0..MAX_PENDING + 5).map(|_| TcpStream::connect(addr).unwrap()).collect();
        for _ in 0..100 {
            h.poll_at(t0, || panic!("nothing to answer"));
            assert!(h.pending.len() <= MAX_PENDING);
            std::thread::sleep(Duration::from_millis(2));
        }
        assert_eq!(h.pending.len(), MAX_PENDING);
    }
}
