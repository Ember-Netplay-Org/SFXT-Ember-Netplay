//! The local link between Ember's xlive.dll and its bridge or the hub (BUILD_PLAN §2 I2,
//! version 1, frozen): the codec, and the server side's sockets and frame reader.
//!
//! TCP frames are `[u32 LE n][u8 type][n-1 bytes body]`, n <= 65536; integers LE, IN_ADDR 4
//! raw bytes, XNADDR 36 raw bytes, strings u8 length + UTF-8. Datagrams go over UDP on the same
//! port as `[u8 kind][u8 seat][u16 LE srcPort][u16 LE dstPort][payload]`.
//!
//! xlive has its own codec of the same spec (`src/xlive/core/LinkProtocol.cxx`), and
//! `tests/data/link-golden.json` holds the bytes both must produce: `link_golden` below decodes
//! every frame there and writes it back byte for byte. The rules match the C++ one: an unknown
//! type, a type sent the wrong way, a body of the wrong length, an out-of-range enum and a TCP
//! chunk over 16 KiB are malformed; n of 0 or above 65536 is oversized. Both end the link.
use std::fmt;
use std::io;
use std::net::{Ipv4Addr, SocketAddr};
use std::time::Duration;

use tokio::io::{AsyncRead, AsyncReadExt};
use tokio::net::{TcpListener, UdpSocket};

pub const VERSION: u16 = 1;
/// n: the type byte and the body.
pub const MAX_FRAME: usize = 65536;
/// The u32 n.
pub const FRAME_HEADER: usize = 4;
/// TCP_DATA bytes per frame.
pub const MAX_TCP_CHUNK: usize = 16 * 1024;
/// A u8 length.
pub const MAX_STRING: usize = 255;
pub const DATAGRAM_HEADER: usize = 6;
/// HELLO.requestedSeat: whichever is free.
pub const ANY_SEAT: u8 = 0xFF;
/// LINE and datagram destination: every other member.
pub const ALL_OTHERS: u8 = 0xFF;
pub const RTT_UNKNOWN: u16 = 0xFFFF;
/// xlive allocates its connection ids (TCP_OPEN) with the high bit clear, the bridge its own
/// (TCP_INCOMING) with it set, so the two never collide on one link.
pub const BRIDGE_CONN_BIT: u32 = 0x8000_0000;

pub type InAddr = [u8; 4];
pub type XnAddr = [u8; 36];
pub type Xnkid = [u8; 8];
pub type Xnkey = [u8; 16];
pub type RoomNonce = [u8; 8];

/// Which way a frame travels.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Direction {
    /// x→b: written by xlive.
    ToBridge,
    /// b→x: written by the bridge or the hub.
    ToXlive,
}

pub mod frame_type {
    pub const HELLO: u8 = 0x01;
    pub const SEAT: u8 = 0x02;
    pub const MEMBER: u8 = 0x03;
    pub const DENY: u8 = 0x04;
    pub const TCP_OPEN: u8 = 0x10;
    pub const TCP_INCOMING: u8 = 0x11;
    pub const TCP_ACCEPTED: u8 = 0x12;
    pub const TCP_REFUSED: u8 = 0x13;
    pub const TCP_DATA: u8 = 0x14;
    pub const TCP_FIN: u8 = 0x15;
    pub const TCP_RESET: u8 = 0x16;
    pub const SESSION_PUT: u8 = 0x20;
    pub const SESSION: u8 = 0x21;
    pub const SESSION_DEL: u8 = 0x22;
    pub const LINE: u8 = 0x30;
    pub const BYE: u8 = 0x3F;
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DenyReason {
    Full = 1,
    DuplicateXuid = 2,
    Version = 3,
}

/// TCP_ACCEPTED, TCP_REFUSED, TCP_FIN and TCP_RESET share one body, a connection id.
/// Accepted and refused answer an OPEN (b→x) or an INCOMING (x→b).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TcpSignal {
    Accepted,
    Refused,
    Fin,
    Reset,
}

