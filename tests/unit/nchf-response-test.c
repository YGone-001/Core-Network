/*
 * Unit tests for the Nchf charging response contract validator.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "nchf-response.h"

static int failures;
static int checks;

static void expect(const char *name, const char *json, uint32_t rg,
        uint32_t exp_rc, uint64_t exp_granted, uint32_t exp_validity,
        bool exp_fui, bool exp_well)
{
    uint64_t granted = 999;
    uint32_t validity = 999;
    bool fui = true;
    uint32_t unit_rc = 999;
    bool well = true;
    uint32_t rc;

    checks++;
    rc = smf_nchf_validate_charging_response(json, rg, &granted,
            &validity, &fui, &unit_rc, &well);
    if (rc != exp_rc || unit_rc != exp_rc || granted != exp_granted ||
            validity != exp_validity || fui != exp_fui ||
            well != exp_well) {
        printf("FAIL %s: rc=%u unit_rc=%u granted=%llu validity=%u "
               "fui=%d well=%d\n", name, rc, unit_rc,
               (unsigned long long)granted, validity, fui, well);
        failures++;
    }
}

static void valid_positive(void)
{
    expect("positive grant",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100},"
        "\"validityTime\":300}]}",
        1001, 2001, 100, 300, false, true);
}

static void valid_boundaries(void)
{
    expect("max exact totalVolume",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":"
        "9007199254740991}}]}",
        1001, 2001, 9007199254740991ULL, 0, false, true);
    expect("positive with FUI",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":5},"
        "\"finalUnitIndication\":{\"finalUnitAction\":\"TERMINATE\"}}]}",
        1001, 2001, 5, 0, true, true);
}

static void valid_zero_and_refusal(void)
{
    expect("zero absent grant with FUI",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,"
        "\"finalUnitIndication\":{\"finalUnitAction\":\"TERMINATE\"}}]}",
        1001, 2001, 0, 0, true, true);
    expect("explicit zero grant with FUI",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":0},"
        "\"finalUnitIndication\":{\"finalUnitAction\":\"TERMINATE\"}}]}",
        1001, 2001, 0, 0, true, true);
    expect("well-formed non-2001 refusal without grant",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":5012}]}",
        1001, 5012, 0, 0, false, true);
}

static void invalid_rejections(void)
{
    expect("zero grant without FUI",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001}]}",
        1001, 5012, 0, 0, false, false);
    expect("explicit zero grant without FUI",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":0}}]}",
        1001, 5012, 0, 0, false, false);
    expect("wrong rating group",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1002,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100}}]}",
        1001, 5012, 0, 0, false, false);
    expect("missing rating group",
        "{\"multipleUnitInformation\":[{\"resultCode\":2001,"
        "\"grantedUnit\":{\"totalVolume\":100}}]}",
        1001, 5012, 0, 0, false, false);
    expect("repeated rating group",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100}},"
        "{\"ratingGroup\":1001,\"resultCode\":2001,"
        "\"grantedUnit\":{\"totalVolume\":100}}]}",
        1001, 5012, 0, 0, false, false);
    expect("unrelated first unit",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1002,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100}},"
        "{\"ratingGroup\":1001,\"resultCode\":2001,"
        "\"grantedUnit\":{\"totalVolume\":100}}]}",
        1001, 5012, 0, 0, false, false);
    expect("missing result code",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"grantedUnit\":{\"totalVolume\":100}}]}",
        1001, 5012, 0, 0, false, false);
    expect("fractional grant",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":19.75}}]}",
        1001, 5012, 0, 0, false, false);
    expect("negative grant",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":-1}}]}",
        1001, 5012, 0, 0, false, false);
    expect("out of range grant",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":"
        "9007199254740992}}]}",
        1001, 5012, 0, 0, false, false);
    expect("missing totalVolume",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{}}]}",
        1001, 5012, 0, 0, false, false);
    expect("non-object grantedUnit",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":100}]}",
        1001, 5012, 0, 0, false, false);
    expect("invalid FUI action",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,"
        "\"finalUnitIndication\":{\"finalUnitAction\":\"REDIRECT\"}}]}",
        1001, 5012, 0, 0, false, false);
    expect("missing FUI action",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"finalUnitIndication\":{}}]}",
        1001, 5012, 0, 0, false, false);
    expect("non-2001 with positive grant",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":5012,\"grantedUnit\":{\"totalVolume\":100}}]}",
        1001, 5012, 0, 0, false, false);
    expect("fractional validityTime",
        "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100},"
        "\"validityTime\":1.5}]}",
        1001, 5012, 0, 0, false, false);
    expect("empty unit array",
        "{\"multipleUnitInformation\":[]}",
        1001, 5012, 0, 0, false, false);
    expect("missing unit array",
        "{}",
        1001, 5012, 0, 0, false, false);
    expect("invalid JSON",
        "{\"multipleUnitInformation\":[",
        1001, 5012, 0, 0, false, false);
    expect("empty body",
        "",
        1001, 5012, 0, 0, false, false);
}


static void expect_eval(const char *name, uint32_t op, long status,
        bool received, const char *body, bool e_success, bool e_refusal,
        bool e_ambiguous, uint64_t e_granted, bool e_well, bool e_fui)
{
    smf_nchf_response_result_t r;

    checks++;
    smf_nchf_evaluate_response(op, status, received, body, 1001, &r);
    if (r.success != e_success || r.known_refusal != e_refusal ||
            r.ambiguous != e_ambiguous || r.granted != e_granted ||
            r.well_formed != e_well || r.final_unit != e_fui) {
        printf("FAIL %s: success=%d refusal=%d ambiguous=%d granted=%llu "
               "well=%d fui=%d\n", name, r.success, r.known_refusal,
               r.ambiguous, (unsigned long long)r.granted,
               r.well_formed, r.final_unit);
        failures++;
    }
}

static void http_decision_contract(void)
{
    const char *pos = "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100}}]}";
    const char *zero_fui = "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"finalUnitIndication\":{\"finalUnitAction\":\"TERMINATE\"}}]}";
    const char *zero_no_fui = "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001}]}";
    const char *frac = "{\"multipleUnitInformation\":[{\"ratingGroup\":1001,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":19.75}}]}";
    const char *wrong_rg = "{\"multipleUnitInformation\":[{\"ratingGroup\":1002,"
        "\"resultCode\":2001,\"grantedUnit\":{\"totalVolume\":100}}]}";

    expect_eval("403 empty body", 2, 403, true, "{}",
            false, true, false, 0, false, false);
    expect_eval("403 contradictory body never grants", 2, 403, true, pos,
            false, true, false, 0, false, false);
    expect_eval("403 create never grants", 1, 403, true, pos,
            false, true, false, 0, false, false);
    expect_eval("update 200 positive", 2, 200, true, pos,
            true, false, false, 100, true, false);
    expect_eval("update zero without FUI ambiguous", 2, 200, true,
            zero_no_fui, false, false, true, 0, false, false);
    expect_eval("update zero with FUI accepted", 2, 200, true,
            zero_fui, true, false, false, 0, true, true);
    expect_eval("update fractional rejected", 2, 200, true, frac,
            false, false, true, 0, false, false);
    expect_eval("update wrong rating group rejected", 2, 200, true,
            wrong_rg, false, false, true, 0, false, false);
    expect_eval("create 201 positive", 1, 201, true, pos,
            true, false, false, 100, true, false);
    expect_eval("create malformed 201 ambiguous", 1, 201, true, "{}",
            false, false, true, 0, false, false);
    expect_eval("release 204 accepted", 3, 204, true, "",
            true, false, false, 0, true, false);
    expect_eval("release 200 accepted", 3, 200, true, "",
            true, false, false, 0, true, false);
    expect_eval("release 410 is closure not settlement", 3, 410, true, "",
            false, false, false, 0, false, false);
    expect_eval("release 403 known refusal", 3, 403, true, pos,
            false, true, false, 0, false, false);
    expect_eval("release 500 unresolved", 3, 500, true, "",
            false, false, true, 0, false, false);
    expect_eval("release response loss unresolved", 3, 500, false, "",
            false, false, true, 0, false, false);
    expect_eval("update timeout unresolved", 2, 0, false, "",
            false, false, true, 0, false, false);
}

static void expect_disposition(const char *name, uint32_t op, long status,
        const char *body, bool e_closed, bool e_unresolved, bool e_committed,
        const char *e_cause)
{
    smf_nchf_response_result_t r;

    checks++;
    smf_nchf_evaluate_response(op, status, true, body, 1001, &r);
    if (r.resource_closed != e_closed ||
            r.unresolved_financial != e_unresolved ||
            r.settlement_committed != e_committed ||
            strcmp(r.cause, e_cause ? e_cause : "") != 0) {
        printf("FAIL %s: closed=%d unresolved=%d committed=%d cause=%s\n",
                name, r.resource_closed, r.unresolved_financial,
                r.settlement_committed, r.cause);
        failures++;
    }
}

static void release_closure_contract(void)
{
    const char *closed_body =
        "{\"status\":410,\"cause\":\"CHARGING_DATA_RESOURCE_RELEASED\"}";
    const char *unresolved_body =
        "{\"status\":410,\"cause\":\"FINAL_USAGE_UNRESOLVED_AFTER_RELEASE\"}";

    expect_disposition("204 committed settlement", 3, 204, "",
            false, false, true, "");
    expect_disposition("410 zero-tail resource closure", 3, 410,
            closed_body, true, false, false,
            "CHARGING_DATA_RESOURCE_RELEASED");
    expect_disposition("410 nonzero tail unresolved", 3, 410,
            unresolved_body, true, true, false,
            "FINAL_USAGE_UNRESOLVED_AFTER_RELEASE");
    expect_disposition("410 bare closure has no proof", 3, 410, "",
            true, false, false, "");
    expect_disposition("403 remains known refusal", 3, 403,
            "{\"cause\":\"CONSUMER_NOT_ALLOWED\"}",
            false, false, false, "CONSUMER_NOT_ALLOWED");
    expect_disposition("update 410 unresolved tail", 2, 410,
            unresolved_body, true, true, false,
            "FINAL_USAGE_UNRESOLVED_AFTER_RELEASE");
    expect_disposition("update 410 resource closed", 2, 410,
            closed_body, false, false, false,
            "CHARGING_DATA_RESOURCE_RELEASED");
}


static void release_503_contract(void)
{
    const char *ok_body =
        "{\"type\":\"/nchf-convergedcharging/v3\",\"status\":503,"
        "\"title\":\"Charging Request Refused\","
        "\"detail\":\"The charging request was not executed\","
        "\"cause\":\"LATE_USAGE_OUTCOME_PERSIST_FAILED\"}";
    struct {
        const char *name;
        uint32_t op;
        long status;
        bool received;
        const char *ct;
        const char *body;
        const char *exp_prod;
        const char *resp_prod;
        bool expect;
    } c[] = {
        {"exact release 503", 3, 503, true, "application/problem+json",
            ok_body, "chf-1", "chf-1", true},
        {"content type with charset", 3, 503, true,
            "application/problem+json; charset=utf-8", ok_body,
            "chf-1", NULL, true},
        {"json content type rejected", 3, 503, true, "application/json",
            ok_body, "chf-1", "chf-1", false},
        {"missing content type rejected", 3, 503, true, NULL,
            ok_body, "chf-1", "chf-1", false},
        {"wrong status body rejected", 3, 503, true,
            "application/problem+json",
            "{\"type\":\"/x\",\"status\":500,\"title\":\"x\","
            "\"cause\":\"LATE_USAGE_OUTCOME_PERSIST_FAILED\"}",
            "chf-1", "chf-1", false},
        {"missing cause rejected", 3, 503, true,
            "application/problem+json",
            "{\"type\":\"/x\",\"status\":503,\"title\":\"x\"}",
            "chf-1", "chf-1", false},
        {"substring cause rejected", 3, 503, true,
            "application/problem+json",
            "{\"type\":\"/x\",\"status\":503,\"title\":\"x\","
            "\"cause\":\"prefix-LATE_USAGE_OUTCOME_PERSIST_FAILED\"}",
            "chf-1", "chf-1", false},
        {"truncated json rejected", 3, 503, true,
            "application/problem+json",
            "{\"type\":\"/x\",\"status\":503,\"title\":\"x\","
            "\"cause\":\"LATE_USAGE_OUTCOME_PERSIST_FAILED\"",
            "chf-1", "chf-1", false},
        {"trailing garbage rejected", 3, 503, true,
            "application/problem+json",
            "{\"type\":\"/x\",\"status\":503,\"title\":\"x\","
            "\"cause\":\"LATE_USAGE_OUTCOME_PERSIST_FAILED\"} {}",
            "chf-1", "chf-1", false},
        {"unknown producer rejected", 3, 503, true,
            "application/problem+json", ok_body, "chf-1", "chf-2", false},
        {"unbound response producer rejected", 3, 503, true,
            "application/problem+json", ok_body, NULL, "chf-2", false},
        {"transport unknown rejected", 3, 503, false,
            "application/problem+json", ok_body, "chf-1", NULL, false},
        {"non release evaluator flag rejected", 2, 503, true,
            "application/problem+json", ok_body, "chf-1", "chf-1", true},
    };
    size_t i;

    for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
        smf_nchf_response_result_t r;
        char cause[64];
        bool got = smf_nchf_release_503_retryable(c[i].status,
                c[i].received, c[i].ct, c[i].body, c[i].exp_prod,
                c[i].resp_prod, cause, sizeof(cause));
        bool flag = false;

        smf_nchf_evaluate_response_ex(c[i].op, c[i].status,
                c[i].received, c[i].ct, c[i].body, c[i].exp_prod,
                c[i].resp_prod, 1001, &r);
        flag = r.late_outcome_retryable;
        checks++;
        if (got != c[i].expect || flag != (c[i].expect && c[i].op == 3) ||
                (c[i].expect && strcmp(cause,
                    "LATE_USAGE_OUTCOME_PERSIST_FAILED") != 0)) {
            printf("FAIL release503 %s: got=%d flag=%d cause=%s\n",
                    c[i].name, got, flag, cause);
            failures++;
        }
        if (c[i].expect && c[i].op == 3 &&
                (r.success || r.settlement_committed ||
                 r.resource_closed || r.unresolved_financial ||
                 r.known_refusal)) {
            printf("FAIL release503 disposition %s: success=%d commit=%d "
                   "closed=%d unresolved=%d refusal=%d\n",
                    c[i].name, r.success, r.settlement_committed,
                    r.resource_closed, r.unresolved_financial,
                    r.known_refusal);
            failures++;
        }
    }
}

static void effective_grant_contract(void)
{
    struct { uint64_t granted, cul, cdl, bul, bdl; uint32_t oth, e_eff, e_th; } c[] = {
        {1000, 1000, 0, 900, 0, 100, 900, 90},
        {1000, 900, 0, 900, 0, 100, 1000, 100},
        {1000, 1100, 0, 900, 0, 100, 800, 80},
        {1000, 1900, 0, 900, 0, 100, 0, 0},
        {1000, 5000, 0, 900, 0, 100, 0, 0},
        {1000, 50, 50, 100, 0, 100, 1000, 100},
        {5, 101, 0, 100, 0, 1, 4, 0},
        {5, 110, 0, 100, 0, 1, 0, 0},
        {1000, UINT64_MAX, 1, 0, 0, 100, 0, 0},
        {1000, 10, 0, UINT64_MAX, 1, 100, 1000, 100},
    };
    size_t i;

    for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
        uint32_t th = 0;
        uint64_t eff = smf_nchf_effective_grant(c[i].granted, c[i].cul,
                c[i].cdl, c[i].bul, c[i].bdl, c[i].oth, &th);
        checks++;
        if (eff != c[i].e_eff || th != c[i].e_th) {
            printf("FAIL effective case %zu: eff=%llu/%llu th=%u/%u\n",
                    i, (unsigned long long)eff,
                    (unsigned long long)c[i].e_eff, th, c[i].e_th);
            failures++;
        }
    }
}

static void range_contract(void)
{
    struct { uint64_t ul, dl, lu, ld; bool bad; } c[] = {
        {0, 0, 0, 0, false},
        {9007199254740991ULL, 0, 0, 0, false},
        {9007199254740992ULL, 0, 0, 0, true},
        {0, 9007199254740992ULL, 0, 0, true},
        {UINT64_MAX, 0, 0, 0, true},
        {UINT64_MAX, 1, 0, 0, true},
        {9007199254740991ULL, 1, 0, 0, true},
        {1000, 0, 400, 0, false},
        {9007199254740991ULL, 0, 0, 0, false},
        {9007199254740992ULL, 0, 0, 0, true},
    };
    size_t i;

    for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
        bool got = smf_nchf_volume_range_bad(c[i].ul, c[i].dl,
                c[i].lu, c[i].ld);
        checks++;
        if (got != c[i].bad) {
            printf("FAIL range case %zu: expected %d got %d\n",
                    i, c[i].bad, got);
            failures++;
        }
    }
}

int main(void)
{
    valid_positive();
    valid_boundaries();
    valid_zero_and_refusal();
    invalid_rejections();
    http_decision_contract();
    release_closure_contract();
    release_503_contract();
    effective_grant_contract();
    range_contract();
    printf("nchf-response-test: %d checks, %d failures\n",
            checks, failures);
    return failures ? 1 : 0;
}
