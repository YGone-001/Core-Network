#if !defined(OGS_S1AP_INSIDE) && !defined(OGS_S1AP_COMPILATION)
#error "This header cannot be included directly."
#endif

#ifndef OGS_S1AP_BUILD_H
#define OGS_S1AP_BUILD_H

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *ogs_s1ap_build_error_indication(
    S1AP_MME_UE_S1AP_ID_t *mme_ue_s1ap_id,
    S1AP_ENB_UE_S1AP_ID_t *enb_ue_s1ap_id,
    S1AP_Cause_PR group, long cause);

ogs_pkbuf_t *ogs_s1ap_build_s1_reset(
    S1AP_Cause_PR group, long cause,
    S1AP_UE_associatedLogicalS1_ConnectionListRes_t *partOfS1_Interface);

void ogs_s1ap_build_part_of_s1_interface(
    S1AP_UE_associatedLogicalS1_ConnectionListRes_t **list,
    uint32_t *mme_ue_s1ap_id,
    uint32_t *enb_ue_s1ap_id);

ogs_pkbuf_t *ogs_s1ap_build_s1_reset_ack(
    S1AP_UE_associatedLogicalS1_ConnectionListRes_t *partOfS1_Interface);

#ifdef __cplusplus
}
#endif

#endif /* OGS_S1AP_BUILD_H */
