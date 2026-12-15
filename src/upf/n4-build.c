#include "context.h"
#include "n4-build.h"

ogs_pkbuf_t *upf_n4_build_session_establishment_response(uint8_t type,
    upf_sess_t *sess, ogs_pfcp_pdr_t *created_pdr[], int num_of_created_pdr)
{
    ogs_pfcp_message_t *pfcp_message = NULL;
    ogs_pfcp_session_establishment_response_t *rsp = NULL;
    ogs_pkbuf_t *pkbuf = NULL;

    int i = 0, j = 0;

    ogs_pfcp_node_id_t node_id;
    ogs_pfcp_f_seid_t f_seid;
    int len = 0;

    ogs_debug("Session Establishment Response");

    pfcp_message = ogs_calloc(1, sizeof(*pfcp_message));
    if (!pfcp_message) {
        ogs_error("ogs_calloc() failed");
        return NULL;
    }

    rsp = &pfcp_message->pfcp_session_establishment_response;

    /* Node ID */
    ogs_pfcp_sockaddr_to_node_id(&node_id, &len);
    rsp->node_id.presence = 1;
    rsp->node_id.data = &node_id;
    rsp->node_id.len = len;

    /* Cause */
    rsp->cause.presence = 1;
    rsp->cause.u8 = OGS_PFCP_CAUSE_REQUEST_ACCEPTED;

    /* F-SEID */
    ogs_pfcp_sockaddr_to_f_seid(&f_seid, &len);
    f_seid.seid = htobe64(sess->upf_n4_seid);
    rsp->up_f_seid.presence = 1;
    rsp->up_f_seid.data = &f_seid;
    rsp->up_f_seid.len = len;

    ogs_pfcp_pdrbuf_init();

    /* Created PDR */
    for (i = 0, j = 0; i < num_of_created_pdr; i++) {
        bool pdr_presence = ogs_pfcp_build_created_pdr(
                &rsp->created_pdr[j], i, created_pdr[i]);
        if (pdr_presence == true) j++;
    }

    pfcp_message->h.type = type;
    pkbuf = ogs_pfcp_build_msg(pfcp_message);
    ogs_expect(pkbuf);

    ogs_pfcp_pdrbuf_clear();
    ogs_free(pfcp_message);

    return pkbuf;
}

