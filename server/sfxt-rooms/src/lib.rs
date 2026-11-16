//! Public room list for SFxT Ember Netplay.
//!
//! A host that opens its room to the public announces it here and refreshes
//! the announcement while the room is open; anyone can list the open rooms.
//! Rooms live in memory only and lapse 90 seconds after their last refresh.
//!
//! - `POST /sfxt/v1/rooms` with `{"code","name","players","capacity",
//!   "version","token"}` creates or refreshes a room, 204. The first announce
//!   of a code binds its token; a refresh with another token gets 403.
//! - `DELETE /sfxt/v1/rooms/{code}` with `X-Room-Token` removes it, 204.
//! - `GET /sfxt/v1/rooms` returns `{"rooms":[{"code","name","players",
//!   "capacity","version","age"}]}`, newest first, `age` in seconds since
//!   the room was first announced.
//! - `GET /sfxt/health` returns `ok`.
//!
//! The token is never logged or returned.
use std::{
    collections::HashMap,
    hash::{BuildHasher, RandomState},
    net::{IpAddr, Ipv4Addr, SocketAddr},
    sync::{Arc, Mutex, MutexGuard},
    time::{SystemTime, UNIX_EPOCH},
};

use axum::{
    Router,
    body::Bytes,
    extract::{ConnectInfo, DefaultBodyLimit, FromRequestParts, Path, State},
    http::{HeaderMap, HeaderValue, StatusCode, header, request::Parts},
    response::{IntoResponse, Response},
    routing::{delete, get},
};
use serde::{Deserialize, Serialize};
use subtle::ConstantTimeEq;

/// Crockford base32 without I, L, O and U, so codes read aloud cleanly.
pub const CODE_ALPHABET: &[u8] = b"0123456789ABCDEFGHJKMNPQRSTVWXYZ";
pub const CODE_LEN: usize = 12;
pub const TOKEN_LEN: usize = 32;
/// The most seats a room may announce: the native room's six (BUILD_PLAN D9). The deployed service took 2..=4
/// until this change, so the bridge announces `LISTED_CAPACITY` (4) until it is redeployed.
pub const MAX_CAPACITY: u8 = 6;
pub const MAX_NAME_BYTES: usize = 32;
pub const MAX_VERSION_BYTES: usize = 40;
pub const MAX_BODY_BYTES: usize = 1024;
/// A room lapses this long after its last announce.
pub const ROOM_TTL_SECS: u64 = 90;

#[derive(Clone, Copy, Debug)]
pub struct Limits {
    /// Open rooms across every client.
    pub max_rooms: usize,
    /// Open rooms first announced from one network address (an IPv4 address
    /// or an IPv6 /64). Refreshing an existing room does not count.
    pub max_rooms_per_address: usize,
}

impl Default for Limits {
    fn default() -> Self {
        Self {
            max_rooms: 200,
            max_rooms_per_address: 4,
        }
    }
}

/// Seconds on a clock the list trusts. Production uses Unix time; tests
/// move a counter.
pub type Clock = Arc<dyn Fn() -> u64 + Send + Sync>;

pub fn system_clock() -> Clock {
    Arc::new(|| {
        SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map_or(0, |elapsed| elapsed.as_secs())
    })
}

struct Room {
    name: String,
    players: u8,
    capacity: u8,
    version: String,
    token: [u8; TOKEN_LEN],
    created: u64,
    refreshed: u64,
    owner: u64,
}

#[derive(Default)]
struct Inner {
    rooms: HashMap<String, Room>,
    owners: HashMap<u64, usize>,
}

impl Inner {
    /// Drops lapsed rooms. Every request sweeps first, so nothing else needs
    /// to check expiry.
    // ponytail: a full scan per request, fine at max_rooms = 200.
    fn sweep(&mut self, now: u64) {
        let owners = &mut self.owners;
        self.rooms.retain(|_, room| {
            let live = room.refreshed + ROOM_TTL_SECS > now;
            if !live && let Some(count) = owners.get_mut(&room.owner) {
                *count = count.saturating_sub(1);
            }
            live
        });
        owners.retain(|_, count| *count > 0);
    }

