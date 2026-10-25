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
/// The record lives this long; the host stores it again every RENEW while it hosts.
const TTL_SECS: u32 = 2 * 60 * 60;
pub const RENEW: Duration = Duration::from_secs(30 * 60);

/// Why a code could not be stored or opened; only this word is printed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ShortError {
    Unavailable,
    Unknown,
    Malformed,
}

impl ShortError {
    pub fn reason(self) -> &'static str {
        match self {
            Self::Unavailable => "short_unavailable",
            Self::Unknown => "short_unknown",
            Self::Malformed => "malformed",
        }
    }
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

fn service() -> String {
    std::env::var(SERVICE_OVERRIDE).unwrap_or_else(|_| DEFAULT_SERVICE.to_owned())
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

/// Stores `ticket`, sealed, under the code's locator for TTL_SECS.
pub async fn publish(keys: &Keys, ticket: &str) -> Result<(), ShortError> {
    let sealed = seal(keys, ticket.as_bytes()).ok_or(ShortError::Malformed)?;
    let body = [&[WIRE_VERSION][..], &TTL_SECS.to_le_bytes(), &keys.write, &sealed].concat();
    let response = client()
        .ok_or(ShortError::Unavailable)?
        .put(format!("{}{}", service(), keys.locator_text()))
        .header(reqwest::header::CONTENT_TYPE, "application/octet-stream")
        .body(body)
        .send()
        .await
        .map_err(|_| ShortError::Unavailable)?;
    if response.status().is_success() { Ok(()) } else { Err(ShortError::Unavailable) }
}

/// The ticket stored under `code`.
pub async fn resolve(code: String) -> Result<String, ShortError> {
    let keys = derive(code).await?;
    let response = client()
        .ok_or(ShortError::Unavailable)?
        .get(format!("{}{}", service(), keys.locator_text()))
        .send()
        .await
        .map_err(|_| ShortError::Unavailable)?;
    match response.status() {
        status if status.is_success() => {}
        reqwest::StatusCode::NOT_FOUND => return Err(ShortError::Unknown),
        _ => return Err(ShortError::Unavailable),
    }
    let sealed = response.bytes().await.map_err(|_| ShortError::Unavailable)?;
    let plaintext = open(&keys, &sealed).ok_or(ShortError::Malformed)?;
    String::from_utf8(plaintext).map_err(|_| ShortError::Malformed)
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
}
