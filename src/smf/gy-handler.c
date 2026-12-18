/* Gy Interface, 3GPP TS 32.299
 * Copyright (C) 2019 by Sukchan Lee <acetcom@gmail.com>
 * Copyright (C) 2022 by sysmocom - s.f.m.c. GmbH <info@sysmocom.de>
 *
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "context.h"
#include "gtp-path.h"
#include "pfcp-path.h"
#include "gy-handler.h"
#include "binding.h"
#include "nchf-response.h"

static void urr_update_volume_apply(smf_sess_t *sess, ogs_pfcp_urr_t *urr,
        ogs_diam_gy_message_t *gy_message, bool granted_present,
        uint64_t granted, uint32_t threshold)
{
    if (granted_present || threshold) {
        urr->meas_method |= OGS_PFCP_MEASUREMENT_METHOD_VOLUME;
        ogs_assert(sess->pfcp_node);
        if (sess->pfcp_node->up_function_features.mnop)
            urr->meas_info.mnop = 1;
    } else {
        urr->meas_method &= ~OGS_PFCP_MEASUREMENT_METHOD_VOLUME;
    }

    /* Volume Quota */
    if (granted_present) {
        ogs_debug("Adding Volume Quota total_octets=%" PRIu64, granted);
        urr->rep_triggers.volume_quota = 1;
        urr->vol_quota.tovol = 1;
        urr->vol_quota.total_volume = granted;
    } else {
        urr->rep_triggers.volume_quota = 0;
        urr->vol_quota.tovol = 0;
        urr->vol_quota.total_volume = 0;
    }

    /* Volume Threshold, requires Volume Quota for calculations */
    if (threshold && granted_present && granted >= threshold) {
        ogs_debug("Adding Volume Threshold total_octets=%" PRIu32, threshold);
        urr->rep_triggers.volume_threshold = 1;
        urr->vol_threshold.tovol = 1;
        urr->vol_threshold.total_volume = granted - threshold;
    } else {
        urr->rep_triggers.volume_threshold = 0;
        urr->vol_threshold.tovol = 0;
        urr->vol_threshold.total_volume = 0;
    }
}

static void urr_update_volume(smf_sess_t *sess, ogs_pfcp_urr_t *urr,
        ogs_diam_gy_message_t *gy_message)
{
    urr_update_volume_apply(sess, urr, gy_message,
            gy_message->cca.granted.cc_total_octets_present,
            gy_message->cca.granted.cc_total_octets,
            gy_message->cca.volume_threshold);
}

/*
 * Convert the OCS grant into the remaining PFCP entitlement at the moment the
 * renewal is installed. Usage already reported to SMF after the baseline that
 * OCS settled (during the Update round trip) consumes part of the new grant;
 * with the UPF measuring the new quota from its last acknowledged report, this
 * prevents any in-flight or reported byte from being promised twice.
 */
static void urr_effective_volume(smf_sess_t *sess,
        ogs_diam_gy_message_t *gy_message, uint64_t *effective,
        uint32_t *threshold)
{
    uint64_t granted = gy_message->cca.granted.cc_total_octets;

    *effective = granted;
    *threshold = gy_message->cca.volume_threshold;
    if (!gy_message->cca.granted.cc_total_octets_present)
        return;
    *effective = smf_nchf_effective_grant(granted,
            sess->gy.ul_octets, sess->gy.dl_octets,
            sess->gy.last_report.ul_octets,
            sess->gy.last_report.dl_octets,
            *threshold, threshold);
}