ogs_pkbuf_t *upf_n4_build_session_modification_response(uint8_t type,
    upf_sess_t *sess, ogs_pfcp_pdr_t *created_pdr[], int num_of_created_pdr,
    ogs_pfcp_user_plane_report_t *report, const uint8_t *query_ref,
    uint16_t query_ref_len)
{
    /* report fills MODIFICATION_RESPONSE usage reports below */
    ogs_pfcp_message_t *pfcp_message = NULL;
    ogs_pfcp_session_modification_response_t *rsp = NULL;
    ogs_pkbuf_t *pkbuf = NULL;
    static ogs_pfcp_volume_measurement_t vol_buf[OGS_MAX_NUM_OF_URR];

    int i = 0, j = 0;

    ogs_debug("Session Modification Response");

    pfcp_message = ogs_calloc(1, sizeof(*pfcp_message));
    if (!pfcp_message) {
        ogs_error("ogs_calloc() failed");
        return NULL;
    }

    rsp = &pfcp_message->pfcp_session_modification_response;

    /* Cause */
    rsp->cause.presence = 1;
    rsp->cause.u8 = OGS_PFCP_CAUSE_REQUEST_ACCEPTED;

    ogs_pfcp_pdrbuf_init();

    /* Created PDR */
    for (i = 0, j = 0; i < num_of_created_pdr; i++) {
        bool pdr_presence = ogs_pfcp_build_created_pdr(
                &rsp->created_pdr[j], i, created_pdr[i]);
        if (pdr_presence == true) j++;
    }

    if (report && report->type.usage_report) {
        memset(vol_buf, 0, sizeof(vol_buf));
        ogs_assert(report->num_of_usage_report <= OGS_MAX_NUM_OF_URR);
        for (i = 0; i < (int)report->num_of_usage_report; i++) {
            ogs_pfcp_tlv_usage_report_session_modification_response_t *ur =
                &rsp->usage_report[i];

            ur->presence = 1;
            ur->urr_id.presence = 1;
            ur->urr_id.u32 = report->usage_report[i].id;
            ur->ur_seqn.presence = 1;
            ur->ur_seqn.u32 = report->usage_report[i].seqn;
            ur->usage_report_trigger.presence = 1;
            ur->usage_report_trigger.u24 =
                (report->usage_report[i].rep_trigger.reptri_5 << 16) |
                (report->usage_report[i].rep_trigger.reptri_6 << 8) |
                (report->usage_report[i].rep_trigger.reptri_7);
            if (report->usage_report[i].start_time) {
                ur->start_time.presence = 1;
                ur->start_time.u32 = report->usage_report[i].start_time;
            }
            if (report->usage_report[i].end_time) {
                ur->end_time.presence = 1;
                ur->end_time.u32 = report->usage_report[i].end_time;
            }
            if (report->usage_report[i].vol_measurement.flags) {
                ur->volume_measurement.presence = 1;
                ogs_pfcp_build_volume_measurement(
                        &ur->volume_measurement,
                        &report->usage_report[i].vol_measurement,
                        &vol_buf[i], sizeof(vol_buf[i]));
            }
            if (report->usage_report[i].dur_measurement) {
                ur->duration_measurement.presence = 1;
                ur->duration_measurement.u32 =
                    report->usage_report[i].dur_measurement;
            }
            if (report->usage_report[i].time_of_first_packet) {
                ur->time_of_first_packet.presence = 1;
                ur->time_of_first_packet.u32 =
                    report->usage_report[i].time_of_first_packet;
            }
            if (report->usage_report[i].time_of_last_packet) {
                ur->time_of_last_packet.presence = 1;
                ur->time_of_last_packet.u32 =
                    report->usage_report[i].time_of_last_packet;
            }
            if (query_ref && query_ref_len) {
                ur->query_urr_reference.presence = 1;
                ur->query_urr_reference.data = (uint8_t *)query_ref;
                ur->query_urr_reference.len = query_ref_len;
            }
        }
    }

    pfcp_message->h.type = type;
    pkbuf = ogs_pfcp_build_msg(pfcp_message);
    ogs_expect(pkbuf);

    ogs_pfcp_pdrbuf_clear();
    ogs_free(pfcp_message);

    return pkbuf;
}

void upf_n4_collect_session_deletion_report(upf_sess_t *sess,
        ogs_pfcp_user_plane_report_t *report)
{
    ogs_pfcp_urr_t *urr = NULL;
    size_t num_of_reports = 0;

    ogs_assert(sess);
    ogs_assert(report);
    memset(report, 0, sizeof(*report));
    ogs_list_for_each(&sess->pfcp.urr_list, urr) {
        ogs_assert(num_of_reports < OGS_ARRAY_SIZE(report->usage_report));
        upf_sess_urr_acc_fill_usage_report(sess, urr, report, num_of_reports);
        report->usage_report[num_of_reports].rep_trigger.termination_report = 1;
        num_of_reports++;
        upf_sess_urr_acc_snapshot(sess, urr);
        sess->urr_acc[urr->id-1].report_pending = false;
    }
    report->num_of_usage_report = num_of_reports;
}

ogs_pkbuf_t *upf_n4_build_session_deletion_response(uint8_t type,
        upf_sess_t *sess)
{
    ogs_pfcp_user_plane_report_t report;

    ogs_debug("Session Deletion Response");
    upf_n4_collect_session_deletion_report(sess, &report);
    return ogs_pfcp_build_session_deletion_response(type,
            OGS_PFCP_CAUSE_REQUEST_ACCEPTED, &report);
}