    fn remove(&mut self, code: &str) {
        if let Some(room) = self.rooms.remove(code)
            && let Some(count) = self.owners.get_mut(&room.owner)
        {
            *count = count.saturating_sub(1);
        }
    }
}

#[derive(Clone)]
pub struct AppState {
    inner: Arc<Mutex<Inner>>,
    limits: Limits,
    clock: Clock,
    /// Keys the address hash so the list never holds a client address.
    address_key: RandomState,
}

impl AppState {
    pub fn new(limits: Limits, clock: Clock) -> Self {
        Self {
            inner: Arc::default(),
            limits,
            clock,
            address_key: RandomState::new(),
        }
    }

    /// Takes the lock and drops lapsed rooms; returns the time it swept at.
    fn lock(&self) -> (MutexGuard<'_, Inner>, u64) {
        let now = (self.clock)();
        let mut inner = self
            .inner
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner());
        inner.sweep(now);
        (inner, now)
    }

    /// Open rooms, for tests.
    pub fn len(&self) -> usize {
        self.lock().0.rooms.len()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    fn address_hash(&self, address: IpAddr) -> u64 {
        // One IPv6 subscriber usually holds a whole /64.
        match address {
            IpAddr::V4(v4) => self.address_key.hash_one(v4.octets()),
            IpAddr::V6(v6) => match v6.to_ipv4_mapped() {
                Some(v4) => self.address_key.hash_one(v4.octets()),
                None => self.address_key.hash_one(&v6.octets()[..8]),
            },
        }
    }
}

/// Serves `state` on `listener` until `shutdown` completes.
pub async fn serve_until(
    listener: tokio::net::TcpListener,
    state: AppState,
    shutdown: impl std::future::Future<Output = ()> + Send + 'static,
) -> std::io::Result<()> {
    axum::serve(
        listener,
        router(state).into_make_service_with_connect_info::<SocketAddr>(),
    )
    .with_graceful_shutdown(shutdown)
    .await
}

pub fn router(state: AppState) -> Router {
    Router::new()
        .route("/sfxt/v1/rooms", get(list).post(announce))
        .route("/sfxt/v1/rooms/{code}", delete(close))
        .route("/sfxt/health", get(health))
        .layer(DefaultBodyLimit::max(MAX_BODY_BYTES))
        .with_state(state)
}

/// The client's network address. The service listens on loopback behind
/// nginx, which sets `X-Real-IP`; only a local process could forge it.
struct Client(u64);

impl FromRequestParts<AppState> for Client {
    type Rejection = std::convert::Infallible;

    async fn from_request_parts(
        parts: &mut Parts,
        state: &AppState,
    ) -> Result<Self, Self::Rejection> {
        let forwarded = parts
            .headers
            .get("x-real-ip")
            .and_then(|value| value.to_str().ok())
            .and_then(|value| value.trim().parse::<IpAddr>().ok());
        let peer = parts
            .extensions
            .get::<ConnectInfo<SocketAddr>>()
            .map(|info| info.0.ip());
        let address = forwarded
            .or(peer)
            .unwrap_or(IpAddr::V4(Ipv4Addr::UNSPECIFIED));
        Ok(Self(state.address_hash(address)))
    }
}

#[derive(Deserialize)]
struct Announce {
    code: String,
    name: String,
    players: u8,
    capacity: u8,
    version: String,
    token: String,
}

#[derive(Serialize)]
struct Listing<'a> {
    rooms: Vec<Listed<'a>>,
}

#[derive(Serialize)]
struct Listed<'a> {
    code: &'a str,
    name: &'a str,
    players: u8,
    capacity: u8,
    version: &'a str,
    age: u64,
}

fn valid_code(code: &str) -> bool {
    code.len() == CODE_LEN && code.bytes().all(|byte| CODE_ALPHABET.contains(&byte))
}

