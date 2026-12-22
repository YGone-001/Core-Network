#ifndef SMF_CHARGING_JOURNAL_H
#define SMF_CHARGING_JOURNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SMF_JOURNAL_SCHEMA_VERSION_V1 1
#define SMF_JOURNAL_SCHEMA_VERSION    2
#define SMF_JOURNAL_REQUEST_MAX      16384

typedef enum {
    SMF_JOP_CREATE = 1,
    SMF_JOP_UPDATE = 2,
    SMF_JOP_RELEASE = 3,
    SMF_JOP_RECOVERY = 4,
    SMF_JOP_UR_SEQN_SUMMARY = 5,
} smf_journal_op_type_e;

typedef enum {
    SMF_JOP_STATE_PREPARED = 1,
    SMF_JOP_STATE_DISPATCHED = 2,
    SMF_JOP_STATE_RESPONSE_RECEIVED = 3,
    SMF_JOP_STATE_PFCP_APPLIED = 4,
    SMF_JOP_STATE_COMPLETED = 5,
    SMF_JOP_STATE_OUTCOME_UNKNOWN = 6,
    SMF_JOP_STATE_RECOVERY_REQUIRED = 7,
    SMF_JOP_STATE_TERMINAL_FAILURE = 8,
    SMF_JOP_STATE_RECOVERY_CLEANED = 9,
    SMF_JOP_STATE_UNRESOLVED = 10,
    SMF_JOP_STATE_HANDOFF_PENDING = 11,
    SMF_JOP_STATE_HANDOFF_REVIEW = 12,
    SMF_JOP_STATE_HANDOFF_EXHAUSTED = 13,
} smf_journal_op_state_e;

/* Durable release receipt handoff (protocol version 1).  Only an exact,
 * trusted Release HTTP 503 + ProblemDetails cause carries this marker; old
 * journal records default to version 0 and are never promoted. */
#define SMF_RELEASE_HANDOFF_VERSION 1

typedef enum {
    SMF_RELEASE_HANDOFF_NONE = 0,
    SMF_RELEASE_HANDOFF_PENDING = 1,
    SMF_RELEASE_HANDOFF_IN_FLIGHT = 2,
    SMF_RELEASE_HANDOFF_STOPPED_UNRESOLVED = 3,
    SMF_RELEASE_HANDOFF_EXHAUSTED = 4,
    SMF_RELEASE_HANDOFF_COMMITTED = 5,
    SMF_RELEASE_HANDOFF_REVIEW = 6,
} smf_release_handoff_state_e;

typedef enum {
    SMF_JOP_REC_STAGE_NONE = 0,
    SMF_JOP_REC_STAGE_STARTED = 1,
    SMF_JOP_REC_STAGE_REPLAY_NCHF = 2,
    SMF_JOP_REC_STAGE_QUERY_PENDING = 3,
    SMF_JOP_REC_STAGE_USAGE_PERSISTED = 4,
    SMF_JOP_REC_STAGE_UPDATE_PENDING = 5,
    SMF_JOP_REC_STAGE_FINANCIAL_SETTLED = 6,
    SMF_JOP_REC_STAGE_DELETE_PENDING = 7,
    SMF_JOP_REC_STAGE_PFCP_DELETED = 8,
    SMF_JOP_REC_STAGE_RELEASE_PENDING = 9,
    SMF_JOP_REC_STAGE_COMPLETED = 10,
    SMF_JOP_REC_STAGE_UNRESOLVED = 11,
} smf_journal_recovery_stage_e;

typedef enum {
    SMF_JOP_REC_CLASS_NONE = 0,
    SMF_JOP_REC_CLASS_UPF_ALIVE = 1,
    SMF_JOP_REC_CLASS_UPF_RESTARTED = 2,
    SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE = 3,
    SMF_JOP_REC_CLASS_SESSION_ABSENT = 4,
    SMF_JOP_REC_CLASS_URR_QUERY_FAILED = 5,
    SMF_JOP_REC_CLASS_UNKNOWN_ESTABLISHMENT = 6,
    SMF_JOP_REC_CLASS_UNRESOLVED_USAGE = 7,
    SMF_JOP_REC_CLASS_RECOVERED = 8,
    SMF_JOP_REC_CLASS_UPF_IDENTITY_MISMATCH = 9,
    SMF_JOP_REC_CLASS_RECOVERY_OWNER_MISMATCH = 10,
    SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE = 11,
    SMF_JOP_REC_CLASS_RETRY_EXHAUSTED = 12,
    SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED = 13,
    SMF_JOP_REC_CLASS_COUNTER_REGRESSION = 14,
} smf_journal_recovery_class_e;

