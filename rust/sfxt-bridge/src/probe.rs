//! The round trip between two members over the room's real path (DELAY, 2026-11-09): what the
//! sidecar's auto input delay and its HUD need, and what QUIC's own `rtt()` cannot give, since
//! the impairment (I7) sits above QUIC and a relayed guest-to-guest pair crosses the host.
//!
//! - Wire (I3 datagram kind 4, PROBE): the 8-byte header with ports 0, then
//!   `[u8 op (0 ping, 1 pong)][u64 LE stamp]`. A bridge sends a ping to every other member
//!   every `PROBE_EVERY`, impaired at the origin as a GGPO datagram to that seat would be
//!   (`Shaper::probe`); the member's bridge answers at once with a pong carrying the same
//!   stamp, impaired at its own origin, so the round trip crosses both directions' impairment
//!   once, as GGPO's input does. The host relays a guest-to-guest probe as it relays GGPO.
//!   A bridge from before DELAY drops the unknown tag: no answer, no measure, and the MEMBER
//!   rtt stays what the host's router says (both QUIC hops).
//! - The stamp is the prober's own clock (microseconds since it started), so nothing is kept
//!   per probe; a pong whose stamp is in the future, or more than `MAX_RTT` old, is ignored.
//! - Per member, the samples of the last `WINDOW`; the round trip told is their upper median
//!   (as the sidecar takes its own medians), so one jittered or late pong does not move it.
//!   No sample in the window (every pong lost, an outage): no value, and MEMBER keeps the last
//!   one told (the router's pairs on the host, `told` on a guest), never the hop sum again.
//! - What is told: each second, an I5 stdout line `RTT <seat> <ms>` for every member with a
//!   value, and the MEMBER rtt the bridge gives its own xlive (I2, resent when it moves by 2
//!   ms or more, as the router does).
use std::collections::VecDeque;
use std::sync::Arc;
use std::time::Duration;

use tokio::time::Instant;

use crate::seat::MAX_MEMBERS;

/// A ping to every other member this often.
pub const PROBE_EVERY: Duration = Duration::from_millis(250);
/// The samples a told round trip is the median of.
pub const WINDOW: Duration = Duration::from_secs(2);
/// A pong later than this is not a round trip any more (and keeps the ms in a u16).
pub const MAX_RTT: Duration = Duration::from_secs(30);
pub const PAYLOAD: usize = 9;
const OP_PING: u8 = 0;
const OP_PONG: u8 = 1;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Probe {
    /// Answer it with a pong of the same stamp.
    Ping(u64),
    /// The answer to one of this bridge's pings.
    Pong(u64),
}

impl Probe {
    pub fn encode(self) -> [u8; PAYLOAD] {
        let (op, stamp) = match self {
            Self::Ping(s) => (OP_PING, s),
            Self::Pong(s) => (OP_PONG, s),
        };
        let mut out = [0u8; PAYLOAD];
        out[0] = op;
        out[1..].copy_from_slice(&stamp.to_le_bytes());
        out
    }

    /// None for a payload of another length or an unknown op.
    pub fn parse(payload: &[u8]) -> Option<Self> {
        if payload.len() != PAYLOAD {
            return None;
        }
        let stamp = u64::from_le_bytes(payload[1..].try_into().ok()?);
        match payload[0] {
            OP_PING => Some(Self::Ping(stamp)),
            OP_PONG => Some(Self::Pong(stamp)),
            _ => None,
        }
    }
}

/// One origin's measured round trips to the other members, by seat.
pub struct Rtts {
    start: Instant,
    samples: [VecDeque<(Instant, u16)>; MAX_MEMBERS],
}

impl Default for Rtts {
    fn default() -> Self {
        Self::new(Instant::now())
    }
}

impl Rtts {
    pub fn new(start: Instant) -> Self {
        Self {
            start,
            samples: Default::default(),
        }
    }

    /// The stamp of a ping sent now.
    pub fn stamp(&self, now: Instant) -> u64 {
        now.saturating_duration_since(self.start).as_micros() as u64
    }

    /// A pong from `seat` with `stamp`, heard at `now`: its round trip, if it is one.
    pub fn pong(&mut self, seat: u8, stamp: u64, now: Instant) -> Option<u16> {
        let samples = self.samples.get_mut(usize::from(seat))?;
        let sent = self.start.checked_add(Duration::from_micros(stamp))?;
        let rtt = now.checked_duration_since(sent)?;
        if rtt > MAX_RTT {
            return None;
        }
        // Rounded to the nearest ms.
        let ms = ((rtt.as_micros() + 500) / 1000) as u16;
        samples.push_back((now, ms));
        Some(ms)
    }

    /// A probe payload from member `src`, heard at `now`: a pong is recorded; a ping gives the
    /// stamp to answer with a pong. The caller has checked that `src` may probe it.
    pub fn on_probe(&mut self, src: u8, payload: &[u8], now: Instant) -> Option<u64> {
        match Probe::parse(payload)? {
            Probe::Ping(stamp) => Some(stamp),
            Probe::Pong(stamp) => {
                self.pong(src, stamp, now);
                None
            }
        }
    }

