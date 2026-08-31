#!/usr/bin/env bash
# ──────────────────────────────────────────────────────────────────────
# test-repair-qualification.sh — Controlled Repair Qualification
#
# Tests the end-to-end repair lifecycle through actual HTTP endpoints:
#   /repair-apply   — generate plan, set eligibility, CAS apply
#   /repair-verify  — read target, compare with desired_after
#
# Uses synthetic test IMSI "999888000000001" in a dedicated test DB.
# Production IMSIs are NEVER touched.
#
# Prerequisites:
#   - OCS daemon running with MongoDB accessible
#   - Test DB accessible via mongosh
#
# Usage:
#   bash misc/tools/test-repair-qualification.sh [base_url]
# ──────────────────────────────────────────────────────────────────────

set -euo pipefail

BASE_URL="${1:-http://127.0.0.17:9090}"
TEST_DB="open5gs_test"
TEST_IMSI="999888000000001"
TEST_SESSION="test-qual-session-001"
ANOMALY_ID="test-qual-anomaly-001"
MONGO="${MONGO:-mongosh}"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'
BOLD='\033[1m'

pass_count=0
fail_count=0

assert() {
    local label="$1"
    local condition="$2"
    local detail="${3:-}"
    if [ "$condition" = "true" ]; then
        echo -e "  ${GREEN}✓${NC} $label"
        pass_count=$((pass_count + 1))
    else
        echo -e "  ${RED}✗${NC} $label${detail:+ — $detail}"
        fail_count=$((fail_count + 1))
    fi
}

mongo_eval() {
    $MONGO --quiet "$TEST_DB" --eval "$1" 2>/dev/null
}

cleanup() {
    echo "  Cleaning up test data..."
    mongo_eval "db.ocs_reconciliation_anomalies.deleteMany({imsi: /^999888/})" >/dev/null 2>&1 || true
    mongo_eval "db.ocs_reservations.deleteMany({imsi: /^999888/})" >/dev/null 2>&1 || true
    mongo_eval "db.ocs_repair_operations.deleteMany({imsi: /^999888/})" >/dev/null 2>&1 || true
    mongo_eval "db.ocs_events.deleteMany({imsi: /^999888/})" >/dev/null 2>&1 || true
    echo "  Cleanup done."
}

# ════════════════════════════════════════════════════════════════════
echo ""
echo -e "${BOLD}═══════════════════════════════════════════════════════════${NC}"
echo -e "${BOLD}  Controlled Repair Qualification${NC}"
echo -e "${BOLD}═══════════════════════════════════════════════════════════${NC}"
echo ""
echo "Base URL:  $BASE_URL"
echo "Test DB:   $TEST_DB"
echo "Test IMSI: $TEST_IMSI"
echo ""

# ── Cleanup from previous runs ──
cleanup

# ── Setup: ensure unique index on repair_operations ──
echo "Setting up test DB indexes..."
mongo_eval "db.ocs_repair_operations.dropIndexes()" >/dev/null 2>&1 || true
mongo_eval "db.ocs_repair_operations.createIndex({repair_operation_id: 1}, {unique: true})" >/dev/null 2>&1 || true

# ════════════════════════════════════════════════════════════════════
# Q1: Insert synthetic anomaly + active reservation
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q1: Setup — Insert Synthetic Data ==="

# Insert anomaly history record (type=RESERVATION_STATE = 6)
mongo_eval "
db.ocs_reconciliation_anomalies.insertOne({
    anomaly_id: '$ANOMALY_ID',
    type: 6,
    imsi: '$TEST_IMSI',
    session_id: '$TEST_SESSION',
    status: 0,
    severity_base: 3,
    severity_effective: 3,
    stabilization_state: 0,
    observation_count: 1,
    consecutive_scans: 1,
    resolution_missing_scans: 0,
    first_seen_at: '2026-08-24T00:00:00Z',
    last_seen_at: '2026-08-24T00:00:00Z',
    first_scan_id: 'test-scan-001',
    last_scan_id: 'test-scan-001'
})
"

# Insert active reservation
mongo_eval "
db.ocs_reservations.insertOne({
    imsi: '$TEST_IMSI',
    session_id: '$TEST_SESSION',
    interface_type: 'ro',
    charging_type: 'voice_time',
    current_reservation: 120,
    total_reservation: 120,
    used: 0,
    state: 'active',
    created_at: '2026-08-24T00:00:00Z',
    version: 1
})
"

# Verify setup
ANOMALY_EXISTS=$(mongo_eval "db.ocs_reconciliation_anomalies.countDocuments({anomaly_id: '$ANOMALY_ID'})")
RESERVATION_STATE=$(mongo_eval "db.ocs_reservations.findOne({session_id: '$TEST_SESSION'}).state")

