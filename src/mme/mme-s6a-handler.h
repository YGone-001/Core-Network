#ifndef MME_S6A_HANDLER_H
#define MME_S6A_HANDLER_H

#include "mme-context.h"

#ifdef __cplusplus
extern "C" {
#endif

uint8_t mme_s6a_handle_aia(
        mme_ue_t *mme_ue, ogs_diam_s6a_message_t *s6a_message);
uint8_t mme_s6a_handle_ula(
        mme_ue_t *mme_ue, ogs_diam_s6a_message_t *s6a_message);
uint8_t mme_s6a_handle_pua(
        mme_ue_t *mme_ue, ogs_diam_s6a_message_t *s6a_message);
uint8_t mme_s6a_handle_idr(
        mme_ue_t *mme_ue, ogs_diam_s6a_message_t *s6a_message);
void mme_s6a_handle_clr(
        mme_ue_t *mme_ue, ogs_diam_s6a_message_t *s6a_message);

#ifdef __cplusplus
}
#endif

#endif /* MME_S6A_HANDLER_H */
