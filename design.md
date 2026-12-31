# Raw IPv4 link

Each process uses a Linux SOCK_RAW socket, bound to control_bind. The client
connects to server_host. The server remembers one authenticated client IPv4.
Linux supplies the outer IPv4 header; receivers strip the header including options.
There is no transport port. All inner messages use the original PSK derivation.

The raw payload is `masked_message || tag`. The 16-byte tag is keyed BLAKE2b
of the masked message. The 32-byte key comes from crypto_kdf_derive_from_key
using the handshake key, context `rawip001` and subkey ID `2 * ip_protocol + d`,
where d=1 for client to server and 0 for server to client. Authentication does
not encrypt the data or guarantee replay protection.

The client sends 0x00, the current timestamp, and the
HMAC of that timestamp. On receipt the server verifies the HMAC and the timestamp (must be
within 1 minute) and records the client IPv4 address, then
replies with a 0x02 ACK (echoed client timestamp + server timestamp + HMAC). The client
sends a handshake every 30 seconds as a heartbeat, which confirms the link is alive.

The UDP port is the data port. Clients on the internet send packets to this port as
usual. The server prefixes the payload with a 48-bit IPv4 address + port header and sends
it to the client via raw IPv4. The client emulates the different clients with
127.0.0.1 sockets, talks to the local udp service, then takes the replies of the udp
server, prefixes them with 0x01 and the 48-bit IPv4 address + port header, and sends them
to the server raw link; the server forwards them back through the data port to the
internet client.

Every datagram on the raw link is sent `client.duplicate_copies` /
`server.duplicate_copies` times (default 2), `*_duplicate_delay_ms` apart
(default 50 ms). All copies carry the same 32-bit sequence number, so the receiver
can drop the repeats: it remembers the numbers it admitted in the last 5 seconds,
at most 4096 of them (the oldest one is evicted first, an expired one at once).
Both bounds are needed - the count bound caps the work at high packet rates, the
age bound is what lets the window recover after a peer restarts and starts
counting from 0 again. With
`duplicate_copies = 1` the sequence number is left out and every datagram is sent
once, which keeps the wire format compatible with older builds.

All inner messages are XOR-masked on the wire: every byte is XORed with `0xA5` (0b10100101)
before sending and restored on receipt. This is a transport-layer detail only;
the message formats below describe the unmasked protocol.

The first byte of every message on the raw link is a type, so data messages from the
server to the client also carry a 0x01 prefix (0x01 + 48-bit header + payload) so that they
can be told apart from the 0x02 ACK.

The client keeps a mapping from 127.0.0.1 port to ipv4+port. Ports idle for 2 minutes must
have their mapping removed.

The internet-facing side is IPv4 only: the data port listens on IPv4 and the forwarding
header is a 48-bit IPv4 address plus port. The raw link is IPv4 only as well.

# Requirements

Plain C.
Networking with epoll only.
Crypto library: libsodium only.
Config files in ini.
Static linking, musl as libc.
libsodium built from source into a static library.
