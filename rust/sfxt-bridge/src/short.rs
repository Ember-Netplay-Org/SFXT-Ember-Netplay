//! Short room codes (`XXXX-XXXX-XXXX`) for the host's ticket, stored in Ember's
//! short invitation service (server/ember-short in the Ember tree), ported from
//! sf4-net's short_invite.rs. The host picks a random code; Argon2id turns it into a
//! locator, a sealing key and a write token here, and the service only ever sees the
//! locator and the sealed ticket. SFxT's own domain string keeps its codes apart
//! from SF4 Ember's.
use std::{
    sync::{Arc, OnceLock},
    time::Duration,
};

use aes_gcm::{
    Aes256Gcm, Nonce,
    aead::{Aead, KeyInit, Payload},
};
use argon2::{Algorithm, Argon2, Params, Version};

pub const DEFAULT_SERVICE: &str = "https://ember.fraccie.be/s/v1/";
const SERVICE_OVERRIDE: &str = "SFXT_SHORT_SERVICE";

const CODE_SYMBOLS: usize = 12;
const ALPHABET: &[u8; 32] = b"0123456789ABCDEFGHJKMNPQRSTVWXYZ";
const DOMAIN: &[u8] = b"SFxT short invitation v1";

// Wire constants, matching ember-short.
const WIRE_VERSION: u8 = 1;
const NONCE_BYTES: usize = 12;
const TAG_BYTES: usize = 16;
const MAX_SEALED_BYTES: usize = 1024;
/// The record lives this long; the host stores it again every RENEW while it hosts. B165 (Beta 14): 10 min, not 2 h,
/// so the code of a room whose host is gone (game closed or crashed: no clean end) stops resolving within minutes
/// instead of sending guests into 50 s of dials for two hours. ember-short takes 60 s to 2 h (MIN/MAX_TTL_SECS).
const TTL_SECS: u32 = 10 * 60;
pub const RENEW: Duration = Duration::from_secs(3 * 60);


/// Why a code could not be stored or opened; only this word goes on stdout (`CODE-ERROR <r>`),
/// what happened goes on stderr (`Failure::detail`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ShortError {
    /// No answer, or one the bridge cannot use (5xx other than 503, 4xx other than 404/429).
    Unavailable,
    /// The service answered 429 or 503: it holds too many records from this network address
    /// for now (16 live ones, ember-short's `max_records_per_address`) or too many requests.
    Busy,
    Unknown,
    Malformed,
}

impl ShortError {
    pub fn reason(self) -> &'static str {
        match self {
            Self::Unavailable => "short_unavailable",
            Self::Busy => "short_busy",
            Self::Unknown => "short_unknown",
            Self::Malformed => "malformed",
        }
    }
}

/// A store or a lookup that failed: the reason, what happened (for people, on stderr) and
/// how long the service asked the bridge to wait (its `Retry-After`).
#[derive(Debug)]
pub struct Failure {
    pub error: ShortError,
    pub detail: String,
    pub retry_after: Option<Duration>,
}

impl From<ShortError> for Failure {
    fn from(error: ShortError) -> Self {
        Self { error, detail: error.reason().to_owned(), retry_after: None }
    }
}

/// The service's host for the detail line (the path holds the locator; it stays out).
fn host_of(service: &str) -> String {
    reqwest::Url::parse(service).ok().and_then(|url| url.host_str().map(str::to_owned)).unwrap_or_else(|| service.to_owned())
}

/// No connection, a timeout, a TLS failure: the error and its causes, without the URL.
fn unreachable(service: &str, error: reqwest::Error) -> Failure {
    let error = error.without_url();
    let mut detail = format!("could not reach the room code service ({}): {error}", host_of(service));
    let mut source = std::error::Error::source(&error);
    while let Some(cause) = source {
        detail.push_str(&format!(": {cause}"));
        source = cause.source();
    }
    Failure { error: ShortError::Unavailable, detail, retry_after: None }
}

