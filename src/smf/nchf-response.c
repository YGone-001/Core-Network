/*
 * Nchf charging response contract validation (pure, unit-testable).
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ogs-core.h"
#include "sbi/openapi/external/cJSON.h"

#include "nchf-response.h"

#define NCHF_RESPONSE_MAX_EXACT_INT 9007199254740991ULL

static bool json_u64_strict(const cJSON *obj, const char *key, uint64_t *out)
{
    cJSON *item;
    double v;

    if (!obj || !cJSON_IsObject(obj))
        return false;
    item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item))
        return false;
    v = item->valuedouble;
    if (!(v >= 0) || v > (double)NCHF_RESPONSE_MAX_EXACT_INT)
        return false;
    if (v > (double)(uint64_t)v)
        return false;
    *out = (uint64_t)v;
    return true;
}

static bool json_u32_strict(const cJSON *obj, const char *key, uint32_t *out)
{
    cJSON *item;
    double v;

    if (!obj || !cJSON_IsObject(obj))
        return false;
    item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item))
        return false;
    v = item->valuedouble;
    if (!(v >= 0) || v > (double)UINT32_MAX)
        return false;
    if (v > (double)(uint32_t)v)
        return false;
    *out = (uint32_t)v;
    return true;
}

/*
 * Validate an Nchf multipleUnitInformation response against the supported
 * contract.  A response is usable only when it is structurally valid, for
 * the expected rating group, and self-consistent:
 *   - exactly one unit with a numeric service identity matching expected_rg
 *   - numeric integral resultCode, validityTime and totalVolume
 *   - positive grant is accepted on resultCode 2001
 *   - zero/absent grant is accepted only together with a valid TERMINATE FUI
 *   - any non-2001 result code never carries a usable grant
 *   - fractional, negative or out-of-range numbers are rejected
 */
uint32_t smf_nchf_validate_charging_response(const char *json,
        uint32_t expected_rg, uint64_t *granted, uint32_t *validity,
        bool *final_unit, uint32_t *unit_rc, bool *well_formed)
{
    cJSON *root = NULL;
    cJSON *units, *unit, *item, *granted_obj, *fui, *action;
    uint32_t rc = 5012;
    uint32_t rg = 0;
    uint32_t result_code = 0;
    uint32_t val_time = 0;
    uint64_t vol = 0;
    bool have_grant = false;
    bool have_result = false;
    bool have_rg = false;
    bool fui_terminate = false;
    bool valid = false;

    *granted = 0;
    *validity = 0;
    *final_unit = false;
    *unit_rc = 5012;
    *well_formed = false;

    if (!json || !json[0])
        return rc;
    root = cJSON_Parse(json);
    if (!root || !cJSON_IsObject(root))
        goto done;

    units = cJSON_GetObjectItemCaseSensitive(root, "multipleUnitInformation");
    if (!cJSON_IsArray(units) || cJSON_GetArraySize(units) != 1) {
        ogs_warn("[nchf] grant response missing/ambiguous multipleUnitInformation");
        goto done;
    }
    unit = cJSON_GetArrayItem(units, 0);
    if (!cJSON_IsObject(unit))
        goto done;

    if (!json_u32_strict(unit, "resultCode", &result_code)) {
        ogs_warn("[nchf] grant response invalid resultCode");
        goto done;
    }
    have_result = true;

    if (!json_u32_strict(unit, "ratingGroup", &rg)) {
        ogs_warn("[nchf] grant response missing/invalid ratingGroup");
        goto done;
    }
    have_rg = true;
    if (rg != expected_rg) {
        ogs_warn("[nchf] grant response ratingGroup=%u expected=%u",
                rg, expected_rg);
        goto done;
    }

    item = cJSON_GetObjectItemCaseSensitive(unit, "validityTime");
    if (item) {
        if (!json_u32_strict(unit, "validityTime", &val_time)) {
            ogs_warn("[nchf] grant response invalid validityTime");
            goto done;
        }
    }

    granted_obj = cJSON_GetObjectItemCaseSensitive(unit, "grantedUnit");
    if (granted_obj) {
        if (!cJSON_IsObject(granted_obj) ||
                !json_u64_strict(granted_obj, "totalVolume", &vol)) {
            ogs_warn("[nchf] grant response invalid grantedUnit.totalVolume");
            goto done;
        }
        have_grant = true;
    }

    fui = cJSON_GetObjectItemCaseSensitive(unit, "finalUnitIndication");
    if (fui) {
        if (!cJSON_IsObject(fui)) {
            ogs_warn("[nchf] grant response invalid finalUnitIndication");
            goto done;
        }
        action = cJSON_GetObjectItemCaseSensitive(fui, "finalUnitAction");
        if (!cJSON_IsString(action) || !action->valuestring ||
                strcmp(action->valuestring, "TERMINATE") != 0) {
            ogs_warn("[nchf] grant response unsupported/invalid finalUnitAction");
            goto done;
        }
        fui_terminate = true;
    }

    if (result_code == 2001) {
        if (have_grant && vol > 0) {
            /* Positive grant: accepted, optionally with FUI. */
            valid = true;
        } else {
            /* Zero or absent grant must carry TERMINATE. */
            if (!fui_terminate) {
                ogs_warn("[nchf] zero/absent grant without TERMINATE FUI");
                goto done;
            }
            vol = 0;
            valid = true;
        }
    } else {
        /* A non-success result code must not carry a usable grant. */
        if (have_grant && vol > 0) {
            ogs_warn("[nchf] non-2001 resultCode=%u with positive grant",
                    result_code);
            goto done;
        }
        vol = 0;
        valid = true;
    }

    rc = result_code;
    *unit_rc = result_code;
    *validity = val_time;
    *granted = (result_code == 2001 && have_grant) ? vol : 0;
    *final_unit = fui_terminate;
    *well_formed = valid;
    (void)have_result;
    (void)have_rg;

done:
    if (root)
        cJSON_Delete(root);
    return rc;
}