typedef struct smf_journal_op_s {
    uint32_t schema_version;
    char op_id[65];
    uint32_t op_type;
    uint32_t state;

    /* Charging session identity (no raw SUPI in identity fields). */
    char charging_session_id[65];
    char subscriber_ref[65];
    uint32_t psi;
    char dnn[100];
    char charging_path[16];
    char session_state[16];

    /* CHF resource identity / binding. */
    char ref[128];
    char producer_id[64];
    char target_apiroot[256];
    char api_version[16];

    /* Sequence and usage / grant. */
    uint32_t seq;
    uint32_t last_confirmed_seq;
    uint32_t charging_id;
    uint32_t urr_id;
    uint32_t pfcp_ur_seqn;
    bool pfcp_ur_seqn_valid;
    uint64_t used;
    uint64_t requested;
    uint64_t ul_octets;
    uint64_t dl_octets;
    uint64_t granted;
    uint32_t validity_time;
    bool final_unit;
    uint32_t result_code;
    uint32_t http_status;
    bool pfcp_applied;
    uint32_t recovery_attempts;
    char outcome_note[128];

    /* Schema v2: PFCP identity and reconciliation state. */
    uint64_t pfcp_cp_seid;
    uint64_t pfcp_up_seid;
    char pfcp_node_addr[128];
    uint32_t pfcp_upf_recovery;
    uint32_t pfcp_assoc_generation;
    uint32_t pfcp_node_id_type;
    char pfcp_node_id_value[128];
    uint32_t pfcp_cp_node_id_type;
    char pfcp_cp_node_id_value[128];
    uint32_t pfcp_ur_seqn_epoch;
    uint32_t pfcp_ul_far_id;
    uint32_t pfcp_dl_far_id;
    char pfcp_op_id[65];
    uint32_t pfcp_tx_state;
    uint32_t pfcp_pending;
    uint32_t pfcp_last_cause;
    uint32_t recovery_stage;
    uint32_t recovery_class;
    uint64_t recovered_ul_octets;
    uint64_t recovered_dl_octets;
    char recovery_update_op_id[65];
    char recovery_release_op_id[65];
    bool recovery_financial_settled;
    bool recovery_final_usage_frozen;
    bool recovery_pfcp_deleted;
    bool pfcp_establishment_dispatched;

    /* Durable receipt handoff of the original immutable Release request. */
    uint32_t release_handoff_version;
    uint32_t release_handoff_state;
    uint32_t release_handoff_attempts;
    uint32_t release_handoff_max_attempts;
    uint32_t release_handoff_rating_group;
    uint32_t release_handoff_http_status;
    uint32_t release_handoff_last_status;
    uint64_t release_handoff_next_at;
    uint64_t release_handoff_last_at;
    char release_handoff_cause[64];
    char release_handoff_last_cause[64];
    char release_handoff_body_hash[65];

    /* Immutable Nchf JSON request body. */
    char request_body[SMF_JOURNAL_REQUEST_MAX];

    uint64_t created_at;
    uint64_t updated_at;
} smf_journal_op_t;

int smf_charging_journal_init(const char *dir);
void smf_charging_journal_fini(void);

/* Append result distinguishes definite pre-write failure, a write whose
 * fsync was not confirmed, and a durable record whose in-memory index update
 * failed.  Callers must not treat any non-OK result as "nothing on disk". */
typedef enum {
    SMF_JOURNAL_APPEND_OK = 0,
    SMF_JOURNAL_APPEND_BEFORE_WRITE = 1,
    SMF_JOURNAL_APPEND_UNCERTAIN_WRITE = 2,
    SMF_JOURNAL_APPEND_INDEX_FAILED = 3,
    SMF_JOURNAL_APPEND_STALE_VIEW = 4,
    SMF_JOURNAL_APPEND_CONFLICT = 5,
} smf_journal_append_result_e;

smf_journal_append_result_e smf_charging_journal_append_ex(
        const smf_journal_op_t *op);
/* Checked transition: reloads if needed, then verifies the stored snapshot
 * still matches expected before appending next.  A conflict never writes. */
smf_journal_append_result_e smf_charging_journal_append_checked(
        const smf_journal_op_t *expected, const smf_journal_op_t *next);
bool smf_charging_journal_append(const smf_journal_op_t *op);
/* Re-read the journal from disk and replace the in-memory index.  Used after
 * an uncertain/partial cache update so no stale snapshot is reused. */
bool smf_charging_journal_reload(void);
bool smf_charging_journal_get(const char *op_id, smf_journal_op_t *out);
smf_journal_op_t *smf_charging_journal_get_all(size_t *count);
void smf_charging_journal_free_ops(smf_journal_op_t *ops);
const char *smf_charging_journal_dir(void);
bool smf_charging_journal_stale(void);
const char *smf_charging_journal_last_error(void);
bool smf_charging_journal_op_confirmed(const char *op_id);
bool smf_charging_journal_confirm_unconfirmed(void);

bool smf_charging_journal_note_ur_seqn(const char *session_id,
        uint64_t cp_seid, uint64_t up_seid,
        uint32_t node_id_type, const char *node_id_value,
        uint32_t generation, uint32_t urr_id, uint32_t seqn);
bool smf_charging_journal_seqn_seen(const char *session_id,
        uint64_t cp_seid, uint64_t up_seid,
        uint32_t node_id_type, const char *node_id_value,
        uint32_t generation, uint32_t urr_id, uint32_t seqn);
bool smf_charging_journal_close_ur_summary(const char *session_id);

#ifdef __cplusplus
}
#endif

#endif /* SMF_CHARGING_JOURNAL_H */