/// An answer that is not the record (or 404, which `resolve` reads as an unknown code).
fn refused(service: &str, response: &reqwest::Response) -> Failure {
    let status = response.status();
    let busy = status == reqwest::StatusCode::TOO_MANY_REQUESTS || status == reqwest::StatusCode::SERVICE_UNAVAILABLE;
    let retry_after = response
        .headers()
        .get(reqwest::header::RETRY_AFTER)
        .and_then(|value| value.to_str().ok())
        .and_then(|value| value.trim().parse::<u64>().ok())
        .map(Duration::from_secs);
    let mut detail = format!("the room code service ({}) answered {status}", host_of(service));
    if let Some(wait) = retry_after {
        detail.push_str(&format!(", retry after {} s", wait.as_secs()));
    }
    if busy {
        detail.push_str(" (too many codes or requests from this network address for now)");
    }
    Failure { error: if busy { ShortError::Busy } else { ShortError::Unavailable }, detail, retry_after }
}

/// Values derived from one code. No Debug: they open the record.
pub struct Keys {
    locator: [u8; 16],
    key: [u8; 32],
    write: [u8; 16],
}

impl Keys {
    fn locator_text(&self) -> String {
        use base64::{Engine, engine::general_purpose::URL_SAFE_NO_PAD};
        URL_SAFE_NO_PAD.encode(self.locator)
    }

    fn aad(&self) -> Vec<u8> {
        [DOMAIN, &self.locator[..]].concat()
    }
}

/// A new room's code: 60 random bits in Crockford base32.
pub fn random_code() -> String {
    let bits = rand::random::<u64>() >> 4;
    (0..CODE_SYMBOLS).map(|index| ALPHABET[((bits >> (55 - 5 * index)) & 31) as usize] as char).collect()
}

/// `XXXX-XXXX-XXXX`.
pub fn display_code(code: &str) -> String {
    code.as_bytes().chunks(4).map(|part| std::str::from_utf8(part).unwrap_or_default()).collect::<Vec<_>>().join("-")
}

/// The canonical code in a pasted code or link (`https://…/j#XXXX-XXXX-XXXX`), with or
/// without dashes or spaces, in any case; None when the text is not one. Crockford
/// look-alikes (O for 0, I and L for 1) are read as digits.
pub fn parse(text: &str) -> Option<String> {
    let text = text.trim();
    if text.len() > 96 {
        return None;
    }
    let rest = text.rsplit_once("/j#").or_else(|| text.rsplit_once("/j/")).map_or(text, |(_, code)| code);
    let mut code = String::with_capacity(CODE_SYMBOLS);
    for character in rest.trim_end_matches('/').chars() {
        let symbol = match character.to_ascii_uppercase() {
            '-' | ' ' => continue,
            'O' => '0',
            'I' | 'L' => '1',
            other if other.is_ascii() && ALPHABET.contains(&(other as u8)) => other,
            _ => return None,
        };
        if code.len() == CODE_SYMBOLS {
            return None;
        }
        code.push(symbol);
    }
    (code.len() == CODE_SYMBOLS).then_some(code)
}

/// Argon2id with OWASP's 19 MiB, two-pass profile, off the async workers.
pub async fn derive(code: String) -> Result<Keys, ShortError> {
    tokio::task::spawn_blocking(move || {
        let params = Params::new(19 * 1024, 2, 1, Some(64)).ok()?;
        let mut output = [0u8; 64];
        Argon2::new(Algorithm::Argon2id, Version::V0x13, params).hash_password_into(code.as_bytes(), DOMAIN, &mut output).ok()?;
        let mut keys = Keys { locator: [0; 16], key: [0; 32], write: [0; 16] };
        keys.locator.copy_from_slice(&output[..16]);
        keys.key.copy_from_slice(&output[16..48]);
        keys.write.copy_from_slice(&output[48..]);
        Some(keys)
    })
    .await
    .ok()
    .flatten()
    .ok_or(ShortError::Malformed)
}

