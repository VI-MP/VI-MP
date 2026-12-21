//! UDP batching never combines payloads or waits to fill a vector.
use std::io::{self, ErrorKind};
use std::net::{SocketAddr, UdpSocket};
use std::time::{Duration, Instant};
use vimp_server::{network_stats::Network, Core};

#[cfg(target_os = "linux")]
mod linux;
const CAP: usize = 64;
const MTU: usize = 1500;
type Packet = (SocketAddr, Vec<u8>);

pub(super) struct Io {
    #[cfg(target_os = "linux")]
    batch: Option<linux::Batch>,
    timeout: Duration,
}
impl Io {
    pub fn new(_socket: &UdpSocket, _max: usize) -> Self {
        Self {
            #[cfg(target_os = "linux")]
            batch: Some(linux::Batch::new(_socket, _max)),
            timeout: Duration::from_millis(5),
        }
    }
    pub fn receive(
        &mut self,
        socket: &UdpSocket,
        limit: usize,
        wait: Duration,
        core: &mut Core,
        ms: impl Fn() -> u64,
    ) -> (Instant, usize) {
        let start = Instant::now();
        #[cfg(target_os = "linux")]
        if let Some(batch) = self.batch.as_mut() {
            match batch.receive(socket, limit, wait, core, &ms) {
                Ok((active, n)) => {
                    core.network.wait_us.duration(active - start);
                    return (active, n);
                }
                Err(e) if e.raw_os_error() == Some(libc::ENOSYS) => self.batch = None,
                Err(_) => {
                    core.network.rx_errors += 1;
                    return (Instant::now(), 0);
                }
            }
        }
        if wait != self.timeout && socket.set_read_timeout(Some(wait)).is_ok() {
            self.timeout = wait;
        }
        let mut buf = [0u8; MTU + 1];
        let first = socket.recv_from(&mut buf);
        let active = Instant::now();
        core.network.wait_us.duration(active - start);
        let mut got = 0;
        let mut next = first;
        loop {
            match next {
                Ok((n, from)) => {
                    got += 1;
                    if n > MTU {
                        core.network.truncated += 1;
                    } else {
                        core.on_datagram(from, &buf[..n], ms());
                    }
                }
                Err(e)
                    if matches!(
                        e.kind(),
                        ErrorKind::WouldBlock | ErrorKind::TimedOut | ErrorKind::Interrupted
                    ) =>
                {
                    break
                }
                Err(_) => {
                    core.network.rx_errors += 1;
                    break;
                }
            }
            if got >= limit {
                break;
            }
            if got == 1 && socket.set_nonblocking(true).is_err() {
                core.network.rx_errors += 1;
                break;
            }
            next = socket.recv_from(&mut buf);
        }
        if got > 0 && limit > 1 && socket.set_nonblocking(false).is_err() {
            core.network.rx_errors += 1;
        }
        (active, got)
    }
    pub fn send(
        &mut self,
        socket: &UdpSocket,
        packets: &[Packet],
        stats: &mut Network,
    ) -> (u64, u64) {
        drain(packets, stats, |slice| {
            #[cfg(target_os = "linux")]
            if let Some(batch) = self.batch.as_mut() {
                match batch.send(socket, slice) {
                    Err(e) if e.raw_os_error() == Some(libc::ENOSYS) => self.batch = None,
                    result => return result,
                }
            }
            socket.send_to(&slice[0].1, slice[0].0).map(|_| 1)
        })
    }
}

