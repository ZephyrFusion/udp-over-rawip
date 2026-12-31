#ifndef UFW_RAWIP_H
#define UFW_RAWIP_H
#include "common.h"
#include "proto.h"

struct raw_link {
    int protocol;
    unsigned char txkey[32], rxkey[32];
};

int raw_open(struct raw_link *link, const ini_t *ini, const char *section,
             const char *local, const unsigned char key[FWD_KEY_LEN]);
ssize_t raw_send(const struct raw_link *link, int fd, const uint8_t *buf, size_t len,
                 struct sockaddr_storage *dst);
/* buf has UFW_MAX_PKT bytes. Returns zero for invalid or unauthenticated packets. */
ssize_t raw_recv(const struct raw_link *link, int fd, uint8_t *buf, struct sockaddr_storage *src);
#endif