static void response_problem_cause(const char *body, char *out, size_t len)
{
    cJSON *root;
    cJSON *cause;

    if (!out || len == 0)
        return;
    out[0] = '\0';
    if (!body || !body[0])
        return;
    root = cJSON_Parse(body);
    if (!root || !cJSON_IsObject(root)) {
        if (root)
            cJSON_Delete(root);
        return;
    }
    cause = cJSON_GetObjectItemCaseSensitive(root, "cause");
    if (cJSON_IsString(cause) && cause->valuestring)
        snprintf(out, len, "%s", cause->valuestring);
    cJSON_Delete(root);
}

bool smf_nchf_release_503_retryable(long status, bool response_received,
        const char *content_type, const char *body,
        const char *expected_producer, const char *response_producer,
        char *cause_out, size_t cause_len)
{
    cJSON *root = NULL;
    cJSON *type, *title, *detail, *cause, *st;
    const char *ct = content_type ? content_type : "";
    const char *parse_end = NULL;
    bool ok = false;

    if (cause_out && cause_len)
        cause_out[0] = '\0';
    if (!response_received || status != 503 || !body || !body[0])
        return false;
    if (strncasecmp(ct, "application/problem+json",
                strlen("application/problem+json")) != 0)
        return false;
    if (ct[strlen("application/problem+json")] != '\0' &&
            ct[strlen("application/problem+json")] != ';' &&
            ct[strlen("application/problem+json")] != ' ' &&
            ct[strlen("application/problem+json")] != '\t')
        return false;
    if (response_producer && response_producer[0]) {
        if (!expected_producer || !expected_producer[0] ||
                strcmp(expected_producer, response_producer) != 0)
            return false;
    }
    root = cJSON_ParseWithOpts(body, &parse_end, 1);
    if (!root || !cJSON_IsObject(root))
        goto done;
    type = cJSON_GetObjectItemCaseSensitive(root, "type");
    title = cJSON_GetObjectItemCaseSensitive(root, "title");
    detail = cJSON_GetObjectItemCaseSensitive(root, "detail");
    cause = cJSON_GetObjectItemCaseSensitive(root, "cause");
    st = cJSON_GetObjectItemCaseSensitive(root, "status");
    if (!cJSON_IsString(type) || !type->valuestring || !type->valuestring[0])
        goto done;
    if (!cJSON_IsString(title) || !title->valuestring ||
            !title->valuestring[0])
        goto done;
    if (detail && !cJSON_IsString(detail))
        goto done;
    if (!cJSON_IsNumber(st) ||
            !(st->valuedouble >= 503.0 && st->valuedouble <= 503.0))
        goto done;
    if (!cJSON_IsString(cause) || !cause->valuestring ||
            strcmp(cause->valuestring, "LATE_USAGE_OUTCOME_PERSIST_FAILED") != 0)
        goto done;
    if (cause_out && cause_len)
        snprintf(cause_out, cause_len, "%s", cause->valuestring);
    ok = true;

done:
    if (root)
        cJSON_Delete(root);
    return ok;
}

