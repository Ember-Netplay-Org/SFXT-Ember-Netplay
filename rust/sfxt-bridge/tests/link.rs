//! The I2 codec (src/link.rs) against tests/data/link-golden.json, the bytes xlive's C++ codec
//! also produces, and its failure rules.
use sfxt_bridge::link::*;

fn hex(s: &str) -> Vec<u8> {
    (0..s.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap())
        .collect()
}

fn golden() -> serde_json::Value {
    let path =
        std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/data/link-golden.json");
    let text = std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
    serde_json::from_str(&text).unwrap()
}

#[test]
fn link_golden() {
    let golden = golden();
    assert_eq!(golden["version"], u64::from(VERSION));
    let frames = golden["frames"].as_array().unwrap();
    let mut types = std::collections::BTreeSet::new();
    for f in frames {
        let name = f["name"].as_str().unwrap();
        let bytes = hex(f["hex"].as_str().unwrap());
        let direction = match f["direction"].as_str().unwrap() {
            "to_bridge" => Direction::ToBridge,
            "to_xlive" => Direction::ToXlive,
            d => panic!("{name}: direction {d}"),
        };
        let (frame, used) = Frame::decode(&bytes, direction)
            .unwrap_or_else(|e| panic!("{name}: {e}"))
            .unwrap_or_else(|| panic!("{name}: incomplete"));
        assert_eq!(used, bytes.len(), "{name}");
        let want =
            u8::from_str_radix(f["type"].as_str().unwrap().trim_start_matches("0x"), 16).unwrap();
        assert_eq!(frame.type_byte(), want, "{name}");
        assert_eq!(frame.encode(direction).unwrap(), bytes, "{name}");
        types.insert(want);
        // Every proper prefix needs more; the other direction is refused unless allowed.
        for cut in 0..bytes.len() {
            assert_eq!(
                Frame::decode(&bytes[..cut], direction),
                Ok(None),
                "{name} cut {cut}"
            );
        }
        let other = match direction {
            Direction::ToBridge => Direction::ToXlive,
            Direction::ToXlive => Direction::ToBridge,
        };
        if !allowed(want, other) {
            assert_eq!(
                Frame::decode(&bytes, other),
                Err(DecodeError::Malformed),
                "{name}"
            );
        }
    }
    assert_eq!(types.len(), 16, "all 16 frame types");
    for d in golden["datagrams"].as_array().unwrap() {
        let name = d["name"].as_str().unwrap();
        let bytes = hex(d["hex"].as_str().unwrap());
        let (header, payload) = DatagramHeader::parse(&bytes).unwrap_or_else(|| panic!("{name}"));
        assert_eq!(header.encode(payload), bytes, "{name}");
    }
}

#[test]
fn golden_hello_fields() {
    let golden = golden();
    let hello = golden["frames"]
        .as_array()
        .unwrap()
        .iter()
        .find(|f| f["name"] == "hello")
        .unwrap();
    let (frame, _) = Frame::decode(&hex(hello["hex"].as_str().unwrap()), Direction::ToBridge)
        .unwrap()
        .unwrap();
    let Frame::Hello(h) = frame else { panic!() };
    assert_eq!(h.version, 1);
    assert_eq!(h.name, "Player1");
}

#[test]
fn bad_frames_fail_cleanly() {
    // n = 0 and n above the max are oversized, whatever follows.
    assert_eq!(
        Frame::decode(&[0, 0, 0, 0, 1], Direction::ToBridge),
        Err(DecodeError::Oversized)
    );
    let over = ((MAX_FRAME + 1) as u32).to_le_bytes();
    assert_eq!(
        Frame::decode(&over, Direction::ToBridge),
        Err(DecodeError::Oversized)
    );
    // An unknown type, a body too short, a body too long.
    assert_eq!(
        Frame::decode(&[1, 0, 0, 0, 0x7E], Direction::ToBridge),
        Err(DecodeError::Malformed)
    );
    assert_eq!(
        Frame::decode(&[2, 0, 0, 0, 0x15, 1], Direction::ToBridge),
        Err(DecodeError::Malformed)
    );
    let mut long = Frame::Tcp(TcpSignal::Fin, 7)
        .encode(Direction::ToBridge)
        .unwrap();
    long.push(0);
    long[0] += 1;
    assert_eq!(
        Frame::decode(&long, Direction::ToBridge),
        Err(DecodeError::Malformed)
    );
    // Enums out of range.
    assert_eq!(
        Frame::decode(&[2, 0, 0, 0, 0x04, 4], Direction::ToXlive),
        Err(DecodeError::Malformed)
    );
    let member = Frame::Member(Member {
        seat: 1,
        gen: 1,
        up: true,
        ina: [0; 4],
        xnaddr: [0; 36],
        xuid: 0,
        rtt_ms: 0,
        name: String::new(),
    });
    let mut bytes = member.encode(Direction::ToXlive).unwrap();
    bytes[FRAME_HEADER + 3] = 2;
    assert_eq!(
        Frame::decode(&bytes, Direction::ToXlive),
        Err(DecodeError::Malformed)
    );
    // A session record whose count lies.
    let mut put = Frame::SessionPut(SessionRecord::default())
        .encode(Direction::ToBridge)
        .unwrap();
    let contexts = put.len() - 4;
    put[contexts] = 9;
    assert_eq!(
        Frame::decode(&put, Direction::ToBridge),
        Err(DecodeError::Malformed)
    );
}