fn seal(keys: &Keys, plaintext: &[u8]) -> Option<Vec<u8>> {
    let cipher = Aes256Gcm::new_from_slice(&keys.key).ok()?;
    let nonce: [u8; NONCE_BYTES] = rand::random();
    let ciphertext = cipher.encrypt(Nonce::from_slice(&nonce), Payload { msg: plaintext, aad: &keys.aad() }).ok()?;
    Some([&nonce[..], &ciphertext].concat())
}

fn open(keys: &Keys, sealed: &[u8]) -> Option<Vec<u8>> {
    if sealed.len() <= NONCE_BYTES + TAG_BYTES || sealed.len() > MAX_SEALED_BYTES {
        return None;
    }
    let cipher = Aes256Gcm::new_from_slice(&keys.key).ok()?;
    cipher.decrypt(Nonce::from_slice(&sealed[..NONCE_BYTES]), Payload { msg: &sealed[NONCE_BYTES..], aad: &keys.aad() }).ok()
}

/// The service's base URL (`SFXT_SHORT_SERVICE`, else DEFAULT_SERVICE).
fn service() -> String {
    service_from(std::env::var(SERVICE_OVERRIDE).ok())
}

fn service_from(value: Option<String>) -> String {
    match value.as_deref().map(str::trim) {
        Some(value) if !value.is_empty() => value.to_owned(),
        _ => DEFAULT_SERVICE.to_owned(),
    }
}

/// The HTTPS client for this and the room list.
pub fn client() -> Option<&'static reqwest::Client> {
    static CLIENT: OnceLock<Option<reqwest::Client>> = OnceLock::new();
    CLIENT
        .get_or_init(|| {
            // Bundled Mozilla roots rather than the platform store: the bridge also
            // runs under Proton, whose certificate store varies.
            let roots = rustls::RootCertStore { roots: webpki_roots::TLS_SERVER_ROOTS.to_vec() };
            let mut tls = rustls::ClientConfig::builder_with_provider(Arc::new(rustls::crypto::ring::default_provider()))
                .with_safe_default_protocol_versions()
                .ok()?
                .with_root_certificates(roots)
                .with_no_client_auth();
            tls.alpn_protocols = vec![b"http/1.1".to_vec()];
            reqwest::Client::builder()
                .tls_backend_preconfigured(tls)
                .http1_only()
                .redirect(reqwest::redirect::Policy::none())
                .connect_timeout(Duration::from_secs(5))
                .timeout(Duration::from_secs(8))
                .user_agent(concat!("sfxt-bridge/", env!("CARGO_PKG_VERSION")))
                .build()
                .ok()
        })
        .as_ref()
}

/// Stores `ticket`, sealed, under the code's locator at `service` for TTL_SECS.
async fn publish_at(service: &str, keys: &Keys, ticket: &str) -> Result<(), Failure> {
    let sealed = seal(keys, ticket.as_bytes()).ok_or(ShortError::Malformed)?;
    let body = [&[WIRE_VERSION][..], &TTL_SECS.to_le_bytes(), &keys.write, &sealed].concat();
    let response = client()
        .ok_or(ShortError::Unavailable)?
        .put(format!("{service}{}", keys.locator_text()))
        .header(reqwest::header::CONTENT_TYPE, "application/octet-stream")
        .body(body)
        .send()
        .await
        .map_err(|e| unreachable(service, e))?;
    if response.status().is_success() { Ok(()) } else { Err(refused(service, &response)) }
}

