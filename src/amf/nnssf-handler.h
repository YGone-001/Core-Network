#ifndef AMF_NNSSF_HANDLER_H
#define AMF_NNSSF_HANDLER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "context.h"

int amf_nnssf_nsselection_handle_get(
        amf_ue_t *amf_ue, ran_ue_t *ran_ue, amf_sess_t *sess,
        int state, ogs_sbi_message_t *recvmsg);

#ifdef __cplusplus
}
#endif

#endif /* AMF_NNSSF_HANDLER_H */
