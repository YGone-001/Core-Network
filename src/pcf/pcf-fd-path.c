/*
 * Copyright (C) 2019-2025 by Sukchan Lee <acetcom@gmail.com>
 *
 * This file is part of Open5GS.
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

#include "pcf-fd-path.h"
#include "sbi-path.h"

static struct disp_hdl *hdl_rx_aar = NULL;
static struct disp_hdl *hdl_rx_str = NULL;
static struct disp_hdl *hdl_rx_asr = NULL;

static int pcf_rx_aar_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act);
static int pcf_rx_str_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act);
static int pcf_rx_asr_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act);

static int pcf_rx_send_aaa(struct msg **msg, struct avp *avp,
        struct session *sess, uint32_t result_code);

/*
 * Build and send AAA (AA-Answer).
 *
 * Follows the PCRF pattern: fd_msg_new_answer_from_req() replaces *msg
 * with the answer in-place. The callback must not return with *msg still
 * pointing to the consumed request, or freeDiameter dispatch will crash.
 */
static int pcf_rx_send_aaa(struct msg **msg, struct avp *avp,
        struct session *sess, uint32_t result_code)
{
    struct avp *exp_result = NULL;
    struct avp *exp_result_code = NULL;
    union avp_value val;
    int ret;

    ogs_assert(msg && *msg);

    ret = fd_msg_new_answer_from_req(fd_g_config->cnf_dict, msg, 0);
    if (ret != 0) {
        ogs_error("fd_msg_new_answer_from_req() failed [%d]", ret);
        return ret;
    }

    /* Set Result-Code */
    ret = fd_msg_rescode_set(*msg,
            (char*)"DIAMETER_SUCCESS", NULL, NULL, 1);
    ogs_assert(ret == 0);

    /* Set Experimental-Result if error */
    if (result_code != 2001) {
        ret = fd_msg_avp_new(ogs_diam_experimental_result, 0, &exp_result);
        ogs_assert(ret == 0);

        ret = fd_msg_avp_new(ogs_diam_experimental_result_code, 0,
                &exp_result_code);
        ogs_assert(ret == 0);

        memset(&val, 0, sizeof(val));
        val.i32 = result_code;
        ret = fd_msg_avp_setvalue(exp_result_code, &val);
        ogs_assert(ret == 0);

        ret = fd_msg_avp_add(exp_result, MSG_BRW_LAST_CHILD, exp_result_code);
        ogs_assert(ret == 0);

        ret = fd_msg_avp_add(*msg, MSG_BRW_LAST_CHILD, exp_result);
        ogs_assert(ret == 0);
    }

    /* Set Origin-Host and Origin-Realm */
    ret = fd_msg_add_origin(*msg, 0);
    ogs_assert(ret == 0);

    /* Send answer - *msg is now the answer, clear local pointer */
    ret = fd_msg_send(msg, NULL, NULL);
    ogs_assert(ret == 0);

    return 0;
}

/* Helper: extract uint32 AVP value from a grouped AVP */
static int extract_u32(struct avp *parent, struct dict_object *what,
        uint32_t *out)
{
    int ret;
    struct avp *avpch = NULL;
    struct avp_hdr *hdr = NULL;

    ret = fd_avp_search_avp(parent, what, &avpch);
    if (ret == 0 && avpch) {
        ret = fd_msg_avp_hdr(avpch, &hdr);
        if (ret == 0 && hdr) {
            *out = hdr->avp_value->u32;
            return 0;
        }
    }
    return -1;
}

/*
 * Extract Media-Component-Description from AAR.
 * Parses Media-Component and its Media-Sub-Components.
 */
static int pcf_rx_extract_media_component(
        struct msg *msg, ogs_ims_data_t *ims_data)
{
    int ret;
    struct avp *avpch1 = NULL, *avpch2 = NULL, *avpch3 = NULL;
    struct avp_hdr *hdr = NULL;
    uint32_t u32val;

    ogs_media_component_t *media_comp = NULL;
    ogs_media_sub_component_t *media_sub = NULL;
    ogs_flow_t *flow = NULL;

