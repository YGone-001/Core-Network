#ifndef EMM_HANDLER_H
#define EMM_HANDLER_H

#include "mme-context.h"

#ifdef __cplusplus
extern "C" {
#endif

int emm_handle_attach_request(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_attach_request_t *attach_request, ogs_pkbuf_t *pkbuf);
int emm_handle_attach_complete(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_attach_complete_t *attach_complete);

int emm_handle_authentication_response(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_authentication_response_t *authentication_response);

int emm_handle_identity_response(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_identity_response_t *identity_response);

int emm_handle_detach_request(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_detach_request_from_ue_t *detach_request);

int emm_handle_service_request(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_service_request_t *service_request);

int emm_handle_tau_request(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_tracking_area_update_request_t *tau_request,
        ogs_pkbuf_t *pkbuf);

int emm_handle_extended_service_request(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_extended_service_request_t *extended_service_request);

int emm_handle_security_mode_complete(
        enb_ue_t *enb_ue, mme_ue_t *mme_ue,
        ogs_nas_eps_security_mode_complete_t *security_mode_complete);

bool emm_tau_request_ue_comes_from_gb_or_iu(
        const ogs_nas_eps_tracking_area_update_request_t *tau_request);

#ifdef __cplusplus
}
#endif

#endif /* EMM_HANDLER_H */
