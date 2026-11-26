#ifndef SEPP_N32C_BUILD_H
#define SEPP_N32C_BUILD_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

ogs_sbi_request_t *sepp_n32c_handshake_build_security_capability_request(
        sepp_node_t *sepp_node, bool none);

#ifdef __cplusplus
}
#endif

#endif /* SEPP_N32C_BUILD_H */
