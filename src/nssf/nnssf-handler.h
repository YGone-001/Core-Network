#ifndef NSSF_NNSSF_HANDLER_H
#define NSSF_NNSSF_HANDLER_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

bool nssf_nnrf_nsselection_handle_get_from_amf_or_vnssf(
        ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);
bool nssf_nnrf_nsselection_handle_get_from_hnssf(
        nssf_home_t *home,
        ogs_sbi_stream_t *stream, ogs_sbi_message_t *message);

#ifdef __cplusplus
}
#endif

#endif /* NSSF_NNSSF_HANDLER_H */
