#if !defined(OGS_S1AP_INSIDE) && !defined(OGS_S1AP_COMPILATION)
#error "This header cannot be included directly."
#endif

#ifndef OGS_S1AP_MESSAGE_H
#define OGS_S1AP_MESSAGE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct S1AP_S1AP_PDU ogs_s1ap_message_t;

int ogs_s1ap_decode(ogs_s1ap_message_t *message, ogs_pkbuf_t *pkbuf);
ogs_pkbuf_t *ogs_s1ap_encode(ogs_s1ap_message_t *message);
void ogs_s1ap_free(ogs_s1ap_message_t *message);

#ifdef __cplusplus
}
#endif

#endif

