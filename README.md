# !! AI SLOP - DO NOT TRUST THIS CODE !!

```
    ###  #####     #### #      ###  ####
   #   #   #      #     #     #   # #   #
   #####   #       ###  #     #   # ####
   #   #   #          # #     #   # #
   #   # #####    ####  #####  ###  #
```

**WARNING: this repository is AI-generated slop.**

Code, tests, comments and docs were all written by an AI and have not been reviewed
by a human. It may contain bugs, security holes and plain bad design. Do not run it in
production, and do not put real traffic or sensitive data through it.

Passing `make test` does not mean the code is correct. Read every line with suspicion.

---

# udp forwarder

Maps one UDP port behind a NATed client onto a server that has a public address.

```
internet client --udp--> server:data_port --(authenticated control channel)--> client --udp--> 127.0.0.1:local_service_port
```

- Plain C + epoll; libsodium provides HMAC-SHA256 and the KDF; statically linked
  (musl + static libsodium).
- The internet-facing data port is IPv4 only; the server <-> client control channel can
  run over IPv4 or IPv6. Single client only.
- Configuration files are ini.

## Build

```sh
make                    # downloads and builds the static libsodium on first run
                        # (needs musl-tools and network access)
make test               # end-to-end tests, all on 127.0.0.1, no root needed
```

The result is a single static binary `udpforwarder`; just scp it to the target machine.

## Run

```sh
# server (the machine with the public address)
./udpforwarder server -c examples/server.ini

# client (the machine behind NAT)
./udpforwarder client -c examples/client.ini
```

The default config paths are `/etc/udpforwarder/server.ini` and
`/etc/udpforwarder/client.ini`.

### Kernel side: socket buffers

A UDP socket that runs out of buffer silently drops datagrams, and the kernel
default (`net.core.rmem_default`, 208 KiB on most systems) is far too small for a
burst of forwarded traffic. The forwarder therefore asks for 4 MiB on every UDP
socket it creates and logs the size it actually got:

```
[INFO] data: socket buffers rcv=8388608 snd=8388608
```

The kernel doubles the request, so granting 4 MiB needs `rmem_max`/`wmem_max` of at
least 8 MiB. If the request is clamped the forwarder says so at start-up:

```
[WARN] data: asked for 4194304 bytes of socket buffer but only got rcv=425984 snd=425984;
       net.core.rmem_max/wmem_max is probably too low
```

Run both ends with at least:

```sh
sysctl -w net.core.rmem_max=16777216 net.core.wmem_max=16777216   # > 2x the requested 4 MiB
sysctl -w net.core.rmem_default=1048576 net.core.wmem_default=1048576
sysctl -w net.core.netdev_max_backlog=8192
```

Put it in `/etc/sysctl.d/99-udp-performance.conf` to make it survive a reboot. Check
the effect on a live system with `ss -uapnmi` (look at `rb=`/`tb=` in the `skmem`
line) and with the per-socket drop counter, the last column of `/proc/net/udp`.

### server config

| Key | Meaning | Default |
| --- | --- | --- |
| `server.bind` | bind address of the data port, IPv4 only, `0.0.0.0` means all interfaces | `0.0.0.0` |
| `server.control_bind` | bind address of the control port, IPv4 or IPv6, `::` serves both | value of `server.bind` |
| `server.control_port` | control port (handshake/heartbeat/return traffic) | required |
| `server.data_port` | data port (internet traffic) | required |
| `server.client_idle_timeout` | forget the client control address after this many seconds without a handshake | 180 |
| `server.duplicate_copies` | how many times every datagram is sent to the client (1 disables duplication and dedup) | 2 |
| `server.duplicate_delay_ms` | gap between two copies, in milliseconds | 50 |
| `key.psk` | pre-shared key, see below | required |

### client config

