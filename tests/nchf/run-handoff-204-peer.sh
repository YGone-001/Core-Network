#!/bin/bash
# run-handoff-204-peer.sh — deterministic protocol-valid peer test for the
# release-handoff dispatcher receiving a trusted 204 after exact 503.
# Uses direct Nchf mock peer for this branch because the pinned real OCS
# returns durable 410 for the exact late-outcome-503 scenario. Real OCS
# accounting semantics remain covered by run-late-release-handoff.sh.
set -u
if [ "${HANDOFF204_INNER:-0}" != "1" ] && [ "$(id -u)" = "0" ] && command -v unshare >/dev/null 2>&1; then
    exec env HANDOFF204_INNER=1 unshare -n bash "$0" "$@"
fi
ROOT=/usr/local/src/xcloud-5gs
W=${HANDOFF204_WORKDIR:-/tmp/ocs-isolated-handoff204}
RULES="$ROOT/tests/nchf/valrules/handoff204.rules"
rm -rf "$W"
env MOCK_RULES_FILE="$RULES" HQ_WORKDIR="$W" SMF_RETRIES=0 \
    QFX_UL_COUNT=${QFX_UL_COUNT:-2} QFX_UL_SIZE=28 QFX_UL_INTERVAL_MS=15 \
    timeout 120 "$ROOT/tests/nchf/run-hard-quota.sh" > "$W.run.out" 2>&1
RC=$?
PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
eq "$RC" "0" "mock peer run completed"
MOCK="$W/mock_chf.log"
J="$W/journal/charging.journal"
[ -f "$MOCK" ] && pass "mock peer log present" || fail "mock peer log missing"
[ -f "$J" ] && pass "journal present" || fail "journal missing"
RELREQ=$(grep -ac '^REQ op=release ' "$MOCK" 2>/dev/null || true)
eq "$RELREQ" "2" "exact original Release sent twice: initial 503 + one handoff retry"
grep -a 'RESP op=release status=503' "$MOCK" | grep -Fq 'LATE_USAGE_OUTCOME_PERSIST_FAILED' && pass "first Release response is exact 503 cause" || fail "first Release 503 response missing/inexact"
grep -a 'RESP op=release status=204' "$MOCK" | head -1 >/dev/null && pass "handoff retry received trusted 204" || fail "handoff retry 204 missing"
python3 - "$J" > "$W.check" <<'PY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
rel=[o for o in latest.values() if o.get('op_type')==3]
sums=[o for o in latest.values() if o.get('op_type')==5]
recs=[o for o in latest.values() if o.get('op_type')==4]
if rel:
    r=sorted(rel,key=lambda x:x.get('created_at',0))[-1]
    print('rel_state=%s handoff_ver=%s handoff_state=%s attempts=%s last_status=%s http=%s note=%s used=%s confirmed_seq=%s/%s' % (
        r.get('state'), r.get('release_handoff_version'), r.get('release_handoff_state'),
        r.get('release_handoff_attempts'), r.get('release_handoff_last_status'),
        r.get('http_status'), r.get('outcome_note'), r.get('used'),
        r.get('last_confirmed_seq'), r.get('seq')))
if sums:
    s=sorted(sums,key=lambda x:x.get('updated_at',0))[-1]
    print('sum_state=%s sum_note=%s' % (s.get('state'),s.get('outcome_note')))
print('rec_unresolved=%d' % len([x for x in recs if x.get('state')==10]))
PY
cat "$W.check"
grep -q 'rel_state=5 handoff_ver=1 handoff_state=5 attempts=1 last_status=204 http=204 note=release_completed used=56 confirmed_seq=1/1' "$W.check" && pass "handoff committed 204 durable state and confirmed sequence exact" || fail "handoff committed state mismatch"
grep -q 'sum_state=5 sum_note=session_closed' "$W.check" && pass "trusted 204 finalize closes UR summary" || fail "UR summary not closed"
grep -q 'rec_unresolved=0' "$W.check" && pass "committed 204 creates no unresolved recovery marker" || fail "unexpected unresolved recovery marker"
echo "handoff-204-peer: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ] || exit 1
exit 0