    /// The round trip told for `seat` at `now`: the upper median of its samples in the window.
    pub fn rtt(&mut self, seat: u8, now: Instant) -> Option<u16> {
        let samples = self.samples.get_mut(usize::from(seat))?;
        while samples
            .front()
            .is_some_and(|&(at, _)| now.saturating_duration_since(at) > WINDOW)
        {
            samples.pop_front();
        }
        let mut ms: Vec<u16> = samples.iter().map(|&(_, ms)| ms).collect();
        if ms.is_empty() {
            return None;
        }
        ms.sort_unstable();
        Some(ms[ms.len() / 2])
    }

    /// Every seat with a round trip at `now`, in seat order.
    pub fn all(&mut self, now: Instant) -> Vec<(u8, u16)> {
        (0..MAX_MEMBERS as u8)
            .filter_map(|s| Some((s, self.rtt(s, now)?)))
            .collect()
    }

    /// The member at `seat` is gone (or came back): its samples were someone else's.
    pub fn forget(&mut self, seat: u8) {
        if let Some(samples) = self.samples.get_mut(usize::from(seat)) {
            samples.clear();
        }
    }

    pub fn clear(&mut self) {
        for samples in &mut self.samples {
            samples.clear();
        }
    }
}

/// Runs `tick` every `PROBE_EVERY` and `report` every fourth tick (once a second). A late
/// tick is delayed, not burst, so MEMBER resends stay at most one a second per member (I2).
pub fn spawn_probes<T: Send + Sync + 'static>(it: Arc<T>, tick: fn(&Arc<T>), report: fn(&Arc<T>)) {
    tokio::spawn(async move {
        let mut every = tokio::time::interval(PROBE_EVERY);
        every.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Delay);
        let mut n = 0u64;
        loop {
            every.tick().await;
            tick(&it);
            n += 1;
            if n.is_multiple_of(4) {
                report(&it);
            }
        }
    });
}

/// The I5 stdout line for one measured member.
pub fn line(seat: u8, ms: u16) -> String {
    format!("RTT {seat} {ms}")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn payload_round_trips() {
        for p in [Probe::Ping(0), Probe::Pong(u64::MAX), Probe::Ping(123_456)] {
            assert_eq!(Probe::parse(&p.encode()), Some(p));
        }
        assert_eq!(Probe::Pong(1).encode(), [1, 1, 0, 0, 0, 0, 0, 0, 0]);
        assert_eq!(
            Probe::parse(&[2, 0, 0, 0, 0, 0, 0, 0, 0]),
            None,
            "unknown op"
        );
        assert_eq!(Probe::parse(&[0; 8]), None, "short");
        assert_eq!(Probe::parse(&[0; 10]), None, "long");
    }

    #[test]
    fn pongs_give_the_window_median() {
        let t0 = Instant::now();
        let mut r = Rtts::new(t0);
        let ms = Duration::from_millis;
        assert_eq!(r.rtt(1, t0), None);
        // Three pings, answered after 100, 140 and 99.6 ms.
        let stamps = [r.stamp(t0), r.stamp(t0 + ms(250)), r.stamp(t0 + ms(500))];
        assert_eq!(r.pong(1, stamps[0], t0 + ms(100)), Some(100));
        assert_eq!(r.pong(1, stamps[1], t0 + ms(390)), Some(140));
        let late = t0 + ms(500) + Duration::from_micros(99_600);
        assert_eq!(r.pong(1, stamps[2], late), Some(100));
        assert_eq!(r.rtt(1, late), Some(100));
        assert_eq!(r.all(late), vec![(1, 100)]);
        // A stamp from the future, a seat out of range, a pong past MAX_RTT: no sample.
        assert_eq!(r.pong(1, r.stamp(t0 + ms(5000)), t0 + ms(600)), None);
        assert_eq!(r.pong(9, stamps[0], t0 + ms(600)), None);
        assert_eq!(r.pong(2, stamps[0], t0 + MAX_RTT + ms(1)), None);
        // Out of the window: no value until a new pong.
        assert_eq!(r.rtt(1, late + WINDOW + ms(1)), None);
        assert_eq!(r.rtt(2, t0), None);
        r.pong(3, stamps[0], t0 + ms(30));
        r.forget(3);
        assert_eq!(r.rtt(3, t0 + ms(30)), None);
        assert_eq!(line(3, 301), "RTT 3 301");
    }

    #[test]
    fn a_ping_is_answered_and_a_pong_is_a_sample() {
        let t0 = Instant::now();
        let ms = Duration::from_millis;
        let mut r = Rtts::new(t0);
        // A member's ping: its own stamp to send back, nothing recorded here.
        assert_eq!(r.on_probe(2, &Probe::Ping(777).encode(), t0), Some(777));
        assert_eq!(r.rtt(2, t0), None);
        // The pong to this bridge's own ping: a sample, nothing to answer.
        let stamp = r.stamp(t0);
        let back = t0 + ms(80);
        assert_eq!(r.on_probe(2, &Probe::Pong(stamp).encode(), back), None);
        assert_eq!(r.rtt(2, back), Some(80));
        // Not a probe payload: neither.
        assert_eq!(r.on_probe(2, &[0; 3], back), None);
        assert_eq!(r.all(back), vec![(2, 80)]);
    }
}
