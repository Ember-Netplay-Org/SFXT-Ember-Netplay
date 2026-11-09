//! Bridge ⇄ bridge over QUIC (BUILD_PLAN §2 I3, frozen), ALPN `sfxt/net/2`: the datagram and
//! virtual TCP headers, the Iroh endpoint and its ticket, and the pump that runs one virtual
//! TCP connection on one bi-stream.
//!
//! - Control: one bi-stream per guest xlive, framed as I2 (guest → host frames encoded x→b,
//!   host → guest b→x). It starts with HELLO, whose length is at most 274, so its first two
//!   bytes are never the `'T' 0x02` that open a virtual TCP stream (n = 0x0254 = 596): the
//!   host tells the two kinds of bi-stream apart by them.
//! - Datagrams: `[u8 0x20|kind][u8 src][u8 dst][u8 srcGen][u16 BE srcPort][u16 BE dstPort]`,
//!   kind 1 VDP, 2 UDP, 3 GGPO. Above `max_datagram_size()` the same bytes go on one uni
//!   stream instead.
//! - Virtual TCP: one bi-stream per connection per hop, opened with
//!   `'T' 0x02 src dst srcG dstG srcPort(BE16) dstPort(BE16) conn(BE32)`. The far end answers
//!   one byte (1 accept, 0 refuse); then raw bytes flow. FIN = stream finish, an error =
//!   RESET_STREAM.
use std::error::Error;
use std::net::SocketAddr;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

use bytes::Bytes;
use futures_core::Stream;
use iroh::endpoint::{
    presets, Connection, PathEvent, QuicTransportConfig, ReadError, RecvStream, SendStream, VarInt,
};
use iroh::{Endpoint, EndpointAddr, EndpointId, RelayMode, TransportAddr};
use tokio::sync::mpsc;

use crate::link::MAX_TCP_CHUNK;

pub const ALPN: &[u8] = b"sfxt/net/2";
/// Connection close codes.
pub const CLOSE_LEFT: u32 = 0;
/// The host refused the connection (its xlive said DENY, or a protocol error).
pub const CLOSE_REFUSED: u32 = 1;
pub const DATAGRAM_HEADER: usize = 8;
pub const OPEN_HEADER: usize = 14;
const DATAGRAM_TAG: u8 = 0x20;
const OPEN_TAG: [u8; 2] = [b'T', 0x02];
/// A datagram on a uni stream: the header and the largest payload a link datagram carries.
pub const MAX_UNI_DATAGRAM: usize = DATAGRAM_HEADER + 64 * 1024;
/// A host that is gone without a close (killed, unplugged) is noticed after this.
const IDLE_TIMEOUT: Duration = Duration::from_secs(8);
const KEEP_ALIVE: Duration = Duration::from_secs(1);

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NetKind {
    Vdp = 1,
    Udp = 2,
    Ggpo = 3,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct NetDatagram {
    pub kind: NetKind,
    pub src: u8,
    pub dst: u8,
    pub src_gen: u8,
    pub src_port: u16,
    pub dst_port: u16,
}

impl NetDatagram {
    pub fn encode(&self, payload: &[u8]) -> Bytes {
        let mut out = Vec::with_capacity(DATAGRAM_HEADER + payload.len());
        out.extend_from_slice(&[
            DATAGRAM_TAG | self.kind as u8,
            self.src,
            self.dst,
            self.src_gen,
        ]);
        out.extend_from_slice(&self.src_port.to_be_bytes());
        out.extend_from_slice(&self.dst_port.to_be_bytes());
        out.extend_from_slice(payload);
        out.into()
    }

    /// The header and the payload; None for a short datagram or an unknown tag or kind.
    pub fn parse(bytes: &[u8]) -> Option<(Self, &[u8])> {
        let h = bytes.get(..DATAGRAM_HEADER)?;
        let kind = match h[0] {
            0x21 => NetKind::Vdp,
            0x22 => NetKind::Udp,
            0x23 => NetKind::Ggpo,
            _ => return None,
        };
        let header = Self {
            kind,
            src: h[1],
            dst: h[2],
            src_gen: h[3],
            src_port: u16::from_be_bytes([h[4], h[5]]),
            dst_port: u16::from_be_bytes([h[6], h[7]]),
        };
        Some((header, &bytes[DATAGRAM_HEADER..]))
    }
}

/// The header that opens a virtual TCP stream on one hop.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct StreamOpen {
    pub src: u8,
    pub dst: u8,
    pub src_gen: u8,
    pub dst_gen: u8,
    pub src_port: u16,
    pub dst_port: u16,
    /// The id the opening side's xlive (guest) or the host's router uses for it.
    pub conn: u32,
}