assert "Anomaly inserted" "$([ "$ANOMALY_EXISTS" = "1" ] && echo true || echo false)"
assert "Reservation is active" "$([ "$RESERVATION_STATE" = "active" ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Q2: Apply — first attempt (should be APPLY_OK)
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q2: Apply — First Attempt ==="

APPLY_URL="$BASE_URL/repair-apply?anomaly-id=$ANOMALY_ID&test_db=$TEST_DB"
APPLY1_RESPONSE=$(curl -s --max-time 10 "$APPLY_URL" 2>&1)
CURL_RV=$?

echo "  Response: $APPLY1_RESPONSE"

if [ $CURL_RV -ne 0 ]; then
    echo -e "${RED}ERROR: curl failed (exit code $CURL_RV)${NC}"
    exit 2
fi

APPLY1_RESULT=$(echo "$APPLY1_RESPONSE" | grep -o '"apply_result":"[^"]*"' | cut -d'"' -f4)
APPLY1_OK=$(echo "$APPLY1_RESPONSE" | grep -o '"apply_ok":[a-z]*' | cut -d: -f2)
APPLY1_OP_ID=$(echo "$APPLY1_RESPONSE" | grep -o '"repair_operation_id":"[^"]*"' | cut -d'"' -f4)

assert "Q2.1 apply_result is APPLIED" \
       "$([ "$APPLY1_RESULT" = "APPLIED" ] && echo true || echo false)" \
       "got=$APPLY1_RESULT"

assert "Q2.2 apply_ok is true" \
       "$([ "$APPLY1_OK" = "true" ] && echo true || echo false)"

assert "Q2.3 operation_id returned" \
       "$([ -n "$APPLY1_OP_ID" ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Q3: Verify target was mutated
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q3: Verify Target Mutation ==="

RESERVATION_AFTER=$(mongo_eval "db.ocs_reservations.findOne({session_id: '$TEST_SESSION'}).state")
assert "Q3.1 reservation state is released" \
       "$([ "$RESERVATION_AFTER" = "released" ] && echo true || echo false)" \
       "got=$RESERVATION_AFTER"

# ════════════════════════════════════════════════════════════════════
# Q4: Repair operation record created
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q4: Repair Operation Record ==="

OP_COUNT=$(mongo_eval "db.ocs_repair_operations.countDocuments({repair_operation_id: '$APPLY1_OP_ID'})")
OP_STATE=$(mongo_eval "db.ocs_repair_operations.findOne({repair_operation_id: '$APPLY1_OP_ID'}).state")

assert "Q4.1 operation record exists" \
       "$([ "$OP_COUNT" = "1" ] && echo true || echo false)"

assert "Q4.2 operation state is APPLIED (2)" \
       "$([ "$OP_STATE" = "2" ] && echo true || echo false)" \
       "got=$OP_STATE"

# ════════════════════════════════════════════════════════════════════
# Q5: Verify endpoint — should be VERIFIED
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q5: Verify Endpoint ==="

VERIFY_URL="$BASE_URL/repair-verify?anomaly-id=$ANOMALY_ID&test_db=$TEST_DB"
VERIFY_RESPONSE=$(curl -s --max-time 10 "$VERIFY_URL" 2>&1)

echo "  Response: $VERIFY_RESPONSE"

VERIFY_RESULT=$(echo "$VERIFY_RESPONSE" | grep -o '"verify_result":"[^"]*"' | cut -d'"' -f4)
VERIFIED=$(echo "$VERIFY_RESPONSE" | grep -o '"verified":[a-z]*' | cut -d: -f2)

assert "Q5.1 verify_result is VERIFIED" \
       "$([ "$VERIFY_RESULT" = "VERIFIED" ] && echo true || echo false)" \
       "got=$VERIFY_RESULT"

assert "Q5.2 verified is true" \
       "$([ "$VERIFIED" = "true" ] && echo true || echo false)"

# Check operation state is now VERIFIED
OP_STATE_AFTER=$(mongo_eval "db.ocs_repair_operations.findOne({repair_operation_id: '$APPLY1_OP_ID'}).state")
assert "Q5.3 operation state is VERIFIED (3)" \
       "$([ "$OP_STATE_AFTER" = "3" ] && echo true || echo false)" \
       "got=$OP_STATE_AFTER"

# ════════════════════════════════════════════════════════════════════
# Q6: Repeated apply — should be ALREADY_APPLIED
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q6: Repeated Apply — Idempotency ==="

APPLY2_RESPONSE=$(curl -s --max-time 10 "$APPLY_URL" 2>&1)

