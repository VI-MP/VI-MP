//! A verified sign-in from outside the game (docs/IDENTITY-PROVIDER.md). The launcher signs the player in with the
//! server owner's portal and gives the game a single-use ticket, which HELLO carries. The server redeems it at
//! the portal with its own key and only then knows the player's `discord:` identifier: nothing the client says
//! about itself is believed.
//!
//! Redeeming is one HTTP request, made by the system's curl on a thread of its own (as master.rs), so the tick
//! never waits. A confirmed license stays good for `GRACE_MS`, so a reconnect (with its used-up ticket) or a
//! portal outage does not put the player out. A refusal by the portal ends that at once.

use std::collections::HashMap;
use std::io::Write;
use std::process::{Command, Stdio};
use std::sync::mpsc::{channel, Receiver, Sender};
use std::sync::{Arc, Mutex};

/// How long a confirmation lasts without a new ticket.
pub const GRACE_MS: u64 = 12 * 60 * 60 * 1000;
/// After an outage, the same ticket is tried again.
pub const RETRY_MS: u64 = 5_000;
const MAX_IN_FLIGHT: usize = 32;
const MAX_REMEMBERED: usize = 4096;

/// license -> discord id of the players confirmed here. The scripts read it (`discord:` identifiers).
pub type Known = Arc<Mutex<HashMap<String, String>>>;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum Mode {
    #[default]
    Off,
    /// A confirmed player has `discord:`; the others come in without.
    Optional,
    /// Only confirmed players come in.
    Required,
}

impl Mode {
    pub fn parse(s: &str) -> Option<Mode> {
        match s.trim().to_ascii_lowercase().as_str() {
            "" | "off" | "0" | "false" => Some(Mode::Off),
            "optional" => Some(Mode::Optional),
            "required" => Some(Mode::Required),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, Default)]
pub struct Settings {
    pub mode: Mode,
    /// Where tickets are redeemed (`vimp_identity_verify_url`).
    pub verify_url: String,
    /// `vimp_identity_key`: never shown.
    pub key: String,
}

impl Settings {
    /// Why these cannot work, if they cannot.
    pub fn problem(&self) -> Option<&'static str> {
        if self.mode == Mode::Off {
            return None;
        }
        if !crate::master::valid_url(&self.verify_url) || self.verify_url.contains(['"', '\\']) {
            return Some("vimp_identity_verify_url must be an http(s) address");
        }
        if self.key.is_empty() || self.key.chars().any(|c| c.is_control() || c == '"' || c == '\\') {
            return Some("vimp_identity_key is missing or has quotes or backslashes");
        }
        None
    }
}

/// What the portal said of a ticket.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Answer {
    Confirmed(String),
    Refused(String),
    /// No answer to go by.
    Outage(String),
}

/// What HELLO gets.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Gate {
    Pass,
    /// Being asked: the game repeats its HELLO.
    Wait,
    Refuse(String),
}

pub const SIGN_IN: &str = "Sign in with Discord in the VI:MP launcher, then join again.";
const UNREACHABLE: &str = "The sign-in could not be checked right now. Try again in a minute.";

enum Seen {
    Asking,
    /// Redeemed.
    Used,
    Refused(String),
    Outage(u64),
}

type Redeem = Arc<dyn Fn(&Settings, &str) -> Answer + Send + Sync>;

pub struct Identity {
    settings: Settings,
    pub known: Known,
    /// license -> until when.
    until: HashMap<String, u64>,
    tickets: HashMap<String, Seen>,
    tx: Sender<(String, String, Answer)>,
    rx: Receiver<(String, String, Answer)>,
    in_flight: usize,
    redeem: Redeem,
    pub log: Vec<String>,
}

impl Default for Identity {
    fn default() -> Self {
        Identity::new(Settings::default())
    }
}

impl Identity {
    pub fn new(settings: Settings) -> Identity {
        Identity::with(settings, Arc::new(curl_redeem))
    }

