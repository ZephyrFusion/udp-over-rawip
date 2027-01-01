# udp-over-rawip

Linux IPv4 fork of udpforwarder. Experimental and unaudited. Not wire-compatible
with the original. One client per server. Both directions use the same raw IP
protocol for heartbeats, ACKs and forwarded frames.

```
UDP user <-> server:data_port <-> raw IPv4 <-> client <-> local UDP service
```

If your local machine has a reachable public IPv4 address and you don’t mind
that address changing between connections, you can run the `server` locally
instead of renting a relay in mainland China. Both networks must pass the
selected raw IP protocol in both directions. When the address changes, update
`client.server_host` on the remote host and restart the client.

## Build and test

`make` builds a static binary with musl-gcc and libsodium. First build downloads
libsodium if absent. `make test` uses Python 3, iproute2 and unshare with a
private network namespace (requires unprivileged user namespaces).

## Configure

Copy `examples/server.ini` and `examples/client.ini` to the respective hosts.
Generate one random PSK (`openssl rand -hex 32`), put it in both `[key]` sections,
and restrict config permissions. Set `client.server_host` to the server IPv4.
Choose the UDP `server.data_port` and `client.local_service_port` independently.

- `[server]` and `[client]`: `ip_protocol` defaults to 253. Use the same number
  on both sides. Accepted: 1–254 except ICMP (1), TCP (6), UDP (17). Use 253 or
  254 for experiments on networks you control. An assigned number does not
  implement its protocol and may conflict with kernel handlers or other services.
- Remove `control_port` and `server_control_port`. `control_bind` is an optional
  local IPv4 literal, defaulting to `bind` on the server and 0.0.0.0 on the client.
  Use distinct link addresses for co-located peers. No port multiplexing.
- Both hosts need CAP_NET_RAW. Allow the selected **IP protocol**, not a UDP port,
  between the two peers only. NAT and middleboxes may not support raw IP.

Run with CAP_NET_RAW and the appropriate configuration on each machine:

```sh
./udp-over-rawip server -c /etc/udp-over-rawip/server.ini
./udp-over-rawip client -c /etc/udp-over-rawip/client.ini
```

Default heartbeat: 30 s. Default duplicate copies: 2, 50 ms apart. Set
`duplicate_copies = 1` to send once. At MTU 1500 without IP options, the
unfragmented UDP payload budget is 1453 bytes (20 IPv4 + 11 framing + 16 MAC),
or 1457 with single-copy framing. Larger packets may fail with EMSGSIZE.
No application fragmentation, encryption or comprehensive replay protection.
Use an encrypted application protocol for sensitive data. See [design.md](design.md).
