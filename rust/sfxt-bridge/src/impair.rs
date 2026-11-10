//! The impairment model (BUILD_PLAN §2 I7, frozen): which datagrams a link drops
//! and when each datagram or stream chunk is due. The bridge and the hub apply it at
//! the origin, per destination seat (`--impair`/`--seed`, `!impair`). The C++ GGPO
//! mesh proxy has the same model in `tests/ggpo/impair.hxx`, and
//! `tests/data/impair-golden.json` holds the decisions both must reproduce bit for
//! bit, so an in-process GGPO run and an e2e bridge run with the same config and
//! seed see the same network.
//!
//! Std only and self-contained, so `scripts/tests/impair-rust-golden.ps1` can test it
//! with a bare `rustc --test` before the crate wires it in. Not thread-safe by
//! design: one `Impairer` per origin, behind the caller's lock.
//!
//! Where I7 leaves a choice open, both implementations fix it the same way:
//! - Rule choice. For a packet to seat `dst` of class `c`, the rule that names the
//!   seat beats `*`, and among those a named class beats `class=all` (score 2 for
//!   the seat, 1 for the class); on a tie the later rule wins. Rules do not merge.
//!   No rule matches: pass-through (due = now).
//! - The packet number n counts every datagram offered on the link, from 0, whatever
//!   its class, armed or not, with or without a matching rule.
//! - Arming gates drops only (I7: "drop if armed"); delay and jitter apply from the
//!   first packet. An outage's `at_ms` counts from the moment the link was armed;
//!   arming an armed link keeps the first time.
//! - Streams take their jitter draw from their own per-link chunk counter m, with
//!   the link id L + 64 in place of L, so their draws are independent of the
//!   datagrams' on the same link. Loss, drop_every and outages never touch streams.
//! - The bridges' round-trip probes (`probe`, I3 kind 4, DELAY 2026-11-09) are decided as
//!   GGPO datagrams from a third counter with link id L + 128. They are bridge-only and
//!   not in the golden vector; the datagram and stream draws are the same with or without
//!   them.
//! - Loss is a percent with up to 4 decimals, kept as an integer in millionths, so
//!   parsing needs no floating point and both sides get `millionths / 1e6`.
use std::fmt;

/// Seats are 0..5 (I1, D9); a link id is `src * 8 + dst` (I7), so every L is below 64.
pub const MAX_SEATS: u8 = 6;
const LINK_STRIDE: u64 = 8;
const LINKS: usize = 64;
/// Stream draws use link id L + this (see the module comment).
const STREAM_LINK_OFFSET: u64 = LINKS as u64;
/// Round-trip probes (`Impairer::probe`) use link id L + this.
const PROBE_LINK_OFFSET: u64 = 2 * LINKS as u64;

// Parser limits: enough for any test (the matrix tops out at 250 ms one way, 30 ms
// jitter), small enough that due never overflows and a typo is refused.
const MAX_DELAY_MS: u64 = 60_000;
const MAX_DROP_EVERY: u64 = 1_000_000;
const MAX_OUTAGE_MS: u64 = 24 * 60 * 60 * 1000;
const LOSS_SCALE: u32 = 1_000_000;
const LOSS_DECIMALS: usize = 4;

/// What a datagram carries (the I3 datagram kinds 1, 2, 3). TCP is a stream.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DatagramClass {
    Vdp,
    Udp,
    Ggpo,
}

/// What a rule applies to.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ClassFilter {
    All,
    Vdp,
    Udp,
    Ggpo,
    Tcp,
}

impl ClassFilter {
    fn by_name(s: &str) -> Option<Self> {
        Some(match s {
            "all" => Self::All,
            "vdp" => Self::Vdp,
            "udp" => Self::Udp,
            "ggpo" => Self::Ggpo,
            "tcp" => Self::Tcp,
            _ => return None,
        })
    }

    fn name(self) -> &'static str {
        match self {
            Self::All => "all",
            Self::Vdp => "vdp",
            Self::Udp => "udp",
            Self::Ggpo => "ggpo",
            Self::Tcp => "tcp",
        }
    }
}

impl From<DatagramClass> for ClassFilter {
    fn from(c: DatagramClass) -> Self {
        match c {
            DatagramClass::Vdp => Self::Vdp,
            DatagramClass::Udp => Self::Udp,
            DatagramClass::Ggpo => Self::Ggpo,
        }
    }
}

