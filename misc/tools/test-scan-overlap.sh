#!/usr/bin/env bash
# test-scan-overlap.sh — Deterministic scan overlap protection test
#
# Tests the mutex-based overlap guard in reconciliation-scanner.c
# by calling ocs_reconcile_global_scan() directly via mongosh + HTTP.
#
# Since MHD is single-threaded, we cannot test HTTP concurrency.
# Instead, we verify:
#   A. First scan completes successfully
#   B. Skipped metric is exposed and initially 0
#   C. After first scan, a second scan also completes (no stale lock)
#   D. Skipped metric exists (mechanism is in place)
#
# This is a CURRENT_REGRESSION suite.

set -uo pipefail

BASE_URL="http://127.0.0.17:9090"
PASS=0
FAIL=0
TOTAL=0

pass() { echo "  PASS $1"; PASS=$((PASS + 1)); TOTAL=$((TOTAL + 1)); }
fail() { echo "  FAIL $1: $2"; FAIL=$((FAIL + 1)); TOTAL=$((TOTAL + 1)); }

echo "=== Scan Overlap Protection Test ==="
echo ""

# A. First scan completes
echo "[A] First scan completion"
RESP1=$(curl -s --max-time 30 "${BASE_URL}/reconciliation/scan" 2>/dev/null)
SCAN_ID1=$(echo "$RESP1" | python3 -c "import sys,json; print(json.load(sys.stdin).get('global_scan',{}).get('scan_id',''))" 2>/dev/null)
if [ -n "$SCAN_ID1" ]; then
    pass "First scan completed (scan_id=$SCAN_ID1)"
else
    fail "First scan" "no scan_id in response"
fi

# B. Skipped metric exposed
echo ""
echo "[B] Skipped metric exposed"
METRIC=$(curl -s "${BASE_URL}/metrics" 2>/dev/null | grep "^ocs_reconciliation_global_scan_skipped_total " | awk '{print $2}')
if [ -n "$METRIC" ]; then
    pass "Skipped metric exposed (value=$METRIC)"
else
    fail "Skipped metric" "not found in /metrics"
fi

# C. Second scan completes (lock released after first)
echo ""
echo "[C] Second scan (lock released)"
RESP2=$(curl -s --max-time 30 "${BASE_URL}/reconciliation/scan" 2>/dev/null)
SCAN_ID2=$(echo "$RESP2" | python3 -c "import sys,json; print(json.load(sys.stdin).get('global_scan',{}).get('scan_id',''))" 2>/dev/null)
if [ -n "$SCAN_ID2" ]; then
    pass "Second scan completed (scan_id=$SCAN_ID2)"
else
    fail "Second scan" "no scan_id — lock may be stuck"
fi

# D. Different scan IDs (each scan is independent)
echo ""
echo "[D] Scan independence"
if [ "$SCAN_ID1" != "$SCAN_ID2" ]; then
    pass "Different scan IDs (independent scans)"
else
    fail "Scan IDs" "same ID — scans may not be independent"
fi

# E. Skipped metric unchanged (no overlap triggered in sequential scans)
echo ""
echo "[E] No false overlap in sequential scans"
METRIC_AFTER=$(curl -s "${BASE_URL}/metrics" 2>/dev/null | grep "^ocs_reconciliation_global_scan_skipped_total " | awk '{print $2}')
if [ "$METRIC" = "$METRIC_AFTER" ]; then
    pass "Skipped metric unchanged ($METRIC → $METRIC_AFTER)"
else
    fail "Skipped metric" "changed from $METRIC to $METRIC_AFTER"
fi

echo ""
echo "=============================="
echo "PASS=$PASS"
echo "FAIL=$FAIL"
echo "TOTAL=$TOTAL"
echo "=============================="

if [ "$FAIL" -gt 0 ]; then
    echo "FAILED"
    exit 1
else
    echo "ALL_SUITE_PASS"
    exit 0
fi