impl StreamOpen {
    pub fn encode(&self) -> [u8; OPEN_HEADER] {
        let mut out = [0u8; OPEN_HEADER];
        out[..2].copy_from_slice(&OPEN_TAG);
        out[2..6].copy_from_slice(&[self.src, self.dst, self.src_gen, self.dst_gen]);
        out[6..8].copy_from_slice(&self.src_port.to_be_bytes());
        out[8..10].copy_from_slice(&self.dst_port.to_be_bytes());
        out[10..14].copy_from_slice(&self.conn.to_be_bytes());
        out
    }

    pub fn parse(b: &[u8; OPEN_HEADER]) -> Option<Self> {
        if b[..2] != OPEN_TAG {
            return None;
        }
        Some(Self {
            src: b[2],
            dst: b[3],
            src_gen: b[4],
            dst_gen: b[5],
            src_port: u16::from_be_bytes([b[6], b[7]]),
            dst_port: u16::from_be_bytes([b[8], b[9]]),
            conn: u32::from_be_bytes([b[10], b[11], b[12], b[13]]),
        })
    }

    /// Whether a bi-stream's first two bytes open a virtual TCP stream (else: a control stream).
    pub fn starts(first: &[u8; 2]) -> bool {
        *first == OPEN_TAG
    }
}

fn transport() -> QuicTransportConfig {
    QuicTransportConfig::builder()
        .keep_alive_interval(KEEP_ALIVE)
        .max_idle_timeout(Some(
            IDLE_TIMEOUT
                .try_into()
                .expect("a few seconds fit an idle timeout"),
        ))
        .build()
}

/// Test switch (`scripts/tests/bridge-star-public.ps1`): no direct paths, so every packet goes
/// by an Iroh relay.
const RELAY_ONLY_ENV: &str = "SFXT_BRIDGE_RELAY_ONLY";

/// The endpoint: with `local`, bound to 127.0.0.1 only, with no relays and no address lookup
/// (tests on one PC); otherwise Iroh's defaults (relays, discovery, hole punching).
pub async fn endpoint(local: bool) -> Result<Endpoint, Box<dyn Error>> {
    let builder = if local {
        Endpoint::builder(presets::Minimal)
            .relay_mode(RelayMode::Disabled)
            .clear_ip_transports()
            .bind_addr("127.0.0.1:0")?
    } else if std::env::var(RELAY_ONLY_ENV).as_deref() == Ok("1") {
        eprintln!("sfxt-bridge: {RELAY_ONLY_ENV}=1: relays only");
        Endpoint::builder(presets::N0).clear_ip_transports()
    } else {
        Endpoint::builder(presets::N0)
    };
    let endpoint = builder
        .alpns(vec![ALPN.to_vec()])
        .transport_config(transport())
        .bind()
        .await?;
    if !local {
        let _ = endpoint.online().await;
    }
    Ok(endpoint)
}

/// At most this many addresses go in a ticket: it must fit the sidecar's 511-character buffer
/// (a node id is 64, an IPv6 address with its port at most 47, and a comma).
pub const MAX_TICKET_ADDRS: usize = 8;