    fn with(settings: Settings, redeem: Redeem) -> Identity {
        let (tx, rx) = channel();
        Identity { settings, known: Known::default(), until: HashMap::new(), tickets: HashMap::new(), tx, rx, in_flight: 0, redeem, log: Vec::new() }
    }

    pub fn mode(&self) -> Mode {
        self.settings.mode
    }

    /// The discord id confirmed for this license.
    pub fn discord(&self, license: &str) -> Option<String> {
        self.known.lock().unwrap().get(license).cloned()
    }

    fn forget(&mut self, license: &str) {
        self.until.remove(license);
        self.known.lock().unwrap().remove(license);
    }

    fn poll(&mut self, now: u64) {
        while let Ok((ticket, license, answer)) = self.rx.try_recv() {
            self.in_flight -= 1;
            match answer {
                Answer::Confirmed(discord) => {
                    self.log.push(format!("identity: license:{license} is discord:{discord}"));
                    self.until.insert(license.clone(), now + GRACE_MS);
                    self.known.lock().unwrap().insert(license.clone(), discord);
                    self.tickets.insert(ticket, Seen::Used);
                }
                Answer::Refused(reason) => {
                    self.log.push(format!("identity: license:{license} refused: {reason}"));
                    self.forget(&license);
                    self.tickets.insert(ticket, Seen::Refused(reason));
                }
                Answer::Outage(e) => {
                    self.log.push(format!("identity: the ticket could not be checked: {e}"));
                    self.tickets.insert(ticket, Seen::Outage(now + RETRY_MS));
                }
            }
        }
    }

    fn confirmed(&mut self, license: &str, now: u64) -> bool {
        match self.until.get(license) {
            Some(&until) if now < until => true,
            Some(_) => {
                self.forget(license);
                false
            }
            None => false,
        }
    }

    /// Whether a HELLO of `license`, with this ticket or none, may come in now.
    pub fn check(&mut self, license: Option<&str>, ticket: Option<&str>, now: u64) -> Gate {
        if self.settings.mode == Mode::Off {
            return Gate::Pass;
        }
        self.poll(now);
        let required = self.settings.mode == Mode::Required;
        let without = |reason: &str| if required { Gate::Refuse(reason.to_string()) } else { Gate::Pass };
        let Some(license) = license else { return without(SIGN_IN) };
        let Some(ticket) = ticket else {
            return if self.confirmed(license, now) { Gate::Pass } else { without(SIGN_IN) };
        };
        match self.tickets.get(ticket) {
            Some(Seen::Asking) => return Gate::Wait,
            // Used up: good only as far as what it confirmed still is (never for another license).
            Some(Seen::Used) => return if self.confirmed(license, now) { Gate::Pass } else { without(SIGN_IN) },
            Some(Seen::Refused(reason)) => {
                let reason = reason.clone();
                return without(&reason);
            }
            Some(Seen::Outage(retry)) if now < *retry => {
                return if self.confirmed(license, now) { Gate::Pass } else { without(UNREACHABLE) };
            }
            _ => {}
        }
        if self.in_flight >= MAX_IN_FLIGHT {
            return Gate::Wait;
        }
        if self.tickets.len() >= MAX_REMEMBERED {
            self.tickets.retain(|_, s| matches!(s, Seen::Asking));
        }
        self.tickets.insert(ticket.to_string(), Seen::Asking);
        self.in_flight += 1;
        let (tx, redeem, settings) = (self.tx.clone(), self.redeem.clone(), self.settings.clone());
        let (ticket, license) = (ticket.to_string(), license.to_string());
        std::thread::spawn(move || {
            let answer = redeem(&settings, &ticket);
            let _ = tx.send((ticket, license, answer));
        });
        Gate::Wait
    }
}