    ret = fd_msg_search_avp(msg,
            ogs_diam_rx_media_component_description, &avpch1);
    if (ret != 0 || !avpch1) {
        ogs_error("No Media-Component-Description");
        return OGS_ERROR;
    }

    media_comp = &ims_data->media_component[ims_data->num_of_media_component];
    ims_data->num_of_media_component++;

    /* Extract Media-Component-Number */
    if (extract_u32(avpch1,
            ogs_diam_rx_media_component_number, &u32val) == 0)
        media_comp->media_component_number = u32val;

    /* Extract Media-Type */
    if (extract_u32(avpch1, ogs_diam_rx_media_type, &u32val) == 0)
        media_comp->media_type = u32val;

    /* Extract Max-Requested-Bandwidth-UL */
    if (extract_u32(avpch1,
            ogs_diam_rx_max_requested_bandwidth_ul, &u32val) == 0)
        media_comp->max_requested_bandwidth_ul = u32val;

    /* Extract Max-Requested-Bandwidth-DL */
    if (extract_u32(avpch1,
            ogs_diam_rx_max_requested_bandwidth_dl, &u32val) == 0)
        media_comp->max_requested_bandwidth_dl = u32val;

    /* Extract Min-Requested-Bandwidth-UL */
    if (extract_u32(avpch1,
            ogs_diam_rx_min_requested_bandwidth_ul, &u32val) == 0)
        media_comp->min_requested_bandwidth_ul = u32val;

    /* Extract Min-Requested-Bandwidth-DL */
    if (extract_u32(avpch1,
            ogs_diam_rx_min_requested_bandwidth_dl, &u32val) == 0)
        media_comp->min_requested_bandwidth_dl = u32val;

    /* Extract RR-Bandwidth */
    if (extract_u32(avpch1, ogs_diam_rx_rr_bandwidth, &u32val) == 0)
        media_comp->rr_bandwidth = u32val;

    /* Extract RS-Bandwidth */
    if (extract_u32(avpch1, ogs_diam_rx_rs_bandwidth, &u32val) == 0)
        media_comp->rs_bandwidth = u32val;

    /* Extract Flow-Status at Media-Component level */
    if (extract_u32(avpch1, ogs_diam_rx_flow_status, &u32val) == 0)
        media_comp->flow_status = u32val;

    /* Extract Media-Sub-Component(s) */
    ret = fd_msg_browse(avpch1, MSG_BRW_FIRST_CHILD, &avpch2, NULL);
    while (avpch2) {
        ret = fd_msg_avp_hdr(avpch2, &hdr);
        if (ret != 0) {
            fd_msg_browse(avpch2, MSG_BRW_NEXT, &avpch2, NULL);
            continue;
        }

        if (hdr->avp_code != OGS_DIAM_RX_AVP_CODE_MEDIA_SUB_COMPONENT) {
            fd_msg_browse(avpch2, MSG_BRW_NEXT, &avpch2, NULL);
            continue;
        }

        if (media_comp->num_of_sub >= OGS_MAX_NUM_OF_MEDIA_SUB_COMPONENT) {
            ogs_error("OVERFLOW media_comp->num_of_sub [%d]",
                    media_comp->num_of_sub);
            break;
        }

        media_sub = &media_comp->sub[media_comp->num_of_sub];

        /* Parse Media-Sub-Component children */
        ret = fd_msg_browse(avpch2, MSG_BRW_FIRST_CHILD, &avpch3, NULL);
        while (avpch3) {
            ret = fd_msg_avp_hdr(avpch3, &hdr);
            if (ret != 0) {
                fd_msg_browse(avpch3, MSG_BRW_NEXT, &avpch3, NULL);
                continue;
            }

            switch (hdr->avp_code) {
            case OGS_DIAM_RX_AVP_CODE_FLOW_NUMBER:
                media_sub->flow_number = hdr->avp_value->i32;
                break;
            case OGS_DIAM_RX_AVP_CODE_FLOW_USAGE:
                switch (hdr->avp_value->i32) {
                case OGS_DIAM_RX_FLOW_USAGE_NO_INFORMATION:
                    media_sub->flow_usage = OGS_FLOW_USAGE_NO_INFO;
                    break;
                case OGS_DIAM_RX_FLOW_USAGE_RTCP:
                    media_sub->flow_usage = OGS_FLOW_USAGE_RTCP;
                    break;
                case OGS_DIAM_RX_FLOW_USAGE_AF_SIGNALLING:
                    media_sub->flow_usage = OGS_FLOW_USAGE_AF_SIGNALLING;
                    break;
                default:
                    ogs_warn("Unknown flow usage = %d",
                            hdr->avp_value->i32);
                }
                break;
            case OGS_DIAM_RX_AVP_CODE_FLOW_DESCRIPTION:
                if (media_sub->num_of_flow >=
                        OGS_MAX_NUM_OF_FLOW_IN_MEDIA_SUB_COMPONENT) {
                    ogs_error("OVERFLOW sub->num_of_flow [%d]",
                            media_sub->num_of_flow);
                    break;
                }
                flow = &media_sub->flow[media_sub->num_of_flow];
                flow->description = ogs_strndup(
                        (char *)hdr->avp_value->os.data,
                        hdr->avp_value->os.len);
                ogs_assert(flow->description);
                flow->direction = OGS_FLOW_BIDIRECTIONAL;
                media_sub->num_of_flow++;
                break;
            default:
                ogs_warn("Not supported AVP code(%d) in Media-Sub-Component",
                        hdr->avp_code);
                break;
            }

            fd_msg_browse(avpch3, MSG_BRW_NEXT, &avpch3, NULL);
        }

        media_comp->num_of_sub++;
        fd_msg_browse(avpch2, MSG_BRW_NEXT, &avpch2, NULL);
    }

