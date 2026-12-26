//! Linux-only socket ABI. The vectors refer to live storage for one synchronous
//! syscall. No kernel pointer is retained or used after that call.
use super::*;
use libc::{sockaddr_in as V4, sockaddr_in6 as V6, sockaddr_storage as Storage};
use std::mem::{size_of, zeroed};
use std::net::{Ipv4Addr, Ipv6Addr, SocketAddrV6};
use std::os::fd::AsRawFd;
use std::ptr;

pub(super) struct Batch {
    data: Vec<[u8; MTU]>,
    drops: Option<u32>,
}
impl Batch {
    pub fn new(socket: &UdpSocket, max_players: usize) -> Self {
        // A 212992-byte receive queue overflowed during scope ticks at
        // 1024 x 30 Hz. Aim for at most ~one small datagram per player.
        // Linux doubles SO_RCVBUF requests for accounting. Never shrink
        // an existing buffer, or change system limits.
        let target = (max_players.min(1024) * 1024) as libc::c_int;
        let mut current: libc::c_int = 0;
        let mut len = size_of::<libc::c_int>() as libc::socklen_t;
        // SAFETY: the option uses a single integer. Both buffers are live
        // across these synchronous calls and have exactly the requested size.
        unsafe {
            if libc::getsockopt(
                socket.as_raw_fd(),
                libc::SOL_SOCKET,
                libc::SO_RCVBUF,
                ptr::from_mut(&mut current).cast(),
                &mut len,
            ) == 0
                && current < target
            {
                let request = target / 2;
                libc::setsockopt(
                    socket.as_raw_fd(),
                    libc::SOL_SOCKET,
                    libc::SO_RCVBUF,
                    ptr::from_ref(&request).cast(),
                    size_of::<libc::c_int>() as _,
                );
            }
        }
        let one: libc::c_int = 1;
        // SAFETY: the kernel copies one integer during the call.
        let result = unsafe {
            libc::setsockopt(
                socket.as_raw_fd(),
                libc::SOL_SOCKET,
                libc::SO_RXQ_OVFL,
                ptr::from_ref(&one).cast(),
                size_of::<libc::c_int>() as _,
            )
        };
        Self {
            data: vec![[0; MTU]; CAP],
            drops: (result == 0).then_some(0),
        }
    }

