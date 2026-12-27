//! PROXY protocol v2 (haproxy.org/download/2.9/doc/proxy-protocol.txt), so a server behind a proxy or tunnel sees
//! each player's own address. A header is read only from `vimp_proxy_ranges`; with none set, nothing changes.
//!
//! UDP: the header may be on every datagram or only on the first of a flow. The rest of the server only knows the
//! player's address: `Udp` translates on the way in and on the way out.

use std::collections::HashMap;
use std::net::{IpAddr, SocketAddr};
use std::time::{Duration, Instant};

pub const SIGNATURE: [u8; 12] = *b"\r\n\r\n\0\r\nQUIT\n";
/// Flows remembered at once; when full, the idle ones are forgotten.
const MAX_FLOWS: usize = 4096;
const IDLE: Duration = Duration::from_secs(120);

/// The addresses that may send a header.
#[derive(Debug, Clone, Default, PartialEq)]
pub struct Trusted(Vec<(IpAddr, u32)>);

impl Trusted {
    /// `"10.0.0.0/8 203.0.113.7, fd00::/8"`; the second value is the entries that could not be read.
    pub fn parse(list: &str) -> (Trusted, Vec<String>) {
        let mut ok = Vec::new();
        let mut bad = Vec::new();
        for e in list.split([' ', ',', ';']).filter(|e| !e.is_empty()) {
            let (ip, bits) = e.split_once('/').map_or((e, None), |(ip, bits)| (ip, Some(bits)));
            let range = ip.parse::<IpAddr>().ok().and_then(|ip| {
                let all = if ip.is_ipv4() { 32 } else { 128 };
                let bits = bits.map_or(Some(all), |b| b.parse().ok())?;
                (bits <= all).then_some((ip, bits))
            });
            match range {
                Some(r) => ok.push(r),
                None => bad.push(e.to_string()),
            }
        }
        (Trusted(ok), bad)
    }

    pub fn is_empty(&self) -> bool {
        self.0.is_empty()
    }

    pub fn contains(&self, ip: IpAddr) -> bool {
        let top = |v: u128, bits: u32, all: u32| v.checked_shr(all - bits).unwrap_or(0);
        self.0.iter().any(|&(net, bits)| match (net, ip.to_canonical()) {
            (IpAddr::V4(n), IpAddr::V4(i)) => top(u32::from(n).into(), bits, 32) == top(u32::from(i).into(), bits, 32),
            (IpAddr::V6(n), IpAddr::V6(i)) => top(n.into(), bits, 128) == top(i.into(), bits, 128),
            _ => false,
        })
    }
}

#[derive(Debug, PartialEq)]
pub enum Header {
    /// No header here: the bytes are the peer's own.
    None,
    /// The start of one; more bytes are needed (TCP).
    Short,
    Bad,
    /// `len` bytes of header. `source` is None for the proxy's own connections (LOCAL, health checks).
    Ok { len: usize, source: Option<SocketAddr> },
}

pub fn header(data: &[u8]) -> Header {
    let n = data.len().min(12);
    if n == 0 || data[..n] != SIGNATURE[..n] {
        return Header::None;
    }
    if data.len() < 16 {
        return Header::Short;
    }
    let len = 16 + usize::from(u16::from_be_bytes([data[14], data[15]]));
    if data[12] >> 4 != 2 || data[12] & 0xf > 1 {
        return Header::Bad;
    }
    if data.len() < len {
        return Header::Short;
    }
    let a = &data[16..len];
    let port = |at: usize| u16::from_be_bytes([a[at], a[at + 1]]);
    let source = match (data[12] & 0xf, data[13] >> 4) {
        (0, _) => None,
        (_, 1) if a.len() >= 12 => Some(SocketAddr::new(IpAddr::from(<[u8; 4]>::try_from(&a[..4]).unwrap()), port(8))),
        (_, 2) if a.len() >= 36 => Some(SocketAddr::new(IpAddr::from(<[u8; 16]>::try_from(&a[..16]).unwrap()).to_canonical(), port(32))),
        _ => return Header::Bad,
    };
    // Nobody arrives through a proxy from this machine or from no address: such a claim would get a local's rights.
    if source.is_some_and(|s| s.port() == 0 || s.ip().is_loopback() || s.ip().is_unspecified() || s.ip().is_multicast()) {
        return Header::Bad;
    }
    Header::Ok { len, source }
}

#[derive(Default)]
pub struct Udp {
    pub trusted: Trusted,
    /// The proxy's address -> the player's, and when it last spoke.
    real: HashMap<SocketAddr, (SocketAddr, Instant)>,
    /// The player's address -> the proxy's.
    via: HashMap<SocketAddr, SocketAddr>,
}

impl Udp {
    pub fn new(trusted: Trusted) -> Udp {
        Udp { trusted, ..Default::default() }
    }