impl TcpSignal {
    fn type_byte(self) -> u8 {
        match self {
            Self::Accepted => frame_type::TCP_ACCEPTED,
            Self::Refused => frame_type::TCP_REFUSED,
            Self::Fin => frame_type::TCP_FIN,
            Self::Reset => frame_type::TCP_RESET,
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Hello {
    pub version: u16,
    pub pid: u32,
    /// Honoured by the hub only; `ANY_SEAT` for whichever is free.
    pub requested_seat: u8,
    /// B (I4): the hub binds this member's GGPO ports from it.
    pub port_base: u16,
    pub xuid: u64,
    pub name: String,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Seat {
    pub seat: u8,
    pub gen: u8,
    pub ina: InAddr,
    pub xnaddr: XnAddr,
    pub room_nonce: RoomNonce,
}

/// Sent for every member on SEAT, on every change, and when rtt moves by 2 ms or more.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Member {
    pub seat: u8,
    pub gen: u8,
    pub up: bool,
    pub ina: InAddr,
    pub xnaddr: XnAddr,
    pub xuid: u64,
    pub rtt_ms: u16,
    pub name: String,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TcpOpen {
    /// xlive-allocated (high bit clear).
    pub conn: u32,
    pub src_port: u16,
    pub dst_seat: u8,
    pub dst_port: u16,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TcpIncoming {
    /// Bridge-allocated (high bit set).
    pub conn: u32,
    pub src_seat: u8,
    pub src_gen: u8,
    pub src_port: u16,
    pub dst_port: u16,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SessionProperty {
    pub id: u32,
    /// The XUSER_DATA type; the value is that type's bytes in LE, a UTF-16LE string with its
    /// NUL, or binary.
    pub kind: u8,
    pub value: Vec<u8>,
}

/// A host's advertised session, as the bridge stores it per (seat, xnkid) and hands it to
/// every member.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct SessionRecord {
    pub xnkid: Xnkid,
    pub xnkey: Xnkey,
    pub flags: u32,
    pub max_public: u32,
    pub max_private: u32,
    pub filled_public: u32,
    pub filled_private: u32,
    pub start_count: u32,
    pub qos_enabled: bool,
    /// The host's XNetQosListen SET_DATA blob.
    pub qos: Vec<u8>,
    /// (id, value).
    pub contexts: Vec<(u32, u32)>,
    pub properties: Vec<SessionProperty>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Frame {
    Hello(Hello),
    Seat(Seat),
    Member(Member),
    Deny(DenyReason),
    TcpOpen(TcpOpen),
    TcpIncoming(TcpIncoming),
    Tcp(TcpSignal, u32),
    TcpData {
        conn: u32,
        bytes: Vec<u8>,
    },
    SessionPut(SessionRecord),
    Session {
        host_seat: u8,
        record: SessionRecord,
    },
    /// x→b carries the xnkid only (`host_seat` is not written and decodes as 0); b→x names
    /// the host seat too.
    SessionDel {
        host_seat: u8,
        xnkid: Xnkid,
    },
    /// x→b: seat = destination (`ALL_OTHERS` = every other member); b→x: seat = the sender.
    /// The text passes byte for byte.
    Line {
        seat: u8,
        text: Vec<u8>,
    },
    Bye,
}

/// Which way a frame type may travel: one way, the other, or both.
pub fn allowed(type_byte: u8, direction: Direction) -> bool {
    use frame_type::*;
    match type_byte {
        HELLO | TCP_OPEN | SESSION_PUT | BYE => direction == Direction::ToBridge,
        SEAT | MEMBER | DENY | TCP_INCOMING | SESSION => direction == Direction::ToXlive,
        TCP_ACCEPTED | TCP_REFUSED | TCP_DATA | TCP_FIN | TCP_RESET | SESSION_DEL | LINE => true,
        _ => false,
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EncodeError {
    /// This frame type does not travel that way.
    Direction,
    /// A string over 255 B, a TCP chunk over 16 KiB, a list over 65535 or a frame over n max.
    TooLong,
}

impl fmt::Display for EncodeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(match self {
            Self::Direction => "a frame sent the wrong way",
            Self::TooLong => "a field or frame too long for the format",
        })
    }
}

impl std::error::Error for EncodeError {}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DecodeError {
    /// n is 0 or above `MAX_FRAME`: the stream is unusable.
    Oversized,
    /// An unknown type, one not sent this way, or a body of the wrong shape.
    Malformed,
}

impl fmt::Display for DecodeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(match self {
            Self::Oversized => "an oversized frame",
            Self::Malformed => "a malformed frame",
        })
    }
}

impl std::error::Error for DecodeError {}

/// Builds one body; a value that cannot be written marks it bad.
struct Writer<'a> {
    out: &'a mut Vec<u8>,
    ok: bool,
}

impl Writer<'_> {
    fn u8(&mut self, v: u8) {
        self.out.push(v);
    }
    fn u16(&mut self, v: u16) {
        self.out.extend_from_slice(&v.to_le_bytes());
    }
    fn u32(&mut self, v: u32) {
        self.out.extend_from_slice(&v.to_le_bytes());
    }
    fn u64(&mut self, v: u64) {
        self.out.extend_from_slice(&v.to_le_bytes());
    }
    fn raw(&mut self, bytes: &[u8]) {
        self.out.extend_from_slice(bytes);
    }
    fn str(&mut self, s: &str) {
        match u8::try_from(s.len()) {
            Ok(n) => {
                self.u8(n);
                self.raw(s.as_bytes());
            }
            Err(_) => self.ok = false,
        }
    }
    /// A u16 count or length.
    fn count16(&mut self, n: usize) {
        match u16::try_from(n) {
            Ok(n) => self.u16(n),
            Err(_) => self.ok = false,
        }
    }
    fn record(&mut self, s: &SessionRecord) {
        self.raw(&s.xnkid);
        self.raw(&s.xnkey);
        for v in [
            s.flags,
            s.max_public,
            s.max_private,
            s.filled_public,
            s.filled_private,
            s.start_count,
        ] {
            self.u32(v);
        }
        self.u8(u8::from(s.qos_enabled));
        self.count16(s.qos.len());
        self.raw(&s.qos);
        self.count16(s.contexts.len());
        for &(id, value) in &s.contexts {
            self.u32(id);
            self.u32(value);
        }
        self.count16(s.properties.len());
        for p in &s.properties {
            self.u32(p.id);
            self.u8(p.kind);
            self.count16(p.value.len());
            self.raw(&p.value);
        }
    }
}

/// Reads one body; a read past the end fails it, and `done` also wants every byte used.
struct Reader<'a> {
    bytes: &'a [u8],
    at: usize,
}

impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Option<&'a [u8]> {
        let end = self
            .at
            .checked_add(n)
            .filter(|&end| end <= self.bytes.len())?;
        let slice = &self.bytes[self.at..end];
        self.at = end;
        Some(slice)
    }
    fn array<const N: usize>(&mut self) -> Option<[u8; N]> {
        self.take(N)
            .map(|s| s.try_into().expect("take returned N bytes"))
    }
    fn u8(&mut self) -> Option<u8> {
        self.array::<1>().map(|[b]| b)
    }
    fn u16(&mut self) -> Option<u16> {
        self.array().map(u16::from_le_bytes)
    }
    fn u32(&mut self) -> Option<u32> {
        self.array().map(u32::from_le_bytes)
    }
    fn u64(&mut self) -> Option<u64> {
        self.array().map(u64::from_le_bytes)
    }
    /// A u8-length string. Not checked as UTF-8 (xlive does not either): invalid bytes are
    /// replaced, so a name stays printable.
    fn str(&mut self) -> Option<String> {
        let n = self.u8()?;
        let bytes = self.take(usize::from(n))?;
        Some(String::from_utf8_lossy(bytes).into_owned())
    }
    fn bytes16(&mut self) -> Option<Vec<u8>> {
        let n = self.u16()?;
        self.take(usize::from(n)).map(<[u8]>::to_vec)
    }
    fn rest(&mut self) -> &'a [u8] {
        let rest = &self.bytes[self.at..];
        self.at = self.bytes.len();
        rest
    }
    fn done(&self) -> bool {
        self.at == self.bytes.len()
    }
    fn record(&mut self) -> Option<SessionRecord> {
        let mut s = SessionRecord {
            xnkid: self.array()?,
            xnkey: self.array()?,
            flags: self.u32()?,
            max_public: self.u32()?,
            max_private: self.u32()?,
            filled_public: self.u32()?,
            filled_private: self.u32()?,
            start_count: self.u32()?,
            qos_enabled: self.u8()? != 0,
            qos: self.bytes16()?,
            ..SessionRecord::default()
        };
        // Counts come from the wire: each entry is read before it is kept, so a lying count
        // fails at the first short read instead of allocating for it.
        for _ in 0..self.u16()? {
            s.contexts.push((self.u32()?, self.u32()?));
        }
        for _ in 0..self.u16()? {
            s.properties.push(SessionProperty {
                id: self.u32()?,
                kind: self.u8()?,
                value: self.bytes16()?,
            });
        }
        Some(s)
    }
}