/// The ticket a host prints (I5): its node id and its LAN addresses, so a guest on the same
/// network dials it directly from the first packet instead of starting on a relay and
/// waiting for hole punching to find the LAN. With `local` the addresses are the bound
/// sockets (127.0.0.1); otherwise the endpoint's interface addresses that are private
/// (`format_ticket`). A guest still runs Iroh's address lookup, which gives it the host's
/// relay: an address that does not answer from the guest's network costs nothing.
pub fn ticket(endpoint: &Endpoint, local: bool) -> String {
    let addrs: Vec<SocketAddr> = if local {
        endpoint.bound_sockets()
    } else {
        endpoint.addr().ip_addrs().copied().collect()
    };
    format_ticket(&endpoint.id(), &addrs)
}

/// `<node-id>[@<ip:port>,...]` with the addresses worth sharing, IPv4 first, at most
/// MAX_TICKET_ADDRS. Only loopback and private ones (10/8, 172.16/12, 192.168/16, fc00::/7):
/// a public address is left to Iroh, which (like its address lookup, which publishes the
/// relay only) never hands it to someone who only holds the ticket or a short code from the
/// public list; hole punching finds it once a guest connects. Link-local addresses need their
/// interface's scope, which means nothing on the guest.
pub fn format_ticket(id: &EndpointId, addrs: &[SocketAddr]) -> String {
    let mut usable: Vec<SocketAddr> = Vec::new();
    for a in addrs {
        if a.port() != 0 && shareable(a.ip()) && !usable.contains(a) {
            usable.push(*a);
        }
    }
    // Stable: the endpoint's own order inside each family.
    usable.sort_by_key(SocketAddr::is_ipv6);
    usable.truncate(MAX_TICKET_ADDRS);
    if usable.is_empty() {
        return id.to_string();
    }
    let list: Vec<String> = usable.iter().map(SocketAddr::to_string).collect();
    format!("{id}@{}", list.join(","))
}

fn shareable(ip: std::net::IpAddr) -> bool {
    use std::net::IpAddr;
    match ip {
        IpAddr::V4(v4) => v4.is_loopback() || v4.is_private(),
        // ::1 and the unique local fc00::/7
        IpAddr::V6(v6) => v6.is_loopback() || (v6.segments()[0] & 0xfe00) == 0xfc00,
    }
}

/// `<node-id>[@<ip:port>,...]` as an address to dial; None when it is not one (a short code).
pub fn parse_ticket(text: &str) -> Option<EndpointAddr> {
    let (id, addrs) = match text.trim().split_once('@') {
        Some((id, addrs)) => (id, Some(addrs)),
        None => (text.trim(), None),
    };
    let id: EndpointId = id.parse().ok()?;
    let mut addr = EndpointAddr::new(id);
    for a in addrs.into_iter().flat_map(|a| a.split(',')) {
        addr = addr.with_ip_addr(a.trim().parse().ok()?);
    }
    Some(addr)
}

/// The rtt of the path the connection sends on, in ms (I2 MEMBER.rttMs).
pub fn rtt_ms(conn: &Connection) -> Option<u16> {
    let paths = conn.paths();
    let path = paths.iter().find(|p| p.is_selected())?;
    let ms = path.rtt().as_millis();
    Some(u16::try_from(ms).unwrap_or(u16::MAX - 1).min(u16::MAX - 1))
}

/// `relay`, `direct` or `custom`, for the log.
fn path_kind(addr: &TransportAddr) -> &'static str {
    match addr {
        TransportAddr::Relay(_) => "relay",
        TransportAddr::Ip(_) => "direct",
        _ => "custom",
    }
}

/// The selected path, as the log names it: `relay <url>` or `direct <ip:port>`.
fn selected_path(conn: &Connection) -> Option<String> {
    let paths = conn.paths();
    let path = paths.iter().find(|p| p.is_selected())?;
    Some(path_name(path.remote_addr()))
}

fn path_name(addr: &TransportAddr) -> String {
    match addr {
        TransportAddr::Relay(url) => format!("relay {url}"),
        TransportAddr::Ip(ip) => format!("direct {ip}"),
        other => format!("custom {other:?}"),
    }
}

