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
    expect_eval("release 410 accepted", 3, 410, true, "",
            true, false, false, 0, true, false);
    expect_eval("release 403 known refusal", 3, 403, true, pos,
            false, true, false, 0, false, false);
    expect_eval("release 500 unresolved", 3, 500, true, "",
            false, false, true, 0, false, false);
    expect_eval("release response loss unresolved", 3, 500, false, "",
            false, false, true, 0, false, false);
    expect_eval("update timeout unresolved", 2, 0, false, "",
            false, false, true, 0, false, false);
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
    range_contract();
    printf("nchf-response-test: %d checks, %d failures\n",
            checks, failures);
    return failures ? 1 : 0;
}
