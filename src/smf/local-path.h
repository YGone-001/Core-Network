#ifndef SMF_LOCAL_PATH_H
#define SMF_LOCAL_PATH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

void smf_trigger_session_release(smf_sess_t *sess,
    ogs_sbi_stream_t *stream, int pfcp_trigger);

#ifdef __cplusplus
}
#endif

#endif /* SMF_LOCAL_PATH_H */