/// How a connection came up, for the log (U16: the datagram size per path).
pub fn describe(conn: &Connection) -> String {
    format!(
        "{}, max_datagram_size {:?}, rtt {:?} ms",
        selected_path(conn).as_deref().unwrap_or("no path yet"),
        conn.max_datagram_size(),
        rtt_ms(conn)
    )
}

/// Logs every change of the path the connection sends on (relay ⇄ direct, or another direct
/// address) with that path's rtt, as `path to <peer>: relay -> direct 192.168.0.189:1234, rtt
/// 1 ms (paths: ...)`, and a direct path that opens or closes. Runs until the connection ends.
/// `log` gets the line without the `sfxt-bridge: ` prefix.
pub fn watch_paths(conn: Connection, peer: String, log: fn(&str)) {
    // Subscribed before the first read, so no selection falls between the two.
    let mut events = conn.path_events();
    let mut current = selected_path(&conn);
    tokio::spawn(async move {
        let closed = conn.closed();
        tokio::pin!(closed);
        loop {
            let event = tokio::select! {
                event = std::future::poll_fn(|cx| std::pin::Pin::new(&mut events).poll_next(cx)) => event,
                _ = &mut closed => return,
            };
            let Some(event) = event else { return };
            match event {
                PathEvent::Opened { remote_addr, .. } if remote_addr.is_ip() => {
                    log(&format!(
                        "path to {peer}: opened {}",
                        path_name(&remote_addr)
                    ));
                }
                PathEvent::Closed { remote_addr, .. } if remote_addr.is_ip() => {
                    log(&format!(
                        "path to {peer}: closed {}",
                        path_name(&remote_addr)
                    ));
                }
                PathEvent::Selected { .. } | PathEvent::Lagged { .. } => {}
                _ => continue,
            }
            // Selected (or events were missed): the selected path as it is now.
            let now = selected_path(&conn);
            if now.is_none() || now == current {
                continue;
            }
            let was = current.as_deref().unwrap_or("no path");
            log(&format!(
                "path to {peer}: {was} -> {}, rtt {} ms (paths: {})",
                now.as_deref().unwrap_or_default(),
                rtt_ms(&conn).map_or("?".to_owned(), |ms| ms.to_string()),
                open_paths(&conn)
            ));
            current = now;
        }
    });
}

/// Every open path with its rtt, the selected one starred: `*relay 81 ms, direct 1 ms`.
fn open_paths(conn: &Connection) -> String {
    let paths = conn.paths();
    let list: Vec<String> = paths
        .iter()
        .map(|p| {
            format!(
                "{}{} {} ms",
                if p.is_selected() { "*" } else { "" },
                path_kind(p.remote_addr()),
                p.rtt().as_millis()
            )
        })
        .collect();
    list.join(", ")
}

/// One datagram to the peer: a QUIC datagram, or a uni stream when it is above
/// `max_datagram_size()` (logged once per connection, with the size).
pub fn send_datagram(conn: &Connection, bytes: Bytes, logged: &AtomicBool) {
    match conn.max_datagram_size() {
        Some(max) if bytes.len() <= max => {
            let _ = conn.send_datagram(bytes);
        }
        max => {
            if !logged.swap(true, Ordering::Relaxed) {
                eprintln!(
                    "sfxt-bridge: a {} B datagram is above max_datagram_size {max:?}: on a uni stream",
                    bytes.len()
                );
            }
            let conn = conn.clone();
            tokio::spawn(async move {
                if let Ok(mut send) = conn.open_uni().await {
                    let _ = send.write_all(&bytes).await;
                    let _ = send.finish();
                }
            });
        }
    }
}

/// Every datagram the peer sends, by either route, to `on`, until the connection ends.
pub fn receive_datagrams(conn: Connection, on: Arc<dyn Fn(Bytes) + Send + Sync>) {
    let datagrams = conn.clone();
    let on_datagram = on.clone();
    tokio::spawn(async move {
        while let Ok(bytes) = datagrams.read_datagram().await {
            on_datagram(bytes);
        }
    });
    tokio::spawn(async move {
        while let Ok(mut recv) = conn.accept_uni().await {
            let on = on.clone();
            tokio::spawn(async move {
                if let Ok(bytes) = recv.read_to_end(MAX_UNI_DATAGRAM).await {
                    on(bytes.into());
                }
            });
        }
    });
}