echo "  Response: $APPLY2_RESPONSE"

APPLY2_RESULT=$(echo "$APPLY2_RESPONSE" | grep -o '"apply_result":"[^"]*"' | cut -d'"' -f4)
APPLY2_ALREADY=$(echo "$APPLY2_RESPONSE" | grep -o '"already_applied":[a-z]*' | cut -d: -f2)

assert "Q6.1 repeated apply returns ALREADY_APPLIED" \
       "$([ "$APPLY2_RESULT" = "ALREADY_APPLIED" ] && echo true || echo false)" \
       "got=$APPLY2_RESULT"

assert "Q6.2 already_applied flag is true" \
       "$([ "$APPLY2_ALREADY" = "true" ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Q7: Production guard — no test_db parameter
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q7: Production Guard — No test_db ==="

NO_TDB_URL="$BASE_URL/repair-apply?anomaly-id=$ANOMALY_ID"
NO_TDB_RESPONSE=$(curl -s --max-time 10 "$NO_TDB_URL" 2>&1)

echo "  Response: $NO_TDB_RESPONSE"

HAS_ERROR=$(echo "$NO_TDB_RESPONSE" | grep -c '"error"' || true)

assert "Q7.1 apply without test_db returns error" \
       "$([ "$HAS_ERROR" -ge 1 ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Q8: Production guard — verify without test_db
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q8: Production Guard — Verify No test_db ==="

NO_TDB_VURL="$BASE_URL/repair-verify?anomaly-id=$ANOMALY_ID"
NO_TDB_VRESPONSE=$(curl -s --max-time 10 "$NO_TDB_VURL" 2>&1)

echo "  Response: $NO_TDB_VRESPONSE"

HAS_ERROR_V=$(echo "$NO_TDB_VRESPONSE" | grep -c '"error"' || true)

assert "Q8.1 verify without test_db returns error" \
       "$([ "$HAS_ERROR_V" -ge 1 ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Q9: Non-existent anomaly
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q9: Non-Existent Anomaly ==="

MISSING_URL="$BASE_URL/repair-apply?anomaly-id=nonexistent-999&test_db=$TEST_DB"
MISSING_RESPONSE=$(curl -s --max-time 10 "$MISSING_URL" 2>&1)

echo "  Response: $MISSING_RESPONSE"

MISSING_ERROR=$(echo "$MISSING_RESPONSE" | grep -o '"error":"[^"]*"' | cut -d'"' -f4)

assert "Q9.1 non-existent anomaly returns anomaly_not_found" \
       "$([ "$MISSING_ERROR" = "anomaly_not_found" ] && echo true || echo false)" \
       "got=$MISSING_ERROR"

# ════════════════════════════════════════════════════════════════════
# Q10: Audit event written
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q10: Audit Event ==="

AUDIT_COUNT=$(mongo_eval "db.ocs_events.countDocuments({imsi: '$TEST_IMSI', event_type: 'repair_apply'})")
assert "Q10.1 audit event exists" \
       "$([ "$AUDIT_COUNT" -ge 1 ] && echo true || echo false)" \
       "count=$AUDIT_COUNT"

# ════════════════════════════════════════════════════════════════════
# Q11: Second anomaly — different session, fresh apply
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q11: Second Anomaly — Independent Apply ==="

ANOMALY_ID_2="test-qual-anomaly-002"
TEST_SESSION_2="test-qual-session-002"

mongo_eval "
db.ocs_reconciliation_anomalies.insertOne({
    anomaly_id: '$ANOMALY_ID_2',
    type: 6,
    imsi: '$TEST_IMSI',
    session_id: '$TEST_SESSION_2',
    status: 0,
    severity_base: 3,
    severity_effective: 3,
    stabilization_state: 0,
    observation_count: 1,
    consecutive_scans: 1,
    resolution_missing_scans: 0,
    first_seen_at: '2026-08-24T00:01:00Z',
    last_seen_at: '2026-08-24T00:01:00Z',
    first_scan_id: 'test-scan-002',
    last_scan_id: 'test-scan-002'
})
"

mongo_eval "
db.ocs_reservations.insertOne({
    imsi: '$TEST_IMSI',
    session_id: '$TEST_SESSION_2',
    interface_type: 'ro',
    charging_type: 'voice_time',
    current_reservation: 60,
    total_reservation: 60,
    used: 0,
    state: 'active',
    created_at: '2026-08-24T00:01:00Z',
    version: 1
})
"

APPLY3_URL="$BASE_URL/repair-apply?anomaly-id=$ANOMALY_ID_2&test_db=$TEST_DB"
APPLY3_RESPONSE=$(curl -s --max-time 10 "$APPLY3_URL" 2>&1)

