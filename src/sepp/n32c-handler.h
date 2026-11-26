#ifndef SEPP_N32C_HANDLER_H
#define SEPP_N32C_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

bool sepp_n32c_handshake_handle_security_capability_request(
    sepp_node_t *sepp_node,
    ogs_sbi_stream_t *stream, ogs_sbi_message_t *recvmsg);
bool sepp_n32c_handshake_handle_security_capability_response(
    sepp_node_t *sepp_node, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* SEPP_N32C_HANDLER_H */