void smf_nchf_evaluate_response_ex(uint32_t op_type, long status,
        bool response_received, const char *content_type, const char *body,
        const char *expected_producer, const char *response_producer,
        uint32_t expected_rg, smf_nchf_response_result_t *out)
{
    memset(out, 0, sizeof(*out));
    out->unit_rc = 5012;

    if (!response_received) {
        out->ambiguous = true;
        return;
    }

    if (op_type == 3) { /* Release */
        if (status == 200 || status == 204) {
            out->unit_rc = 2001;
            out->well_formed = true;
            out->success = true;
            out->settlement_committed = true;
            return;
        }
        if (status == 410) {
            /* Resource closure is not proof that this invocation settled any
             * reported usage.  A bare 410 or a zero-tail closure is recorded
             * separately from an unresolved nonzero tail. */
            response_problem_cause(body, out->cause, sizeof(out->cause));
            out->resource_closed = true;
            if (!strcmp(out->cause,
                        "FINAL_USAGE_UNRESOLVED_AFTER_RELEASE"))
                out->unresolved_financial = true;
            return;
        }
        if (status >= 400 && status < 500) {
            response_problem_cause(body, out->cause, sizeof(out->cause));
            out->known_refusal = true;
            return;
        }
        if (status == 503 &&
                smf_nchf_release_503_retryable(status, response_received,
                    content_type, body, expected_producer,
                    response_producer, out->cause, sizeof(out->cause))) {
            out->late_outcome_retryable = true;
            out->ambiguous = true; /* conservative fallback if handoff cannot persist */
            return;
        }
        out->ambiguous = true;
        return;
    }

    if (status >= 400 && status < 500) {
        /* A rejected HTTP response never supplies a usable grant, even
         * when its body carries resultCode 2001 and grantedUnit. */
        response_problem_cause(body, out->cause, sizeof(out->cause));
        if (!strcmp(out->cause,
                    "FINAL_USAGE_UNRESOLVED_AFTER_RELEASE")) {
            out->resource_closed = true;
            out->unresolved_financial = true;
            return;
        }
        out->known_refusal = true;
        return;
    }

    if ((op_type == 1 && status == 201) ||
            (op_type == 2 && status == 200)) {
        out->unit_rc = smf_nchf_validate_charging_response(body,
                expected_rg, &out->granted, &out->validity,
                &out->final_unit, &out->unit_rc, &out->well_formed);
        out->success = out->well_formed && out->unit_rc == 2001;
        if (!out->success) {
            out->granted = 0;
            out->validity = 0;
            out->final_unit = false;
            if (!out->well_formed)
                out->ambiguous = true;
        }
        return;
    }
    out->ambiguous = true;
}

void smf_nchf_evaluate_response(uint32_t op_type, long status,
        bool response_received, const char *body, uint32_t expected_rg,
        smf_nchf_response_result_t *out)
{
    smf_nchf_evaluate_response_ex(op_type, status, response_received,
            NULL, body, NULL, NULL, expected_rg, out);
}

bool smf_nchf_volume_range_bad(uint64_t ul, uint64_t dl,
        uint64_t last_ul, uint64_t last_dl)
{
    uint64_t cur, last;

    if (ul > UINT64_MAX - dl || ul > NCHF_RESPONSE_MAX_EXACT_INT ||
            dl > NCHF_RESPONSE_MAX_EXACT_INT)
        return true;
    if (last_ul > UINT64_MAX - last_dl)
        return true;
    cur = ul + dl;
    last = last_ul + last_dl;
    if (cur >= last && cur - last > NCHF_RESPONSE_MAX_EXACT_INT)
        return true;
    return false;
}

uint64_t smf_nchf_effective_grant(uint64_t granted,
        uint64_t cur_ul, uint64_t cur_dl,
        uint64_t base_ul, uint64_t base_dl,
        uint32_t orig_threshold, uint32_t *threshold)
{
    uint64_t cur, base, beyond = 0;

    if (threshold)
        *threshold = orig_threshold;
    if (cur_ul > UINT64_MAX - cur_dl)
        cur = UINT64_MAX;
    else
        cur = cur_ul + cur_dl;
    if (base_ul > UINT64_MAX - base_dl)
        base = UINT64_MAX;
    else
        base = base_ul + base_dl;
    if (cur > base)
        beyond = cur - base;
    if (beyond >= granted) {
        if (threshold)
            *threshold = 0;
        return 0;
    }
    if (beyond > 0) {
        uint64_t effective = granted - beyond;
        if (threshold)
            *threshold = (uint32_t)(effective / 10);
        return effective;
    }
    return granted;
}