/// Bridge: arm a link at its first GGPO datagram. GGPO test: arm at synchronisation.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Arming {
    Manual,
    FirstGgpo,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Outage {
    pub at_ms: u64,
    pub len_ms: u64,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Rule {
    /// A destination seat 0..5, or None for `*`.
    pub target: Option<u8>,
    pub classes: ClassFilter,
    pub delay_ms: u32,
    pub jitter_ms: u32,
    pub loss_millionths: u32,
    /// 0 = off.
    pub drop_every: u32,
    pub outages: Vec<Outage>,
}

impl Default for Rule {
    fn default() -> Self {
        Self {
            target: None,
            classes: ClassFilter::All,
            delay_ms: 0,
            jitter_ms: 0,
            loss_millionths: 0,
            drop_every: 0,
            outages: Vec::new(),
        }
    }
}

impl Rule {
    pub fn loss(&self) -> f64 {
        f64::from(self.loss_millionths) / f64::from(LOSS_SCALE)
    }
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Config {
    pub rules: Vec<Rule>,
}

/// Why a config was refused; printed as is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ParseError(pub String);

impl fmt::Display for ParseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for ParseError {}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decision {
    pub drop: bool,
    /// Computed for a dropped datagram too, so both implementations compare on it.
    pub due_ms: u64,
}

/// One reliable stream's release clock: chunks leave in order.
#[derive(Clone, Copy, Debug, Default)]
pub struct StreamClock {
    pub prev_due_ms: u64,
}

/// The splitmix64 finaliser as a hash of x (Steele, Lea, Flood 2014), as I7 names it.
pub const fn splitmix64(x: u64) -> u64 {
    let mut z = x.wrapping_add(0x9E37_79B9_7F4A_7C15);
    z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
    z ^ (z >> 31)
}

/// The top 53 bits as a double in [0, 1): exact, so the same in every language.
pub fn unit(r: u64) -> f64 {
    (r >> 11) as f64 * (1.0 / (1u64 << 53) as f64)
}

/// floor(u01(splitmix64(r)) * (jitter + 1)), I7's jitter draw.
fn jitter_draw(r: u64, jitter_ms: u32) -> u64 {
    (unit(splitmix64(r)) * (f64::from(jitter_ms) + 1.0)).floor() as u64
}

fn trim(s: &str) -> &str {
    s.trim_matches(' ')
}

/// Plain decimal digits, no sign, at most 10 of them.
fn unsigned(s: &str, max: u64) -> Option<u64> {
    if s.is_empty() || s.len() > 10 || !s.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let v = s.bytes().fold(0u64, |v, b| v * 10 + u64::from(b - b'0'));
    (v <= max).then_some(v)
}

/// A percent 0..100 with up to 4 decimals ("3", "0.5", "12.25"), in millionths.
fn loss_millionths(s: &str) -> Option<u32> {
    let (whole, frac) = match s.split_once('.') {
        Some((w, f)) => (w, Some(f)),
        None => (s, None),
    };
    let whole = unsigned(whole, 100)?;
    let frac = match frac {
        None => 0,
        Some(digits) => {
            if digits.is_empty() || digits.len() > LOSS_DECIMALS {
                return None;
            }
            let f = unsigned(digits, 9999)?;
            f * 10u64.pow((LOSS_DECIMALS - digits.len()) as u32)
        }
    };
    let millionths = whole * 10_000 + frac;
    (millionths <= u64::from(LOSS_SCALE)).then_some(millionths as u32)
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Key {
    Class,
    Delay,
    Jitter,
    Loss,
    DropEvery,
    Outage,
}

impl Key {
    fn by_name(s: &str) -> Option<Self> {
        Some(match s {
            "class" => Self::Class,
            "delay" => Self::Delay,
            "jitter" => Self::Jitter,
            "loss" => Self::Loss,
            "drop_every" => Self::DropEvery,
            "outage" => Self::Outage,
            _ => return None,
        })
    }
}

/// Sets one key's value on the rule; None for a value the key does not take.
fn set_value(rule: &mut Rule, key: Key, value: &str) -> Option<()> {
    match key {
        Key::Class => rule.classes = ClassFilter::by_name(value)?,
        Key::Delay => rule.delay_ms = unsigned(value, MAX_DELAY_MS)? as u32,
        Key::Jitter => rule.jitter_ms = unsigned(value, MAX_DELAY_MS)? as u32,
        Key::Loss => rule.loss_millionths = loss_millionths(value)?,
        Key::DropEvery => rule.drop_every = unsigned(value, MAX_DROP_EVERY)? as u32,
        Key::Outage => {
            let (at, len) = value.split_once('+')?;
            let at_ms = unsigned(at, MAX_OUTAGE_MS)?;
            let len_ms = unsigned(len, MAX_OUTAGE_MS)?;
            if len_ms == 0 {
                return None;
            }
            rule.outages.push(Outage { at_ms, len_ms });
        }
    }
    Some(())
}

/// rule := target ':' kv (',' kv)*. Every key but outage may appear once.
fn parse_rule(text: &str) -> Result<Rule, ParseError> {
    let err = |s: String| Err(ParseError(s));
    let Some((target, kvs)) = text.split_once(':') else {
        return err("rule without ':'".into());
    };
    let mut rule = Rule::default();
    let target = trim(target);
    rule.target = match target.as_bytes() {
        b"*" => None,
        [d] if d.is_ascii_digit() && d - b'0' < MAX_SEATS => Some(d - b'0'),
        _ => return err(format!("bad target '{target}'")),
    };
    let mut seen: Vec<Key> = Vec::new();
    for kv in kvs.split(',') {
        let kv = trim(kv);
        let Some((name, value)) = kv.split_once('=') else {
            return err(format!("'{kv}' is not key=value"));
        };
        let (name, value) = (trim(name), trim(value));
        let Some(key) = Key::by_name(name) else {
            return err(format!("unknown key '{name}'"));
        };
        if key != Key::Outage && seen.contains(&key) {
            return err(format!("'{name}' given twice"));
        }
        seen.push(key);
        if set_value(&mut rule, key, value).is_none() {
            return err(format!("bad value for '{name}': '{value}'"));
        }
    }
    Ok(rule)
}

impl Config {
    /// cfg := rule (';' rule)* (I7). The empty string (or only spaces) is the zero
    /// config: a pass-through. Spaces around tokens are ignored.
    pub fn parse(text: &str) -> Result<Self, ParseError> {
        if trim(text).is_empty() {
            return Ok(Self::default());
        }
        let rules = text
            .split(';')
            .map(|part| parse_rule(trim(part)))
            .collect::<Result<_, _>>()?;
        Ok(Self { rules })
    }

    /// The rule for a packet to dst of class c, or None for a pass-through.
    pub fn select(&self, dst: u8, c: ClassFilter) -> Option<&Rule> {
        let mut best: Option<(&Rule, u8)> = None;
        for r in &self.rules {
            if r.target.is_some_and(|t| t != dst)
                || (r.classes != ClassFilter::All && r.classes != c)
            {
                continue;
            }
            let score =
                if r.target.is_some() { 2 } else { 0 } + u8::from(r.classes != ClassFilter::All);
            if best.is_none_or(|(_, s)| score >= s) {
                best = Some((r, score));
            }
        }
        best.map(|(r, _)| r)
    }
}

/// Every value spelled out in a fixed order, so the golden file checks both parsers
/// field by field.
impl fmt::Display for Config {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        for (i, r) in self.rules.iter().enumerate() {
            if i > 0 {
                f.write_str(";")?;
            }
            match r.target {
                Some(t) => write!(f, "{t}")?,
                None => f.write_str("*")?,
            }
            write!(
                f,
                ":class={},delay={},jitter={},loss={}",
                r.classes.name(),
                r.delay_ms,
                r.jitter_ms,
                r.loss_millionths / 10_000
            )?;
            let frac = r.loss_millionths % 10_000;
            if frac != 0 {
                let digits = format!("{frac:04}");
                write!(f, ".{}", digits.trim_end_matches('0'))?;
            }
            write!(f, ",drop_every={}", r.drop_every)?;
            for o in &r.outages {
                write!(f, ",outage={}+{}", o.at_ms, o.len_ms)?;
            }
        }
        Ok(())
    }
}

#[derive(Clone, Copy, Debug, Default)]
struct LinkState {
    datagrams: u64,
    chunks: u64,
    probes: u64,
    armed_at_ms: Option<u64>,
}

pub struct Impairer {
    config: Config,
    seed: u64,
    arming: Arming,
    links: [LinkState; LINKS],
}

impl Impairer {
    pub fn new(config: Config, seed: u64, arming: Arming) -> Self {
        Self {
            config,
            seed,
            arming,
            links: [LinkState::default(); LINKS],
        }
    }

    pub fn config(&self) -> &Config {
        &self.config
    }

    pub fn link_id(src: u8, dst: u8) -> u64 {
        u64::from(src) * LINK_STRIDE + u64::from(dst)
    }

    /// Seats are 0..5 (I1). Anything else is a caller bug that would share another
    /// link's counters, so it stops here rather than make a plausible wrong network.
    fn index(src: u8, dst: u8) -> usize {
        assert!(
            src < MAX_SEATS && dst < MAX_SEATS,
            "impair: seat {src}->{dst} out of range"
        );
        Self::link_id(src, dst) as usize
    }

    fn link(&mut self, src: u8, dst: u8) -> &mut LinkState {
        &mut self.links[Self::index(src, dst)]
    }

    pub fn arm(&mut self, src: u8, dst: u8, now_ms: u64) {
        let link = self.link(src, dst);
        link.armed_at_ms.get_or_insert(now_ms);
    }

    pub fn armed(&self, src: u8, dst: u8) -> bool {
        self.links[Self::index(src, dst)].armed_at_ms.is_some()
    }

    /// One datagram from src to dst at now_ms: dropped, or due at due_ms (datagrams
    /// may overtake each other).
    pub fn datagram(&mut self, src: u8, dst: u8, class: DatagramClass, now_ms: u64) -> Decision {
        if self.arming == Arming::FirstGgpo && class == DatagramClass::Ggpo {
            self.arm(src, dst, now_ms);
        }
        let link = self.link(src, dst);
        let n = link.datagrams;
        link.datagrams += 1;
        let armed_at = link.armed_at_ms;
        self.decide(Self::link_id(src, dst), n, armed_at, dst, class, now_ms)
    }

    /// One round-trip probe from src to dst at now_ms (the bridges' I3 kind 4, not in the
    /// golden): decided as a GGPO datagram on that link would be (its rule, its arming), but
    /// from its own per-link counter with the link id L + 128, so a probe changes none of
    /// the datagrams' or the streams' draws. It does not arm the link.
    pub fn probe(&mut self, src: u8, dst: u8, now_ms: u64) -> Decision {
        let link = self.link(src, dst);
        let n = link.probes;
        link.probes += 1;
        let armed_at = link.armed_at_ms;
        let l = Self::link_id(src, dst) + PROBE_LINK_OFFSET;
        self.decide(l, n, armed_at, dst, DatagramClass::Ggpo, now_ms)
    }

    /// I7's per-packet decision for packet n on link id l.
    fn decide(
        &self,
        l: u64,
        n: u64,
        armed_at: Option<u64>,
        dst: u8,
        class: DatagramClass,
        now_ms: u64,
    ) -> Decision {
        let Some(rule) = self.config.select(dst, class.into()) else {
            return Decision {
                drop: false,
                due_ms: now_ms,
            };
        };
        let r = splitmix64(self.seed ^ (l << 32) ^ n);
        let drop = armed_at.is_some_and(|armed_at| {
            let every_nth =
                rule.drop_every != 0 && (n + 7 * l).is_multiple_of(u64::from(rule.drop_every));
            let in_outage = rule.outages.iter().any(|o| {
                let start = armed_at + o.at_ms;
                now_ms >= start && now_ms < start + o.len_ms
            });
            every_nth || unit(r) < rule.loss() || in_outage
        });
        Decision {
            drop,
            due_ms: now_ms + u64::from(rule.delay_ms) + jitter_draw(r, rule.jitter_ms),
        }
    }

    /// One chunk of a reliable stream from src to dst at now_ms: never dropped,
    /// released in order.
    pub fn stream_chunk(&mut self, src: u8, dst: u8, now_ms: u64, clock: &mut StreamClock) -> u64 {
        let l = Self::link_id(src, dst) + STREAM_LINK_OFFSET;
        let seed = self.seed;
        let link = self.link(src, dst);
        let m = link.chunks;
        link.chunks += 1;
        let due = match self.config.select(dst, ClassFilter::Tcp) {
            Some(rule) => {
                now_ms
                    + u64::from(rule.delay_ms)
                    + jitter_draw(splitmix64(seed ^ (l << 32) ^ m), rule.jitter_ms)
            }
            None => now_ms,
        };
        clock.prev_due_ms = clock.prev_due_ms.max(due);
        clock.prev_due_ms
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn cfg(text: &str) -> Config {
        Config::parse(text).unwrap_or_else(|e| panic!("'{text}' refused: {e}"))
    }

    /// A JSON value, as much of JSON as the golden file uses (std only: no serde).
    #[derive(Debug, PartialEq)]
    enum Json {
        Null,
        Bool(bool),
        Num(u64),
        Str(String),
        Arr(Vec<Json>),
        Obj(Vec<(String, Json)>),
    }

    impl Json {
        fn get(&self, key: &str) -> &Json {
            match self {
                Json::Obj(fields) => fields
                    .iter()
                    .find(|(k, _)| k == key)
                    .map(|(_, v)| v)
                    .unwrap_or_else(|| panic!("golden: no '{key}'")),
                _ => panic!("golden: '{key}' looked up on a non-object"),
            }
        }
        fn arr(&self) -> &[Json] {
            match self {
                Json::Arr(items) => items,
                _ => panic!("golden: not an array: {self:?}"),
            }
        }
        fn str(&self) -> &str {
            match self {
                Json::Str(s) => s,
                _ => panic!("golden: not a string: {self:?}"),
            }
        }
        fn num(&self) -> u64 {
            match self {
                Json::Num(n) => *n,
                _ => panic!("golden: not a number: {self:?}"),
            }
        }
        fn bool(&self) -> bool {
            match self {
                Json::Bool(b) => *b,
                _ => panic!("golden: not a bool: {self:?}"),
            }
        }
    }

    struct Reader<'a> {
        bytes: &'a [u8],
        at: usize,
    }

    impl Reader<'_> {
        fn skip_space(&mut self) {
            while self.at < self.bytes.len() && self.bytes[self.at].is_ascii_whitespace() {
                self.at += 1;
            }
        }
        fn eat(&mut self, b: u8) {
            self.skip_space();
            assert_eq!(
                self.bytes.get(self.at),
                Some(&b),
                "golden: expected '{}' at {}",
                b as char,
                self.at
            );
            self.at += 1;
        }
        fn peek(&mut self) -> u8 {
            self.skip_space();
            self.bytes[self.at]
        }
        fn literal(&mut self, word: &str, value: Json) -> Json {
            assert!(
                self.bytes[self.at..].starts_with(word.as_bytes()),
                "golden: bad literal at {}",
                self.at
            );
            self.at += word.len();
            value
        }
        fn string(&mut self) -> String {
            self.eat(b'"');
            let mut out = String::new();
            loop {
                let c = self.bytes[self.at];
                self.at += 1;
                match c {
                    b'"' => return out,
                    b'\\' => {
                        let e = self.bytes[self.at];
                        self.at += 1;
                        match e {
                            b'"' | b'\\' | b'/' => out.push(e as char),
                            b'n' => out.push('\n'),
                            b't' => out.push('\t'),
                            b'r' => out.push('\r'),
                            b'u' => {
                                let hex =
                                    std::str::from_utf8(&self.bytes[self.at..self.at + 4]).unwrap();
                                self.at += 4;
                                out.push(
                                    char::from_u32(u32::from_str_radix(hex, 16).unwrap()).unwrap(),
                                );
                            }
                            _ => panic!("golden: escape \\{} unsupported", e as char),
                        }
                    }
                    _ => {
                        // Copy a whole UTF-8 sequence; the golden file is ASCII, but stay correct.
                        let start = self.at - 1;
                        while self.at < self.bytes.len() && (self.bytes[self.at] & 0xC0) == 0x80 {
                            self.at += 1;
                        }
                        out.push_str(std::str::from_utf8(&self.bytes[start..self.at]).unwrap());
                    }
                }
            }
        }
        fn value(&mut self) -> Json {
            match self.peek() {
                b'{' => {
                    self.eat(b'{');
                    let mut fields = Vec::new();
                    if self.peek() != b'}' {
                        loop {
                            let key = self.string();
                            self.eat(b':');
                            fields.push((key, self.value()));
                            if self.peek() != b',' {
                                break;
                            }
                            self.eat(b',');
                        }
                    }
                    self.eat(b'}');
                    Json::Obj(fields)
                }
                b'[' => {
                    self.eat(b'[');
                    let mut items = Vec::new();
                    if self.peek() != b']' {
                        loop {
                            items.push(self.value());
                            if self.peek() != b',' {
                                break;
                            }
                            self.eat(b',');
                        }
                    }
                    self.eat(b']');
                    Json::Arr(items)
                }
                b'"' => Json::Str(self.string()),
                b't' => self.literal("true", Json::Bool(true)),
                b'f' => self.literal("false", Json::Bool(false)),
                b'n' => self.literal("null", Json::Null),
                _ => {
                    // Only unsigned integers: every number in the golden file is one (seeds are u64).
                    let start = self.at;
                    while self.at < self.bytes.len() && self.bytes[self.at].is_ascii_digit() {
                        self.at += 1;
                    }
                    let text = std::str::from_utf8(&self.bytes[start..self.at]).unwrap();
                    Json::Num(
                        text.parse()
                            .unwrap_or_else(|_| panic!("golden: bad number at {start}")),
                    )
                }
            }
        }
    }

    fn golden_path() -> std::path::PathBuf {
        if let Ok(p) = std::env::var("SFXT_IMPAIR_GOLDEN") {
            return p.into();
        }
        // Under cargo the crate dir is known at compile time; under a bare rustc the
        // script sets the variable above (or runs from rust/sfxt-bridge).
        let crate_dir = option_env!("CARGO_MANIFEST_DIR").unwrap_or(".");
        std::path::Path::new(crate_dir).join("../../tests/data/impair-golden.json")
    }

    fn golden() -> Json {
        let path = golden_path();
        let text = std::fs::read(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
        let mut reader = Reader {
            bytes: &text,
            at: 0,
        };
        let value = reader.value();
        reader.skip_space();
        assert_eq!(reader.at, text.len(), "golden: trailing bytes");
        value
    }

    fn class_by_name(s: &str) -> DatagramClass {
        match s {
            "vdp" => DatagramClass::Vdp,
            "udp" => DatagramClass::Udp,
            "ggpo" => DatagramClass::Ggpo,
            _ => panic!("golden: datagram class '{s}'"),
        }
    }

    fn seat(v: &Json) -> u8 {
        u8::try_from(v.num()).expect("golden: seat")
    }

    #[test]
    fn golden_parse_matches() {
        let g = golden();
        for case in g.get("parse").arr() {
            let text = case.get("cfg").str();
            assert_eq!(
                cfg(text).to_string(),
                case.get("canonical").str(),
                "canonical form of '{text}'"
            );
        }
        for text in g.get("reject").arr() {
            let text = text.str();
            assert!(Config::parse(text).is_err(), "'{text}' was accepted");
        }
    }

    #[test]
    fn golden_decisions_match() {
        let g = golden();
        let columns: Vec<&str> = g.get("columns").arr().iter().map(Json::str).collect();
        assert_eq!(
            columns,
            ["op", "src", "dst", "class", "now_ms", "drop", "due_ms"]
        );
        let configs = g.get("configs").arr();
        assert_eq!(configs.len(), 3);
        for config in configs {
            let name = config.get("name").str();
            let arming = match config.get("arming").str() {
                "manual" => Arming::Manual,
                "first_ggpo" => Arming::FirstGgpo,
                other => panic!("golden: arming '{other}'"),
            };
            let mut imp = Impairer::new(
                cfg(config.get("cfg").str()),
                config.get("seed").num(),
                arming,
            );
            let mut clocks = [[StreamClock::default(); MAX_SEATS as usize]; MAX_SEATS as usize];
            let mut decisions = 0;
            for (i, row) in config.get("events").arr().iter().enumerate() {
                let row = row.arr();
                let (src, dst, now) = (seat(&row[1]), seat(&row[2]), row[4].num());
                let (drop, due) = (row[5].bool(), row[6].num());
                let got = match row[0].str() {
                    "arm" => {
                        imp.arm(src, dst, now);
                        continue;
                    }
                    "datagram" => imp.datagram(src, dst, class_by_name(row[3].str()), now),
                    "stream" => Decision {
                        drop: false,
                        due_ms: imp.stream_chunk(
                            src,
                            dst,
                            now,
                            &mut clocks[src as usize][dst as usize],
                        ),
                    },
                    op => panic!("golden: op '{op}'"),
                };
                decisions += 1;
                assert_eq!(got, Decision { drop, due_ms: due }, "{name} event {i}");
            }
            assert_eq!(decisions, 1000, "{name}: decisions in the golden file");
        }
    }

    #[test]
    fn parser_values() {
        let c = cfg(" 1 : delay = 40 , jitter=8,loss=2 ; *:class=ggpo,delay=20");
        assert_eq!(c.rules.len(), 2);
        assert_eq!(c.rules[0].target, Some(1));
        assert_eq!((c.rules[0].delay_ms, c.rules[0].jitter_ms), (40, 8));
        assert_eq!(c.rules[0].loss_millionths, 20_000);
        assert_eq!(c.rules[0].loss(), 0.02); // percent on the CLI, probability inside (D8)
        assert_eq!(c.rules[1].target, None);
        assert_eq!(c.rules[1].classes, ClassFilter::Ggpo);
        assert_eq!(cfg("*:loss=0.0001").rules[0].loss_millionths, 1);
        let canonical = c.to_string();
        assert_eq!(cfg(&canonical).to_string(), canonical);
        for bad in [
            "*:delay=1,delay=2",
            "7:delay=1",
            "*:loss=101",
            "*:outage=1+0",
            "*:nope=1",
            "*:delay=1;",
        ] {
            assert!(Config::parse(bad).is_err(), "'{bad}' was accepted");
        }
    }

    #[test]
    fn rule_choice() {
        let c = cfg("*:delay=1;*:class=ggpo,delay=2;3:delay=3;3:class=ggpo,delay=4;*:delay=5");
        let delay = |dst, class| c.select(dst, class).map(|r| r.delay_ms);
        assert_eq!(delay(3, ClassFilter::Ggpo), Some(4));
        assert_eq!(delay(3, ClassFilter::Vdp), Some(3));
        assert_eq!(delay(1, ClassFilter::Ggpo), Some(2));
        assert_eq!(delay(1, ClassFilter::Udp), Some(5));
        assert!(cfg("2:delay=9").select(1, ClassFilter::Vdp).is_none());
    }

    #[test]
    fn zero_config_passes_through() {
        let mut imp = Impairer::new(cfg(""), 42, Arming::Manual);
        let mut clock = StreamClock::default();
        imp.arm(0, 1, 0);
        let classes = [DatagramClass::Vdp, DatagramClass::Udp, DatagramClass::Ggpo];
        for i in 0..1000u64 {
            let d = imp.datagram(0, 1, classes[(i % 3) as usize], i);
            assert_eq!(
                d,
                Decision {
                    drop: false,
                    due_ms: i
                }
            );
            assert_eq!(imp.stream_chunk(0, 1, i, &mut clock), i);
        }
        let mut other = Impairer::new(cfg("2:delay=50,loss=100"), 42, Arming::Manual);
        other.arm(0, 1, 0);
        assert_eq!(
            other.datagram(0, 1, DatagramClass::Ggpo, 7),
            Decision {
                drop: false,
                due_ms: 7
            }
        );
    }

    #[test]
    fn loss_within_half_a_percent_over_100k() {
        for text in ["*:loss=1", "*:loss=3", "*:loss=12.5"] {
            let mut imp = Impairer::new(cfg(text), 1234, Arming::Manual);
            imp.arm(1, 2, 0);
            let packets = 100_000u64;
            let dropped = (0..packets)
                .filter(|&i| imp.datagram(1, 2, DatagramClass::Ggpo, i).drop)
                .count();
            let rate = dropped as f64 / packets as f64;
            let want = imp.config().rules[0].loss();
            assert!((rate - want).abs() <= 0.005, "{text}: rate {rate}");
        }
        let mut all = Impairer::new(cfg("*:loss=100"), 9, Arming::Manual);
        all.arm(0, 1, 0);
        assert!((0..1000).all(|i| all.datagram(0, 1, DatagramClass::Vdp, i).drop));
    }

    #[test]
    fn jitter_stays_in_range_and_reorders() {
        let mut imp = Impairer::new(cfg("*:delay=50,jitter=10"), 5, Arming::Manual);
        let (mut reordered, mut saw_min, mut saw_max, mut last) = (false, false, false, 0);
        for now in 0..2000u64 {
            let due = imp.datagram(2, 0, DatagramClass::Ggpo, now).due_ms;
            assert!((now + 50..=now + 60).contains(&due));
            saw_min |= due == now + 50;
            saw_max |= due == now + 60;
            reordered |= due < last;
            last = due;
        }
        assert!(saw_min && saw_max && reordered);
    }

    #[test]
    fn arming_gates_drops_only() {
        let mut manual = Impairer::new(cfg("*:delay=30,loss=100"), 3, Arming::Manual);
        assert_eq!(
            manual.datagram(0, 1, DatagramClass::Ggpo, 10),
            Decision {
                drop: false,
                due_ms: 40
            }
        );
        manual.arm(0, 1, 20);
        assert!(manual.datagram(0, 1, DatagramClass::Ggpo, 20).drop);
        assert!(!manual.armed(1, 0));

        let mut first = Impairer::new(cfg("*:loss=100"), 3, Arming::FirstGgpo);
        assert!(!first.datagram(0, 1, DatagramClass::Vdp, 0).drop);
        assert!(first.datagram(0, 1, DatagramClass::Ggpo, 1).drop);
        assert!(first.datagram(0, 1, DatagramClass::Vdp, 2).drop);
        assert!(!first.datagram(1, 0, DatagramClass::Vdp, 3).drop);
    }

    #[test]
    fn outage_drops_its_window() {
        let mut imp = Impairer::new(cfg("*:outage=100+50"), 11, Arming::Manual);
        imp.arm(0, 2, 1000);
        imp.arm(0, 2, 5000); // keeps the first time
        for now in 1000..1300u64 {
            let in_window = (1100..1150).contains(&now);
            assert_eq!(
                imp.datagram(0, 2, DatagramClass::Udp, now).drop,
                in_window,
                "at {now}"
            );
        }
    }

    #[test]
    fn drop_every_counts_per_link() {
        let mut imp = Impairer::new(cfg("*:drop_every=5"), 0, Arming::Manual);
        imp.arm(1, 3, 0);
        let l = Impairer::link_id(1, 3);
        for n in 0..100u64 {
            assert_eq!(
                imp.datagram(1, 3, DatagramClass::Vdp, n).drop,
                (n + 7 * l).is_multiple_of(5)
            );
        }
    }

    #[test]
    fn streams_keep_order_and_never_drop() {
        let text = "*:class=tcp,delay=40,jitter=30,loss=100,drop_every=1,outage=0+100000";
        let mut imp = Impairer::new(cfg(text), 8, Arming::Manual);
        imp.arm(0, 1, 0);
        let mut clock = StreamClock::default();
        let (mut last, mut held) = (0, false);
        for now in (0..3000u64).step_by(5) {
            let due = imp.stream_chunk(0, 1, now, &mut clock);
            assert!((now + 40..=now + 70).contains(&due));
            assert!(due >= last);
            held |= due == last;
            last = due;
        }
        assert!(held);
    }

    #[test]
    fn probes_take_the_ggpo_rule_and_leave_the_datagram_draws_alone() {
        let text = "*:delay=5;1:class=ggpo,delay=70,jitter=10,loss=50";
        let mut plain = Impairer::new(cfg(text), 21, Arming::FirstGgpo);
        let mut probed = Impairer::new(cfg(text), 21, Arming::FirstGgpo);
        let (mut early_drops, mut armed_drops) = (0, 0);
        for now in 0..2000u64 {
            // Probes do not arm, so loss waits for the first GGPO datagram (at 1000).
            let p = probed.probe(0, 1, now);
            assert!((now + 70..=now + 80).contains(&p.due_ms), "the GGPO rule");
            if now < 1000 {
                early_drops += u32::from(p.drop);
                assert!(!probed.armed(0, 1));
            } else {
                armed_drops += u32::from(p.drop);
            }
            let class = if now >= 1000 {
                DatagramClass::Ggpo
            } else {
                DatagramClass::Vdp
            };
            assert_eq!(
                probed.datagram(0, 1, class, now),
                plain.datagram(0, 1, class, now),
                "datagram {now}"
            );
        }
        assert_eq!(early_drops, 0);
        assert!(
            (400..600).contains(&armed_drops),
            "loss 50 %: {armed_drops}"
        );
        // A seat with no GGPO-class rule: the `*` rule.
        assert_eq!(probed.probe(0, 2, 3).due_ms, 8);
    }

    #[test]
    #[should_panic(expected = "out of range")]
    fn seat_out_of_range_panics() {
        Impairer::new(Config::default(), 0, Arming::Manual).datagram(0, 6, DatagramClass::Vdp, 0);
    }
}