/// What the local side asks of a virtual TCP stream, in order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum StreamOp {
    /// The answer to an open (acceptor only): 1 accept, 0 refuse (the stream then ends).
    Answer(bool),
    Data(Vec<u8>),
    Fin,
    Reset,
}

/// What the far end did.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum StreamEvent {
    /// The far end's answer to our open (opener only).
    Answer(bool),
    Data(Vec<u8>),
    Fin,
    Reset,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Role {
    /// We wrote the open header: the first byte back is the answer.
    Opener,
    /// We read the open header: we write the answer.
    Acceptor,
}

/// Reads the far end's side: the answer (opener), then data, then FIN or a reset.
async fn read_side(mut recv: RecvStream, role: Role, on: Arc<dyn Fn(StreamEvent) + Send + Sync>) {
    if role == Role::Opener {
        let mut answer = [0u8; 1];
        let accepted = recv.read_exact(&mut answer).await.is_ok() && answer[0] == 1;
        on(StreamEvent::Answer(accepted));
        if !accepted {
            return;
        }
    }
    loop {
        match recv.read_chunk(MAX_TCP_CHUNK).await {
            Ok(Some(chunk)) => on(StreamEvent::Data(chunk.to_vec())),
            Ok(None) => return on(StreamEvent::Fin),
            Err(ReadError::ClosedStream) => return,
            Err(_) => return on(StreamEvent::Reset),
        }
    }
}

