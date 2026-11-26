#if !defined(OGS_NGAP_INSIDE) && !defined(OGS_NGAP_COMPILATION)
#error "This header cannot be included directly."
#endif

#ifndef OGS_NGAP_MESSAGE_H
#define OGS_NGAP_MESSAGE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NGAP_NGAP_PDU ogs_ngap_message_t;

int ogs_ngap_decode(ogs_ngap_message_t *message, ogs_pkbuf_t *pkbuf);
ogs_pkbuf_t *ogs_ngap_encode(ogs_ngap_message_t *message);
void ogs_ngap_free(ogs_ngap_message_t *message);

#ifdef __cplusplus
}
#endif

#endif

