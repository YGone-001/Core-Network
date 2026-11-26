#ifndef SMF_NGAP_PATH_H
#define SMF_NGAP_PATH_H

#include "ngap-build.h"

#ifdef __cplusplus
extern "C" {
#endif

void ngap_send_to_n2sm(smf_sess_t *sess,
        ogs_sbi_stream_t *stream, int type, ogs_pkbuf_t *pkbuf);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NGAP_PATH_H */