    return OGS_OK;
}

/*
 * Extract Framed-IP-Address and Framed-IPv6-Prefix from AAR.
 * Caller must ogs_free() *ip and *ipv6_prefix if non-NULL.
 */
static void pcf_rx_extract_ip_address(struct msg *msg,
        char **ip, char **ipv6_prefix)
{
    int ret;
    struct avp *avpch1 = NULL;
    struct avp_hdr *hdr = NULL;

    *ip = NULL;
    *ipv6_prefix = NULL;

    /* Extract Framed-IP-Address */
    ret = fd_msg_search_avp(msg, ogs_diam_rx_framed_ip_address, &avpch1);
    if (ret == 0 && avpch1) {
        ret = fd_msg_avp_hdr(avpch1, &hdr);
        if (ret == 0 && hdr && hdr->avp_value->os.len >= 4) {
            *ip = ogs_msprintf("%d.%d.%d.%d",
                    hdr->avp_value->os.data[0],
                    hdr->avp_value->os.data[1],
                    hdr->avp_value->os.data[2],
                    hdr->avp_value->os.data[3]);
        }
    }

    /* Extract Framed-IPv6-Prefix */
    ret = fd_msg_search_avp(msg, ogs_diam_rx_framed_ipv6_prefix, &avpch1);
    if (ret == 0 && avpch1) {
        ret = fd_msg_avp_hdr(avpch1, &hdr);
        if (ret == 0 && hdr && hdr->avp_value->os.len >= 8) {
            *ipv6_prefix = ogs_msprintf(
                    "%02x%02x:%02x%02x:%02x%02x:%02x%02x",
                    hdr->avp_value->os.data[0],
                    hdr->avp_value->os.data[1],
                    hdr->avp_value->os.data[2],
                    hdr->avp_value->os.data[3],
                    hdr->avp_value->os.data[4],
                    hdr->avp_value->os.data[5],
                    hdr->avp_value->os.data[6],
                    hdr->avp_value->os.data[7]);
        }
    }
}

/*
 * Inherit QoS parameters from existing PCC rules or MongoDB session data.
 *
 * When PCF receives Rx AAR from P-CSCF for IMS voice/video, it builds a
 * new PCC rule from scratch. Without inheritance, 5QI=0 and
 * pre_emption_capability=0 causes ASN.1 encoding failure in SMF's NGAP builder.
 *
 * Strategy:
 *   1. Try to inherit from existing app session PCC rules
 *   2. If not available, look up from MongoDB session data
 *   3. If still not found, use defaults based on media type
 */