    pub fn receive(
        &mut self,
        socket: &UdpSocket,
        limit: usize,
        wait: Duration,
        core: &mut Core,
        ms: &impl Fn() -> u64,
    ) -> io::Result<(Instant, usize)> {
        let fd = socket.as_raw_fd();
        let mut poll = libc::pollfd {
            fd,
            events: libc::POLLIN,
            revents: 0,
        };
        // SAFETY: exactly one writable descriptor and a short finite timeout.
        let ready = unsafe { libc::poll(&mut poll, 1, wait.as_millis().clamp(1, 5) as _) };
        let active = Instant::now();
        core.network.dropped = self.drops;
        if ready < 0 {
            let e = io::Error::last_os_error();
            if e.kind() != ErrorKind::Interrupted {
                return Err(e);
            }
        }
        if ready <= 0 {
            return Ok((active, 0));
        }
        let mut total = 0;
        while total < limit {
            let cap = (limit - total).min(CAP);
            // SAFETY: these C structs contain integers and raw pointers, all
            // zero-valid. Each slot points to disjoint, aligned storage.
            let mut headers: [libc::mmsghdr; CAP] = unsafe { zeroed() };
            let mut names: [Storage; CAP] = unsafe { zeroed() };
            let mut iov: [libc::iovec; CAP] = unsafe { zeroed() };
            let mut control = [[0usize; 8]; CAP];
            for (i, buf) in self.data.iter_mut().take(cap).enumerate() {
                iov[i] = libc::iovec {
                    iov_base: buf.as_mut_ptr().cast(),
                    iov_len: MTU,
                };
                let h = &mut headers[i].msg_hdr;
                h.msg_name = ptr::from_mut(&mut names[i]).cast();
                h.msg_namelen = size_of::<Storage>() as _;
                h.msg_iov = &mut iov[i];
                h.msg_iovlen = 1;
                h.msg_control = control[i].as_mut_ptr().cast();
                h.msg_controllen = size_of::<[usize; 8]>() as _;
            }
            // SAFETY: cap <= CAP. Every header and all its output buffers
            // remain alive and unmoved until recvmmsg returns.
            let n = unsafe {
                libc::recvmmsg(
                    fd,
                    headers.as_mut_ptr(),
                    cap as _,
                    libc::MSG_DONTWAIT,
                    ptr::null_mut(),
                )
            };
            if n < 0 {
                let e = io::Error::last_os_error();
                if total == 0 && e.raw_os_error() == Some(libc::ENOSYS) {
                    return Err(e);
                }
                if !matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::Interrupted) {
                    core.network.rx_errors += 1;
                }
                break;
            }
            let n = n as usize;
            for i in 0..n {
                let h = &headers[i].msg_hdr;
                let len = headers[i].msg_len as usize;
                if self.drops.is_some() && h.msg_controllen > 0 {
                    // SAFETY: control is aligned for cmsghdr. Check that the first
                    // ancillary record holds a complete u32 before reading it.
                    unsafe {
                        let c = libc::CMSG_FIRSTHDR(h);
                        if !c.is_null()
                            && (*c).cmsg_level == libc::SOL_SOCKET
                            && (*c).cmsg_type == libc::SO_RXQ_OVFL
                            && (*c).cmsg_len as usize >= libc::CMSG_LEN(4) as usize
                            && (*c).cmsg_len <= h.msg_controllen
                        {
                            self.drops = Some(libc::CMSG_DATA(c).cast::<u32>().read_unaligned());
                            core.network.dropped = self.drops;
                        }
                    }
                }
                if h.msg_flags & libc::MSG_TRUNC != 0 || len > MTU {
                    core.network.truncated += 1;
                    continue;
                }
                if let Some(addr) = decode(&names[i], h.msg_namelen as usize) {
                    core.on_datagram(addr, &self.data[i][..len], ms());
                } else {
                    core.network.rx_errors += 1;
                }
            }
            total += n;
            if n < cap {
                break;
            }
        }
        Ok((active, total))
    }

    pub fn send(&mut self, socket: &UdpSocket, packets: &[Packet]) -> io::Result<usize> {
        assert!(packets.len() <= CAP);
        // SAFETY: as for receive, null pointers and zero lengths are valid.
        let mut headers: [libc::mmsghdr; CAP] = unsafe { zeroed() };
        let mut names: [Storage; CAP] = unsafe { zeroed() };
        let mut iov: [libc::iovec; CAP] = unsafe { zeroed() };
        for (i, (addr, payload)) in packets.iter().enumerate() {
            let h = &mut headers[i].msg_hdr;
            h.msg_namelen = encode(&mut names[i], *addr) as _;
            h.msg_name = ptr::from_mut(&mut names[i]).cast();
            iov[i] = libc::iovec {
                iov_base: payload.as_ptr().cast_mut().cast(),
                iov_len: payload.len(),
            };
            h.msg_iov = &mut iov[i];
            h.msg_iovlen = 1;
        }
        // SAFETY: sendmmsg only reads destinations and payloads. All backing
        // allocations are live until return. Only headers receive length writes.
        let n = unsafe {
            libc::sendmmsg(
                socket.as_raw_fd(),
                headers.as_mut_ptr(),
                packets.len() as _,
                libc::MSG_DONTWAIT,
            )
        };
        if n < 0 {
            Err(io::Error::last_os_error())
        } else {
            Ok(n as usize)
        }
    }
}

fn encode(storage: &mut Storage, addr: SocketAddr) -> usize {
    // SAFETY: sockaddr_storage is sized and aligned for both address families
    // and the caller has zeroed it, including padding.
    unsafe {
        match addr {
            SocketAddr::V4(a) => {
                let raw = &mut *ptr::from_mut(storage).cast::<V4>();
                raw.sin_family = libc::AF_INET as _;
                raw.sin_port = a.port().to_be();
                raw.sin_addr.s_addr = u32::from_ne_bytes(a.ip().octets());
                size_of::<V4>()
            }
            SocketAddr::V6(a) => {
                let raw = &mut *ptr::from_mut(storage).cast::<V6>();
                raw.sin6_family = libc::AF_INET6 as _;
                raw.sin6_port = a.port().to_be();
                raw.sin6_addr.s6_addr = a.ip().octets();
                raw.sin6_flowinfo = a.flowinfo().to_be();
                raw.sin6_scope_id = a.scope_id();
                size_of::<V6>()
            }
        }
    }
}
fn decode(storage: &Storage, len: usize) -> Option<SocketAddr> {
    // SAFETY: storage is aligned for either address. Check family and
    // kernel-supplied length before interpreting the initialized prefix.
    unsafe {
        match storage.ss_family as i32 {
            libc::AF_INET if len >= size_of::<V4>() => {
                let a = &*ptr::from_ref(storage).cast::<V4>();
                Some(
                    (
                        Ipv4Addr::from(a.sin_addr.s_addr.to_ne_bytes()),
                        u16::from_be(a.sin_port),
                    )
                        .into(),
                )
            }
            libc::AF_INET6 if len >= size_of::<V6>() => {
                let a = &*ptr::from_ref(storage).cast::<V6>();
                Some(
                    SocketAddrV6::new(
                        Ipv6Addr::from(a.sin6_addr.s6_addr),
                        u16::from_be(a.sin6_port),
                        u32::from_be(a.sin6_flowinfo),
                        a.sin6_scope_id,
                    )
                    .into(),
                )
            }
            _ => None,
        }
    }
}