impl Frame {
    pub fn type_byte(&self) -> u8 {
        use frame_type::*;
        match self {
            Self::Hello(_) => HELLO,
            Self::Seat(_) => SEAT,
            Self::Member(_) => MEMBER,
            Self::Deny(_) => DENY,
            Self::TcpOpen(_) => TCP_OPEN,
            Self::TcpIncoming(_) => TCP_INCOMING,
            Self::Tcp(signal, _) => signal.type_byte(),
            Self::TcpData { .. } => TCP_DATA,
            Self::SessionPut(_) => SESSION_PUT,
            Self::Session { .. } => SESSION,
            Self::SessionDel { .. } => SESSION_DEL,
            Self::Line { .. } => LINE,
            Self::Bye => BYE,
        }
    }

    /// Appends the whole frame, with its length prefix, to out. On an error out is unchanged.
    pub fn encode_into(&self, direction: Direction, out: &mut Vec<u8>) -> Result<(), EncodeError> {
        let type_byte = self.type_byte();
        if !allowed(type_byte, direction) {
            return Err(EncodeError::Direction);
        }
        let start = out.len();
        out.extend_from_slice(&[0; FRAME_HEADER]);
        let mut w = Writer { out, ok: true };
        w.u8(type_byte);
        match self {
            Self::Hello(f) => {
                w.u16(f.version);
                w.u32(f.pid);
                w.u8(f.requested_seat);
                w.u16(f.port_base);
                w.u64(f.xuid);
                w.str(&f.name);
            }
            Self::Seat(f) => {
                w.u8(f.seat);
                w.u8(f.gen);
                w.raw(&f.ina);
                w.raw(&f.xnaddr);
                w.raw(&f.room_nonce);
            }
            Self::Member(f) => {
                w.u8(f.seat);
                w.u8(f.gen);
                w.u8(u8::from(f.up));
                w.raw(&f.ina);
                w.raw(&f.xnaddr);
                w.u64(f.xuid);
                w.u16(f.rtt_ms);
                w.str(&f.name);
            }
            Self::Deny(reason) => w.u8(*reason as u8),
            Self::TcpOpen(f) => {
                w.u32(f.conn);
                w.u16(f.src_port);
                w.u8(f.dst_seat);
                w.u16(f.dst_port);
            }
            Self::TcpIncoming(f) => {
                w.u32(f.conn);
                w.u8(f.src_seat);
                w.u8(f.src_gen);
                w.u16(f.src_port);
                w.u16(f.dst_port);
            }
            Self::Tcp(_, conn) => w.u32(*conn),
            Self::TcpData { conn, bytes } => {
                w.ok &= bytes.len() <= MAX_TCP_CHUNK;
                w.u32(*conn);
                w.raw(bytes);
            }
            Self::SessionPut(record) => w.record(record),
            Self::Session { host_seat, record } => {
                w.u8(*host_seat);
                w.record(record);
            }
            Self::SessionDel { host_seat, xnkid } => {
                // The one body whose shape depends on the direction.
                if direction == Direction::ToXlive {
                    w.u8(*host_seat);
                }
                w.raw(xnkid);
            }
            Self::Line { seat, text } => {
                w.u8(*seat);
                w.raw(text);
            }
            Self::Bye => {}
        }
        let ok = w.ok;
        let n = out.len() - start - FRAME_HEADER;
        if !ok || n > MAX_FRAME {
            out.truncate(start);
            return Err(EncodeError::TooLong);
        }
        out[start..start + FRAME_HEADER].copy_from_slice(&(n as u32).to_le_bytes());
        Ok(())
    }