/// The ticket stored under `code` at `service`, asked once.
async fn resolve_once(service: &str, keys: &Keys) -> Result<String, Failure> {
    let response = client()
        .ok_or(ShortError::Unavailable)?
        .get(format!("{service}{}", keys.locator_text()))
        .send()
        .await
        .map_err(|e| unreachable(service, e))?;
    match response.status() {
        status if status.is_success() => {}
        reqwest::StatusCode::NOT_FOUND => return Err(ShortError::Unknown.into()),
        _ => return Err(refused(service, &response)),
    }
    let sealed = response.bytes().await.map_err(|e| unreachable(service, e))?;
    let plaintext = open(keys, &sealed).ok_or(ShortError::Malformed)?;
    String::from_utf8(plaintext).map_err(|_| ShortError::Malformed.into())
}

/// How many times a guest asks for a code's ticket while the service is busy or unreachable.
const RESOLVE_TRIES: u32 = 3;

/// The ticket stored under `code`. A busy or unreachable service is asked again, RESOLVE_TRIES
/// times in all (its `Retry-After`, 1 to 10 s, else 3 s apart); an unknown code is not. Each
/// failure that is tried again goes to `log`.
pub async fn resolve(code: String, log: impl Fn(&str)) -> Result<String, Failure> {
    let keys = derive(code).await?;
    resolve_at(&service(), &keys, log).await
}

async fn resolve_at(service: &str, keys: &Keys, log: impl Fn(&str)) -> Result<String, Failure> {
    let mut tries = 1;
    loop {
        match resolve_once(service, keys).await {
            Err(failure) if tries < RESOLVE_TRIES && matches!(failure.error, ShortError::Busy | ShortError::Unavailable) => {
                let wait = failure.retry_after.map_or(Duration::from_secs(3), |w| w.clamp(Duration::from_secs(1), Duration::from_secs(10)));
                log(&format!("room code: {}; asking again in {} s", failure.detail, wait.as_secs()));
                tokio::time::sleep(wait).await;
                tries += 1;
            }
            result => return result,
        }
    }
}

/// A guest's target that is not a ticket: the ticket its short code stands for. When that
/// fails, `room code: <detail>` goes to `log`, `CODE-ERROR <reason>` to `emit`, and the reason
/// comes back (a target that is not a code is `malformed`).
pub async fn resolve_target(target: &str, emit: impl Fn(&str), log: impl Fn(&str)) -> Result<String, &'static str> {
    let ticket = match parse(target) {
        Some(code) => resolve(code, &log).await,
        None => Err(ShortError::Malformed.into()),
    };
    ticket.map_err(|failure| {
        log(&format!("room code: {}", failure.detail));
        emit(&format!("CODE-ERROR {}", failure.error.reason()));
        failure.error.reason()
    })
}

/// Before the first store succeeds, the host tries again after this, doubling up to
/// FIRST_RETRY_MAX (or after the service's `Retry-After` when that is longer, at most RENEW).
const FIRST_RETRY: Duration = Duration::from_secs(20);
const FIRST_RETRY_MAX: Duration = Duration::from_secs(5 * 60);
/// A renewal that fails is tried again after this (the record lives TTL_SECS, three RENEWs and a bit).
const RENEW_RETRY: Duration = Duration::from_secs(2 * 60);
/// A renewal retry lands at least this long before the record would expire (review F-4, Beta 14).
const RENEW_MARGIN: Duration = Duration::from_secs(60);
// A failed renewal is tried again well inside the record's life, so a live room keeps its code.
const _: () = assert!(RENEW.as_secs() + RENEW_RETRY.as_secs() < TTL_SECS as u64);
const _: () = assert!(RENEW.as_secs() + RENEW_MARGIN.as_secs() < TTL_SECS as u64);