/// The string after `"key":` in a flat JSON object, unescaped.
fn string_field(json: &str, key: &str) -> Option<String> {
    let pat = format!("\"{key}\"");
    let at = json.find(&pat)? + pat.len();
    let mut chars = json[at..].trim_start().strip_prefix(':')?.trim_start().strip_prefix('"')?.chars();
    let mut out = String::new();
    loop {
        match chars.next()? {
            '"' => return Some(out),
            '\\' => match chars.next()? {
                'n' | 't' | 'r' => out.push(' '),
                'u' => {
                    let hex: String = chars.by_ref().take(4).collect();
                    out.push(u32::from_str_radix(&hex, 16).ok().and_then(char::from_u32).unwrap_or('?'));
                }
                c => out.push(c),
            },
            c => out.push(c),
        }
    }
}

/// The portal's answer: `{"ok":true,"discord_id":".."}` or `{"ok":false,"reason":".."}` with status 200.
pub fn parse_answer(body: &str, status: u16) -> Answer {
    if status != 200 {
        return Answer::Outage(format!("HTTP {status}"));
    }
    let compact: String = body.chars().filter(|c| !c.is_whitespace()).collect();
    if compact.contains("\"ok\":true") {
        match string_field(body, "discord_id") {
            Some(id) if (1..=32).contains(&id.len()) && id.bytes().all(|c| c.is_ascii_digit()) => Answer::Confirmed(id),
            _ => Answer::Outage("no discord_id in the answer".into()),
        }
    } else if compact.contains("\"ok\":false") {
        let reason: String = string_field(body, "reason").unwrap_or_else(|| SIGN_IN.into()).chars().filter(|c| !c.is_control()).take(200).collect();
        Answer::Refused(reason)
    } else {
        Answer::Outage("unexpected answer".into())
    }
}

