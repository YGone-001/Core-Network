#ifndef SMF_NCHF_H
#define SMF_NCHF_H

#include "ogs-diameter-gy.h"
#include "charging-journal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct smf_sess_s smf_sess_t;

typedef struct smf_nchf_message_s {
    ogs_diam_gy_message_t *gy_message;
    char ref[128];
    char producer_id[64];
    char target_apiroot[256];
    char op_id[65];
    char session_id[65];
    bool recovery;
    bool response_received;
    bool transport_unknown;
    bool known_refusal;
    bool resource_closed;
    bool unresolved_financial;
    bool settlement_committed;
    bool release_503_retryable;
    char cause[64];
    long http_status;
    uint64_t used;
    uint64_t ul_octets;
    uint64_t dl_octets;
    uint32_t seq;
} smf_nchf_message_t;

typedef struct smf_nchf_recovery_meta_s {
    char charging_session_id[65];
    char subscriber_ref[65];
    char dnn[100];
    char ref[128];
    char producer_id[64];
    char target_apiroot[256];
    char api_version[16];
    char pfcp_node_addr[128];
    uint32_t pfcp_node_id_type;
    char pfcp_node_id_value[128];
    uint32_t pfcp_cp_node_id_type;
    char pfcp_cp_node_id_value[128];
    uint32_t pfcp_assoc_generation;
    char prior_body[SMF_JOURNAL_REQUEST_MAX];
    uint32_t psi;
    uint32_t charging_id;
    uint32_t max_seq;
    uint32_t urr_id;
    uint32_t pfcp_ul_far_id;
    uint32_t pfcp_dl_far_id;
    uint32_t pfcp_upf_recovery;
    uint64_t pfcp_cp_seid;
    uint64_t pfcp_up_seid;
    uint64_t last_ul_octets;
    uint64_t last_dl_octets;
    bool have_resource;
    bool release_completed;
} smf_nchf_recovery_meta_t;

int smf_nchf_init(void);
void smf_nchf_final(void);

void smf_nchf_adopt(smf_sess_t *sess, const smf_nchf_message_t *msg);
bool smf_nchf_start_release(smf_sess_t *sess);
void smf_nchf_on_pfcp_result(smf_sess_t *sess, bool success);
void smf_nchf_detached_cleanup(const char *op_id);

void smf_test_failpoint(const char *name);

bool smf_nchf_ur_seqn_seen(smf_sess_t *sess, uint32_t urr_id,
        uint32_t seqn);
void smf_nchf_note_ur_seqn(smf_sess_t *sess, uint32_t urr_id,
        uint32_t seqn);
bool smf_nchf_usage_range_bad(smf_sess_t *sess);

bool smf_nchf_recovery_meta(const char *session_id,
        smf_nchf_recovery_meta_t *meta);
void smf_nchf_recovery_make_op_id(const char *session_id, uint32_t type,
        uint32_t seq, char out[65]);
bool smf_nchf_recovery_prepare_update(const char *session_id, uint32_t seq,
        uint64_t used, uint64_t ul_octets, uint64_t dl_octets,
        smf_journal_op_t *out);
bool smf_nchf_recovery_prepare_release(const char *session_id, uint32_t seq,
        smf_journal_op_t *out);
bool smf_nchf_recovery_dispatch(const smf_journal_op_t *op);
void smf_nchf_mark_pfcp_establishment(smf_sess_t *sess);
bool smf_nchf_release_is_trusted_receipt(const smf_journal_op_t *op);
bool smf_nchf_recovery_complete_receipt(const smf_journal_op_t *receipt,
        const char *note);
bool smf_nchf_local_finalize_session(const char *session_id);


#ifdef __cplusplus
}
#endif

#endif /* SMF_NCHF_H */