    /// Who a datagram is from and what it says; None drops it.
    pub fn receive<'a>(&mut self, from: SocketAddr, data: &'a [u8], now: Instant) -> Option<(SocketAddr, &'a [u8])> {
        if !self.trusted.contains(from.ip()) {
            return Some((from, data));
        }
        match header(data) {
            Header::None => match self.real.get_mut(&from) {
                Some((real, seen)) => {
                    *seen = now;
                    Some((*real, data))
                }
                None => Some((from, data)),
            },
            Header::Ok { len, source: Some(source) } => {
                if !self.real.contains_key(&from) && self.real.len() >= MAX_FLOWS {
                    let via = &mut self.via;
                    self.real.retain(|_, (real, seen)| {
                        let keep = now.duration_since(*seen) < IDLE;
                        if !keep {
                            via.remove(real);
                        }
                        keep
                    });
                    if self.real.len() >= MAX_FLOWS {
                        return None;
                    }
                }
                if let Some((old, _)) = self.real.insert(from, (source, now)) {
                    if old != source {
                        self.via.remove(&old);
                    }
                }
                if let Some(old) = self.via.insert(source, from) {
                    if old != from {
                        self.real.remove(&old);
                    }
                }
                Some((source, &data[len..]))
            }
            Header::Ok { len, source: None } => Some((from, &data[len..])),
            Header::Short | Header::Bad => None,
        }
    }

    /// Where to send what is meant for `to`.
    pub fn route(&self, to: SocketAddr) -> SocketAddr {
        self.via.get(&to).copied().unwrap_or(to)
    }
}

/// A v2 header for tests: PROXY over UDP or TCP from `source`.
#[cfg(test)]
pub(crate) fn make(source: std::net::SocketAddrV4) -> Vec<u8> {
    let mut h = SIGNATURE.to_vec();
    h.extend([0x21, 0x12, 0, 12]);
    h.extend(source.ip().octets());
    h.extend([10, 0, 0, 1]);
    h.extend(source.port().to_be_bytes());
    h.extend(7788u16.to_be_bytes());
    h
}

#[cfg(test)]
mod tests {
    use super::*;

    fn a(s: &str) -> SocketAddr {
        s.parse().unwrap()
    }

    #[test]
    fn ranges_match_by_prefix() {
        let (t, bad) = Trusted::parse("10.0.0.0/8, 203.0.113.7 fd00::/8 nonsense 1.2.3.4/33");
        assert_eq!(bad, ["nonsense", "1.2.3.4/33"]);
        for ip in ["10.9.8.7", "203.0.113.7", "fd12::1", "::ffff:10.0.0.1"] {
            assert!(t.contains(ip.parse().unwrap()), "{ip}");
        }
        for ip in ["11.0.0.1", "203.0.113.8", "fe80::1"] {
            assert!(!t.contains(ip.parse().unwrap()), "{ip}");
        }
        assert!(Trusted::parse("0.0.0.0/0").0.contains("8.8.8.8".parse().unwrap()));
        assert!(!Trusted::default().contains("10.0.0.1".parse().unwrap()));
    }

    #[test]
    fn a_header_is_read_and_a_false_one_refused() {
        let h = make("198.51.100.4:5000".parse().unwrap());
        assert_eq!(header(&h), Header::Ok { len: 28, source: Some(a("198.51.100.4:5000")) });
        assert_eq!(header(b"GET / HTTP/1.1"), Header::None);
        assert_eq!(header(b"VM\x03"), Header::None);
        assert_eq!(header(&h[..5]), Header::Short);
        assert_eq!(header(&h[..20]), Header::Short);
        assert_eq!(header(&make("127.0.0.1:5000".parse().unwrap())), Header::Bad);
        let mut v1 = h.clone();
        v1[12] = 0x11;
        assert_eq!(header(&v1), Header::Bad);
    }

    #[test]
    fn a_flow_keeps_its_player_and_replies_go_to_the_proxy() {
        let mut udp = Udp { trusted: Trusted::parse("10.0.0.0/8").0, ..Default::default() };
        let (proxy, player, now) = (a("10.0.0.2:4000"), a("198.51.100.4:5000"), Instant::now());
        let mut first = make("198.51.100.4:5000".parse().unwrap());
        first.extend(b"VMhello");
        assert_eq!(udp.receive(proxy, &first, now), Some((player, &b"VMhello"[..])));
        // Only the first datagram carried it.
        assert_eq!(udp.receive(proxy, b"VMmore", now), Some((player, &b"VMmore"[..])));
        assert_eq!(udp.route(player), proxy);
        // An untrusted peer's header is just bytes, and moves nobody.
        let outsider = a("192.0.2.1:9");
        assert_eq!(udp.receive(outsider, &first, now), Some((outsider, &first[..])));
        assert_eq!(udp.route(player), proxy);
        // The same player on a new flow.
        let second = a("10.0.0.2:4001");
        udp.receive(second, &first, now);
        assert_eq!(udp.route(player), second);
        assert_eq!(udp.receive(proxy, b"VM", now), Some((proxy, &b"VM"[..])));
    }
}