/// Trims the name and parses the token, or `None` when any field is out of
/// bounds.
fn validate(announce: &mut Announce) -> Option<[u8; TOKEN_LEN]> {
    announce.name = announce.name.trim().to_owned();
    let token: [u8; TOKEN_LEN] = announce.token.as_bytes().try_into().ok()?;
    let ok = valid_code(&announce.code)
        && (1..=MAX_NAME_BYTES).contains(&announce.name.len())
        && !announce.name.chars().any(char::is_control)
        && (2..=MAX_CAPACITY).contains(&announce.capacity)
        && announce.players <= announce.capacity
        && announce.version.len() <= MAX_VERSION_BYTES
        && announce
            .version
            .bytes()
            .all(|byte| (0x20..0x7f).contains(&byte))
        && token
            .iter()
            .all(|byte| matches!(byte, b'0'..=b'9' | b'a'..=b'f'));
    ok.then_some(token)
}

fn status(code: StatusCode) -> Response {
    let mut response = code.into_response();
    response
        .headers_mut()
        .insert(header::CACHE_CONTROL, HeaderValue::from_static("no-store"));
    response
}

async fn health() -> Response {
    let mut response = "ok".into_response();
    response
        .headers_mut()
        .insert(header::CACHE_CONTROL, HeaderValue::from_static("no-store"));
    response
}

async fn list(State(state): State<AppState>) -> Response {
    let (inner, now) = state.lock();
    let mut rooms: Vec<_> = inner.rooms.iter().collect();
    rooms.sort_by(|(a_code, a), (b_code, b)| b.created.cmp(&a.created).then(a_code.cmp(b_code)));
    let listing = Listing {
        rooms: rooms
            .into_iter()
            .map(|(code, room)| Listed {
                code,
                name: &room.name,
                players: room.players,
                capacity: room.capacity,
                version: &room.version,
                age: now.saturating_sub(room.created),
            })
            .collect(),
    };
    let Ok(body) = serde_json::to_vec(&listing) else {
        return status(StatusCode::INTERNAL_SERVER_ERROR);
    };
    drop(inner);
    let mut response = body.into_response();
    let headers = response.headers_mut();
    headers.insert(header::CACHE_CONTROL, HeaderValue::from_static("no-store"));
    headers.insert(
        header::CONTENT_TYPE,
        HeaderValue::from_static("application/json"),
    );
    response
}

async fn announce(State(state): State<AppState>, Client(client): Client, body: Bytes) -> Response {
    let Ok(mut announce) = serde_json::from_slice::<Announce>(&body) else {
        return status(StatusCode::BAD_REQUEST);
    };
    let Some(token) = validate(&mut announce) else {
        return status(StatusCode::BAD_REQUEST);
    };
    let limits = state.limits;
    let (mut inner, now) = state.lock();
    if let Some(room) = inner.rooms.get_mut(&announce.code) {
        if !bool::from(room.token.ct_eq(&token)) {
            return status(StatusCode::FORBIDDEN);
        }
        room.name = announce.name;
        room.players = announce.players;
        room.capacity = announce.capacity;
        room.version = announce.version;
        room.refreshed = now;
        return status(StatusCode::NO_CONTENT);
    }
    if inner.rooms.len() >= limits.max_rooms {
        return status(StatusCode::SERVICE_UNAVAILABLE);
    }
    if inner.owners.get(&client).copied().unwrap_or(0) >= limits.max_rooms_per_address {
        return status(StatusCode::TOO_MANY_REQUESTS);
    }
    *inner.owners.entry(client).or_default() += 1;
    inner.rooms.insert(
        announce.code,
        Room {
            name: announce.name,
            players: announce.players,
            capacity: announce.capacity,
            version: announce.version,
            token,
            created: now,
            refreshed: now,
            owner: client,
        },
    );
    status(StatusCode::NO_CONTENT)
}

async fn close(
    State(state): State<AppState>,
    Path(code): Path<String>,
    headers: HeaderMap,
) -> Response {
    if !valid_code(&code) {
        return status(StatusCode::BAD_REQUEST);
    }
    let token = headers
        .get("x-room-token")
        .map_or(&[][..], HeaderValue::as_bytes);
    let (mut inner, _) = state.lock();
    let Some(room) = inner.rooms.get(&code) else {
        return status(StatusCode::NOT_FOUND);
    };
    // Slices of different lengths compare unequal.
    if !bool::from(room.token[..].ct_eq(token)) {
        return status(StatusCode::FORBIDDEN);
    }
    inner.remove(&code);
    status(StatusCode::NO_CONTENT)
}

