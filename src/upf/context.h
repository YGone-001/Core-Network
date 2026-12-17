#ifndef UPF_CONTEXT_H
#define UPF_CONTEXT_H

#include "upf-config.h"

#if HAVE_NET_IF_H
#include <net/if.h>
#endif

#include "ogs-gtp.h"
#include "ogs-pfcp.h"
#include "ogs-app.h"

#include "ipfw/ogs-ipfw.h"

#include "timer.h"
#include "upf-sm.h"
#include "metrics.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int __upf_log_domain;

#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __upf_log_domain

struct upf_route_trie_node;

typedef struct upf_context_s {
#ifdef ENABLE_LIC
    //lic configure
    const char *lic_service_ip;
    int lic_service_port;
    const char *ne_type;
    const char *auth_plmn;
    int timeout;
#endif

    ogs_hash_t *upf_n4_seid_hash;   /* hash table (UPF-N4-SEID) */
    ogs_hash_t *smf_n4_seid_hash;   /* hash table (SMF-N4-SEID) */
    ogs_hash_t *smf_n4_f_seid_hash; /* hash table (SMF-N4-F-SEID) */
    ogs_hash_t *ipv4_hash;  /* hash table (IPv4 Address) */
    ogs_hash_t *ipv6_hash;  /* hash table (IPv6 Address) */

    /* IPv4 framed routes trie */
    struct upf_route_trie_node *ipv4_framed_routes;
    /* IPv6 framed routes trie */
    struct upf_route_trie_node *ipv6_framed_routes;

    ogs_list_t sess_list;
} upf_context_t;

/* trie mapping from IP framed routes to session. */
struct upf_route_trie_node {
    struct upf_route_trie_node *left;
    struct upf_route_trie_node *right;
    upf_sess_t *sess;
};

/* Accounting: */
typedef struct upf_sess_urr_acc_s {
    bool reporting_enabled;
    ogs_timer_t *t_validity_time; /* Quota Validity Time expiration handler */
    ogs_timer_t *t_time_quota; /* Time Quota expiration handler */
    ogs_timer_t *t_time_threshold; /* Time Threshold expiration handler */
    uint32_t time_start; /* When t_time_* started */
    ogs_pfcp_urr_ur_seqn_t report_seqn; /* Next seqn to use when reporting */
    uint64_t total_octets;
    uint64_t ul_octets;
    uint64_t dl_octets;
    uint64_t total_pkts;
    uint64_t ul_pkts;
    uint64_t dl_pkts;
    ogs_time_t time_of_first_packet;
    ogs_time_t time_of_last_packet;
    /* Snapshot of measurement when last report was sent: */
    struct {
        uint64_t total_octets;
        uint64_t ul_octets;
        uint64_t dl_octets;
        uint64_t total_pkts;
        uint64_t ul_pkts;
        uint64_t dl_pkts;
        ogs_time_t timestamp;
    } last_report;
    /* Pending threshold/time report snapshot committed on accepted report
     * response.  Until then counters remain recoverable through Query URR. */
    bool report_pending;
    /* Volume quota enforcement baseline for the currently granted quota. */
    uint64_t quota_base_total;
    bool quota_blocked;
    struct {
        uint64_t total_octets;
        uint64_t ul_octets;
        uint64_t dl_octets;
        uint64_t total_pkts;
        uint64_t ul_pkts;
        uint64_t dl_pkts;
        ogs_time_t timestamp;
        uint32_t seqn;
        uint32_t start_time;
        uint32_t end_time;
        uint32_t duration;
        uint32_t first_packet;
        uint32_t last_packet;
        uint32_t trigger;
        ogs_pfcp_volume_measurement_t vol;
    } pending_report;
    /* Last Query URR response, keyed by Query URR Reference (idempotent
     * retry after SMF restart/crash before durable persistence). */
    bool query_cache_valid;
    uint8_t query_ref[16];
    uint16_t query_ref_len;
    uint32_t query_urr_id;
    int query_num;
    struct {
        uint32_t seqn;
        uint32_t start_time;
        uint32_t end_time;
        uint32_t duration;
        uint32_t first_packet;
        uint32_t last_packet;
        uint32_t trigger;
        ogs_pfcp_volume_measurement_t vol;
    } query_cache[2];
} upf_sess_urr_acc_t;