| Key | Meaning | Default |
| --- | --- | --- |
| `client.server_host` | IPv4 or IPv6 address literal of the server (`203.0.113.10`, `2001:db8::1`, `[2001:db8::1]`) | required |
| `client.server_control_port` | server control port | required |
| `client.local_service_host` | local service address, IPv4 only | `127.0.0.1` |
| `client.local_service_port` | local service port | required |
| `client.heartbeat_interval` | heartbeat (handshake) interval in seconds | 30 |
| `client.mapping_idle_timeout` | drop a mapping after this many idle seconds | 120 |
| `client.max_mappings` | upper bound of the mapping table | 1024 |
| `client.duplicate_copies` | how many times every datagram is sent to the server (1 disables duplication and dedup) | 2 |
| `client.duplicate_delay_ms` | gap between two copies, in milliseconds | 50 |

`key.psk` accepts two forms: 64 hex characters (recommended, `openssl rand -hex 32`) are
used as a 32-byte raw key; anything else is treated as a passphrase (at least 16
characters) and stretched to 32 bytes with blake2b. Both ends must match.

### Key derivation

```
master = hex_decode(psk)            or  blake2b(psk)            # passphrase case
key    = crypto_kdf_derive_from_key(32, id=1, context="udpfwd01", master)
```

`key` is the HMAC-SHA256 key used for handshakes and ACKs.

## Protocol

The first byte of every message on the control port is a type. Timestamps are 8-byte
big-endian Unix seconds, MACs are the raw 32 bytes of HMAC-SHA256.

| Message | Direction | Format |
| --- | --- | --- |
| handshake | client -> server | `0x00 \| ts(8) \| hmac(ts)(32)`, 41 bytes |
| handshake reply | server -> client | `0x02 \| our ts(8) \| server ts(8) \| hmac(both ts)(32)`, 49 bytes |
| data | both ways | `0x01 \| ipv4(4) \| port(2) \| payload` |
| data with sequence number | both ways | `0x03 \| seq(4) \| ipv4(4) \| port(2) \| payload` |

Flow:

1. The client handshakes right after start-up, then once every `heartbeat_interval`
   (30 seconds by default) as a heartbeat.
2. The server checks the MAC and the timestamp (at most 60 seconds away from its own
   clock), records that UDP source address as the client control address and replies
   with a `0x02` ACK (echoing the client ts, carrying its own ts).
3. The client checks the ACK's MAC, the server timestamp window, and that the echoed ts
   is one it recently sent; only then is the link considered up. Three heartbeat periods
   without an ACK are treated as a broken link and trigger a reconnecting handshake.
4. An internet client sends a datagram to `data_port`; the server prefixes it with the
   source `ipv4+port` header and sends it to the client control address.
5. The client allocates an ephemeral port on `127.0.0.1` for every source `ipv4+port`
   and talks to that source one-to-one; replies from the local service get the same
   header and go back to the server control port as `0x01`.
6. The server strips the header and sends the payload from `data_port` to the matching
   internet client.
7. Mappings without traffic for `mapping_idle_timeout` (120 seconds by default) are
   closed and cleaned up.

Downstream data messages carry the `0x01` type byte so they can be told apart from ACKs
(`0x02`) without ambiguity on the same control port.

### Redundant sending and duplicate suppression

International links (and policers in general) drop single datagrams. The forwarder
therefore sends every datagram more than once over the client <-> server link:
the first copy immediately, the rest `duplicate_delay_ms` apart (50 ms by default,
one copy every 50 ms after the first). All copies carry the same 32-bit sequence
number, and the receiver remembers the numbers it admitted recently, so a copy
that shows up twice is dropped before it reaches the local service or the internet
client. That memory is bounded both by count and by age: at most 4096 numbers are
remembered (the oldest is evicted first), and a number is forgotten 5 seconds
after it was seen (`UFW_DEDUP_RING` / `UFW_DEDUP_MAX_AGE_MS` in `src/dedup.h`).
The count bound caps memory and scan cost at high packet rates. The age bound is
what lets the window recover on its own: sequence numbers are only meaningful
within one run of the sending process, so a peer that restarts - and starts
counting from 0 again - must not have its new traffic taken for a replay of the
old one. On a slow link the count bound alone would keep the previous run's
numbers around for many minutes. A copy only ever travels `duplicate_delay_ms`
behind the original, so 5 seconds is a very wide margin. (The count-only version of
this window deadlocked a live path when the client machine rebooted; see the incident
note below.)