echo "  Response: $APPLY3_RESPONSE"

APPLY3_RESULT=$(echo "$APPLY3_RESPONSE" | grep -o '"apply_result":"[^"]*"' | cut -d'"' -f4)
RESERVATION2_STATE=$(mongo_eval "db.ocs_reservations.findOne({session_id: '$TEST_SESSION_2'}).state")

assert "Q11.1 second anomaly applies successfully" \
       "$([ "$APPLY3_RESULT" = "APPLIED" ] && echo true || echo false)" \
       "got=$APPLY3_RESULT"

assert "Q11.2 second reservation released" \
       "$([ "$RESERVATION2_STATE" = "released" ] && echo true || echo false)" \
       "got=$RESERVATION2_STATE"

# First reservation should still be released (not affected)
RESERVATION1_STATE=$(mongo_eval "db.ocs_reservations.findOne({session_id: '$TEST_SESSION'}).state")
assert "Q11.3 first reservation still released" \
       "$([ "$RESERVATION1_STATE" = "released" ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Q12: Non-RESERVATION_STATE anomaly type
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q12: Unsupported Anomaly Type ==="

ANOMALY_ID_3="test-qual-anomaly-003"
mongo_eval "
db.ocs_reconciliation_anomalies.insertOne({
    anomaly_id: '$ANOMALY_ID_3',
    type: 0,
    imsi: '$TEST_IMSI',
    session_id: 'test-qual-session-003',
    status: 0,
    severity_base: 3,
    severity_effective: 3,
    stabilization_state: 0,
    observation_count: 1,
    consecutive_scans: 1,
    resolution_missing_scans: 0,
    first_seen_at: '2026-08-24T00:02:00Z',
    last_seen_at: '2026-08-24T00:02:00Z',
    first_scan_id: 'test-scan-003',
    last_scan_id: 'test-scan-003'
})
"

APPLY4_URL="$BASE_URL/repair-apply?anomaly-id=$ANOMALY_ID_3&test_db=$TEST_DB"
APPLY4_RESPONSE=$(curl -s --max-time 10 "$APPLY4_URL" 2>&1)

echo "  Response: $APPLY4_RESPONSE"

APPLY4_ERROR=$(echo "$APPLY4_RESPONSE" | grep -o '"error":"[^"]*"' | cut -d'"' -f4)

assert "Q12.1 unsupported type returns no_safe_repair" \
       "$([ "$APPLY4_ERROR" = "no_safe_repair" ] && echo true || echo false)" \
       "got=$APPLY4_ERROR"

# ════════════════════════════════════════════════════════════════════
# Q13: Production data untouched
# ════════════════════════════════════════════════════════════════════
echo ""
echo "=== Q13: Production Data Untouched ==="

# Check production anomaly collections are empty for test IMSI
PROD_ANOMALY_COUNT=$(mongosh --quiet open5gs --eval "
db.ocs_reconciliation_anomalies.countDocuments({imsi: /^999888/})
" 2>/dev/null || echo "0")

PROD_RESERVATION_COUNT=$(mongosh --quiet open5gs --eval "
db.ocs_reservations.countDocuments({imsi: /^999888/})
" 2>/dev/null || echo "0")

PROD_OP_COUNT=$(mongosh --quiet open5gs --eval "
db.ocs_repair_operations.countDocuments({imsi: /^999888/})
" 2>/dev/null || echo "0")

assert "Q13.1 no test anomalies in production DB" \
       "$([ "$PROD_ANOMALY_COUNT" = "0" ] && echo true || echo false)"

assert "Q13.2 no test reservations in production DB" \
       "$([ "$PROD_RESERVATION_COUNT" = "0" ] && echo true || echo false)"

assert "Q13.3 no test operations in production DB" \
       "$([ "$PROD_OP_COUNT" = "0" ] && echo true || echo false)"

# ════════════════════════════════════════════════════════════════════
# Cleanup and Summary
# ════════════════════════════════════════════════════════════════════

cleanup

echo ""
echo -e "${BOLD}═══════════════════════════════════════════════════════════${NC}"
echo -e "Total: $(( pass_count + fail_count ))  ${GREEN}Pass: $pass_count${NC}  ${RED}Fail: $fail_count${NC}"
echo -e "${BOLD}═══════════════════════════════════════════════════════════${NC}"

if [ "$fail_count" -eq 0 ]; then
    echo ""
    echo -e "${GREEN}━━━ REPAIR QUALIFICATION PASSED ━━━${NC}"
    echo ""
    exit 0
else
    echo ""
    echo -e "${RED}━━━ REPAIR QUALIFICATION FAILED ━━━${NC}"
    echo ""
    exit 1
fi
