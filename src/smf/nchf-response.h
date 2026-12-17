#ifndef SMF_NCHF_RESPONSE_H
#define SMF_NCHF_RESPONSE_H

#include <stdbool.h>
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
} smf_nchf_response_result_t;

void smf_nchf_evaluate_response(uint32_t op_type, long status,
        bool response_received, const char *body, uint32_t expected_rg,
        smf_nchf_response_result_t *out);

/* True when cumulative/derived usage cannot be represented exactly in the
 * supported 0..2^53-1 Nchf range (or wraps uint64). */
bool smf_nchf_volume_range_bad(uint64_t ul, uint64_t dl,
        uint64_t last_ul, uint64_t last_dl);

#endif /* SMF_NCHF_RESPONSE_H */
