#ifndef SMF_CHARGING_JOURNAL_H
#define SMF_CHARGING_JOURNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SMF_JOURNAL_SCHEMA_VERSION   1
#define SMF_JOURNAL_REQUEST_MAX      16384

typedef enum {
    SMF_JOP_CREATE = 1,
    SMF_JOP_UPDATE = 2,
    SMF_JOP_RELEASE = 3,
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
} smf_journal_op_state_e;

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

    /* Immutable Nchf JSON request body. */
    char request_body[SMF_JOURNAL_REQUEST_MAX];

    uint64_t created_at;
    uint64_t updated_at;
} smf_journal_op_t;

int smf_charging_journal_init(const char *dir);
void smf_charging_journal_fini(void);

bool smf_charging_journal_append(const smf_journal_op_t *op);
bool smf_charging_journal_get(const char *op_id, smf_journal_op_t *out);
smf_journal_op_t *smf_charging_journal_get_all(size_t *count);
void smf_charging_journal_free_ops(smf_journal_op_t *ops);
const char *smf_charging_journal_dir(void);

#ifdef __cplusplus
}
#endif

#endif /* SMF_CHARGING_JOURNAL_H */