    pub fn encode(&self, direction: Direction) -> Result<Vec<u8>, EncodeError> {
        let mut out = Vec::new();
        self.encode_into(direction, &mut out)?;
        Ok(out)
    }

    /// The first frame of bytes that arrive in the given direction, and how many bytes it
    /// took; `Ok(None)` when the bytes end inside it (read more and call again with all).
    pub fn decode(
        bytes: &[u8],
        direction: Direction,
    ) -> Result<Option<(Frame, usize)>, DecodeError> {
        let Some(header) = bytes.get(..FRAME_HEADER) else {
            return Ok(None);
        };
        let n = u32::from_le_bytes(header.try_into().expect("4 bytes")) as usize;
        if n == 0 || n > MAX_FRAME {
            return Err(DecodeError::Oversized);
        }
        let Some(body) = bytes.get(FRAME_HEADER..FRAME_HEADER + n) else {
            return Ok(None);
        };
        let type_byte = body[0];
        if !allowed(type_byte, direction) {
            return Err(DecodeError::Malformed);
        }
        let mut r = Reader {
            bytes: &body[1..],
            at: 0,
        };
        let frame = decode_body(type_byte, direction, &mut r).ok_or(DecodeError::Malformed)?;
        if !r.done() {
            return Err(DecodeError::Malformed);
        }
        Ok(Some((frame, FRAME_HEADER + n)))
    }
}

