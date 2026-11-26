#ifndef SMF_NAS_5GS_PATH_H
#define SMF_NAS_5GS_PATH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

void nas_5gs_send_to_gsm(
        smf_sess_t *sess, ogs_sbi_stream_t *stream, ogs_pkbuf_t *pkbuf);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NAS_5GS_PATH_H */