#[test]
fn encode_refuses_what_does_not_fit() {
    let data = Frame::TcpData {
        conn: 1,
        bytes: vec![0; MAX_TCP_CHUNK + 1],
    };
    assert_eq!(data.encode(Direction::ToBridge), Err(EncodeError::TooLong));
    let hello = Frame::Hello(Hello {
        version: 1,
        pid: 0,
        requested_seat: ANY_SEAT,
        port_base: 0,
        xuid: 0,
        name: "x".repeat(MAX_STRING + 1),
    });
    assert_eq!(hello.encode(Direction::ToBridge), Err(EncodeError::TooLong));
    assert_eq!(
        Frame::Bye.encode(Direction::ToXlive),
        Err(EncodeError::Direction)
    );
    let line = Frame::Line {
        seat: 0,
        text: vec![b'a'; MAX_FRAME],
    };
    let mut out = vec![9];
    assert_eq!(
        line.encode_into(Direction::ToBridge, &mut out),
        Err(EncodeError::TooLong)
    );
    assert_eq!(out, [9], "out unchanged on an error");
    let line = Frame::Line {
        seat: 0,
        text: vec![b'a'; MAX_FRAME - 2],
    };
    let bytes = line.encode(Direction::ToBridge).unwrap();
    assert_eq!(
        Frame::decode(&bytes, Direction::ToBridge)
            .unwrap()
            .unwrap()
            .0,
        line
    );
}

#[test]
fn session_records_round_trip() {
    let record = SessionRecord {
        xnkid: [0x81, 1, 2, 3, 4, 5, 6, 7],
        xnkey: [9; 16],
        flags: 0x23,
        max_public: 4,
        max_private: 1,
        filled_public: 2,
        filled_private: 0,
        start_count: 3,
        qos_enabled: true,
        qos: vec![1, 2, 3],
        contexts: vec![(0x800A, 1), (0x800B, 2)],
        properties: vec![SessionProperty {
            id: 0x1000_0001,
            kind: 1,
            value: 7u32.to_le_bytes().to_vec(),
        }],
    };
    for (frame, direction) in [
        (Frame::SessionPut(record.clone()), Direction::ToBridge),
        (
            Frame::Session {
                host_seat: 2,
                record: record.clone(),
            },
            Direction::ToXlive,
        ),
        (
            Frame::SessionDel {
                host_seat: 2,
                xnkid: record.xnkid,
            },
            Direction::ToXlive,
        ),
    ] {
        let bytes = frame.encode(direction).unwrap();
        assert_eq!(
            Frame::decode(&bytes, direction).unwrap().unwrap(),
            (frame, bytes.len())
        );
    }
}

#[test]
fn datagram_header() {
    assert_eq!(DatagramHeader::parse(&[1, 2, 3, 4, 5]), None);
    assert_eq!(DatagramHeader::parse(&[3, 0, 0, 0, 0, 0]), None);
    let (h, payload) = DatagramHeader::parse(&[2, 0xFF, 0xE9, 0x03, 0xE9, 0x03, 0xAA]).unwrap();
    assert_eq!(
        h,
        DatagramHeader {
            kind: DatagramKind::Udp,
            seat: ALL_OTHERS,
            src_port: 1001,
            dst_port: 1001
        }
    );
    assert_eq!(payload, [0xAA]);
}

#[tokio::test]
async fn reader_splits_a_stream() {
    let mut bytes = Vec::new();
    let frames = [
        Frame::Tcp(TcpSignal::Accepted, 5),
        Frame::TcpData {
            conn: 5,
            bytes: (0..=255).collect(),
        },
        Frame::Bye,
    ];
    for f in &frames {
        f.encode_into(Direction::ToBridge, &mut bytes).unwrap();
    }
    let mut reader = FrameReader::new(&bytes[..], Direction::ToBridge);
    for f in &frames {
        assert_eq!(reader.next().await.unwrap().as_ref(), Some(f));
    }
    assert!(reader.next().await.unwrap().is_none());
    let mut cut = FrameReader::new(&bytes[..bytes.len() - 1], Direction::ToBridge);
    cut.next().await.unwrap();
    cut.next().await.unwrap();
    assert!(matches!(cut.next().await, Err(LinkError::Truncated)));
}

/// B165: a busy link port is waited for, then taken once its holder lets it go; one held past the wait fails as in use.
#[tokio::test]
async fn bind_waits_for_a_busy_port() {
    use std::time::{Duration, Instant};
    let held = LinkServer::bind(0).await.unwrap();
    let port = held.port;
    let release = tokio::spawn(async move {
        tokio::time::sleep(Duration::from_millis(400)).await;
        drop(held);
    });
    let started = Instant::now();
    let taken = LinkServer::bind_within(port, Duration::from_secs(3)).await.unwrap();
    assert_eq!(taken.port, port);
    assert!(started.elapsed() >= Duration::from_millis(300), "it waited for the holder");
    release.await.unwrap();

    let started = Instant::now();
    let error = LinkServer::bind_within(port, Duration::from_millis(500)).await.err().expect("still held");
    assert_eq!(error.kind(), std::io::ErrorKind::AddrInUse);
    assert!(started.elapsed() >= Duration::from_millis(350) && started.elapsed() < Duration::from_secs(3));
    drop(taken);
}