fn decode_body(type_byte: u8, direction: Direction, r: &mut Reader<'_>) -> Option<Frame> {
    use frame_type::*;
    Some(match type_byte {
        HELLO => Frame::Hello(Hello {
            version: r.u16()?,
            pid: r.u32()?,
            requested_seat: r.u8()?,
            port_base: r.u16()?,
            xuid: r.u64()?,
            name: r.str()?,
        }),
        SEAT => Frame::Seat(Seat {
            seat: r.u8()?,
            gen: r.u8()?,
            ina: r.array()?,
            xnaddr: r.array()?,
            room_nonce: r.array()?,
        }),
        MEMBER => Frame::Member(Member {
            seat: r.u8()?,
            gen: r.u8()?,
            up: match r.u8()? {
                0 => false,
                1 => true,
                _ => return None,
            },
            ina: r.array()?,
            xnaddr: r.array()?,
            xuid: r.u64()?,
            rtt_ms: r.u16()?,
            name: r.str()?,
        }),
        DENY => Frame::Deny(match r.u8()? {
            1 => DenyReason::Full,
            2 => DenyReason::DuplicateXuid,
            3 => DenyReason::Version,
            _ => return None,
        }),
        TCP_OPEN => Frame::TcpOpen(TcpOpen {
            conn: r.u32()?,
            src_port: r.u16()?,
            dst_seat: r.u8()?,
            dst_port: r.u16()?,
        }),
        TCP_INCOMING => Frame::TcpIncoming(TcpIncoming {
            conn: r.u32()?,
            src_seat: r.u8()?,
            src_gen: r.u8()?,
            src_port: r.u16()?,
            dst_port: r.u16()?,
        }),
        TCP_ACCEPTED => Frame::Tcp(TcpSignal::Accepted, r.u32()?),
        TCP_REFUSED => Frame::Tcp(TcpSignal::Refused, r.u32()?),
        TCP_FIN => Frame::Tcp(TcpSignal::Fin, r.u32()?),
        TCP_RESET => Frame::Tcp(TcpSignal::Reset, r.u32()?),
        TCP_DATA => {
            let conn = r.u32()?;
            let bytes = r.rest();
            if bytes.len() > MAX_TCP_CHUNK {
                return None;
            }
            Frame::TcpData {
                conn,
                bytes: bytes.to_vec(),
            }
        }
        SESSION_PUT => Frame::SessionPut(r.record()?),
        SESSION => Frame::Session {
            host_seat: r.u8()?,
            record: r.record()?,
        },
        SESSION_DEL => Frame::SessionDel {
            host_seat: if direction == Direction::ToXlive {
                r.u8()?
            } else {
                0
            },
            xnkid: r.array()?,
        },
        LINE => Frame::Line {
            seat: r.u8()?,
            text: r.rest().to_vec(),
        },
        BYE => Frame::Bye,
        _ => return None,
    })
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DatagramKind {
    /// Empty, every second after SEAT until the bridge echoes one back. Its seat byte is the
    /// sender's own seat: that is how the hub tells the xlives' datagram sockets apart.
    Register = 0,
    Vdp = 1,
    Udp = 2,
}

impl DatagramKind {
    pub fn from_byte(b: u8) -> Option<Self> {
        Some(match b {
            0 => Self::Register,
            1 => Self::Vdp,
            2 => Self::Udp,
            _ => return None,
        })
    }
}

/// A datagram's header. Going out (x→b), seat = destination (`ALL_OTHERS` = every other
/// member); coming in (b→x), the source. The payload passes byte for byte.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct DatagramHeader {
    pub kind: DatagramKind,
    pub seat: u8,
    pub src_port: u16,
    pub dst_port: u16,
}