#[cfg(test)]
mod tests {
    use std::sync::atomic::{AtomicU64, Ordering};

    use axum::{
        body::Body,
        http::{Method, Request},
    };
    use serde_json::{Value, json};
    use tower::ServiceExt;

    use super::*;

    const TOKEN: &str = "0123456789abcdef0123456789abcdef";
    const OTHER: &str = "fedcba9876543210fedcba9876543210";

    struct Harness {
        state: AppState,
        time: Arc<AtomicU64>,
    }

    impl Harness {
        fn new(limits: Limits) -> Self {
            let time = Arc::new(AtomicU64::new(1_000_000));
            let clock_time = time.clone();
            let state = AppState::new(limits, Arc::new(move || clock_time.load(Ordering::SeqCst)));
            Self { state, time }
        }

        fn advance(&self, seconds: u64) {
            self.time.fetch_add(seconds, Ordering::SeqCst);
        }

        async fn send(&self, request: Request<Body>) -> (StatusCode, Vec<u8>) {
            let response = router(self.state.clone()).oneshot(request).await.unwrap();
            let code = response.status();
            // axum's own 413 carries no headers of ours.
            if code != StatusCode::PAYLOAD_TOO_LARGE {
                assert_eq!(response.headers()[header::CACHE_CONTROL], "no-store");
            }
            let bytes = axum::body::to_bytes(response.into_body(), usize::MAX)
                .await
                .unwrap();
            (code, bytes.to_vec())
        }

        async fn post_raw(&self, body: impl Into<Body>, address: &str) -> StatusCode {
            let request = Request::builder()
                .method(Method::POST)
                .uri("/sfxt/v1/rooms")
                .header("x-real-ip", address)
                .header(header::CONTENT_TYPE, "application/json")
                .body(body.into())
                .unwrap();
            self.send(request).await.0
        }

        async fn post(&self, body: Value, address: &str) -> StatusCode {
            self.post_raw(body.to_string(), address).await
        }

        async fn delete(&self, code: &str, token: Option<&str>) -> StatusCode {
            let mut request = Request::builder()
                .method(Method::DELETE)
                .uri(format!("/sfxt/v1/rooms/{code}"));
            if let Some(token) = token {
                request = request.header("x-room-token", token);
            }
            self.send(request.body(Body::empty()).unwrap()).await.0
        }

        async fn list(&self) -> Vec<Value> {
            let request = Request::builder()
                .uri("/sfxt/v1/rooms")
                .body(Body::empty())
                .unwrap();
            let (code, bytes) = self.send(request).await;
            assert_eq!(code, StatusCode::OK);
            let value: Value = serde_json::from_slice(&bytes).unwrap();
            value["rooms"].as_array().unwrap().clone()
        }
    }

    fn code(seed: usize) -> String {
        format!("RM{seed:010}")
    }

    fn room(code: &str, name: &str, players: u8, token: &str) -> Value {
        json!({
            "code": code,
            "name": name,
            "players": players,
            "capacity": 2,
            "version": "0.1.0",
            "token": token,
        })
    }

