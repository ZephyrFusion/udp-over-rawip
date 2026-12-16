/* Small shared helpers: clocks, logging, socket setup. */
#ifndef UFW_COMMON_H
#define UFW_COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "ini.h"

#define UFW_VERSION "1.0.0"

/* Max size of a single UDP datagram (IPv4 UDP payload limit). */
#define UFW_MAX_PKT 65535

/* Monotonic clock in milliseconds, used for timeouts and activity tracking. */
uint64_t ufw_mono_ms(void);

/* Wall clock in seconds, used for handshake timestamps of the control protocol. */
uint64_t ufw_realtime_s(void);

void ufw_log(const char *level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#define log_info(...)  ufw_log("INFO", __VA_ARGS__)
#define log_warn(...)  ufw_log("WARN", __VA_ARGS__)
#define log_error(...) ufw_log("ERROR", __VA_ARGS__)

int ufw_set_nonblock(int fd);

/* Parses a numeric address literal into ss. IPv4 dotted decimal is always
 * accepted; when allow_v6 is set, IPv6 literals ("::1", "[::1]") are accepted
 * too. On failure -1 is returned and err holds the reason. */
int ufw_parse_addr(const char *host, int allow_v6, struct sockaddr_storage *ss,
                   socklen_t *slen, char *err, size_t errlen);

/* Parses a decimal port number in 1-65535. Returns -1 with the reason in err. */
int ufw_parse_port(const char *str, uint16_t *port, char *err, size_t errlen);

void ufw_sockaddr_set_port(struct sockaddr_storage *ss, uint16_t port);

/* Formats an IPv4/IPv6 sockaddr as "1.2.3.4:53" / "[::1]:53". buf should hold at
 * least 48 bytes. */
const char *ufw_sockaddr_str(const struct sockaddr *sa, char *buf, size_t buflen);

/* Compares family, address and port of two sockaddrs. */
int ufw_sockaddr_eq(const struct sockaddr *a, const struct sockaddr *b);

/* Asks the kernel for UFW_SOCK_BUF bytes of send and receive buffer on a UDP
 * socket. Datagram sockets drop silently when they run out of buffer, and the
 * system default (208 KiB) is far too small for bursty traffic, so ask for it
 * explicitly instead of relying on net.core.{r,w}mem_default. The kernel clamps
 * the request to net.core.{r,w}mem_max and doubles the value it reports back;
 * the effective size is logged. Never fatal. */
#define UFW_SOCK_BUF (4 * 1024 * 1024)
void ufw_udp_set_buffers(int fd, const char *what);

/* Redundant sending (see dupsend.h): reads <section>.duplicate_copies (how many
 * times every datagram is sent, default 2, 1 disables duplication) and
 * <section>.duplicate_delay_ms (gap between two copies, default 50 ms).
 * Returns -1 when either value is missing/invalid, with the reason in err. */
int ufw_get_dup_config(const ini_t *ini, const char *section, unsigned *copies, uint64_t *delay_ms,
                       char *err, size_t errlen);

/* Rate-limited logging: a given message is emitted at most once per interval_ms,
 * with the number of suppressed occurrences appended. */
struct ufw_ratelog {
    uint64_t next_ms;
    uint64_t count;
};

void ufw_ratelog_reset(struct ufw_ratelog *rl);
void ufw_ratelog_emit(struct ufw_ratelog *rl, const char *level, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif /* UFW_COMMON_H */