static void pcf_rx_inherit_qos(pcf_sess_t *pcf_sess,
        ogs_ims_data_t *ims_data, ogs_pcc_rule_t *pcc_rule)
{
    pcf_app_t *app = NULL;

    /* Step 1: Try existing app session PCC rules */
    ogs_list_for_each(&pcf_sess->app_list, app) {
        if (app->num_of_pcc_rule > 0) {
            pcc_rule->qos.arp.priority_level =
                app->pcc_rule[0].qos.arp.priority_level;
            pcc_rule->qos.arp.pre_emption_capability =
                app->pcc_rule[0].qos.arp.pre_emption_capability;
            pcc_rule->qos.arp.pre_emption_vulnerability =
                app->pcc_rule[0].qos.arp.pre_emption_vulnerability;
            pcc_rule->qos.index = app->pcc_rule[0].qos.index;
            return;
        }
    }

    /* Step 2: Look up from MongoDB session data */
    if (ims_data->num_of_media_component > 0) {
        pcf_ue_sm_t *pcf_ue_sm = NULL;
        ogs_session_data_t session_data;
        int rv;
        ogs_media_component_t *mc = &ims_data->media_component[0];
        uint8_t qos_index = 0;

        /* Determine qos_index from media type */
        switch (mc->media_type) {
        case OGS_DIAM_RX_MEDIA_TYPE_AUDIO:
            qos_index = OGS_QOS_INDEX_1;
            break;
        case OGS_DIAM_RX_MEDIA_TYPE_VIDEO:
            qos_index = OGS_QOS_INDEX_2;
            break;
        case OGS_DIAM_RX_MEDIA_TYPE_CONTROL:
            qos_index = OGS_QOS_INDEX_5;
            break;
        default:
            ogs_warn("[Rx] Unknown media type %d, using QoS index 1",
                    mc->media_type);
            qos_index = OGS_QOS_INDEX_1;
            break;
        }

        pcf_ue_sm = pcf_ue_sm_find_by_id(pcf_sess->pcf_ue_sm_id);
        if (!pcf_ue_sm || !pcf_ue_sm->supi) {
            ogs_error("[Rx] Cannot find pcf_ue_sm for pcf_ue_sm_id=%d",
                    pcf_sess->pcf_ue_sm_id);
            return;
        }

        memset(&session_data, 0, sizeof(session_data));
        rv = pcf_get_session_data(
                pcf_ue_sm->supi,
                pcf_sess->home.presence == true ?
                    &pcf_sess->home.plmn_id : NULL,
                &pcf_sess->s_nssai, pcf_sess->dnn,
                &session_data, 0);
        if (rv != OGS_OK) {
            ogs_error("[Rx] pcf_get_session_data() failed for SUPI=%s",
                    pcf_ue_sm->supi);
            return;
        }

        int j;
        ogs_pcc_rule_t *db_pcc_rule = NULL;

        /* Find matching PCC rule by qos_index */
        for (j = 0; j < session_data.num_of_pcc_rule; j++) {
            if (session_data.pcc_rule[j].qos.index == qos_index) {
                db_pcc_rule = &session_data.pcc_rule[j];
                break;
            }
        }

        if (db_pcc_rule) {
            memcpy(&pcc_rule->qos, &db_pcc_rule->qos, sizeof(ogs_qos_t));
            ogs_debug("[Rx] Inherited QoS from MongoDB PCC rule [%s]",
                    db_pcc_rule->id ? db_pcc_rule->id : "null");
        } else if (session_data.session.qos.index > 0) {
            pcc_rule->qos.index = session_data.session.qos.index;
            pcc_rule->qos.arp.priority_level =
                session_data.session.qos.arp.priority_level;
            pcc_rule->qos.arp.pre_emption_capability =
                session_data.session.qos.arp.pre_emption_capability;
            pcc_rule->qos.arp.pre_emption_vulnerability =
                session_data.session.qos.arp.pre_emption_vulnerability;
            ogs_debug("[Rx] Inherited QoS from MongoDB session");
        } else {
            ogs_warn("[Rx] No PCC rule in MongoDB for "
                    "qos_index=%d, media_type=%d",
                    qos_index, mc->media_type);
        }
    }
}

