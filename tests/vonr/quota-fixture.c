#include "test-common.h"
#include "af/sbi-path.h"
#include <poll.h>
#include <arpa/inet.h>
#include <netinet/udp.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <unistd.h>

#define ENABLE_PCF_INITIATED_SESSION_RELEASE 0


static int qfx_env_int(const char *name, int def)
{
    const char *v = getenv(name);
    if (!v || !*v) return def;
    return atoi(v);
}

static const char *qfx_env_str(const char *name, const char *def)
{
    const char *v = getenv(name);
    if (!v || !*v) return def;
    return v;
}

static int qfx_send_ip_packet(ogs_socknode_t *gtpu, test_bearer_t *bearer,
        const char *dst_ip, int total_len, int icmp_echo, int seqno)
{
    int rv;
    test_sess_t *sess = NULL;
    ogs_gtp2_header_desc_t header_desc;
    ogs_pkbuf_t *pkbuf = NULL;
    ogs_ipsubnet_t dst_ipsub;
    struct ip *ip_h;
    uint8_t *payload;
    int payload_len;

    if (!bearer || !dst_ip || total_len < 28)
        return OGS_ERROR;
    sess = bearer->sess;
    if (!sess)
        return OGS_ERROR;
    rv = ogs_ipsubnet(&dst_ipsub, dst_ip, NULL);
    if (rv != OGS_OK || dst_ipsub.family != AF_INET)
        return OGS_ERROR;

    pkbuf = ogs_pkbuf_alloc(NULL, OGS_GTPV1U_5GC_HEADER_LEN + total_len + 32);
    if (!pkbuf)
        return OGS_ERROR;
    ogs_pkbuf_reserve(pkbuf, OGS_GTPV1U_5GC_HEADER_LEN);
    ogs_pkbuf_put(pkbuf, total_len);
    memset(pkbuf->data, 0, total_len);

    ip_h = (struct ip *)pkbuf->data;
    ip_h->ip_v = 4;
    ip_h->ip_hl = 5;
    ip_h->ip_tos = 0;
    ip_h->ip_id = (uint16_t)seqno;
    ip_h->ip_off = 0;
    ip_h->ip_ttl = 255;
    ip_h->ip_p = icmp_echo ? IPPROTO_ICMP : IPPROTO_UDP;
    ip_h->ip_len = htobe16(total_len);
    ip_h->ip_src.s_addr = sess->ue_ip.addr;
    ip_h->ip_dst.s_addr = dst_ipsub.sub[0];
    ip_h->ip_sum = ogs_in_cksum((uint16_t *)ip_h, sizeof *ip_h);

    payload = (uint8_t *)ip_h + sizeof *ip_h;
    payload_len = total_len - (int)sizeof *ip_h;
    if (icmp_echo) {
        struct icmp *icmp_h = (struct icmp *)payload;
        icmp_h->icmp_type = 8;
        icmp_h->icmp_code = 0;
        icmp_h->icmp_cksum = 0;
        icmp_h->icmp_id = 0x1234;
        icmp_h->icmp_seq = (uint16_t)seqno;
        if (payload_len > ICMP_MINLEN) {
            int i;
            for (i = ICMP_MINLEN; i < payload_len; i++)
                payload[i] = (uint8_t)(i & 0xff);
        }
        icmp_h->icmp_cksum = ogs_in_cksum((uint16_t *)icmp_h, payload_len);
    } else {
        struct udphdr *udp = (struct udphdr *)payload;
        udp->source = htobe16(40000);
        udp->dest = htobe16(9999);
        udp->len = htobe16(payload_len);
        udp->check = 0;
        if (payload_len > (int)sizeof(*udp)) {
            int i;
            for (i = sizeof(*udp); i < payload_len; i++)
                payload[i] = (uint8_t)(i & 0xff);
        }
    }

    memset(&header_desc, 0, sizeof(header_desc));
    header_desc.type = OGS_GTPU_MSGTYPE_GPDU;
    if (bearer->qfi) {
        header_desc.teid = sess->upf_n3_teid;
        header_desc.pdu_type = OGS_GTP2_EXTENSION_HEADER_PDU_TYPE_UL_PDU_SESSION_INFORMATION;
        header_desc.qos_flow_identifier = bearer->qfi;
    } else {
        ogs_pkbuf_free(pkbuf);
        return OGS_ERROR;
    }
    rv = test_gtpu_send(gtpu, bearer, &header_desc, pkbuf);
    return rv;
}

