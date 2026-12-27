//! SRV records: `_vimp._udp.<domain>` says the host and port behind a domain typed without a port, for both UDP
//! and TCP. The client does the same for the game's socket (client/srv.h): the two change together.
//!
//! An address is kept as it was typed when its domain has a record (the port stays unset, so a moved tunnel is
//! followed), and gets `:7788` as before when it has none.

use std::net::Ipv4Addr;

use vimp_proto::DEFAULT_PORT;

/// A name that can have a record: no port, not an IP, and with a dot (not `localhost` or a PC's name).
fn may_have_record(addr: &str) -> bool {
    addr.contains('.') && !addr.contains(':') && addr.parse::<Ipv4Addr>().is_err()
}

/// The address as it is saved, shown and given to the game.
pub fn canonical(addr: &str) -> String {
    canonical_with(addr, lookup)
}

/// The host and port to connect to.
pub fn target(addr: &str) -> String {
    target_with(addr, lookup)
}

fn canonical_with(addr: &str, lookup: impl Fn(&str) -> Option<String>) -> String {
    if addr.contains(':') || (may_have_record(addr) && lookup(addr).is_some()) {
        addr.to_string()
    } else {
        format!("{addr}:{DEFAULT_PORT}")
    }
}

fn target_with(addr: &str, lookup: impl Fn(&str) -> Option<String>) -> String {
    if addr.contains(':') {
        return addr.to_string();
    }
    may_have_record(addr).then(|| lookup(addr)).flatten().unwrap_or_else(|| format!("{addr}:{DEFAULT_PORT}"))
}

/// `host:port` of the domain's record: the lowest priority, then the highest weight.
// shortcut: one record is used, without weighted choice or trying the next one; add both if someone runs several.
#[cfg(windows)]
fn lookup(domain: &str) -> Option<String> {
    #[repr(C)]
    struct Record {
        next: *const Record,
        name: *const u16,
        kind: u16,
        length: u16,
        flags: u32,
        ttl: u32,
        reserved: u32,
        // DNS_SRV_DATAW
        target: *const u16,
        priority: u16,
        weight: u16,
        port: u16,
        pad: u16,
    }
    #[link(name = "dnsapi")]
    extern "system" {
        fn DnsQuery_W(name: *const u16, kind: u16, options: u32, extra: *const u8, out: *mut *const Record, reserved: *const u8) -> i32;
        fn DnsRecordListFree(list: *const Record, free: i32);
    }
    const SRV: u16 = 33;
    let name: Vec<u16> = format!("_vimp._udp.{domain}").encode_utf16().chain([0]).collect();
    let mut list: *const Record = std::ptr::null();
    // SAFETY: a NUL-ended name and a place for the list; Windows' resolver caches answers, negative ones too.
    if unsafe { DnsQuery_W(name.as_ptr(), SRV, 0, std::ptr::null(), &mut list, std::ptr::null()) } != 0 {
        return None;
    }
    let mut best: Option<(u16, u16, String)> = None;
    let mut at = list;
    // SAFETY: the list Windows returned, read until its end and freed once; a target is NUL-ended.
    unsafe {
        while let Some(r) = at.as_ref() {
            at = r.next;
            if r.kind != SRV || r.port == 0 || r.target.is_null() {
                continue;
            }
            let len = (0..254).find(|&i| *r.target.add(i) == 0).unwrap_or(0);
            let host = String::from_utf16_lossy(std::slice::from_raw_parts(r.target, len));
            let host = host.trim_end_matches('.');
            // "." as the target says there is no such service; anything odd is not passed on.
            if host.is_empty() || !host.bytes().all(|b| b.is_ascii_alphanumeric() || b"-._".contains(&b)) {
                continue;
            }
            if best.as_ref().is_none_or(|(p, w, _)| r.priority < *p || (r.priority == *p && r.weight > *w)) {
                best = Some((r.priority, r.weight, format!("{host}:{}", r.port)));
            }
        }
        if !list.is_null() {
            DnsRecordListFree(list, 1);
        }
    }
    best.map(|(_, _, target)| target)
}

#[cfg(not(windows))]
fn lookup(_: &str) -> Option<String> {
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_port_stays_unset_only_for_a_domain_with_a_record() {
        let found = |d: &str| (d == "play.example.com").then(|| "tunnel.example.net:12345".to_string());
        assert_eq!(canonical_with("play.example.com", found), "play.example.com");
        assert_eq!(target_with("play.example.com", found), "tunnel.example.net:12345");
        assert_eq!(canonical_with("other.example.com", found), "other.example.com:7788");
        assert_eq!(target_with("other.example.com", found), "other.example.com:7788");
        // A typed port or an IP is used as it is, and nothing is asked.
        let never = |_: &str| -> Option<String> { panic!("no lookup") };
        for (typed, kept) in [("play.example.com:1", "play.example.com:1"), ("203.0.113.7", "203.0.113.7:7788"), ("localhost", "localhost:7788")] {
            assert_eq!(canonical_with(typed, never), kept);
            assert_eq!(target_with(typed, never), kept);
        }
    }
}