// A positive short write commits only that prefix. A hard error belongs to
// the first unsent datagram. Bound transient retries and never replay stale
// poses or session tokens in a later pass. Reliable items retain their RTO.
fn drain(
    mut packets: &[Packet],
    stats: &mut Network,
    mut send: impl FnMut(&[Packet]) -> io::Result<usize>,
) -> (u64, u64) {
    let (mut count, mut bytes) = (0, 0);
    let mut retries = 0;
    while !packets.is_empty() {
        let n = packets.len().min(CAP);
        match send(&packets[..n]) {
            Ok(sent) if sent > 0 && sent <= n => {
                count += sent as u64;
                bytes += packets[..sent]
                    .iter()
                    .map(|(_, p)| p.len() as u64)
                    .sum::<u64>();
                packets = &packets[sent..];
                retries = 0;
            }
            Err(e) if matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::Interrupted) => {
                if e.kind() == ErrorKind::WouldBlock {
                    stats.blocked += 1;
                }
                if retries < 2 {
                    retries += 1;
                    continue;
                }
                stats.tx_errors += packets.len() as u64;
                break;
            }
            _ => {
                stats.tx_errors += 1;
                packets = &packets[1..];
                retries = 0;
            }
        }
    }
    stats.tx += count;
    (count, bytes)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn packets(n: u8) -> Vec<Packet> {
        (0..n)
            .map(|i| (([127, 0, 0, 1], 1111).into(), vec![i]))
            .collect()
    }
    #[test]
    fn partial_failure_commits_only_successful_prefix() {
        let mut sequence = vec![];
        let mut stats = Network::default();
        let mut replies = [
            Ok(2),
            Err(ErrorKind::Interrupted.into()),
            Err(ErrorKind::InvalidInput.into()),
            Ok(1),
            Ok(2),
        ]
        .into_iter();
        let result = drain(&packets(6), &mut stats, |part| {
            sequence.push(part[0].1[0]);
            replies.next().unwrap()
        });
        assert_eq!(sequence, [0, 2, 2, 3, 4]);
        assert_eq!(result, (5, 5));
        assert_eq!(stats.tx_errors, 1);
    }
    #[test]
    fn blocked_socket_has_a_bounded_retry_budget() {
        let mut stats = Network::default();
        assert_eq!(
            drain(&packets(5), &mut stats, |_| Err(
                ErrorKind::WouldBlock.into()
            )),
            (0, 0)
        );
        assert_eq!((stats.blocked, stats.tx_errors), (3, 5));
    }
    fn loopback(bind: &str, portable: bool) {
        let a = UdpSocket::bind(bind).unwrap();
        let b = UdpSocket::bind(bind).unwrap();
        let mut io = Io::new(&a, 32);
        #[cfg(target_os = "linux")]
        if portable {
            io.batch = None;
        }
        let _ = portable;
        let mut c = Core::new(Default::default());
        let remote = b.local_addr().unwrap();
        let mut v = packets(75);
        for (dst, _) in &mut v {
            *dst = remote;
        }
        assert_eq!(io.send(&a, &v, &mut c.network), (75, 75));
        b.set_read_timeout(Some(Duration::from_secs(1))).unwrap();
        for i in 0..75 {
            let mut buf = [0u8; 4];
            assert_eq!(b.recv_from(&mut buf).unwrap(), (1, a.local_addr().unwrap()));
            assert_eq!(buf[0], i);
        }
        b.send_to(&[0; MTU + 2], a.local_addr().unwrap()).unwrap();
        for i in 0..4 {
            let hello = vimp_proto::Msg::Hello {
                version: vimp_proto::VERSION,
                name: format!("p{i}"),
            };
            b.send_to(&hello.encode(), a.local_addr().unwrap()).unwrap();
        }
        let wait = Duration::from_millis(10);
        assert_eq!(io.receive(&a, 3, wait, &mut c, || 1).1, 3);
        assert_eq!(io.receive(&a, 3, wait, &mut c, || 1).1, 2);
        assert_eq!(c.network.truncated, 1);
        assert_eq!(c.player_count(), 1);
        assert!(c.take_out().iter().any(|(to, _)| *to == remote));
        assert_eq!(io.receive(&a, 3, wait, &mut c, || 1).1, 0);
        assert_eq!(c.network.rx_errors, 0);
    }
    #[test]
    fn portable_loopback() {
        loopback("127.0.0.1:0", true);
    }
    #[cfg(target_os = "linux")]
    #[test]
    fn linux_loopback() {
        loopback("127.0.0.1:0", false);
        if UdpSocket::bind("[::1]:0").is_ok() {
            loopback("[::1]:0", false);
        }
    }
}