/*
 * Build SmPolicyDecision from PCC rule and notify SMF via N7.
 */
static void pcf_rx_send_smpolicy_update(pcf_sess_t *pcf_sess,
        ogs_ims_data_t *ims_data, ogs_pcc_rule_t *pcc_rule)
{
    OpenAPI_sm_policy_decision_t SmPolicyDecision;
    OpenAPI_list_t *PccRuleList = NULL, *QosDecisionList = NULL;
    OpenAPI_map_t *PccRuleMap = NULL, *QosDecisionMap = NULL;
    OpenAPI_pcc_rule_t *PccRule = NULL;
    OpenAPI_qos_data_t *QosData = NULL;
    OpenAPI_lnode_t *node = NULL;
    int flow_presence = 0;

    if (ims_data->num_of_media_component == 0)
        return;

    ogs_media_component_t *media_comp = &ims_data->media_component[0];

    memset(&SmPolicyDecision, 0, sizeof(SmPolicyDecision));

    /* Generate PCC rule ID */
    pcc_rule->id = ogs_msprintf("ims-rx-%s",
            pcf_sess->sm_policy_id ?
            pcf_sess->sm_policy_id : "unknown");
    ogs_assert(pcc_rule->id);

    /* Install flows from media component */
    if (ogs_pcc_rule_install_flow_from_media(pcc_rule, media_comp) == OGS_OK)
        flow_presence = 1;

    /* Update QoS from media component */
    ogs_pcc_rule_update_qos_from_media(pcc_rule, media_comp);

    PccRuleList = OpenAPI_list_create();
    ogs_assert(PccRuleList);
    QosDecisionList = OpenAPI_list_create();
    ogs_assert(QosDecisionList);

    /* Build PCC Rule */
    PccRule = ogs_sbi_build_pcc_rule(pcc_rule, flow_presence);
    if (PccRule) {
        PccRuleMap = OpenAPI_map_create(PccRule->pcc_rule_id, PccRule);
        ogs_assert(PccRuleMap);
        OpenAPI_list_add(PccRuleList, PccRuleMap);
    }

    /* Build QoS Data */
    QosData = ogs_sbi_build_qos_data(pcc_rule);
    if (QosData && QosData->qos_id) {
        QosDecisionMap = OpenAPI_map_create(QosData->qos_id, QosData);
        ogs_assert(QosDecisionMap);
        OpenAPI_list_add(QosDecisionList, QosDecisionMap);
    }

    if (PccRuleList->count)
        SmPolicyDecision.pcc_rules = PccRuleList;
    if (QosDecisionList->count)
        SmPolicyDecision.qos_decs = QosDecisionList;

    /* Send SmPolicyNotification to SMF */
    if ((PccRuleList->count || QosDecisionList->count) &&
            pcf_sess->nsmf.client) {
        ogs_assert(true == pcf_sbi_send_smpolicycontrol_update_notify(
                pcf_sess, &SmPolicyDecision));
        ogs_debug("[Rx] SmPolicyNotification sent for session [%s]",
                pcf_sess->sm_policy_id);
    }

    /* Cleanup PCC Rule list */
    OpenAPI_list_for_each(PccRuleList, node) {
        PccRuleMap = node->data;
        if (PccRuleMap) {
            PccRule = PccRuleMap->value;
            if (PccRule)
                ogs_sbi_free_pcc_rule(PccRule);
            ogs_free(PccRuleMap);
        }
    }
    OpenAPI_list_free(PccRuleList);

    /* Cleanup QoS Decision list */
    OpenAPI_list_for_each(QosDecisionList, node) {
        QosDecisionMap = node->data;
        if (QosDecisionMap) {
            QosData = QosDecisionMap->value;
            if (QosData)
                ogs_sbi_free_qos_data(QosData);
            ogs_free(QosDecisionMap);
        }
    }
    OpenAPI_list_free(QosDecisionList);
}

