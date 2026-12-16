#include "common.h"

#include <arpa/inet.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

#include "ini.h"

#define RATELOG_INTERVAL_MS 5000

/* Bounds of the duplication settings: more than 8 copies of every datagram is
 * never useful, and a gap longer than a second adds more latency than it saves. */
#define DUP_COPIES_DEFAULT 2
#define DUP_COPIES_MAX 8
#define DUP_DELAY_MS_DEFAULT 50
#define DUP_DELAY_MS_MAX 1000

uint64_t ufw_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

int ufw_get_dup_config(const ini_t *ini, const char *section, unsigned *copies, uint64_t *delay_ms,
                       char *err, size_t errlen)
{
    unsigned long n;

    if (ini_get_uint(ini, section, "duplicate_copies", DUP_COPIES_DEFAULT, 1, DUP_COPIES_MAX,
                     &n) != 0) {
        snprintf(err, errlen, "%s.duplicate_copies must be within 1-%d", section, DUP_COPIES_MAX);
        return -1;
    }
    *copies = (unsigned)n;
    if (ini_get_uint(ini, section, "duplicate_delay_ms", DUP_DELAY_MS_DEFAULT, 0, DUP_DELAY_MS_MAX,
                     &n) != 0) {
        snprintf(err, errlen, "%s.duplicate_delay_ms must be within 0-%d", section,
                 DUP_DELAY_MS_MAX);
        return -1;
    }
    *delay_ms = (uint64_t)n;
    return 0;
}

uint64_t ufw_realtime_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec;
}

void ufw_log(const char *level, const char *fmt, ...)
{
    struct timespec ts;
    struct tm tm;
    char tbuf[32];
    va_list ap;

    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &tm);

    fprintf(stderr, "%s.%03ld [%s] ", tbuf, ts.tv_nsec / 1000000L, level);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

int ufw_set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        return -1;
    return 0;
}

int ufw_parse_addr(const char *host, int allow_v6, struct sockaddr_storage *ss, socklen_t *slen,
                   char *err, size_t errlen)
{
    char buf[INET6_ADDRSTRLEN + 2];
    size_t len;
    struct sockaddr_in *sin = (struct sockaddr_in *)ss;
    struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)ss;

    memset(ss, 0, sizeof(*ss));
    if (!host || *host == '\0') {
        snprintf(err, errlen, "address is missing");
        return -1;
    }

    /* also accept the bracketed form, as in "[::1]" */
    len = strlen(host);
    if (len >= 2 && host[0] == '[' && host[len - 1] == ']') {
        if (len - 2 >= sizeof(buf)) {
            snprintf(err, errlen, "address is too long");
            return -1;
        }
        memcpy(buf, host + 1, len - 2);
        buf[len - 2] = '\0';
        host = buf;
    }

    if (inet_pton(AF_INET, host, &sin->sin_addr) == 1) {
        sin->sin_family = AF_INET;
        *slen = sizeof(*sin);
        return 0;
    }
    if (allow_v6) {
        if (inet_pton(AF_INET6, host, &sin6->sin6_addr) == 1) {
            sin6->sin6_family = AF_INET6;
            *slen = sizeof(*sin6);
            return 0;
        }
        snprintf(err, errlen, "not a valid ipv4 or ipv6 address literal: %s", host);
        return -1;
    }
    snprintf(err, errlen, "not a valid ipv4 dotted decimal address (ipv6 is not allowed here): %s",
             host);
    return -1;
}

int ufw_parse_port(const char *str, uint16_t *port, char *err, size_t errlen)
{
    char *end = NULL;
    unsigned long v;

    if (!str || *str == '\0') {
        snprintf(err, errlen, "port is missing");
        return -1;
    }
    errno = 0;
    v = strtoul(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0' || v < 1 || v > 65535) {
        snprintf(err, errlen, "port is invalid: %s", str);
        return -1;
    }
    *port = (uint16_t)v;
    return 0;
}

void ufw_sockaddr_set_port(struct sockaddr_storage *ss, uint16_t port)
{
    if (ss->ss_family == AF_INET6)
        ((struct sockaddr_in6 *)ss)->sin6_port = htons(port);
    else
        ((struct sockaddr_in *)ss)->sin_port = htons(port);
}

const char *ufw_sockaddr_str(const struct sockaddr *sa, char *buf, size_t buflen)
{
    char host[INET6_ADDRSTRLEN] = {0};

    if (sa->sa_family == AF_INET6) {
        const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)sa;
        inet_ntop(AF_INET6, &sin6->sin6_addr, host, sizeof(host));
        snprintf(buf, buflen, "[%s]:%u", host, (unsigned)ntohs(sin6->sin6_port));
    } else {
        const struct sockaddr_in *sin = (const struct sockaddr_in *)sa;
        inet_ntop(AF_INET, &sin->sin_addr, host, sizeof(host));
        snprintf(buf, buflen, "%s:%u", host, (unsigned)ntohs(sin->sin_port));
    }
    return buf;
}

int ufw_sockaddr_eq(const struct sockaddr *a, const struct sockaddr *b)
{
    if (a->sa_family != b->sa_family)
        return 0;
    if (a->sa_family == AF_INET6) {
        const struct sockaddr_in6 *x = (const struct sockaddr_in6 *)a;
        const struct sockaddr_in6 *y = (const struct sockaddr_in6 *)b;
        return x->sin6_port == y->sin6_port &&
               memcmp(&x->sin6_addr, &y->sin6_addr, sizeof(x->sin6_addr)) == 0;
    }
    if (a->sa_family == AF_INET) {
        const struct sockaddr_in *x = (const struct sockaddr_in *)a;
        const struct sockaddr_in *y = (const struct sockaddr_in *)b;
        return x->sin_port == y->sin_port && x->sin_addr.s_addr == y->sin_addr.s_addr;
    }
    return 0;
}

void ufw_udp_set_buffers(int fd, const char *what)
{
    int want = UFW_SOCK_BUF;
    int rbuf = 0;
    int sbuf = 0;
    socklen_t len = sizeof(rbuf);

    (void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &want, sizeof(want));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &want, sizeof(want));
    if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rbuf, &len) < 0)
        rbuf = 0;
    len = sizeof(sbuf);
    if (getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sbuf, &len) < 0)
        sbuf = 0;

    /* The kernel reports twice the requested size, so compare against that. */
    if (rbuf < want || sbuf < want)
        log_warn("%s: asked for %d bytes of socket buffer but only got rcv=%d snd=%d; "
                 "net.core.rmem_max/wmem_max is probably too low", what, want, rbuf, sbuf);
    else
        log_info("%s: socket buffers rcv=%d snd=%d", what, rbuf, sbuf);
}

void ufw_ratelog_reset(struct ufw_ratelog *rl)
{
    rl->next_ms = 0;
    rl->count = 0;
}

void ufw_ratelog_emit(struct ufw_ratelog *rl, const char *level, const char *fmt, ...)
{
    uint64_t now = ufw_mono_ms();
    char msg[256];
    va_list ap;

    rl->count++;
    if (now < rl->next_ms)
        return;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    if (rl->count > 1)
        ufw_log(level, "%s (%llu times since the last output)", msg, (unsigned long long)rl->count);
    else
        ufw_log(level, "%s", msg);
    rl->count = 0;
    rl->next_ms = now + RATELOG_INTERVAL_MS;
}
