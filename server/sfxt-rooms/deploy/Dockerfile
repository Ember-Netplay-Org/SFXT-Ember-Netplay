# sfxt-rooms beside ember-short on the staging website. Build context: server/sfxt-rooms.
FROM rust:1.98-trixie AS rust
WORKDIR /src
COPY . .
RUN cargo build --release --locked
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends tini && rm -rf /var/lib/apt/lists/*
COPY --from=rust /src/target/release/sfxt-rooms /usr/local/bin/
USER 65534:65534
ENTRYPOINT ["tini", "--", "sfxt-rooms", "--listen", "127.0.0.1:47821"]