impl DatagramHeader {
    /// The header and the payload; None for bytes shorter than the header or of an unknown
    /// kind.
    pub fn parse(bytes: &[u8]) -> Option<(Self, &[u8])> {
        if bytes.len() < DATAGRAM_HEADER {
            return None;
        }
        let header = Self {
            kind: DatagramKind::from_byte(bytes[0])?,
            seat: bytes[1],
            src_port: u16::from_le_bytes([bytes[2], bytes[3]]),
            dst_port: u16::from_le_bytes([bytes[4], bytes[5]]),
        };
        Some((header, &bytes[DATAGRAM_HEADER..]))
    }

    pub fn encode(&self, payload: &[u8]) -> Vec<u8> {
        let mut out = Vec::with_capacity(DATAGRAM_HEADER + payload.len());
        out.push(self.kind as u8);
        out.push(self.seat);
        out.extend_from_slice(&self.src_port.to_le_bytes());
        out.extend_from_slice(&self.dst_port.to_le_bytes());
        out.extend_from_slice(payload);
        out
    }
}

/// Why a link ended.
#[derive(Debug)]
pub enum LinkError {
    Io(io::Error),
    Decode(DecodeError),
    /// The peer closed inside a frame.
    Truncated,
}

impl fmt::Display for LinkError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Io(e) => write!(f, "{e}"),
            Self::Decode(e) => write!(f, "{e}"),
            Self::Truncated => f.write_str("closed inside a frame"),
        }
    }
}

impl std::error::Error for LinkError {}

impl From<io::Error> for LinkError {
    fn from(e: io::Error) -> Self {
        Self::Io(e)
    }
}

/// Frames from one side of a link, in order.
pub struct FrameReader<R> {
    inner: R,
    buf: Vec<u8>,
    direction: Direction,
}

impl<R: AsyncRead + Unpin> FrameReader<R> {
    /// direction: the way the frames this reads travel (`ToBridge` on the server side).
    pub fn new(inner: R, direction: Direction) -> Self {
        Self {
            inner,
            buf: Vec::with_capacity(2 * (FRAME_HEADER + MAX_FRAME)),
            direction,
        }
    }