static void urr_update_time(smf_sess_t *sess, ogs_pfcp_urr_t *urr, ogs_diam_gy_message_t *gy_message)
{
    uint32_t time_quota;

    if (sess->pfcp_node->up_function_features.vtime) {
        if (gy_message->cca.validity_time > 0) {
            urr->rep_triggers.quota_validity_time = 1;
            urr->quota_validity_time = gy_message->cca.validity_time;
        } else {
            urr->rep_triggers.quota_validity_time = 0;
            urr->quota_validity_time = 0;
        }
        time_quota = gy_message->cca.granted.cc_time_present ? gy_message->cca.granted.cc_time : 0;
    } else {
        /* Store Validity Time as Volume Quota (if not longer than Volume Quota) */
        if (gy_message->cca.validity_time && (gy_message->cca.granted.cc_time_present && gy_message->cca.granted.cc_time > 0))
            time_quota = (gy_message->cca.validity_time <= gy_message->cca.granted.cc_time) ?
                             gy_message->cca.validity_time : gy_message->cca.granted.cc_time;
        else if (gy_message->cca.validity_time)
            time_quota = gy_message->cca.validity_time;
        else if (gy_message->cca.granted.cc_time_present && gy_message->cca.granted.cc_time > 0)
            time_quota = gy_message->cca.granted.cc_time;
        else
            time_quota = 0;
    }

    if (gy_message->cca.validity_time || time_quota || gy_message->cca.time_threshold) {
        urr->meas_method |= OGS_PFCP_MEASUREMENT_METHOD_DURATION;
        urr->meas_info.istm  = 1;
    } else {
        urr->meas_info.istm  = 0;
        urr->meas_method &= ~OGS_PFCP_MEASUREMENT_METHOD_DURATION;
    }

    /* Time Quota */
    if (time_quota) {
        ogs_debug("Adding Time Quota secs=%" PRIu32, time_quota);
        urr->rep_triggers.time_quota = 1;
        urr->time_quota = time_quota;
    } else {
        urr->rep_triggers.time_quota = 0;
        urr->time_quota = 0;
    }

    /* Time Threshold, requires Time Quota for calculations */
    if (gy_message->cca.time_threshold &&
        time_quota >= gy_message->cca.time_threshold) {
        ogs_debug("Adding Time Threshold secs=%" PRIu32, gy_message->cca.time_threshold);
        urr->rep_triggers.time_threshold = 1;
        urr->time_threshold = (time_quota - gy_message->cca.time_threshold);
    } else {
        urr->rep_triggers.time_threshold = 0;
        urr->time_threshold = 0;
    }
}

/* Returns ER_DIAMETER_SUCCESS on success, Diameter error code on failue.
 * Upon failure, CCR-Terminate is needed based on "need_termination" value (this
 * may happen eg. if messaged RC is successful but MSCC RC is rejected). */
uint32_t smf_gy_handle_cca_initial_request(
        smf_sess_t *sess, ogs_diam_gy_message_t *gy_message,
        ogs_gtp_xact_t *gtp_xact,
        bool *need_termination)
{
    smf_ue_t *smf_ue;
    smf_bearer_t *bearer;

    ogs_assert(sess);
    ogs_assert(gy_message);
    ogs_assert(gtp_xact);
    ogs_assert(need_termination);

    smf_ue = smf_ue_find_by_id(sess->smf_ue_id);
    ogs_assert(smf_ue);

    ogs_debug("[Gy CCA Initial]");
    ogs_debug("    SGW_S5C_TEID[0x%x] PGW_S5C_TEID[0x%x]",
            sess->sgw_s5c_teid, sess->smf_n4_teid);

    *need_termination = false;
    if (gy_message->result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("Gy CCA Initial Diameter failure: res=%u",
            gy_message->result_code);
        return gy_message->err ? *gy_message->err :
                                 ER_DIAMETER_AUTHENTICATION_REJECTED;
    }
    if (gy_message->cca.result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("Gy CCA Initial Diameter Multiple-Services-Credit-Control Result-Code=%u",
            gy_message->cca.result_code);
        /* Message RC was successful but MSCC was rejected. The session needs to
         * be tear down through CCR-T: */
        *need_termination = true;
        return gy_message->cca.err ? *gy_message->cca.err :
                                     ER_DIAMETER_AUTHENTICATION_REJECTED;
    }

    bearer = smf_default_bearer_in_sess(sess);
    ogs_assert(bearer);

    if (!bearer->urr)
        bearer->urr = ogs_pfcp_urr_add(&sess->pfcp);
    ogs_assert(bearer->urr);

    /* Configure based on what we received from OCS: */
    urr_update_time(sess, bearer->urr, gy_message);
    urr_update_volume(sess, bearer->urr, gy_message);
    sess->gy.final_unit = gy_message->cca.final.cc_final_action_present;

    if (sess->gy.final_unit) {
        ogs_info("[Gy FUI] CCA-I imsi=%s dnn=%s "
                 "final_unit_action=%d granted=%" PRIu64 " "
                 "action=mark_final_unit",
                smf_ue->imsi_bcd, sess->session.name,
                gy_message->cca.final.cc_final_action,
                gy_message->cca.granted.cc_total_octets_present ?
                    gy_message->cca.granted.cc_total_octets : 0);
    }

    /* Associate acconting URR each direction PDR: */
    ogs_pfcp_pdr_associate_urr(bearer->ul_pdr, bearer->urr);
    ogs_pfcp_pdr_associate_urr(bearer->dl_pdr, bearer->urr);
    return ER_DIAMETER_SUCCESS;
}