/* AAR callback - handle AA-Request from P-CSCF */
static int pcf_rx_aar_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act)
{
    int ret;
    struct avp *avpch1 = NULL;
    struct avp_hdr *hdr = NULL;

    char *ip = NULL;
    char *ipv6_prefix = NULL;
    uint8_t *rx_sid = NULL;
    unsigned int rx_sid_len = 0;

    ogs_ims_data_t ims_data;
    pcf_sess_t *pcf_sess = NULL;
    ogs_pcc_rule_t pcc_rule;

    ogs_assert(msg);

    ogs_debug("[Rx] AAR received");

    memset(&ims_data, 0, sizeof(ims_data));
    memset(&pcc_rule, 0, sizeof(pcc_rule));

    /* Extract Session-Id */
    ret = fd_msg_search_avp(*msg, ogs_diam_session_id, &avpch1);
    if (ret == 0 && avpch1) {
        ret = fd_msg_avp_hdr(avpch1, &hdr);
        if (ret == 0 && hdr) {
            rx_sid = hdr->avp_value->os.data;
            rx_sid_len = hdr->avp_value->os.len;
        }
    }

    /* Extract Media-Component-Description */
    ret = pcf_rx_extract_media_component(*msg, &ims_data);
    if (ret != OGS_OK) {
        pcf_rx_send_aaa(msg, avp, sess,
                OGS_DIAM_RX_DIAMETER_INVALID_SERVICE_INFORMATION);
        return 0;
    }

    /* Extract IP addresses */
    pcf_rx_extract_ip_address(*msg, &ip, &ipv6_prefix);

    /* Find PCF session by IP address */
    if (ip)
        pcf_sess = pcf_sess_find_by_ipv4addr(ip);
    if (!pcf_sess && ipv6_prefix)
        pcf_sess = pcf_sess_find_by_ipv6prefix(ipv6_prefix);

    if (!pcf_sess) {
        ogs_error("[Rx] No session found for IP [%s] IPv6 [%s]",
                ip ? ip : "N/A", ipv6_prefix ? ipv6_prefix : "N/A");
        pcf_rx_send_aaa(msg, avp, sess,
                OGS_DIAM_RX_DIAMETER_IP_CAN_SESSION_NOT_AVAILABLE);
        goto out;
    }

    /* Store Rx session ID in PCF session */
    if (rx_sid && rx_sid_len > 0 && rx_sid_len <= PCF_MAX_DIAM_SID_LEN) {
        memcpy(pcf_sess->rx_sid, rx_sid, rx_sid_len);
        pcf_sess->rx_sid_len = rx_sid_len;
    }

    /* Inherit QoS parameters */
    pcf_rx_inherit_qos(pcf_sess, &ims_data, &pcc_rule);

    /* Build SmPolicyDecision and notify SMF */
    pcf_rx_send_smpolicy_update(pcf_sess, &ims_data, &pcc_rule);

    /* Free pcc_rule ID */
    if (pcc_rule.id)
        ogs_free(pcc_rule.id);

    /* Send AAA success */
    pcf_rx_send_aaa(msg, avp, sess, 2001 /* DIAMETER_SUCCESS */);

    ogs_debug("[Rx] AAR processed for session [%s]",
            pcf_sess->sm_policy_id);

out:
    if (ip) ogs_free(ip);
    if (ipv6_prefix) ogs_free(ipv6_prefix);

    return 0;
}

/* STR callback - handle Session-Termination-Request */
static int pcf_rx_str_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act)
{
    int ret;

    ogs_assert(msg && *msg);

    ogs_debug("[Rx] STR received");

    /* Build STA - replace *msg with answer in-place */
    ret = fd_msg_new_answer_from_req(fd_g_config->cnf_dict, msg, 0);
    if (ret != 0) {
        ogs_error("fd_msg_new_answer_from_req() failed [%d]", ret);
        return ret;
    }

    ret = fd_msg_rescode_set(*msg, (char*)"DIAMETER_SUCCESS", NULL, NULL, 1);
    ogs_assert(ret == 0);

    ret = fd_msg_add_origin(*msg, 0);
    ogs_assert(ret == 0);

    ret = fd_msg_send(msg, NULL, NULL);
    ogs_assert(ret == 0);

    ogs_debug("[Rx] STA sent");

    return 0;
}