/// Runs one virtual TCP connection on its bi-stream: `ops` in order onto the send side, the
/// far end's side as events to `on`. A closed `ops` channel resets what was not finished.
/// Returns when both sides are done.
pub async fn run_stream(
    mut send: SendStream,
    recv: RecvStream,
    role: Role,
    mut ops: mpsc::UnboundedReceiver<StreamOp>,
    on: Arc<dyn Fn(StreamEvent) + Send + Sync>,
) {
    let mut reader = tokio::spawn(read_side(recv, role, on));
    let mut finished = false;
    let mut read_done = false;
    let reset = |send: &mut SendStream| {
        let _ = send.reset(VarInt::from_u32(0));
    };
    loop {
        tokio::select! {
            op = ops.recv() => match op {
                None | Some(StreamOp::Reset) => {
                    if !finished {
                        reset(&mut send);
                    }
                    reader.abort();
                    return;
                }
                Some(StreamOp::Answer(accept)) => {
                    if send.write_all(&[u8::from(accept)]).await.is_err() || !accept {
                        let _ = send.finish();
                        reader.abort();
                        return;
                    }
                }
                Some(StreamOp::Data(bytes)) => {
                    if !finished && send.write_all(&bytes).await.is_err() {
                        reset(&mut send);
                        finished = true;
                    }
                }
                Some(StreamOp::Fin) => {
                    if !finished {
                        let _ = send.finish();
                        finished = true;
                    }
                    if read_done {
                        return;
                    }
                }
            },
            _ = &mut reader, if !read_done => {
                read_done = true;
                if finished {
                    return;
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn datagram_header_is_i3() {
        let h = NetDatagram {
            kind: NetKind::Ggpo,
            src: 2,
            dst: 0,
            src_gen: 7,
            src_port: 0x1234,
            dst_port: 1000,
        };
        let bytes = h.encode(b"xy");
        assert_eq!(
            &bytes[..],
            &[0x23, 2, 0, 7, 0x12, 0x34, 0x03, 0xE8, b'x', b'y']
        );
        assert_eq!(NetDatagram::parse(&bytes), Some((h, &b"xy"[..])));
        assert_eq!(NetDatagram::parse(&bytes[..7]), None, "short");
        for bad in [0x20, 0x24, 0x01, 0x31] {
            let mut b = bytes.to_vec();
            b[0] = bad;
            assert_eq!(NetDatagram::parse(&b), None, "tag 0x{bad:02x}");
        }
    }

    #[test]
    fn open_header_is_i3() {
        let o = StreamOpen {
            src: 1,
            dst: 3,
            src_gen: 2,
            dst_gen: 9,
            src_port: 1000,
            dst_port: 1001,
            conn: 0x8000_0005,
        };
        let b = o.encode();
        assert_eq!(
            b,
            [b'T', 2, 1, 3, 2, 9, 0x03, 0xE8, 0x03, 0xE9, 0x80, 0, 0, 5]
        );
        assert_eq!(StreamOpen::parse(&b), Some(o));
        assert!(StreamOpen::starts(&[b'T', 2]));
        let mut bad = b;
        bad[1] = 1;
        assert_eq!(StreamOpen::parse(&bad), None);
    }

    #[test]
    fn a_hello_never_looks_like_an_open() {
        use crate::link::{Direction, Frame, Hello};
        let hello = Frame::Hello(Hello {
            version: 1,
            pid: 1,
            requested_seat: 0xFF,
            port_base: 17000,
            xuid: 1,
            name: "n".repeat(255),
        });
        let bytes = hello.encode(Direction::ToBridge).unwrap();
        assert_eq!(bytes.len(), 4 + 274, "the longest HELLO");
        assert!(!StreamOpen::starts(&[bytes[0], bytes[1]]));
    }

    #[test]
    fn tickets() {
        let id = iroh::SecretKey::from_bytes(&[7; 32]).public();
        let addr = parse_ticket(&format!("{id}")).unwrap();
        assert_eq!((addr.id, addr.ip_addrs().count()), (id, 0));
        let addr = parse_ticket(&format!(" {id}@127.0.0.1:5000,127.0.0.1:5001 ")).unwrap();
        let ips: Vec<String> = addr.ip_addrs().map(|a| a.to_string()).collect();
        assert_eq!(ips, ["127.0.0.1:5000", "127.0.0.1:5001"]);
        assert!(parse_ticket("7K3M-0X1R-T9PZ").is_none(), "a short code");
        assert!(parse_ticket(&format!("{id}@nowhere")).is_none());
    }

    #[test]
    fn a_ticket_carries_the_private_addresses_ipv4_first() {
        let id = iroh::SecretKey::from_bytes(&[7; 32]).public();
        let a = |s: &str| s.parse::<SocketAddr>().unwrap();
        assert_eq!(
            format_ticket(&id, &[]),
            id.to_string(),
            "no address: the id alone"
        );
        let addrs = [
            a("[fd12:3456::5]:4001"),
            a("192.168.0.57:4000"),
            a("[fe80::1]:4001"),
            a("0.0.0.0:4000"),
            a("169.254.3.4:4000"),
            a("192.168.0.57:4000"),
            a("81.82.83.84:61000"),
            a("[2a02:1810::5]:4001"),
            a("10.0.0.2:0"),
            a("172.20.1.2:4000"),
            a("127.0.0.1:5000"),
        ];
        let t = format_ticket(&id, &addrs);
        assert_eq!(
            t,
            format!("{id}@192.168.0.57:4000,172.20.1.2:4000,127.0.0.1:5000,[fd12:3456::5]:4001"),
            "no public, link-local, unspecified or port-0 address, no repeat"
        );
        assert_eq!(
            format_ticket(&id, &[a("81.82.83.84:61000")]),
            id.to_string()
        );
        let back = parse_ticket(&t).unwrap();
        assert_eq!(
            (back.id, back.ip_addrs().count()),
            (id, 4),
            "it parses back"
        );
        let many: Vec<SocketAddr> = (1..=20)
            .map(|n| a(&format!("[fdff:ffff:ffff:ffff:ffff:ffff:ffff:{n:x}]:65535")))
            .collect();
        let t = format_ticket(&id, &many);
        assert_eq!(
            parse_ticket(&t).unwrap().ip_addrs().count(),
            MAX_TICKET_ADDRS
        );
        assert!(
            t.len() <= 511,
            "fits the sidecar's ticket buffer: {}",
            t.len()
        );
    }
}
