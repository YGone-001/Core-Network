#ifndef SMF_NCHF_RESPONSE_H
#define SMF_NCHF_RESPONSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Validate an Nchf multipleUnitInformation charging response against the
 * supported contract. Returns the per-unit result code (5012 on a contract
 * violation) and fills the disposition fields. Never returns a usable grant
 * for a malformed, ambiguous or rejected response.
 */
uint32_t smf_nchf_validate_charging_response(const char *json,
        uint32_t expected_rg, uint64_t *granted, uint32_t *validity,
        bool *final_unit, uint32_t *unit_rc, bool *well_formed);

#ifdef __cplusplus
}
#endif

/* Disposition of one Nchf charging response according to its operation,
 * HTTP status and body contract. Never supplies a usable grant for a
 * rejected, malformed or contradictory response. */
typedef struct smf_nchf_response_result_s {
    uint64_t granted;
    uint32_t validity;
    bool final_unit;
    uint32_t unit_rc;
    bool well_formed;
    bool success;
    bool known_refusal;
    bool ambiguous;
    bool resource_closed;        /* HTTP 410: resource closure, not settlement */
    bool unresolved_financial;   /* reported usage could not be settled */
    bool settlement_committed;   /* 200/204: exact invocation settled */
    bool late_outcome_retryable; /* exact Release 503 ProblemDetails contract */
    char cause[64];              /* Problem cause when present */
} smf_nchf_response_result_t;

void smf_nchf_evaluate_response(uint32_t op_type, long status,
        bool response_received, const char *body, uint32_t expected_rg,
        smf_nchf_response_result_t *out);

/* Strict Release-only HTTP 503 ProblemDetails contract check.  Requires a
 * complete application/problem+json document with status 503 and the exact
 * cause LATE_USAGE_OUTCOME_PERSIST_FAILED.  A bound producer, when supplied,
 * must not be contradicted by an unknown response producer. */
bool smf_nchf_release_503_retryable(long status, bool response_received,
        const char *content_type, const char *body,
        const char *expected_producer, const char *response_producer,
        char *cause_out, size_t cause_len);

void smf_nchf_evaluate_response_ex(uint32_t op_type, long status,
        bool response_received, const char *content_type, const char *body,
        const char *expected_producer, const char *response_producer,
        uint32_t expected_rg, smf_nchf_response_result_t *out);

/* True when cumulative/derived usage cannot be represented exactly in the
 * supported 0..2^53-1 Nchf range (or wraps uint64). */
bool smf_nchf_volume_range_bad(uint64_t ul, uint64_t dl,
        uint64_t last_ul, uint64_t last_dl);
/* Remaining entitlement to install in PFCP for a renewal response, after
 * subtracting usage already reported after the OCS baseline (in-flight or
 * concurrent report window). Saturates safely and scales the threshold. */
uint64_t smf_nchf_effective_grant(uint64_t granted,
        uint64_t cur_ul, uint64_t cur_dl,
        uint64_t base_ul, uint64_t base_dl,
        uint32_t orig_threshold, uint32_t *threshold);


#endif /* SMF_NCHF_RESPONSE_H */