Spacing the copies matters, and what matters is the total span `(copies - 1) *
duplicate_delay_ms`, not the number of copies. Measured on a 60 packets/s,
1000-byte echo flow over a QoS'd trans-Pacific link (raye <-> lap, 130 ms RTT),
300 packets per block, blocks interleaved so that slow drifts of the link hit
every setting equally:

| setting | span | blocks | median loss | worst block |
| --- | --- | --- | --- | --- |
| 1 copy (control) | 0 ms | 8 | 4.5% | 76.7% |
| 2 x 5 ms | 5 ms | 13 | 4.7% | 76.3% |
| 2 x 10 ms | 10 ms | 13 | 2.0% | 8.0% |
| 3 x 5 ms | 10 ms | 8 | 2.0% | 8.0% |
| 2 x 30 ms | 30 ms | 5 | 5.3% | 6.3% |
| 2 x 50 ms | 50 ms | 1 | 0.0% | 0.0% |
| 2 x 100 ms | 100 ms | 1 | 0.0% | 0.0% |

Two things are visible. The median barely moves, but the bad blocks do: with a
span below ~10 ms the link still produces blocks where 35-77% of the datagrams
are lost, because a burst of loss (or the rate limiter) lasts longer than the gap
and takes both copies. A span of 10 ms is enough to avoid those, and everything
above it looks alike - so the default is 50 ms, a few packet slots of margin over
the smallest span that worked, and the worst case added latency is one gap (only
a datagram whose first copy was lost waits for the second).

`duplicate_copies = 1` disables the whole mechanism and
falls back to the `0x01` format, which is also what to use when one end still runs
an older build (older builds do not know message type `0x03` and would drop it).
Message type `0x01` continues to be accepted in both directions, so a new receiver
works with an old sender without any configuration change.

The duplicate queue holds at most 1024 entries; if the loop ever stalls badly
enough to fill it, the extra copies are dropped (with a rate-limited warning) and
forwarding continues. Duplicate counts are logged at most once a minute:

```
[INFO] duplicate suppression: 118 copies dropped, 1174 datagrams forwarded
```

### Replay protection

The server only accepts a handshake whose timestamp is greater than the timestamp of the
last accepted handshake; replaying a captured handshake verbatim (including from a
different source address) therefore never yields an ACK. Side effect: if an attacker
sends a valid handshake with a far-future timestamp, the real client's heartbeats are
rejected (for at most 60 seconds) until they catch up, after which it heals itself.

### Security boundaries

- The control channel's integrity and the handshake authentication rely on HMAC, but the
  data payload itself is not encrypted (the design goal is port forwarding, not a VPN).
  If you need encryption, layer it on top or change the protocol.
- The data port is open to the internet, so anyone who can send packets to `data_port`
  can reach the local service behind the client. Use it together with a firewall and the
  local service's own access control.

## Incident: a restarted peer deadlocked the duplicate window (2026-12-16)

Deployment: server on `raye` (144.34.131.147, `la.nebula.moe`), second server on
`roze` (121.40.137.206, `sh.nebula.moe`), both clients on `lap` behind a NAT,
forwarding to a Factorio server on 127.0.0.1:34197.

Symptom: one of the two paths (`la`) stopped carrying traffic. Its Factorio client
could still receive, and `handshake with server succeeded (ACK received), link is up`
kept appearing every 30 seconds, but nothing it sent ever reached the server, and the
game disconnected shortly after joining. The other path (`sh`) was fine.

Diagnosis, in the order that actually narrowed it down:

