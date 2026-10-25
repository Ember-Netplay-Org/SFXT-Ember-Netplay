# sfxt-rooms

The public room list for SFxT Ember Netplay. A host that opens its room to
the public announces it here and refreshes it while the room is open; room
screens list what is open. Rooms live in memory only and lapse 90 seconds
after their last refresh. The API is described at the top of `src/lib.rs`.

It listens on loopback only (`--listen 127.0.0.1:47821` by default), behind
nginx, and writes no request log.

## Build

```
cargo test
cargo build --release
```

The binary is `target/release/sfxt-rooms`.

## Install (Debian/Ubuntu with nginx and systemd)

```
sudo install -D -o root -g root -m 0755 target/release/sfxt-rooms /usr/local/lib/sfxt-rooms/sfxt-rooms
sudo install -m 0644 deploy/sfxt-rooms.service /etc/systemd/system/sfxt-rooms.service
sudo systemctl daemon-reload
sudo systemctl enable --now sfxt-rooms
curl -s http://127.0.0.1:47821/sfxt/health   # ok

sudo install -m 0644 deploy/nginx/sfxt-rooms-zone.conf /etc/nginx/conf.d/sfxt-rooms.conf
sudo install -m 0644 deploy/nginx/sfxt-rooms-locations.conf /etc/nginx/snippets/sfxt-rooms.conf
# In the ember.fraccie.be 443 server block:
#     include snippets/sfxt-rooms.conf;
# and set the front proxy's address in that snippet (see its comments).
sudo nginx -t && sudo systemctl reload nginx
curl -s https://ember.fraccie.be/sfxt/health   # ok
```

To update, build again, install the binary and `sudo systemctl restart sfxt-rooms`.
A restart empties the list; open rooms reappear on their next refresh.