    /// The next frame, or None when the peer closed between frames.
    pub async fn next(&mut self) -> Result<Option<Frame>, LinkError> {
        loop {
            match Frame::decode(&self.buf, self.direction) {
                Ok(Some((frame, used))) => {
                    self.buf.drain(..used);
                    return Ok(Some(frame));
                }
                Ok(None) => {}
                Err(e) => return Err(LinkError::Decode(e)),
            }
            self.buf.reserve(FRAME_HEADER + MAX_FRAME);
            if self.inner.read_buf(&mut self.buf).await? == 0 {
                return if self.buf.is_empty() {
                    Ok(None)
                } else {
                    Err(LinkError::Truncated)
                };
            }
        }
    }
}

/// The server side of the link: a TCP listener and a UDP socket on the same loopback port L.
pub struct LinkServer {
    pub tcp: TcpListener,
    pub udp: UdpSocket,
    pub port: u16,
}

/// How long a busy link port is waited for (B165): a bridge that was just told to leave still holds L for up to
/// about 1.3 s while it closes (net.rs `finish`), and the next one (a host after this PC's guest, a respawn) binds L
/// at once. No SO_REUSEADDR: on Windows it would let this bridge take a port in active use, xlive's live link.
pub const BIND_WAIT: Duration = Duration::from_secs(3);
const BIND_RETRY: Duration = Duration::from_millis(100);

impl LinkServer {
    /// Binds 127.0.0.1:port for TCP and UDP, waiting up to BIND_WAIT while the port is in use. Port 0 picks a free
    /// one for both (tests).
    pub async fn bind(port: u16) -> io::Result<Self> {
        Self::bind_within(port, BIND_WAIT).await
    }

    /// `bind` with its wait for a busy port (tests use a short one).
    pub async fn bind_within(port: u16, wait: Duration) -> io::Result<Self> {
        if port != 0 {
            let deadline = tokio::time::Instant::now() + wait;
            let mut said = false;
            loop {
                let error = match TcpListener::bind((Ipv4Addr::LOCALHOST, port)).await {
                    Ok(tcp) => match UdpSocket::bind((Ipv4Addr::LOCALHOST, port)).await {
                        Ok(udp) => return Ok(Self { tcp, udp, port }),
                        Err(e) => e,
                    },
                    Err(e) => e,
                };
                if error.kind() != io::ErrorKind::AddrInUse || tokio::time::Instant::now() + BIND_RETRY > deadline {
                    return Err(error);
                }
                if !said {
                    said = true;
                    eprintln!("sfxt-bridge: link port {port} is in use; waiting up to {} s for it", wait.as_secs());
                }
                tokio::time::sleep(BIND_RETRY).await;
            }
        }
        // A port free for one protocol may be taken or reserved for the other. Windows reserves port blocks per
        // protocol inside the ephemeral range (`netsh int ipv4 show excludedportrange`) and hands ephemeral ports out
        // nearly in sequence, so while a TCP pick sits in a block reserved for UDP only every TCP-first try fails (and
        // the other way round): alternate which protocol picks the port.
        let mut last = io::Error::new(io::ErrorKind::AddrInUse, "no free link port");
        for attempt in 0..16 {
            let pair = if attempt % 2 == 0 {
                let tcp = TcpListener::bind((Ipv4Addr::LOCALHOST, 0)).await?;
                let port = tcp.local_addr()?.port();
                UdpSocket::bind((Ipv4Addr::LOCALHOST, port)).await.map(|udp| (tcp, udp, port))
            } else {
                let udp = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await?;
                let port = udp.local_addr()?.port();
                TcpListener::bind((Ipv4Addr::LOCALHOST, port)).await.map(|tcp| (tcp, udp, port))
            };
            match pair {
                Ok((tcp, udp, port)) => return Ok(Self { tcp, udp, port }),
                Err(e) => last = e,
            }
        }
        Err(last)
    }

    pub fn local(&self) -> SocketAddr {
        SocketAddr::from((Ipv4Addr::LOCALHOST, self.port))
    }
}
