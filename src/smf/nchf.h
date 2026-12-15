#ifndef SMF_NCHF_H
#define SMF_NCHF_H

#include "ogs-diameter-gy.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct smf_sess_s smf_sess_t;

typedef struct smf_nchf_message_s {
    ogs_diam_gy_message_t *gy_message;
    char ref[128];
    char producer_id[64];
    char target_apiroot[256];
    char op_id[65];
    uint32_t seq;
} smf_nchf_message_t;

int smf_nchf_init(void);
void smf_nchf_final(void);

void smf_nchf_adopt(smf_sess_t *sess, const smf_nchf_message_t *msg);
bool smf_nchf_start_release(smf_sess_t *sess);
void smf_nchf_on_pfcp_result(smf_sess_t *sess, bool success);
void smf_nchf_detached_cleanup(const char *op_id);

#ifdef __cplusplus
}
#endif

#endif /* SMF_NCHF_H */