1. Both ends alive, control channel healthy: the server's control port saw a
   handshake out of the client's port every 30 seconds and answered it, and the data
   port accepted the client's packets (nft `udp dport 34198 counter` ticking up).
2. The server's own counter was the giveaway. It logged
   `duplicate suppression: 290485 copies dropped (656 stale), 318887 datagrams forwarded`
   once a minute and `datagrams forwarded` had not moved since the previous evening,
   while `stale` kept growing. Every upstream datagram was being thrown away, quietly.
3. A capture on both ends pinned it to the server: internet -> data port -> control
   port -> client -> 127.0.0.1:34197 -> reply -> client -> control port all showed up,
   and the server logged nothing at all while swallowing the reply.
4. `stale` is the old sliding window's "more than 1024 behind the newest number" case.
   The client process on `lap` restarts whenever the machine reboots (daily), and a
   restarted sender starts counting from 0 again, while the server's window anchor was
   still at the previous run's total. On `sh` the anchor happened to be within 1024 of
   0, so it worked; on `la` it was 318887, so every datagram of the new run counted as
   stale. That is a deadlock, not a slow start: the datagrams being dropped are what
   would have moved the anchor forward.

What the window actually needs to be:

- Sequence numbers are only meaningful within one run of the sending process. Nothing
  in the protocol ties them to a session, and tying them to the handshake would not be
  enough on its own: a handshake can be lost, and a peer that restarts while its old
  numbers are still remembered collides with them.
- What the receiver wants to know is "did I forward this datagram a moment ago".
  A moment is bounded: a second copy never travels more than `duplicate_delay_ms` behind
  the original. So the memory is bounded by count *and* by age now
  (`UFW_DEDUP_RING` = 4096, `UFW_DEDUP_MAX_AGE_MS` = 5000): the count bound caps memory
  and scan cost at high packet rates, the age bound is what makes the window recover on
  its own after a restart, in at most five seconds and without needing anything from
  the peer. See "Redundant sending and duplicate suppression" above.

Operational notes that came out of this:

- Restarting both ends at once made the old window agree again, which is what got the
  path back that evening; restarting only the server would have broken the other
  direction just as thoroughly. With the current window the order does not matter.
- The forwarder's silence is the reason this took a while to find: a datagram dropped
  as a duplicate looks exactly like a datagram that never arrived. `stale` in the stats
  line was the only visible symptom, and it is gone now because the condition cannot
  happen any more.
- To test a path end to end without a game client, send a 16-byte ConnectionRequest to
  the data port and look for the server's 9-byte `Empty` reply: header byte `0x02`
  (flags: type = ConnectionRequest), 16-bit message id, 16-bit confirm count (0),
  `major`, `minor`, `patch` bytes, 32-bit build, 32-bit random request id - everything
  little-endian after the header byte. The layout is in Hornwitser's
  `factorio_dissector`; connecting directly to 127.0.0.1:34197 gives the same reply for
  comparison. This is what distinguished "the forwarder is broken" from "the game is
  refusing the client" (a real join additionally needs `require_user_verification` and
  the game password).

## Known limitations

- Only a single client; the server and client configs are a matched pair.
- When the client's NAT port changes, the server only learns the new target address on
  the next heartbeat (at most 30 seconds by default); downstream datagrams sent in the
  meantime hit the old port and are lost.
- The internet side is IPv4 only: the data port listens on IPv4 and the forwarding header
  is a 48-bit IPv4 address plus port. Only the server <-> client link may use IPv6.
- Host names are not resolved; addresses must be numeric literals.

## Layout

```
src/main.c     command line entry point
src/common.*   clocks, logging, rate-limited logging
src/ini.*      ini parser
src/proto.*    message formats, KDF, HMAC
src/dedup.*    memory of recently admitted sequence numbers (duplicate suppression)
src/dupsend.*  redundant sending with a delay between copies
src/server.c   server: control port + data port
src/client.c   client: mapping table + local service I/O
tests/test_forward.py  end-to-end tests
examples/*.ini example configs
```