    #[tokio::test]
    async fn rooms_are_listed_newest_first_until_they_lapse() {
        let harness = Harness::new(Limits::default());
        let address = "203.0.113.5";
        assert_eq!(
            harness
                .post(room(&code(1), "  Alpha  ", 1, TOKEN), address)
                .await,
            StatusCode::NO_CONTENT
        );
        harness.advance(10);
        assert_eq!(
            harness
                .post(room(&code(2), "Beta", 1, OTHER), address)
                .await,
            StatusCode::NO_CONTENT
        );
        let rooms = harness.list().await;
        assert_eq!(rooms.len(), 2);
        assert_eq!(
            rooms[0],
            json!({"code": code(2), "name": "Beta", "players": 1, "capacity": 2, "version": "0.1.0", "age": 0})
        );
        assert_eq!(rooms[1]["name"], "Alpha");
        assert_eq!(rooms[1]["age"], 10);
        assert!(rooms.iter().all(|room| room.get("token").is_none()));
        // A refresh keeps the room alive and its age, and updates the rest;
        // Beta, never refreshed, lapses.
        harness.advance(ROOM_TTL_SECS - 11);
        assert_eq!(
            harness
                .post(room(&code(1), "Alpha", 2, TOKEN), "198.51.100.9")
                .await,
            StatusCode::NO_CONTENT
        );
        harness.advance(11);
        let rooms = harness.list().await;
        assert_eq!(rooms.len(), 1);
        assert_eq!(rooms[0]["players"], 2);
        assert_eq!(rooms[0]["age"], ROOM_TTL_SECS + 10);
        harness.advance(ROOM_TTL_SECS);
        assert!(harness.list().await.is_empty());
        assert!(harness.state.is_empty());
    }

    #[tokio::test]
    async fn only_the_first_token_may_refresh_or_close_a_room() {
        let harness = Harness::new(Limits::default());
        let address = "203.0.113.5";
        harness
            .post(room(&code(1), "Alpha", 1, TOKEN), address)
            .await;
        assert_eq!(
            harness
                .post(room(&code(1), "Mine now", 1, OTHER), address)
                .await,
            StatusCode::FORBIDDEN
        );
        assert_eq!(harness.list().await[0]["name"], "Alpha");
        assert_eq!(
            harness.delete(&code(1), Some(OTHER)).await,
            StatusCode::FORBIDDEN
        );
        assert_eq!(harness.delete(&code(1), None).await, StatusCode::FORBIDDEN);
        assert_eq!(
            harness.delete(&code(1), Some("short")).await,
            StatusCode::FORBIDDEN
        );
        assert_eq!(
            harness.delete(&code(1), Some(TOKEN)).await,
            StatusCode::NO_CONTENT
        );
        assert_eq!(
            harness.delete(&code(1), Some(TOKEN)).await,
            StatusCode::NOT_FOUND
        );
        assert_eq!(
            harness.delete("rm0000000001", Some(TOKEN)).await,
            StatusCode::BAD_REQUEST
        );
        assert!(harness.list().await.is_empty());
        // Once a room has lapsed its code is free for another token.
        harness
            .post(room(&code(2), "Beta", 1, TOKEN), address)
            .await;
        harness.advance(ROOM_TTL_SECS);
        assert_eq!(
            harness
                .post(room(&code(2), "Gamma", 1, OTHER), address)
                .await,
            StatusCode::NO_CONTENT
        );
    }

    #[tokio::test]
    async fn malformed_announces_are_refused() {
        let harness = Harness::new(Limits::default());
        let address = "203.0.113.5";
        let good = room(&code(1), "Alpha", 1, TOKEN);
        let mut bad = Vec::new();
        for (field, value) in [
            ("code", json!("RM000000001")),
            ("code", json!("RM00000000011")),
            ("code", json!("RM000000000I")),
            ("code", json!("rm0000000001")),
            ("name", json!("")),
            ("name", json!("   ")),
            ("name", json!("a".repeat(MAX_NAME_BYTES + 1))),
            ("name", json!("two\nlines")),
            ("name", json!("tab\there")),
            ("name", json!("bell\u{7}")),
            ("players", json!(3)),
            ("players", json!(-1)),
            ("capacity", json!(1)),
            ("capacity", json!(MAX_CAPACITY + 1)),
            ("capacity", json!(300)),
            ("version", json!("v".repeat(MAX_VERSION_BYTES + 1))),
            ("version", json!("caf\u{e9}")),
            ("version", json!("line\n")),
            ("token", json!(&TOKEN[1..])),
            ("token", json!(TOKEN.to_uppercase())),
            ("token", json!(format!("{}g", &TOKEN[1..]))),
            ("token", json!(1)),
        ] {
            let mut body = good.clone();
            body[field] = value;
            bad.push(body);
        }
        let mut missing = good.clone();
        missing.as_object_mut().unwrap().remove("version");
        bad.push(missing);
        for body in bad {
            assert_eq!(
                harness.post(body.clone(), address).await,
                StatusCode::BAD_REQUEST,
                "{body}"
            );
        }
        assert_eq!(
            harness.post_raw("not json", address).await,
            StatusCode::BAD_REQUEST
        );
        assert_eq!(
            harness
                .post_raw(vec![b' '; MAX_BODY_BYTES + 1], address)
                .await,
            StatusCode::PAYLOAD_TOO_LARGE
        );
        assert!(harness.state.is_empty());
        // The edges of every bound are accepted.
        let mut edge = good.clone();
        edge["name"] = json!("\u{e9}".repeat(MAX_NAME_BYTES / 2));
        edge["version"] = json!("~".repeat(MAX_VERSION_BYTES));
        edge["players"] = json!(4);
        edge["capacity"] = json!(4);
        edge["code"] = json!("0123456789YZ");
        assert_eq!(harness.post(edge, address).await, StatusCode::NO_CONTENT);
        let mut empty = good.clone();
        empty["players"] = json!(0);
        assert_eq!(harness.post(empty, address).await, StatusCode::NO_CONTENT);
        assert_eq!(harness.state.len(), 2);
    }

