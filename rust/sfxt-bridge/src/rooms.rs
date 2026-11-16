//! The public room list: a host that chose Public lists its short code there while it
//! has an open seat, and refreshes it every REFRESH (an entry expires 90 s after its
//! last refresh).
//!
//!   POST   {service}rooms          {"code","name","players","capacity","version","token"}
//!   DELETE {service}rooms/{code}   X-Room-Token: <token>
//!   GET    {service}rooms          {"rooms":[{"code","name","players","capacity","version","age"}]}
use std::time::Duration;

use crate::short::client;

const DEFAULT_SERVICE: &str = "https://ember.fraccie.be/sfxt/v1/";
const SERVICE_OVERRIDE: &str = "SFXT_ROOMS_SERVICE";
pub const REFRESH: Duration = Duration::from_secs(30);
/// The largest `capacity` the deployed service accepts (server/sfxt-rooms `validate`: 2..=4). The native room
/// seats MAX_MEMBERS (6, D9); until the deployed service is updated to take 6, a native host announces this
/// and counts a room with this many members as having no open seat.
pub const LISTED_CAPACITY: usize = 4;

fn service() -> String {
    std::env::var(SERVICE_OVERRIDE).unwrap_or_else(|_| DEFAULT_SERVICE.to_owned())
}

/// Lists or refreshes the room with `players` in it (the host and its guests). `about` is
/// the sidecar's "<version> <name>". The bridge takes the room off once every seat is taken.
pub async fn post(code: &str, token: &str, about: &str, players: usize) -> bool {
    post_room(code, token, about, players, usize::from(crate::MAX_GUESTS) + 1).await
}

/// `post` for a room of `capacity` seats (the native room has 6, D9).
pub async fn post_room(code: &str, token: &str, about: &str, players: usize, capacity: usize) -> bool {
    let (version, name) = about.split_once(' ').unwrap_or((about, ""));
    // The service takes 1..=32 bytes with no control characters.
    let mut name: String = name.chars().filter(|c| !c.is_control()).collect();
    while name.len() > 32 {
        name.pop();
    }
    if name.trim().is_empty() {
        name = "SFxT room".into();
    }
    let body = serde_json::json!({"code": code, "name": name, "players": players, "capacity": capacity, "version": version, "token": token});
    let Some(client) = client() else { return false };
    let sent = client
        .post(format!("{}rooms", service()))
        .header(reqwest::header::CONTENT_TYPE, "application/json")
        .body(body.to_string())
        .send()
        .await;
    // A refused or failed announce is said once per outcome change, so a room that silently never lists cannot
    // happen again (the 400 for capacity 6 went unreported for every native room).
    static LAST: std::sync::Mutex<Option<String>> = std::sync::Mutex::new(None);
    let outcome = match &sent {
        Ok(response) if response.status().is_success() => None,
        Ok(response) => Some(format!("room list: announce refused: {}", response.status())),
        Err(e) => Some(format!("room list: announce failed: {e}")),
    };
    if let Ok(mut last) = LAST.lock() {
        if *last != outcome {
            if let Some(line) = &outcome {
                eprintln!("{line}");
            }
            *last = outcome.clone();
        }
    }
    outcome.is_none()
}

pub async fn delete(code: &str, token: &str) {
    if let Some(client) = client() {
        let _ = client.delete(format!("{}rooms/{code}", service())).header("X-Room-Token", token).send().await;
    }
}

/// The list as "ROOM <code> <players>/<capacity> <age> <version> <name>" lines.
pub async fn list() -> Option<Vec<String>> {
    let Some(c) = client() else { eprintln!("room list: no http client (tls build failed)"); return None };
    let response = match c.get(format!("{}rooms", service())).send().await {
        Ok(r) => r,
        Err(e) => { eprintln!("room list: request failed: {e}"); return None }
    };
    if !response.status().is_success() {
        eprintln!("room list: service answered {}", response.status());
        return None;
    }
    let bytes = response.bytes().await.ok()?;
    let list: serde_json::Value = serde_json::from_slice(&bytes).ok()?;
    Some(list["rooms"].as_array()?.iter().filter_map(line).collect())
}

fn line(room: &serde_json::Value) -> Option<String> {
    let code = crate::short::parse(room["code"].as_str()?)?;
    let number = |key: &str| room[key].as_u64().unwrap_or(0);
    let version: String = room["version"].as_str().unwrap_or("").chars().filter(|c| c.is_ascii_graphic()).take(32).collect();
    let name: String = room["name"].as_str().unwrap_or("").chars().filter(|c| !c.is_control()).take(40).collect();
    Some(format!(
        "ROOM {code} {}/{} {} {} {name}",
        number("players"),
        number("capacity"),
        number("age"),
        if version.is_empty() { "?" } else { &version }
    ))
}

#[cfg(test)]
mod tests {
    #[test]
    fn a_listed_room_is_one_safe_line() {
        let room = serde_json::json!({"code": "7K3M0X1RT9PZ", "name": "Ryu\nmain", "players": 1, "capacity": 2, "version": "1 abc", "age": 12});
        assert_eq!(super::line(&room).unwrap(), "ROOM 7K3M0X1RT9PZ 1/2 12 1abc Ryumain");
        assert!(super::line(&serde_json::json!({"code": "nope"})).is_none());
    }
}