#define UPF_SESS(pfcp_sess) ogs_container_of(pfcp_sess, upf_sess_t, pfcp)
typedef struct upf_sess_s {
    ogs_lnode_t     lnode;
    ogs_pool_id_t   id;
    ogs_pool_id_t   *upf_n4_seid_node;  /* A node of UPF-N4-SEID */

    ogs_pfcp_sess_t pfcp;

    uint64_t        upf_n4_seid;        /* UPF SEID is derived from NODE */
    struct {
        uint64_t    seid;
        ogs_ip_t    ip;
    } smf_n4_f_seid;                    /* SMF SEID is received from Peer */

    /* APN Configuration */
    ogs_pfcp_ue_ip_t *ipv4;
    ogs_pfcp_ue_ip_t *ipv6;

    ogs_ipsubnet_t   *ipv4_framed_routes;
    ogs_ipsubnet_t   *ipv6_framed_routes;

    char            *gx_sid;            /* Gx Session ID */
    ogs_pfcp_node_t *pfcp_node;

    /* Accounting: */
    upf_sess_urr_acc_t urr_acc[OGS_MAX_NUM_OF_URR]; /* FIXME: This probably needs to be mved to a hashtable or alike */
    char            *apn_dnn;            /* APN/DNN Item */

    /* Bounded retention timer for a session gated after SMF restart. */
    ogs_timer_t     *t_retention;
    bool            nssai_present;      /* 5GC session establishment marker */
} upf_sess_t;

void upf_context_init(void);
void upf_context_final(void);
upf_context_t *upf_self(void);

int upf_context_parse_config(void);

upf_sess_t *upf_sess_add_by_message(ogs_pfcp_message_t *message);

upf_sess_t *upf_sess_add(ogs_pfcp_f_seid_t *f_seid);
int upf_sess_remove(upf_sess_t *sess);
void upf_sess_remove_all(void);
upf_sess_t *upf_sess_find_by_smf_n4_seid(uint64_t seid);
upf_sess_t *upf_sess_find_by_smf_n4_f_seid(ogs_pfcp_f_seid_t *f_seid);
upf_sess_t *upf_sess_find_by_upf_n4_seid(uint64_t seid);
upf_sess_t *upf_sess_find_by_ipv4(uint32_t addr);
upf_sess_t *upf_sess_find_by_ipv6(uint32_t *addr6);
upf_sess_t *upf_sess_find_by_id(ogs_pool_id_t id);

uint8_t upf_sess_set_ue_ip(upf_sess_t *sess,
        uint8_t session_type, ogs_pfcp_pdr_t *pdr);
uint8_t upf_sess_set_ue_ipv4_framed_routes(upf_sess_t *sess,
        char *framed_routes[]);
uint8_t upf_sess_set_ue_ipv6_framed_routes(upf_sess_t *sess,
        char *framed_routes[]);

bool upf_sess_urr_acc_admit_pdr(upf_sess_t *sess, ogs_pfcp_pdr_t *pdr,
        size_t size);
void upf_sess_urr_acc_add(upf_sess_t *sess, ogs_pfcp_urr_t *urr, size_t size, bool is_uplink);
void upf_sess_urr_acc_quota_renew(upf_sess_t *sess, ogs_pfcp_urr_t *urr);
void upf_sess_urr_acc_quota_block_install(upf_sess_t *sess, ogs_pfcp_urr_t *urr);
void upf_sess_urr_acc_resume_after_report(upf_sess_t *sess);
void upf_sess_urr_acc_fill_usage_report(upf_sess_t *sess, const ogs_pfcp_urr_t *urr,
                                        ogs_pfcp_user_plane_report_t *report, unsigned int idx);
void upf_sess_urr_acc_snapshot(upf_sess_t *sess, ogs_pfcp_urr_t *urr);
void upf_sess_urr_acc_prepare_report(upf_sess_t *sess, ogs_pfcp_urr_t *urr,
        const ogs_pfcp_user_plane_report_t *report);
void upf_sess_urr_acc_commit_pending(upf_sess_t *sess);
void upf_sess_urr_acc_commit_pending_seqn(upf_sess_t *sess,
        uint32_t urr_id, bool urr_valid, uint32_t seqn, bool valid);
void upf_sess_arm_retention(upf_sess_t *sess);

#define UPF_RETAINED_SESSION_TIMEOUT_SEC 300
void upf_deletion_tombstone_store(ogs_pfcp_node_t *node,
        uint64_t up_seid, uint64_t cp_seid,
        const ogs_pfcp_user_plane_report_t *report);
bool upf_deletion_tombstone_find(ogs_pfcp_node_t *node,
        uint64_t up_seid, uint64_t *cp_seid,
        ogs_pfcp_user_plane_report_t *report);
bool upf_sess_urr_acc_query(upf_sess_t *sess, ogs_pfcp_urr_t *urr,
        const uint8_t *ref, uint16_t ref_len,
        ogs_pfcp_user_plane_report_t *report);
void upf_sess_urr_acc_timers_setup(upf_sess_t *sess, ogs_pfcp_urr_t *urr);
void upf_sess_urr_acc_remove(upf_sess_t *sess, ogs_pfcp_urr_t *urr);
void upf_sess_urr_acc_remove_all(upf_sess_t *sess);

#ifdef __cplusplus
}
#endif

#endif /* UPF_CONTEXT_H */