uint32_t smf_gy_handle_cca_initial_request_5gc(
        smf_sess_t *sess, ogs_diam_gy_message_t *gy_message)
{
    smf_ue_t *smf_ue;
    smf_bearer_t *bearer;

    ogs_assert(sess);
    ogs_assert(gy_message);

    smf_ue = smf_ue_find_by_id(sess->smf_ue_id);
    ogs_assert(smf_ue);

    if (gy_message->result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("Nchf Create failure: res=%u", gy_message->result_code);
        return gy_message->err ? *gy_message->err :
                                 ER_DIAMETER_AUTHENTICATION_REJECTED;
    }
    if (gy_message->cca.result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("Nchf Create unit Result-Code=%u",
                gy_message->cca.result_code);
        return gy_message->cca.err ? *gy_message->cca.err :
                                     ER_DIAMETER_AUTHENTICATION_REJECTED;
    }

    bearer = smf_default_bearer_in_sess(sess);
    if (!bearer || !bearer->ul_pdr || !bearer->dl_pdr) {
        ogs_error("[%s:%d] No default QoS flow for Nchf Create",
                smf_ue->supi, sess->psi);
        return ER_DIAMETER_UNABLE_TO_COMPLY;
    }

    if (!bearer->urr)
        bearer->urr = ogs_pfcp_urr_add(&sess->pfcp);
    if (!bearer->urr) {
        ogs_error("[%s:%d] Cannot allocate URR for Nchf Create",
                smf_ue->supi, sess->psi);
        return ER_DIAMETER_UNABLE_TO_COMPLY;
    }

    urr_update_time(sess, bearer->urr, gy_message);
    urr_update_volume(sess, bearer->urr, gy_message);
    sess->gy.final_unit = gy_message->cca.final.cc_final_action_present;

    ogs_pfcp_pdr_associate_urr(bearer->ul_pdr, bearer->urr);
    ogs_pfcp_pdr_associate_urr(bearer->dl_pdr, bearer->urr);

    ogs_info("[Nchf Create] imsi=%s dnn=%s granted=%" PRIu64 " "
             "threshold=%u final_unit=%d",
            smf_ue->imsi_bcd, sess->session.name,
            gy_message->cca.granted.cc_total_octets_present ?
                gy_message->cca.granted.cc_total_octets : 0,
            gy_message->cca.volume_threshold, sess->gy.final_unit);
    return ER_DIAMETER_SUCCESS;
}

