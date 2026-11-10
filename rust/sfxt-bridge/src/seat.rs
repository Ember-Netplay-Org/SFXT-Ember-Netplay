//! Seats, generations and member addresses (BUILD_PLAN §2 I1, frozen). The bridge host or
//! the hub is the authority: it hands out the seats and computes every member's IN_ADDR and
//! XNADDR, and every xlive takes them as given (xlive's `Members.cxx` decodes the same
//! layout).
use crate::link::{InAddr, RoomNonce, XnAddr};

/// D9: six members; the seventh is told FULL.
pub const MAX_MEMBERS: usize = 6;
/// `XNADDR.wPortOnline`, stored in network order.
pub const XNADDR_PORT_ONLINE: u16 = 1000;

/// Seat s with generation g: `00 00 g (s+1)` in network order, never 0 or 0xFFFFFFFF.
pub fn in_addr(seat: u8, gen: u8) -> InAddr {
    [0, 0, gen, seat + 1]
}

/// The 36-byte XNADDR of seat s, generation g, identical on every peer:
/// `ina = inaOnline = IN_ADDR`, `wPortOnline = htons(1000)`, `abEnet = 'E' 'M' 00 00 g s`,
/// `abOnline = roomNonce ‖ s ‖ g ‖ 'S' 'F' 'X' 'T' ‖ 00 x6`.
pub fn xnaddr(seat: u8, gen: u8, nonce: &RoomNonce) -> XnAddr {
    let ina = in_addr(seat, gen);
    let mut x = [0u8; 36];
    x[0..4].copy_from_slice(&ina);
    x[4..8].copy_from_slice(&ina);
    x[8..10].copy_from_slice(&XNADDR_PORT_ONLINE.to_be_bytes());
    x[10..16].copy_from_slice(&[b'E', b'M', 0, 0, gen, seat]);
    x[16..24].copy_from_slice(nonce);
    x[24..30].copy_from_slice(&[seat, gen, b'S', b'F', b'X', b'T']);
    x
}

/// Which seats are taken, and how many times each has been handed out in this room.
#[derive(Clone, Debug)]
pub struct SeatTable {
    nonce: RoomNonce,
    taken: [bool; MAX_MEMBERS],
    /// The last generation handed out per seat; 0 = never.
    gens: [u8; MAX_MEMBERS],
}

impl SeatTable {
    pub fn new(nonce: RoomNonce) -> Self {
        Self {
            nonce,
            taken: [false; MAX_MEMBERS],
            gens: [0; MAX_MEMBERS],
        }
    }

    /// A table with 8 random nonce bytes, chosen once per room.
    pub fn random() -> Self {
        Self::new(rand::random())
    }

    pub fn nonce(&self) -> &RoomNonce {
        &self.nonce
    }

    /// Hands out the requested seat when it is a seat and free, else the lowest free one, with
    /// that seat's next generation (1..255, then 1 again). None: all six are taken.
    pub fn assign(&mut self, requested: Option<u8>) -> Option<(u8, u8)> {
        let free = |s: usize| !self.taken[s];
        let seat = requested
            .map(usize::from)
            .filter(|&s| s < MAX_MEMBERS && free(s))
            .or_else(|| (0..MAX_MEMBERS).find(|&s| free(s)))?;
        self.taken[seat] = true;
        let gen = match self.gens[seat] {
            255 => 1,
            g => g + 1,
        };
        self.gens[seat] = gen;
        Some((seat as u8, gen))
    }

    pub fn release(&mut self, seat: u8) {
        if let Some(taken) = self.taken.get_mut(usize::from(seat)) {
            *taken = false;
        }
    }

    pub fn taken(&self, seat: u8) -> bool {
        self.taken.get(usize::from(seat)).copied().unwrap_or(false)
    }

    pub fn count(&self) -> usize {
        self.taken.iter().filter(|&&t| t).count()
    }

    pub fn xnaddr(&self, seat: u8, gen: u8) -> XnAddr {
        xnaddr(seat, gen, &self.nonce)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const NONCE: RoomNonce = [0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7];

    #[test]
    fn addresses_follow_i1() {
        assert_eq!(in_addr(0, 1), [0, 0, 1, 1]);
        assert_eq!(in_addr(5, 255), [0, 0, 255, 6]);
        let x = xnaddr(2, 3, &NONCE);
        let want: [u8; 36] = [
            0, 0, 3, 3, // ina
            0, 0, 3, 3, // inaOnline
            0x03, 0xE8, // htons(1000)
            b'E', b'M', 0, 0, 3, 2, // abEnet
            0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, // roomNonce
            2, 3, b'S', b'F', b'X', b'T', 0, 0, 0, 0, 0, 0,
        ];
        assert_eq!(x, want);
        // Never 0 or broadcast, for every seat and generation.
        for s in 0..MAX_MEMBERS as u8 {
            for g in 1..=255 {
                let ina = u32::from_be_bytes(in_addr(s, g));
                assert!(ina != 0 && ina != u32::MAX);
            }
        }
    }

    #[test]
    fn seats_by_order_and_by_request() {
        let mut t = SeatTable::new(NONCE);
        assert_eq!(t.assign(None), Some((0, 1)));
        assert_eq!(t.assign(Some(3)), Some((3, 1)));
        // Taken or out of range: the lowest free instead.
        assert_eq!(t.assign(Some(3)), Some((1, 1)));
        assert_eq!(t.assign(Some(0xFF)), Some((2, 1)));
        assert_eq!(t.assign(Some(9)), Some((4, 1)));
        assert_eq!(t.assign(None), Some((5, 1)));
        assert_eq!(t.count(), 6);
        assert_eq!(t.assign(None), None, "the seventh");
        t.release(3);
        assert!(!t.taken(3));
        assert_eq!(
            t.assign(None),
            Some((3, 2)),
            "a rejoin gets a new generation"
        );
    }

    #[test]
    fn generations_wrap_past_255() {
        let mut t = SeatTable::new(NONCE);
        for g in 1..=255u8 {
            assert_eq!(t.assign(Some(4)), Some((4, g)));
            t.release(4);
        }
        assert_eq!(t.assign(Some(4)), Some((4, 1)));
    }

    #[test]
    fn random_nonces_differ() {
        assert_ne!(SeatTable::random().nonce(), SeatTable::random().nonce());
    }
}
