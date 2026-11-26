#ifndef OGS_TUN_H
#define OGS_TUN_H

#include "proto/ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * OGS_TUN_MAX_HEADROOM(16bytes)
 *
 * Linux
 * - ogs_tun_read(16bytes)
 *   OGS_GTPV1U_5GC_HEADER_LEN(16bytes)
 * - ogs_tun_write(0bytes)
 *   No Need for headroom
 *
 * Mac OS X
 * - ogs_tun_read(12bytes)
 *   OGS_GTPV1U_5GC_HEADER_LEN(16bytes) - Null/Loopback(4bytes)
 * - ogs_tun_write(4bytes)
 *   Null/Loopback(4bytes)
 *
 * So, we'll just use 12bytes.
 */
#define OGS_TUN_MAX_HEADROOM 16

ogs_socket_t ogs_tun_open(char *ifname, int maxlen, int is_tap);
int ogs_tun_set_ip(char *ifname, ogs_ipsubnet_t *gw,  ogs_ipsubnet_t *sub);

ogs_pkbuf_t *ogs_tun_read(ogs_socket_t fd, ogs_pkbuf_pool_t *packet_pool);
int ogs_tun_write(ogs_socket_t fd, ogs_pkbuf_t *pkbuf);

#ifdef __cplusplus
}
#endif

#endif /* OGS_TUN_H */