/// The wait before the next store: RENEW after a success, else `backoff` (doubled for the
/// time after) or the service's `Retry-After` when that is longer. `first` is where the
/// back-off starts again after a success (FIRST_RETRY). `since_stored` is the time since the
/// last successful store, none before the first: a renewal retry never waits past the
/// record's life less RENEW_MARGIN, whatever the service's `Retry-After` says, so it takes
/// three refused renewals in a row to lose a live room's code, not two and a long wait. Once
/// that point has passed (the record is gone or about to be), the usual waits apply: the
/// next store makes the record again.
fn next_wait(result: &Result<(), Failure>, backoff: &mut Duration, since_stored: Option<Duration>, first: Duration) -> Duration {
    match result {
        Ok(()) => {
            *backoff = first;
            RENEW
        }
        Err(failure) => {
            let base = if since_stored.is_some() { RENEW_RETRY } else { *backoff };
            *backoff = (*backoff * 2).min(FIRST_RETRY_MAX);
            let wait = failure.retry_after.map_or(base, |wait| wait.max(base).min(RENEW));
            let life = Duration::from_secs(TTL_SECS.into()).saturating_sub(RENEW_MARGIN);
            match since_stored {
                Some(since) if since < life => wait.min(life - since),
                _ => wait,
            }
        }
    }
}

/// Host: a random short code for the ticket, stored again every RENEW while it hosts, each
/// time with `ticket()` as it is then (the endpoint's direct addresses of the moment).
/// `CODE <c>` goes to `emit` once the first store succeeds. When it fails first,
/// `CODE-ERROR <r>` goes out once (the room is shared by its ticket meanwhile) and the store is
/// tried again until it succeeds, then `CODE` follows. What happened goes to `log`.
pub async fn host_code(ticket: impl Fn() -> String, slot: Arc<OnceLock<String>>, emit: impl Fn(&str), log: impl Fn(&str)) {
    host_code_at(&service(), FIRST_RETRY, ticket, slot, emit, log).await
}