/* ASR callback - handle Abort-Session-Request */
static int pcf_rx_asr_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act)
{
    int ret;

    ogs_assert(msg && *msg);

    ogs_debug("[Rx] ASR received");

    /* Build ASA - replace *msg with answer in-place */
    ret = fd_msg_new_answer_from_req(fd_g_config->cnf_dict, msg, 0);
    if (ret != 0) {
        ogs_error("fd_msg_new_answer_from_req() failed [%d]", ret);
        return ret;
    }

    ret = fd_msg_rescode_set(*msg, (char*)"DIAMETER_SUCCESS", NULL, NULL, 1);
    ogs_assert(ret == 0);

    ret = fd_msg_add_origin(*msg, 0);
    ogs_assert(ret == 0);

    ret = fd_msg_send(msg, NULL, NULL);
    ogs_assert(ret == 0);

    ogs_debug("[Rx] ASA sent");

    return 0;
}

/* Send RAR (Re-Auth-Request) to P-CSCF */
int pcf_rx_send_rar(uint8_t *rx_sid)
{
    int ret;
    struct session *sess = NULL;
    struct msg *req = NULL;
    struct avp *avp = NULL;
    union avp_value val;

    ogs_assert(rx_sid);

    ogs_debug("[Rx] Sending RAR");

    /* Find session by Rx session ID */
    ret = fd_sess_fromsid_msg(rx_sid,
            strlen((char *)rx_sid), &sess, NULL);
    if (ret != 0 || !sess) {
        ogs_error("[Rx] Session not found for RAR");
        return OGS_ERROR;
    }

    /* Create RAR */
    ret = fd_msg_new(ogs_diam_rx_cmd_rar, MSGFL_ALLOC_ETEID, &req);
    ogs_assert(ret == 0);

    /* Set Session-Id */
    ret = fd_msg_avp_new(ogs_diam_session_id, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.os.data = rx_sid;
    val.os.len = strlen((char *)rx_sid);
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Set Origin-Host and Origin-Realm */
    ret = fd_msg_add_origin(req, 0);
    ogs_assert(ret == 0);

    /* Set Auth-Application-Id = Rx (16777236) */
    ret = fd_msg_avp_new(ogs_diam_auth_application_id, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.u32 = OGS_DIAM_RX_APPLICATION_ID;
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Set IP-Can-Type = 3GPP_5GS (7) */
    ret = fd_msg_avp_new(ogs_diam_rx_ip_can_type, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.u32 = 7; /* 3GPP_5GS */
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Set Re-Auth-Request-Type = AUTHORIZE_ONLY (0) */
    ret = fd_msg_avp_new(ogs_diam_re_auth_request_type, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.u32 = 0;
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Send RAR */
    ret = fd_msg_send(&req, NULL, NULL);
    ogs_assert(ret == 0);

    ogs_debug("[Rx] RAR sent");
    return OGS_OK;
}

/* Send ASR (Abort-Session-Request) to P-CSCF */
int pcf_rx_send_asr(uint8_t *rx_sid, uint32_t abort_cause)
{
    int ret;
    struct session *sess = NULL;
    struct msg *req = NULL;
    struct avp *avp = NULL;
    union avp_value val;

    ogs_assert(rx_sid);

    ogs_debug("[Rx] Sending ASR");

    /* Find session by Rx session ID */
    ret = fd_sess_fromsid_msg(rx_sid,
            strlen((char *)rx_sid), &sess, NULL);
    if (ret != 0 || !sess) {
        ogs_error("[Rx] Session not found for ASR");
        return OGS_ERROR;
    }

    /* Create ASR */
    ret = fd_msg_new(ogs_diam_rx_cmd_asr, MSGFL_ALLOC_ETEID, &req);
    ogs_assert(ret == 0);

    /* Set Session-Id */
    ret = fd_msg_avp_new(ogs_diam_session_id, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.os.data = rx_sid;
    val.os.len = strlen((char *)rx_sid);
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Set Origin-Host and Origin-Realm */
    ret = fd_msg_add_origin(req, 0);
    ogs_assert(ret == 0);

    /* Set Auth-Application-Id = Rx (16777236) */
    ret = fd_msg_avp_new(ogs_diam_auth_application_id, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.u32 = OGS_DIAM_RX_APPLICATION_ID;
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Set Abort-Cause */
    ret = fd_msg_avp_new(ogs_diam_rx_abort_cause, 0, &avp);
    ogs_assert(ret == 0);
    memset(&val, 0, sizeof(val));
    val.u32 = abort_cause;
    ret = fd_msg_avp_setvalue(avp, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(req, MSG_BRW_LAST_CHILD, avp);
    ogs_assert(ret == 0);

    /* Send ASR */
    ret = fd_msg_send(&req, NULL, NULL);
    ogs_assert(ret == 0);

    ogs_debug("[Rx] ASR sent");
    return OGS_OK;
}

/* Initialize Rx Diameter interface */
int pcf_rx_init(void)
{
    int ret;
    struct disp_when data;

    ogs_debug("[Rx] Initializing Diameter Rx interface");

    /* Register AAR handler */
    memset(&data, 0, sizeof(data));
    data.app = ogs_diam_rx_application;
    data.command = ogs_diam_rx_cmd_aar;
    ret = fd_disp_register(pcf_rx_aar_cb, DISP_HOW_CC,
            &data, NULL, &hdl_rx_aar);
    ogs_assert(ret == 0);

    /* Register STR handler */
    data.command = ogs_diam_rx_cmd_str;
    ret = fd_disp_register(pcf_rx_str_cb, DISP_HOW_CC,
            &data, NULL, &hdl_rx_str);
    ogs_assert(ret == 0);

    /* Register ASR handler */
    data.command = ogs_diam_rx_cmd_asr;
    ret = fd_disp_register(pcf_rx_asr_cb, DISP_HOW_CC,
            &data, NULL, &hdl_rx_asr);
    ogs_assert(ret == 0);

    /* Advertise Rx application support */
    ret = fd_disp_app_support(ogs_diam_rx_application, ogs_diam_vendor,
            1, 0);
    ogs_assert(ret == 0);

    ogs_info("[Rx] Diameter Rx interface initialized");
    return OGS_OK;
}

/* Finalize Rx Diameter interface */
void pcf_rx_final(void)
{
    ogs_debug("[Rx] Finalizing Diameter Rx interface");

    if (hdl_rx_aar) {
        fd_disp_unregister(&hdl_rx_aar, NULL);
        hdl_rx_aar = NULL;
    }
    if (hdl_rx_str) {
        fd_disp_unregister(&hdl_rx_str, NULL);
        hdl_rx_str = NULL;
    }
    if (hdl_rx_asr) {
        fd_disp_unregister(&hdl_rx_asr, NULL);
        hdl_rx_asr = NULL;
    }
}

/* Initialize freeDiameter */
int pcf_fd_init(void)
{
    int rv;

    ogs_debug("[FD] Initializing freeDiameter");

    rv = ogs_diam_init(FD_MODE_CLIENT | FD_MODE_SERVER,
            pcf_self()->diam_conf_path, pcf_self()->diam_config);
    ogs_assert(rv == 0);

    rv = ogs_diam_rx_init();
    ogs_assert(rv == OGS_OK);

    rv = pcf_rx_init();
    ogs_assert(rv == OGS_OK);

    rv = ogs_diam_start();
    ogs_assert(rv == 0);

    ogs_info("[FD] freeDiameter initialized");
    return OGS_OK;
}

/* Finalize freeDiameter */
void pcf_fd_final(void)
{
    ogs_debug("[FD] Finalizing freeDiameter");

    pcf_rx_final();
    ogs_diam_final();
}
