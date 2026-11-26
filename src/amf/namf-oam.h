#ifndef AMF_NAMF_OAM_H
#define AMF_NAMF_OAM_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Namf_OAM API Handler
 *
 * OAM = Operations, Administration and Maintenance
 * Custom API for dynamic configuration management (not part of 3GPP standard)
 */
bool amf_namf_oam_handler(ogs_sbi_stream_t *stream, ogs_sbi_message_t *message, ogs_sbi_request_t *request);

/* Individual endpoint handlers */
bool namf_oam_handle_plmns_get(ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);
bool namf_oam_handle_plmns_post(ogs_sbi_stream_t *stream,
    ogs_sbi_message_t *message,
    ogs_sbi_request_t *request);

bool namf_oam_handle_plmns_delete(
    ogs_sbi_stream_t *stream,
    ogs_sbi_message_t *message);

bool namf_oam_handle_plmns_get_by_id(
    ogs_sbi_stream_t *stream,
    ogs_sbi_message_t *message);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NAMF_OAM_H */