/// `host_code` against `service`, its back-off starting at `first` (FIRST_RETRY; tests go faster).
async fn host_code_at(
    service: &str,
    first: Duration,
    ticket: impl Fn() -> String,
    slot: Arc<OnceLock<String>>,
    emit: impl Fn(&str),
    log: impl Fn(&str),
) {
    let code = random_code();
    let keys = match derive(code.clone()).await {
        Ok(keys) => keys,
        Err(e) => return emit(&format!("CODE-ERROR {}", e.reason())),
    };
    let mut told = false;
    let mut backoff = first;
    let mut last_stored: Option<tokio::time::Instant> = None;
    loop {
        let result = publish_at(service, &keys, &ticket()).await;
        let stored = slot.get().is_some();
        if result.is_ok() {
            last_stored = Some(tokio::time::Instant::now());
        }
        let wait = next_wait(&result, &mut backoff, last_stored.map(|at| at.elapsed()), first);
        match &result {
            Ok(()) if !stored => {
                let _ = slot.set(code.clone());
                emit(&format!("CODE {}", display_code(&code)));
            }
            Ok(()) => {}
            Err(failure) => {
                let what = if stored { "renewing the code" } else { "no code yet" };
                log(&format!("room code: {}; {what}, trying again in {} s", failure.detail, wait.as_secs()));
                if !stored && !told {
                    told = true;
                    emit(&format!("CODE-ERROR {}", failure.error.reason()));
                }
            }
        }
        tokio::time::sleep(wait).await;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn codes_and_links_normalize_to_the_canonical_code() {
        let code = random_code();
        assert_eq!(code.len(), CODE_SYMBOLS);
        assert_eq!(parse(&display_code(&code)).as_deref(), Some(code.as_str()));
        for text in [
            "7K3M-0X1R-T9PZ",
            " 7k3m 0x1r t9pz ",
            "7k3mox1rt9pz",
            "7K3M-OXIR-T9PZ",
            "https://ember.fraccie.be/j#7K3M-0X1R-T9PZ",
            "https://ember.fraccie.be/j/7k3m0x1rt9pz/",
        ] {
            assert_eq!(parse(text).as_deref(), Some("7K3M0X1RT9PZ"), "{text:?}");
        }
        for text in ["", "7K3M-0X1R-T9P", "7K3M-0X1R-T9PZZ", "7K3M-0X1R-T9PU", "https://x/y#7K3M0X1RT9PZ", &"a".repeat(64)] {
            assert_eq!(parse(text), None, "{text:?}");
        }
    }

    #[tokio::test]
    async fn a_record_opens_only_with_its_own_code() {
        let keys = derive("7K3M0X1RT9PZ".into()).await.unwrap();
        let sealed = seal(&keys, b"ticket").unwrap();
        assert_eq!(open(&keys, &sealed).unwrap(), b"ticket");
        assert!(open(&derive("7K3M0X1RT9PY".into()).await.unwrap(), &sealed).is_none());
        let mut damaged = sealed.clone();
        damaged[NONCE_BYTES] ^= 1;
        assert!(open(&keys, &damaged).is_none());
    }

    /// A stand-in for ember-short on loopback: answers each request with the next of `script`
    /// (status line and headers), then 204. Returns its base URL and the requests' methods.
    async fn stub(script: Vec<&'static str>) -> (String, Arc<std::sync::Mutex<Vec<String>>>) {
        use tokio::io::{AsyncReadExt, AsyncWriteExt};
        let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let base = format!("http://{}/s/v1/", listener.local_addr().unwrap());
        let seen = Arc::new(std::sync::Mutex::new(Vec::new()));
        let log = seen.clone();
        tokio::spawn(async move {
            let mut script = script.into_iter();
            while let Ok((mut socket, _)) = listener.accept().await {
                let mut request = Vec::new();
                let mut buffer = [0u8; 2048];
                // The head, then as much body as it announces.
                loop {
                    let got = socket.read(&mut buffer).await.unwrap_or(0);
                    request.extend_from_slice(&buffer[..got]);
                    let text = String::from_utf8_lossy(&request).to_string();
                    if let Some(end) = text.find("\r\n\r\n") {
                        let length = text
                            .lines()
                            .find_map(|l| l.to_ascii_lowercase().strip_prefix("content-length:").map(|v| v.trim().parse::<usize>().unwrap_or(0)))
                            .unwrap_or(0);
                        if request.len() >= end + 4 + length || got == 0 {
                            break;
                        }
                    } else if got == 0 {
                        break;
                    }
                }
                let text = String::from_utf8_lossy(&request).to_string();
                log.lock().unwrap().push(text.split(' ').next().unwrap_or_default().to_owned());
                let head = script.next().unwrap_or("HTTP/1.1 204 No Content");
                let _ = socket.write_all(format!("{head}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n").as_bytes()).await;
                let _ = socket.shutdown().await;
            }
        });
        (base, seen)
    }

    type Lines = Arc<std::sync::Mutex<Vec<String>>>;

    /// Runs the host's code loop against `service`, its back-off starting at `first`, until it
    /// prints `CODE `, at most `within`.
    async fn host_until_code(service: &str, first: Duration, within: Duration) -> (Lines, Lines, Arc<OnceLock<String>>) {
        let (out, err) = (Lines::default(), Lines::default());
        let slot = Arc::new(OnceLock::new());
        let done = Arc::new(tokio::sync::Notify::new());
        let (o, e, d) = (out.clone(), err.clone(), done.clone());
        let emit = move |line: &str| {
            o.lock().unwrap().push(line.to_owned());
            if line.starts_with("CODE ") {
                d.notify_one();
            }
        };
        let log = move |line: &str| e.lock().unwrap().push(line.to_owned());
        tokio::select! {
            _ = host_code_at(service, first, || "node@192.168.0.57:1".to_owned(), slot.clone(), emit, log) => {}
            _ = done.notified() => {}
            _ = tokio::time::sleep(within) => {}
        }
        (out, err, slot)
    }

    #[tokio::test]
    async fn a_busy_service_says_so_once_and_the_code_follows() {
        let (service, seen) = stub(vec!["HTTP/1.1 429 Too Many Requests\r\nRetry-After: 1"]).await;
        let (out, err, slot) = host_until_code(&service, Duration::from_secs(1), Duration::from_secs(20)).await;
        let out = out.lock().unwrap().clone();
        assert_eq!(out.len(), 2, "{out:?}");
        assert_eq!(out[0], "CODE-ERROR short_busy");
        assert!(out[1].starts_with("CODE ") && parse(&out[1][5..]).as_deref() == slot.get().map(String::as_str), "{out:?}");
        let err = err.lock().unwrap().join("\n");
        assert!(err.contains("answered 429 Too Many Requests, retry after 1 s") && err.contains("no code yet, trying again in 1 s"), "{err}");
        assert!(err.contains("(127.0.0.1)") && !err.contains("/s/v1/"), "the host, not the locator: {err}");
        assert_eq!(*seen.lock().unwrap(), ["PUT", "PUT"]);
    }

    #[tokio::test]
    async fn a_service_that_answers_at_once_gives_the_code_and_no_error() {
        let (service, _) = stub(vec![]).await;
        let (out, err, _) = host_until_code(&service, FIRST_RETRY, Duration::from_secs(10)).await;
        let out = out.lock().unwrap().clone();
        assert!(out.len() == 1 && out[0].starts_with("CODE ") && out[0].len() == 5 + 14, "{out:?}");
        assert!(err.lock().unwrap().is_empty());
    }

    #[tokio::test]
    async fn no_service_is_unavailable_and_says_why() {
        // A port nothing listens on.
        let port = std::net::TcpListener::bind("127.0.0.1:0").unwrap().local_addr().unwrap().port();
        let (out, err, slot) = host_until_code(&format!("http://127.0.0.1:{port}/s/v1/"), FIRST_RETRY, Duration::from_secs(3)).await;
        assert_eq!(*out.lock().unwrap(), ["CODE-ERROR short_unavailable"]);
        assert!(slot.get().is_none());
        let err = err.lock().unwrap().join("\n");
        assert!(err.contains("could not reach the room code service (127.0.0.1)") && err.contains("trying again in 20 s"), "{err}");
    }

    #[tokio::test]
    async fn a_guest_asks_again_while_busy_but_not_for_an_unknown_code() {
        let keys = derive("7K3M0X1RT9PZ".into()).await.unwrap();
        let (service, seen) = stub(vec!["HTTP/1.1 503 Service Unavailable\r\nRetry-After: 1", "HTTP/1.1 404 Not Found"]).await;
        let logged = Lines::default();
        let l = logged.clone();
        let failure = resolve_at(&service, &keys, move |line: &str| l.lock().unwrap().push(line.to_owned())).await.unwrap_err();
        assert_eq!(failure.error, ShortError::Unknown);
        assert_eq!(*seen.lock().unwrap(), ["GET", "GET"]);
        assert!(logged.lock().unwrap()[0].contains("answered 503 Service Unavailable, retry after 1 s"), "{:?}", logged.lock().unwrap());

        let (service, seen) = stub(vec!["HTTP/1.1 429 Too Many Requests\r\nRetry-After: 1"; 3]).await;
        let failure = resolve_at(&service, &keys, |_: &str| {}).await.unwrap_err();
        assert_eq!((failure.error, seen.lock().unwrap().len()), (ShortError::Busy, RESOLVE_TRIES as usize));
        assert_eq!(failure.error.reason(), "short_busy");
    }

    #[test]
    fn waits_back_off_and_honour_retry_after() {
        let busy = |retry: Option<u64>| -> Result<(), Failure> {
            Err(Failure { error: ShortError::Busy, detail: String::new(), retry_after: retry.map(Duration::from_secs) })
        };
        let mut backoff = FIRST_RETRY;
        let firsts: Vec<u64> = (0..6).map(|_| next_wait(&busy(None), &mut backoff, None, FIRST_RETRY).as_secs()).collect();
        assert_eq!(firsts, [20, 40, 80, 160, 300, 300]);
        assert_eq!(next_wait(&Ok(()), &mut backoff, None, FIRST_RETRY), RENEW);
        assert_eq!(backoff, FIRST_RETRY, "a success starts the back-off again");
        let renewal = Some(RENEW); // the first renewal, RENEW after the store
        assert_eq!(next_wait(&busy(None), &mut backoff, renewal, FIRST_RETRY), RENEW_RETRY, "a renewal that fails");
        // A Retry-After shorter than the back-off waits the back-off; a longer one is honoured.
        backoff = FIRST_RETRY;
        assert_eq!(next_wait(&busy(Some(0)), &mut backoff, None, FIRST_RETRY), FIRST_RETRY);
        assert_eq!(next_wait(&busy(Some(1)), &mut backoff, renewal, FIRST_RETRY), RENEW_RETRY);
        assert_eq!(next_wait(&busy(Some(150)), &mut backoff, None, FIRST_RETRY), Duration::from_secs(150));
        assert_eq!(next_wait(&busy(Some(7200)), &mut backoff, None, FIRST_RETRY), RENEW);
    }

    #[test]
    fn a_renewal_retry_never_waits_past_the_codes_life() {
        let busy = |retry: Option<u64>| -> Result<(), Failure> {
            Err(Failure { error: ShortError::Busy, detail: String::new(), retry_after: retry.map(Duration::from_secs) })
        };
        let secs = |s: u64| Duration::from_secs(s);
        let life = TTL_SECS as u64 - RENEW_MARGIN.as_secs(); // 540: a retry lands by then
        let mut backoff = FIRST_RETRY;
        // Refused at 420 s with Retry-After 180: before, the retry came at 600, as the record expired. Now at 540.
        assert_eq!(next_wait(&busy(Some(180)), &mut backoff, Some(secs(420)), FIRST_RETRY), secs(120));
        // Where it does not bind, nothing changes.
        assert_eq!(next_wait(&busy(Some(180)), &mut backoff, Some(secs(300)), FIRST_RETRY), secs(180));
        assert_eq!(next_wait(&busy(None), &mut backoff, Some(secs(180)), FIRST_RETRY), RENEW_RETRY);
        // Past that point the record is gone or nearly: the usual waits (the next store makes it again).
        assert_eq!(next_wait(&busy(None), &mut backoff, Some(secs(life)), FIRST_RETRY), RENEW_RETRY);
        assert_eq!(next_wait(&busy(Some(180)), &mut backoff, Some(secs(700)), FIRST_RETRY), RENEW);
        // Every renewal retry inside the record's life lands by `life`, whatever the service asks.
        for since in 0..life {
            for retry in [None, Some(0), Some(1), Some(119), Some(150), Some(180), Some(600), Some(7200)] {
                let wait = next_wait(&busy(retry), &mut backoff, Some(secs(since)), FIRST_RETRY);
                assert!(since + wait.as_secs() <= life, "since {since} retry {retry:?}: waits {wait:?}");
                assert!(!wait.is_zero(), "since {since}: a retry always waits");
            }
        }
        // The code is lost only after three refused renewals in a row: success at 0, refused at 180, 360 and 540 (each
        // waiting the most the service can ask, RENEW), then the record expires at 600 before the next store.
        let mut at = RENEW.as_secs();
        let mut refusals = 0;
        while at < TTL_SECS as u64 {
            refusals += 1;
            at += next_wait(&busy(Some(7200)), &mut backoff, Some(secs(at)), FIRST_RETRY).as_secs();
        }
        assert_eq!(refusals, 3);
    }

    #[test]
    fn the_service_can_be_moved() {
        assert_eq!(service_from(None), DEFAULT_SERVICE);
        assert_eq!(service_from(Some(" ".into())), DEFAULT_SERVICE);
        assert_eq!(service_from(Some(" http://127.0.0.1:9/s/v1/ ".into())), "http://127.0.0.1:9/s/v1/");
    }
}