uint32_t smf_gy_handle_cca_update_request(
        smf_sess_t *sess, ogs_diam_gy_message_t *gy_message,
        ogs_pfcp_xact_t *pfcp_xact)
{
    ogs_pfcp_urr_t *urr = NULL;
    smf_bearer_t *bearer;
    int rv;
    uint64_t modify_flags = 0;
    ogs_pfcp_measurement_method_t prev_meas_method;
    ogs_pfcp_reporting_triggers_t prev_rep_triggers;
    ogs_pfcp_quota_validity_time_t prev_quota_validity_time;
    ogs_pfcp_time_quota_t prev_time_quota;
    ogs_pfcp_volume_threshold_t prev_vol_threshold;
    ogs_pfcp_time_threshold_t prev_time_threshold;

    ogs_assert(sess);
    ogs_assert(gy_message);
    ogs_assert(pfcp_xact);

    ogs_debug("[Gy CCA Update]");
    ogs_debug("    SGW_S5C_TEID[0x%x] PGW_S5C_TEID[0x%x]",
            sess->sgw_s5c_teid, sess->smf_n4_teid);

    if (gy_message->result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("Gy CCA Update Diameter failure: Result-Code=%u",
            gy_message->result_code);
        return gy_message->err ? *gy_message->err :
                                 ER_DIAMETER_AUTHENTICATION_REJECTED;
    }
    if (gy_message->cca.result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("Gy CCA Update Diameter Multiple-Services-Credit-Control Result-Code=%u",
            gy_message->cca.result_code);
        return gy_message->cca.err ? *gy_message->cca.err :
                                     ER_DIAMETER_AUTHENTICATION_REJECTED;
    }

    bearer = smf_default_bearer_in_sess(sess);
    ogs_assert(bearer);

    urr = bearer->urr;
    ogs_assert(urr);
    prev_meas_method = urr->meas_method;
    prev_rep_triggers = urr->rep_triggers;
    prev_quota_validity_time = urr->quota_validity_time;
    prev_time_quota = urr->time_quota;
    prev_vol_threshold = urr->vol_threshold;
    prev_time_threshold = urr->time_threshold;

    urr_update_time(sess, urr, gy_message);
    {
        uint64_t effective = 0;
        uint32_t threshold = 0;
        urr_effective_volume(sess, gy_message, &effective, &threshold);
        if (effective != gy_message->cca.granted.cc_total_octets)
            ogs_info("[Gy Update] effective grant=%" PRIu64
                     " (ocs=%" PRIu64 ")",
                    effective, gy_message->cca.granted.cc_total_octets);
        urr_update_volume_apply(sess, urr, gy_message,
                gy_message->cca.granted.cc_total_octets_present,
                effective, threshold);
    }
    sess->gy.final_unit = gy_message->cca.final.cc_final_action_present;

    if (sess->gy.final_unit) {
        smf_ue_t *smf_ue_local = smf_ue_find_by_id(sess->smf_ue_id);
        ogs_info("[Gy FUI] CCA-U imsi=%s dnn=%s "
                 "final_unit_action=%d granted=%" PRIu64 " "
                 "action=%s",
                smf_ue_local ? smf_ue_local->imsi_bcd : "?",
                sess->session.name,
                gy_message->cca.final.cc_final_action,
                gy_message->cca.granted.cc_total_octets_present ?
                    gy_message->cca.granted.cc_total_octets : 0,
                (gy_message->cca.granted.cc_total_octets_present &&
                 gy_message->cca.granted.cc_total_octets == 0) ?
                    "release_session" : "mark_final_unit");
    }

    /* Associate accounting URR each direction PDR: */
    ogs_pfcp_pdr_associate_urr(bearer->ul_pdr, urr);
    ogs_pfcp_pdr_associate_urr(bearer->dl_pdr, urr);

    if (urr->meas_method != prev_meas_method)
        modify_flags |= OGS_PFCP_MODIFY_URR_MEAS_METHOD;

    if (urr->rep_triggers.quota_validity_time != prev_rep_triggers.quota_validity_time ||
        urr->rep_triggers.time_quota != prev_rep_triggers.time_quota ||
        urr->rep_triggers.volume_quota != prev_rep_triggers.volume_quota ||
        urr->rep_triggers.time_threshold != prev_rep_triggers.time_threshold ||
        urr->rep_triggers.volume_threshold != prev_rep_triggers.volume_threshold)
        modify_flags |= OGS_PFCP_MODIFY_URR_REPORT_TRIGGER;

    if (urr->quota_validity_time != prev_quota_validity_time)
        modify_flags |= OGS_PFCP_MODIFY_URR_QUOTA_VALIDITY_TIME;

    if (urr->time_quota != prev_time_quota)
        modify_flags |= OGS_PFCP_MODIFY_URR_TIME_QUOTA;

    if (urr->vol_quota.tovol || urr->vol_quota.total_volume)
        modify_flags |= OGS_PFCP_MODIFY_URR_VOLUME_QUOTA;

    if (urr->time_threshold != prev_time_threshold)
        modify_flags |= OGS_PFCP_MODIFY_URR_TIME_THRESH;

    if (urr->vol_threshold.tovol != prev_vol_threshold.tovol ||
        urr->vol_threshold.total_volume != prev_vol_threshold.total_volume)
        modify_flags |= OGS_PFCP_MODIFY_URR_VOLUME_THRESH;

    /* Send PFCP Session Modification Request if we need to update the params. */
    if (modify_flags) {
        modify_flags |= OGS_PFCP_MODIFY_URR|OGS_PFCP_MODIFY_UL_ONLY;
        rv = smf_epc_pfcp_send_all_pdr_modification_request(
                sess, OGS_INVALID_POOL_ID, NULL, modify_flags,
                OGS_NAS_PROCEDURE_TRANSACTION_IDENTITY_UNASSIGNED,
                OGS_GTP1_CAUSE_REACTIACTION_REQUESTED);
        ogs_assert(rv == OGS_OK);
    }
    return ER_DIAMETER_SUCCESS;
}


