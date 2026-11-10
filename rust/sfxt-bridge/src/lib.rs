//! sfxt-bridge: the switch between Ember's xlive.dll instances (docs/design/online/
//! TRANSPORT.md §7, BUILD_PLAN §2 I1-I7).
//!
//! - `link`: the I2 local-link codec and its server sockets.
//! - `seat`: I1 seats, generations, IN_ADDR/XNADDR and the room nonce.
//! - `route`: the room's switch as pure state (members, sessions, datagrams, virtual TCP).
//! - `local`: a bridge's own side on this PC (its xlive's link, its sidecar's GGPO ports),
//!   and the pieces the hub shares.
//! - `hub`: `sfxt-bridge hub`, the one-PC room over `route`.
//! - `quic_link`: the I3 bridge-to-bridge wire over Iroh QUIC.
//! - `net`: `sfxt-bridge host|join --base`, the room over the internet (or `--local`).
//! - `impair`: the I7 impairment model.
//! - `probe`: the bridges' round trip between members over the real (impaired) path.
//! - `panic`: the panic hook's dump and PANIC line for the crash reports (package CR).
//! - `legacy`: the forced-room bridge (`host <udp_port>`, `join`, `list`, `!pair`), kept
//!   unchanged until package R5, with its short codes and public list.

pub mod hub;
pub mod impair;
// Kept as they were written (BUILD_PLAN BR1: moved byte for byte), so not reformatted.
#[rustfmt::skip]
pub mod legacy;
pub mod link;
pub mod local;
pub mod net;
pub mod panic;
pub mod probe;
pub mod quic_link;
#[rustfmt::skip]
mod rooms;
pub mod route;
pub mod seat;
#[rustfmt::skip]
mod short;

// rooms.rs names it from the crate root, where it was before the split.
use legacy::MAX_GUESTS;