fn curl_redeem(settings: &Settings, ticket: &str) -> Answer {
    // The key and the body go on stdin: the command line is readable by other programs.
    let body = format!("{{\"ticket\":\"{ticket}\"}}").replace('"', "\\\"");
    let config = format!(
        "url = \"{}\"\nheader = \"Authorization: Bearer {}\"\nheader = \"Content-Type: application/json\"\ndata = \"{body}\"\n",
        settings.verify_url, settings.key
    );
    let run = || -> std::io::Result<std::process::Output> {
        let mut child = Command::new(if cfg!(windows) { "curl.exe" } else { "curl" })
            .args(["-q", "-sS", "--max-time", "10", "--proto", "=http,https", "-w", "\n%{http_code}", "-K", "-"])
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()?;
        child.stdin.take().expect("piped").write_all(config.as_bytes())?;
        child.wait_with_output()
    };
    match run() {
        Ok(out) if out.status.success() => {
            let text = String::from_utf8_lossy(&out.stdout);
            let (body, status) = crate::master::split_status(&text);
            parse_answer(body, status)
        }
        Ok(out) => Answer::Outage(String::from_utf8_lossy(&out.stderr).trim().to_string()),
        Err(e) => Answer::Outage(format!("cannot run curl: {e}")),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const LIC: &str = "0123456789abcdef0123456789abcdef01234567";

    fn portal(mode: Mode, answer: Arc<Mutex<Answer>>) -> Identity {
        let settings = Settings { mode, verify_url: "http://127.0.0.1:1/x".into(), key: "k".into() };
        Identity::with(settings, Arc::new(move |_, _| answer.lock().unwrap().clone()))
    }

    fn settle(i: &mut Identity, license: &str, ticket: &str, now: u64) -> Gate {
        for _ in 0..500 {
            match i.check(Some(license), Some(ticket), now) {
                Gate::Wait => std::thread::sleep(std::time::Duration::from_millis(2)),
                other => return other,
            }
        }
        panic!("no answer");
    }

    #[test]
    fn off_asks_nothing() {
        let mut i = Identity::default();
        assert_eq!(i.check(None, None, 0), Gate::Pass);
    }

    #[test]
    fn a_confirmed_player_stays_confirmed_for_the_grace_time() {
        let answer = Arc::new(Mutex::new(Answer::Confirmed("42".into())));
        let mut i = portal(Mode::Required, answer.clone());
        assert_eq!(i.check(Some(LIC), None, 0), Gate::Refuse(SIGN_IN.into()));
        assert_eq!(settle(&mut i, LIC, "t1", 0), Gate::Pass);
        assert_eq!(i.discord(LIC).as_deref(), Some("42"));
        // The reconnect, with the used ticket or none.
        assert_eq!(i.check(Some(LIC), Some("t1"), 1000), Gate::Pass);
        assert_eq!(i.check(Some(LIC), None, GRACE_MS - 1), Gate::Pass);
        // Somebody else's license with the used ticket gets nothing.
        assert!(matches!(i.check(Some("other"), Some("t1"), 1000), Gate::Refuse(_)));
        // The portal is away: the confirmed one comes in, a new one does not.
        *answer.lock().unwrap() = Answer::Outage("down".into());
        assert_eq!(settle(&mut i, LIC, "t2", 2000), Gate::Pass);
        assert_eq!(settle(&mut i, "new", "t3", 2000), Gate::Refuse(UNREACHABLE.into()));
        assert_eq!(i.check(Some(LIC), None, GRACE_MS + 1), Gate::Refuse(SIGN_IN.into()));
        assert_eq!(i.discord(LIC), None);
    }

    #[test]
    fn a_refusal_ends_the_grace_time() {
        let answer = Arc::new(Mutex::new(Answer::Confirmed("42".into())));
        let mut i = portal(Mode::Required, answer.clone());
        assert_eq!(settle(&mut i, LIC, "t1", 0), Gate::Pass);
        *answer.lock().unwrap() = Answer::Refused("banned".into());
        assert_eq!(settle(&mut i, LIC, "t2", 1), Gate::Refuse("banned".into()));
        assert_eq!(i.discord(LIC), None);
        assert!(matches!(i.check(Some(LIC), None, 2), Gate::Refuse(_)));
    }

    #[test]
    fn optional_lets_everyone_in() {
        let mut i = portal(Mode::Optional, Arc::new(Mutex::new(Answer::Refused("no".into()))));
        assert_eq!(i.check(None, None, 0), Gate::Pass);
        assert_eq!(i.check(Some(LIC), None, 0), Gate::Pass);
        assert_eq!(settle(&mut i, LIC, "t1", 0), Gate::Pass);
        assert_eq!(i.discord(LIC), None);
    }

    #[test]
    fn answers_are_read_strictly() {
        assert_eq!(parse_answer(r#"{"ok":true,"discord_id":"100","discord_name":"a,\"b"}"#, 200), Answer::Confirmed("100".into()));
        assert_eq!(parse_answer(r#"{"ok": false, "reason": "Gesperrt, ä"}"#, 200), Answer::Refused("Gesperrt, ä".into()));
        assert!(matches!(parse_answer(r#"{"ok":true,"discord_id":"1'--"}"#, 200), Answer::Outage(_)));
        assert!(matches!(parse_answer(r#"{"ok":true,"discord_id":"1"}"#, 401), Answer::Outage(_)));
        assert!(matches!(parse_answer("<html>", 200), Answer::Outage(_)));
    }

    #[test]
    fn curl_sends_the_key_and_the_ticket() {
        use std::io::Read;
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let url = format!("http://{}/redeem", listener.local_addr().unwrap());
        let server = std::thread::spawn(move || {
            let (mut c, _) = listener.accept().unwrap();
            let mut got = Vec::new();
            let mut buf = [0u8; 1024];
            while !String::from_utf8_lossy(&got).contains("\"ticket\":\"abc\"}") {
                let n = c.read(&mut buf).unwrap();
                assert!(n > 0, "{}", String::from_utf8_lossy(&got));
                got.extend_from_slice(&buf[..n]);
            }
            let body = r#"{"ok":true,"discord_id":"7"}"#;
            write!(c, "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}", body.len()).unwrap();
            String::from_utf8_lossy(&got).into_owned()
        });
        let settings = Settings { mode: Mode::Required, verify_url: url, key: "secret-key".into() };
        assert_eq!(curl_redeem(&settings, "abc"), Answer::Confirmed("7".into()));
        assert!(server.join().unwrap().contains("Authorization: Bearer secret-key"));
    }
}
