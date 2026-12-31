#include "rawip.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>

#define TAG_LEN 16

int raw_open(struct raw_link *link, const ini_t *ini, const char *section,
             const char *local, const unsigned char key[FWD_KEY_LEN])
{
    unsigned long proto;
    struct sockaddr_storage ss;
    socklen_t size;
    char err[128];
    int client = !strcmp(section, "client");
    if (ini_get(ini, section, client ? "server_control_port" : "control_port") ||
        ini_get_uint(ini, section, "ip_protocol", 253, 1, 254, &proto) != 0 ||
        proto == IPPROTO_TCP || proto == IPPROTO_UDP || proto == IPPROTO_ICMP) {
        log_error("[%s] use ip_protocol (1..254 except ICMP/TCP/UDP), not a control port", section);
        return -1;
    }
    if (ufw_parse_addr(local ? local : "0.0.0.0", 0, &ss, &size, err, sizeof(err))) {
        log_error("[%s] invalid control_bind: %s", section, err);
        return -1;
    }
    /* Separate directions and protocol numbers so a reflected frame is invalid. */
    link->protocol = (int)proto;
    if (crypto_kdf_derive_from_key(link->txkey, 32, proto * 2 + client, "rawip001", key) ||
        crypto_kdf_derive_from_key(link->rxkey, 32, proto * 2 + !client, "rawip001", key)) {
        log_error("[%s] raw IP key derivation failed", section);
        return -1;
    }
    int fd = socket(AF_INET, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, link->protocol);
    if (fd < 0) {
        log_error("[%s] raw IPv4 socket (requires CAP_NET_RAW): %s", section, strerror(errno));
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&ss, size) < 0) {
        log_error("[%s] control_bind: %s", section, strerror(errno));
        close(fd);
        return -1;
    }
    ufw_udp_set_buffers(fd, "raw IP link");
    return fd;
}

ssize_t raw_send(const struct raw_link *link, int fd, const uint8_t *buf, size_t len,
                 struct sockaddr_storage *dst)
{
    unsigned char tag[TAG_LEN];
    struct iovec vec[] = {{(void *)buf, len}, {tag, sizeof(tag)}};
    struct msghdr msg = {.msg_name = dst, .msg_namelen = dst ? sizeof(struct sockaddr_in) : 0,
                         .msg_iov = vec, .msg_iovlen = 2};
    if (crypto_generichash(tag, sizeof(tag), buf, len, link->txkey, sizeof(link->txkey))) {
        errno = EINVAL;
        return -1;
    }
    return sendmsg(fd, &msg, 0);
}

ssize_t raw_recv(const struct raw_link *link, int fd, uint8_t *buf, struct sockaddr_storage *src)
{
    unsigned char tag[TAG_LEN];
    socklen_t size = sizeof(*src);
    ssize_t n = recvfrom(fd, buf, UFW_MAX_PKT, 0, (struct sockaddr *)src, src ? &size : NULL);
    if (n < 0)
        return -1;
    /* Linux delivers the outer IPv4 header, including any options. */
    if (n < 20 || (buf[0] >> 4) != 4 || buf[9] != link->protocol)
        return 0;
    size_t hdr = (buf[0] & 15) * 4;
    if (hdr < 20 || (size_t)n <= hdr + TAG_LEN || ((buf[2] << 8) | buf[3]) != n)
        return 0;
    size_t len = (size_t)n - hdr - TAG_LEN;
    if (crypto_generichash(tag, sizeof(tag), buf + hdr, len, link->rxkey, sizeof(link->rxkey)) ||
        sodium_memcmp(tag, buf + hdr + len, sizeof(tag)))
        return 0;
    memmove(buf, buf + hdr, len);
    return (ssize_t)len;
}