    #[tokio::test]
    async fn the_list_and_each_address_are_capped() {
        let harness = Harness::new(Limits {
            max_rooms: 5,
            max_rooms_per_address: 2,
        });
        for seed in 0..2 {
            assert_eq!(
                harness
                    .post(room(&code(seed), "A", 1, TOKEN), "203.0.113.5")
                    .await,
                StatusCode::NO_CONTENT
            );
        }
        assert_eq!(
            harness
                .post(room(&code(9), "A", 1, TOKEN), "203.0.113.5")
                .await,
            StatusCode::TOO_MANY_REQUESTS
        );
        // A refresh of its own room still goes through.
        assert_eq!(
            harness
                .post(room(&code(0), "A", 2, TOKEN), "203.0.113.5")
                .await,
            StatusCode::NO_CONTENT
        );
        // One IPv6 /64 counts as one address.
        for (seed, address) in [(10, "2001:db8:1:2::1"), (11, "2001:db8:1:2::ffff")] {
            assert_eq!(
                harness
                    .post(room(&code(seed), "B", 1, TOKEN), address)
                    .await,
                StatusCode::NO_CONTENT
            );
        }
        assert_eq!(
            harness
                .post(room(&code(12), "B", 1, TOKEN), "2001:db8:1:2:abcd::1")
                .await,
            StatusCode::TOO_MANY_REQUESTS
        );
        assert_eq!(
            harness
                .post(room(&code(20), "C", 1, TOKEN), "198.51.100.1")
                .await,
            StatusCode::NO_CONTENT
        );
        assert_eq!(
            harness
                .post(room(&code(21), "D", 1, TOKEN), "198.51.100.2")
                .await,
            StatusCode::SERVICE_UNAVAILABLE
        );
        // Closing a room frees its slot and its address's.
        assert_eq!(
            harness.delete(&code(1), Some(TOKEN)).await,
            StatusCode::NO_CONTENT
        );
        assert_eq!(
            harness
                .post(room(&code(9), "A", 1, TOKEN), "203.0.113.5")
                .await,
            StatusCode::NO_CONTENT
        );
        // Lapsing frees both too.
        harness.advance(ROOM_TTL_SECS);
        assert_eq!(
            harness
                .post(room(&code(21), "D", 1, TOKEN), "198.51.100.2")
                .await,
            StatusCode::NO_CONTENT
        );
        assert_eq!(harness.state.len(), 1);
    }

    #[tokio::test]
    async fn health_answers_ok() {
        let harness = Harness::new(Limits::default());
        let request = Request::builder()
            .uri("/sfxt/health")
            .body(Body::empty())
            .unwrap();
        assert_eq!(
            harness.send(request).await,
            (StatusCode::OK, b"ok".to_vec())
        );
    }
}