static int qfx_read_gtpu(ogs_socknode_t *gtpu, int timeout_ms)
{
    struct pollfd pfd;
    int rc;
    uint8_t buf[4096];
    struct sockaddr_storage from;
    socklen_t fromlen = sizeof(from);
    int count = 0;

    if (!gtpu || !gtpu->sock)
        return 0;
    for (;;) {
        pfd.fd = gtpu->sock->fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        rc = poll(&pfd, 1, timeout_ms);
        if (rc <= 0)
            break;
        rc = (int)recvfrom(gtpu->sock->fd, buf, sizeof(buf), 0,
                (struct sockaddr *)&from, &fromlen);
        if (rc <= 0)
            break;
        count++;
        timeout_ms = 0;
    }
    return count;
}

static void qfx_wait_for_file(const char *path, int max_ms)
{
    int waited = 0;
    if (!path || !*path)
        return;
    while (access(path, F_OK) != 0) {
        if (waited >= max_ms)
            break;
        ogs_msleep(20);
        waited += 20;
    }
}

static void test1_func(abts_case *tc, void *data)
{
    int rv;
    ogs_socknode_t *ngap;
    ogs_socknode_t *gtpu;
    ogs_pkbuf_t *gmmbuf;
    ogs_pkbuf_t *gsmbuf;
    ogs_pkbuf_t *nasbuf;
    ogs_pkbuf_t *sendbuf;
    ogs_pkbuf_t *recvbuf;
    ogs_ngap_message_t message;
    int i;

    uint8_t tmp[OGS_HUGE_LEN];
    char *_gtp_payload = "34ff0024"
        "0000000100000085 010002004500001c 0c0b000040015a7a 0a2d00010a2d0002"
        "00000964cd7c291f";

    ogs_nas_5gs_mobile_identity_suci_t mobile_identity_suci;
    test_ue_t *test_ue = NULL;
    test_sess_t *sess = NULL;
    test_bearer_t *qos_flow = NULL;

    af_sess_t *af_sess = NULL;
    af_npcf_policyauthorization_param_t af_param;

    bson_t *doc = NULL;

    /* Setup Test UE & Session Context */
    memset(&mobile_identity_suci, 0, sizeof(mobile_identity_suci));

    mobile_identity_suci.h.supi_format = OGS_NAS_5GS_SUPI_FORMAT_IMSI;
    mobile_identity_suci.h.type = OGS_NAS_5GS_MOBILE_IDENTITY_SUCI;
    mobile_identity_suci.routing_indicator1 = 0;
    mobile_identity_suci.routing_indicator2 = 0xf;
    mobile_identity_suci.routing_indicator3 = 0xf;
    mobile_identity_suci.routing_indicator4 = 0xf;
    mobile_identity_suci.protection_scheme_id = OGS_PROTECTION_SCHEME_NULL;
    mobile_identity_suci.home_network_pki_value = 0;

    test_ue = test_ue_add_by_suci(&mobile_identity_suci, "0000203190");
    ogs_assert(test_ue);

    test_ue->nr_cgi.cell_id = 0x40001;

    test_ue->nas.registration.tsc = 0;
    test_ue->nas.registration.ksi = OGS_NAS_KSI_NO_KEY_IS_AVAILABLE;
    test_ue->nas.registration.follow_on_request = 1;
    test_ue->nas.registration.value = OGS_NAS_5GS_REGISTRATION_TYPE_INITIAL;

    test_ue->k_string = "465b5ce8b199b49faa5f0a2ee238a6bc";
    test_ue->opc_string = "e8ed289deba952e4283b54e88e6183ca";

    /* gNB connects to AMF */
    ngap = testngap_client(1, AF_INET);
    ABTS_PTR_NOTNULL(tc, ngap);

    /* gNB connects to UPF */
    gtpu = test_gtpu_server(1, AF_INET);
    ABTS_PTR_NOTNULL(tc, gtpu);

    /* Send NG-Setup Reqeust */
    sendbuf = testngap_build_ng_setup_request(0x4000, 22);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive NG-Setup Response */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);

    /********** Insert Subscriber in Database */
    doc = test_db_new_ims(test_ue);
    ABTS_PTR_NOTNULL(tc, doc);
    ABTS_INT_EQUAL(tc, OGS_OK, test_db_insert_ue(test_ue, doc));

    /* Send Registration request */
    test_ue->registration_request_param.guti = 1;
    gmmbuf = testgmm_build_registration_request(test_ue, NULL, false, false);
    ABTS_PTR_NOTNULL(tc, gmmbuf);

    test_ue->registration_request_param.gmm_capability = 1;
    test_ue->registration_request_param.requested_nssai = 1;
    test_ue->registration_request_param.last_visited_registered_tai = 1;
    test_ue->registration_request_param.ue_usage_setting = 1;
    nasbuf = testgmm_build_registration_request(test_ue, NULL, false, false);
    ABTS_PTR_NOTNULL(tc, nasbuf);

    sendbuf = testngap_build_initial_ue_message(test_ue, gmmbuf,
                NGAP_RRCEstablishmentCause_mo_Signalling, false, true);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive Identity request */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);

    /* Send Identity response */
    gmmbuf = testgmm_build_identity_response(test_ue);
    ABTS_PTR_NOTNULL(tc, gmmbuf);
    sendbuf = testngap_build_uplink_nas_transport(test_ue, gmmbuf);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive Authentication request */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);

    /* Send Authentication response */
    gmmbuf = testgmm_build_authentication_response(test_ue);
    ABTS_PTR_NOTNULL(tc, gmmbuf);
    sendbuf = testngap_build_uplink_nas_transport(test_ue, gmmbuf);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive Security mode command */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);

    /* Send Security mode complete */
    gmmbuf = testgmm_build_security_mode_complete(test_ue, nasbuf);
    ABTS_PTR_NOTNULL(tc, gmmbuf);
    sendbuf = testngap_build_uplink_nas_transport(test_ue, gmmbuf);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive InitialContextSetupRequest +
     * Registration accept */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);
    ABTS_INT_EQUAL(tc,
            NGAP_ProcedureCode_id_InitialContextSetup,
            test_ue->ngap_procedure_code);

    /* Send UERadioCapabilityInfoIndication */
    sendbuf = testngap_build_ue_radio_capability_info_indication(test_ue);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Send InitialContextSetupResponse */
    sendbuf = testngap_build_initial_context_setup_response(test_ue, false);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Send Registration complete */
    gmmbuf = testgmm_build_registration_complete(test_ue);
    ABTS_PTR_NOTNULL(tc, gmmbuf);
    sendbuf = testngap_build_uplink_nas_transport(test_ue, gmmbuf);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive Configuration update command */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);

    /* Send PDU session establishment request */
    sess = test_sess_add_by_dnn_and_psi(test_ue, "internet", 5);
    ogs_assert(sess);

    sess->ul_nas_transport_param.request_type =
        OGS_NAS_5GS_REQUEST_TYPE_INITIAL;
    sess->ul_nas_transport_param.dnn = 1;
    sess->ul_nas_transport_param.s_nssai = 1;

    sess->pdu_session_establishment_param.ssc_mode = 1;
    sess->pdu_session_establishment_param.epco = 1;

    gsmbuf = testgsm_build_pdu_session_establishment_request(sess);
    ABTS_PTR_NOTNULL(tc, gsmbuf);
    gmmbuf = testgmm_build_ul_nas_transport(sess,
            OGS_NAS_PAYLOAD_CONTAINER_N1_SM_INFORMATION, gsmbuf);
    ABTS_PTR_NOTNULL(tc, gmmbuf);
    sendbuf = testngap_build_uplink_nas_transport(test_ue, gmmbuf);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive PDUSessionResourceSetupRequest +
     * DL NAS transport +
     * PDU session establishment accept */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);
    ABTS_INT_EQUAL(tc,
            NGAP_ProcedureCode_id_PDUSessionResourceSetup,
            test_ue->ngap_procedure_code);

    /* Send PDUSessionResourceSetupResponse */
    sendbuf = testngap_sess_build_pdu_session_resource_setup_response(sess);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Controlled quota fixture traffic */
    {
        int ul_count = qfx_env_int("QFX_UL_COUNT", 0);
        int ul_size = qfx_env_int("QFX_UL_SIZE", 28);
        int ul_interval = qfx_env_int("QFX_UL_INTERVAL_MS", 0);
        int drain_ms = qfx_env_int("QFX_DRAIN_MS", 500);
        int hold_ms = qfx_env_int("QFX_HOLD_MS", 0);
        int icmp = qfx_env_int("QFX_UL_ICMP", 0);
        const char *dst = qfx_env_str("QFX_UL_DST", "10.45.0.1");
        const char *hold_file = qfx_env_str("QFX_HOLD_FILE", NULL);
        int i;

        ogs_msleep(qfx_env_int("QFX_SETUP_WAIT_MS", 200));
        qos_flow = test_qos_flow_find_by_qfi(sess, 1);
        ogs_assert(qos_flow);
        {
            char uebuf[32], upfbuf[32];
            inet_ntop(AF_INET, &sess->ue_ip.addr, uebuf, sizeof(uebuf));
            inet_ntop(AF_INET, &sess->upf_n3_ip.addr, upfbuf, sizeof(upfbuf));
            fprintf(stderr, "QFX_READY ue_ip=%s upf_n3=%s teid=0x%x qfi=%u ul_count=%d ul_size=%d dst=%s\n",
                    uebuf, upfbuf, (unsigned)sess->upf_n3_teid,
                    qos_flow->qfi, ul_count, ul_size, dst);
        }
        fflush(stderr);
        if (hold_file && *hold_file) {
            FILE *fp = fopen(hold_file, "w");
            if (fp) { fputs("ready\n", fp); fclose(fp); }
        }
        qfx_wait_for_file(qfx_env_str("QFX_GO_FILE", NULL), 30000);
        for (i = 0; i < ul_count; i++) {
            rv = qfx_send_ip_packet(gtpu, qos_flow, dst, ul_size, icmp, i);
            if (rv != OGS_OK)
                ogs_error("QFX UL send failed i=%d", i);
            if (qfx_read_gtpu(gtpu, 0) > 0) { /* drain nonblocking */ }
            if (ul_interval > 0)
                ogs_msleep(ul_interval);
        }
        fprintf(stderr, "QFX_TRAFFIC_DONE\n"); fflush(stderr);
        if (drain_ms > 0) { int dc = qfx_read_gtpu(gtpu, drain_ms); fprintf(stderr, "QFX_DL_READ=%d\n", dc); fflush(stderr); }
        {
            const char *post_ready = qfx_env_str("QFX_POST_READY_FILE", NULL);
            const char *post_release = qfx_env_str("QFX_POST_RELEASE_FILE", NULL);

            if (post_release && *post_release) {
                if (post_ready && *post_ready) {
                    FILE *fp = fopen(post_ready, "w");
                    if (fp) { fputs("traffic_done\n", fp); fclose(fp); }
                }
                qfx_wait_for_file(post_release,
                        qfx_env_int("QFX_POST_WAIT_MS", 60000));
            }
        }
        if (hold_ms > 0)
            ogs_msleep(hold_ms);
    }

    /* Send UEContextReleaseRequest */
    sendbuf = testngap_build_ue_context_release_request(test_ue,
            NGAP_Cause_PR_radioNetwork, NGAP_CauseRadioNetwork_user_inactivity,
            true);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive UEContextReleaseCommand */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);
    ABTS_INT_EQUAL(tc,
            NGAP_ProcedureCode_id_UEContextRelease,
            test_ue->ngap_procedure_code);

    /* Send UEContextReleaseComplete */
    sendbuf = testngap_build_ue_context_release_complete(test_ue);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Send De-registration request */
    gmmbuf = testgmm_build_de_registration_request(test_ue, 1, true, false);
    ABTS_PTR_NOTNULL(tc, gmmbuf);
    sendbuf = testngap_build_initial_ue_message(test_ue, gmmbuf,
                NGAP_RRCEstablishmentCause_mo_Signalling, true, false);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    /* Receive UEContextReleaseCommand */
    recvbuf = testgnb_ngap_read(ngap);
    ABTS_PTR_NOTNULL(tc, recvbuf);
    testngap_recv(test_ue, recvbuf);
    ABTS_INT_EQUAL(tc,
            NGAP_ProcedureCode_id_UEContextRelease,
            test_ue->ngap_procedure_code);

    /* Send UEContextReleaseComplete */
    sendbuf = testngap_build_ue_context_release_complete(test_ue);
    ABTS_PTR_NOTNULL(tc, sendbuf);
    rv = testgnb_ngap_send(ngap, sendbuf);
    ABTS_INT_EQUAL(tc, OGS_OK, rv);

    ogs_msleep(300);

    /********** Remove Subscriber in Database */
    ABTS_INT_EQUAL(tc, OGS_OK, test_db_remove_ue(test_ue));

    /* gNB disonncect from UPF */
    testgnb_gtpu_close(gtpu);

    /* gNB disonncect from AMF */
    testgnb_ngap_close(ngap);

    /* Clear Test UE Context */
    test_ue_remove(test_ue);
}

abts_suite *test_simple(abts_suite *suite)
{
    suite = ADD_SUITE(suite)

    abts_run_test(suite, test1_func, NULL);

    return suite;
}