uint32_t smf_gy_handle_cca_update_request_5gc(
        smf_sess_t *sess, ogs_diam_gy_message_t *gy_message,
        bool *pfcp_sent)
{
    smf_ue_t *smf_ue;
    smf_bearer_t *bearer;
    ogs_pfcp_urr_t *urr = NULL;
    uint64_t modify_flags = 0;
    int rv;
    ogs_pfcp_measurement_method_t prev_meas_method;
    ogs_pfcp_reporting_triggers_t prev_rep_triggers;
    ogs_pfcp_quota_validity_time_t prev_quota_validity_time;
    ogs_pfcp_time_quota_t prev_time_quota;
    ogs_pfcp_volume_threshold_t prev_vol_threshold;
    ogs_pfcp_time_threshold_t prev_time_threshold;

    ogs_assert(sess);
    ogs_assert(gy_message);
    if (pfcp_sent)
        *pfcp_sent = false;

    smf_ue = smf_ue_find_by_id(sess->smf_ue_id);
    ogs_assert(smf_ue);

    if (gy_message->result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("[Nchf Update] failure Result-Code=%u",
                gy_message->result_code);
        return gy_message->err ? *gy_message->err :
                                 ER_DIAMETER_AUTHENTICATION_REJECTED;
    }
    if (gy_message->cca.result_code != ER_DIAMETER_SUCCESS) {
        ogs_warn("[Nchf Update] unit Result-Code=%u",
                gy_message->cca.result_code);
        return gy_message->cca.err ? *gy_message->cca.err :
                                     ER_DIAMETER_AUTHENTICATION_REJECTED;
    }

    bearer = smf_default_bearer_in_sess(sess);
    if (!bearer || !bearer->urr || !bearer->ul_pdr || !bearer->dl_pdr) {
        ogs_error("[%s:%d] No URR/QoS flow for Nchf Update",
                smf_ue->supi, sess->psi);
        return ER_DIAMETER_UNABLE_TO_COMPLY;
    }
    urr = bearer->urr;

    sess->gy.final_unit = gy_message->cca.final.cc_final_action_present;
    if (gy_message->cca.granted.cc_total_octets_present &&
            gy_message->cca.granted.cc_total_octets == 0) {
        /* No positive replacement grant: never install a zero/empty quota
         * update or renew the UPF baseline. Keep UPF blocked on the old
         * baseline; termination (if FUI) happens through final deletion. */
        ogs_info("[Nchf Update] imsi=%s dnn=%s granted=0 threshold=%u "
                 "final_unit=%d action=no_pfcp_quota_install",
                smf_ue->imsi_bcd, sess->session.name,
                gy_message->cca.volume_threshold, sess->gy.final_unit);
        return ER_DIAMETER_SUCCESS;
    }

    prev_meas_method = urr->meas_method;
    prev_rep_triggers = urr->rep_triggers;
    prev_quota_validity_time = urr->quota_validity_time;
    prev_time_quota = urr->time_quota;
    prev_vol_threshold = urr->vol_threshold;
    prev_time_threshold = urr->time_threshold;

    urr_update_time(sess, urr, gy_message);
    {
        uint64_t effective = 0;
        uint32_t threshold = 0;
        urr_effective_volume(sess, gy_message, &effective, &threshold);
        if (effective != gy_message->cca.granted.cc_total_octets)
            ogs_info("[Nchf Update] effective grant=%" PRIu64
                     " (ocs=%" PRIu64 ")",
                    effective, gy_message->cca.granted.cc_total_octets);
        urr_update_volume_apply(sess, urr, gy_message,
                gy_message->cca.granted.cc_total_octets_present,
                effective, threshold);
    }
    sess->gy.final_unit = gy_message->cca.final.cc_final_action_present;

    ogs_pfcp_pdr_associate_urr(bearer->ul_pdr, urr);
    ogs_pfcp_pdr_associate_urr(bearer->dl_pdr, urr);

    if (urr->meas_method != prev_meas_method)
        modify_flags |= OGS_PFCP_MODIFY_URR_MEAS_METHOD;
    if (urr->rep_triggers.quota_validity_time != prev_rep_triggers.quota_validity_time ||
        urr->rep_triggers.time_quota != prev_rep_triggers.time_quota ||
        urr->rep_triggers.volume_quota != prev_rep_triggers.volume_quota ||
        urr->rep_triggers.time_threshold != prev_rep_triggers.time_threshold ||
        urr->rep_triggers.volume_threshold != prev_rep_triggers.volume_threshold)
        modify_flags |= OGS_PFCP_MODIFY_URR_REPORT_TRIGGER;
    if (urr->quota_validity_time != prev_quota_validity_time)
        modify_flags |= OGS_PFCP_MODIFY_URR_QUOTA_VALIDITY_TIME;
    if (urr->time_quota != prev_time_quota)
        modify_flags |= OGS_PFCP_MODIFY_URR_TIME_QUOTA;
    if (urr->vol_quota.tovol || urr->vol_quota.total_volume)
        modify_flags |= OGS_PFCP_MODIFY_URR_VOLUME_QUOTA;
    if (urr->time_threshold != prev_time_threshold)
        modify_flags |= OGS_PFCP_MODIFY_URR_TIME_THRESH;
    if (urr->vol_threshold.tovol != prev_vol_threshold.tovol ||
        urr->vol_threshold.total_volume != prev_vol_threshold.total_volume)
        modify_flags |= OGS_PFCP_MODIFY_URR_VOLUME_THRESH;

    ogs_info("[Nchf Update] imsi=%s dnn=%s granted=%" PRIu64 " "
             "threshold=%u final_unit=%d",
            smf_ue->imsi_bcd, sess->session.name,
            gy_message->cca.granted.cc_total_octets_present ?
                gy_message->cca.granted.cc_total_octets : 0,
            gy_message->cca.volume_threshold, sess->gy.final_unit);

    if (modify_flags) {
        modify_flags |= OGS_PFCP_MODIFY_URR | OGS_PFCP_MODIFY_UL_ONLY;
        rv = smf_5gc_pfcp_send_all_pdr_modification_request(
                sess, NULL, modify_flags, 0, 0);
        if (rv == OGS_OK && pfcp_sent)
            *pfcp_sent = true;
        if (rv != OGS_OK) {
            ogs_error("[%s:%d] Nchf Update PFCP modification failed",
                    smf_ue->supi, sess->psi);
            return ER_DIAMETER_UNABLE_TO_COMPLY;
        }
    }
    return ER_DIAMETER_SUCCESS;
}

uint32_t smf_gy_handle_cca_termination_request(
        smf_sess_t *sess, ogs_diam_gy_message_t *gy_message,
        ogs_gtp_xact_t *gtp_xact)
{
    ogs_assert(sess);
    ogs_assert(gy_message);

    ogs_debug("[SMF] Delete Session Response");
    ogs_debug("    SGW_S5C_TEID[0x%x] SMF_N4_TEID[0x%x]",
            sess->sgw_s5c_teid, sess->smf_n4_teid);

     return ER_DIAMETER_SUCCESS;
}

void smf_gy_handle_re_auth_request(
        smf_sess_t *sess, ogs_diam_gy_message_t *gy_message)
{
    /* TODO: find out what to do here */
}
