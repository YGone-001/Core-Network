#!/bin/bash
# run-nchf-regressions.sh — committed reproducible Nchf/SMF/UPF regressions.
# Run as root on a host with TUN support; the script isolates each scenario in
# its own network namespace and disposable MongoDB.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
if [ "${NCHF_REG_INNER:-0}" != "1" ] && [ "$(id -u)" = "0" ] && command -v unshare >/dev/null 2>&1; then
    exec env NCHF_REG_INNER=1 unshare -n bash "$0" "$@"
fi
if [ "${NCHF_REG_INNER:-0}" = "1" ]; then
    ip link set lo up 2>/dev/null || true
fi
MOCK_BIN="$ROOT/build/tests/vonr/mock_chf"
FIXTURE="$ROOT/build/tests/vonr/quota-fixture"
if [ ! -x "$FIXTURE" ]; then
    ninja -C "$ROOT/build" tests/vonr/quota-fixture >/dev/null || exit 2
fi
if [ ! -x "$MOCK_BIN" ] || [ "$HERE/mock_chf.c" -nt "$MOCK_BIN" ]; then
    gcc -O2 -o "$MOCK_BIN" "$HERE/mock_chf.c" -lnghttp2 || exit 2
fi
TMP="$(mktemp -d /tmp/nchf-reg-XXXXXX)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
has(){ grep -q -- "$2" "$1" && pass "$3" || fail "$3"; }
lacks(){ grep -q -- "$2" "$1" && fail "$3" || pass "$3"; }

run_case(){ # name rules timeout count size interval
    local n="$1" r="$2" t="$3" c="$4" sz="$5" iv="$6"
    HQ_WORKDIR="$TMP/$n" MOCK_RULES_FILE="$HERE/$r" SMF_TIMEOUT_MS="$t" \
        QFX_UL_COUNT="$c" QFX_UL_SIZE="$sz" QFX_UL_INTERVAL_MS="$iv" \
        bash "$HERE/run-hard-quota.sh" > "$TMP/$n.out" 2>&1
    echo "$?" > "$TMP/$n.rc"
}

run_case wrongrg valrules/wrongrg.rules 500 6 28 100
has "$TMP/wrongrg.rc" "^0$" "wrongrg runner completed"
has "$TMP/wrongrg.out" "grant response ratingGroup=1002 expected=1001" "wrong ratingGroup rejected"
has "$TMP/wrongrg.out" "UNRESOLVED" "wrong ratingGroup fail-closed unresolved"
has "$TMP/wrongrg.out" "inner_ip_bytes=84" "wrong ratingGroup forwards no extra octets"

run_case frac valrules/frac.rules 500 6 28 100
has "$TMP/frac.out" "invalid grantedUnit.totalVolume" "fractional grant rejected"
has "$TMP/frac.out" "UNRESOLVED" "fractional grant unresolved"

run_case 403body valrules/403body.rules 500 6 28 100
has "$TMP/403body.out" "Release queued:" "rejected HTTP body releases with prior usage"
has "$TMP/403body.out" "used=84" "rejected 403 settles 84 octets"
lacks "$TMP/403body.out" "UNRESOLVED" "403 is classified as known refusal"

run_case zeronofui valrules/zeronofui.rules 500 6 28 100
has "$TMP/zeronofui.out" "zero/absent grant without TERMINATE FUI" "zero grant without FUI rejected"
has "$TMP/zeronofui.out" "UNRESOLVED" "zero grant without FUI unresolved"
lacks "$TMP/zeronofui.out" "Release queued" "ambiguous zero grant does not send false Release"

run_case firstbig valrules/firstbig.rules 500 1 60 100
has "$TMP/firstbig.out" "volume quota blocked pkt=60 used=0 quota=28" "first oversized packet blocked at zero usage"
has "$TMP/firstbig.out" "Update queued: psi=5 seq=1 used=0" "blocked session emits zero-usage report"
has "$TMP/firstbig.out" "inner_ip_bytes=0" "no oversized packet forwarded"

run_case inflight0 valrules/inflight0.rules 1000 12 28 50
has "$TMP/inflight0.out" "Update queued: psi=5 seq=1 used=252" "threshold report carries 252 before delayed decision"
has "$TMP/inflight0.out" "Release queued: psi=5 seq=2 used=28" "in-flight 28 is settled by Release delta"
has "$TMP/inflight0.out" "inner_ip_bytes=280" "in-flight forwarding exact 280"

run_case inflightpos valrules/inflight_pos.rules 1000 20 28 100
has "$TMP/inflightpos.out" "Update queued: psi=5 seq=1 used=252" "delayed positive renewal applied"
has "$TMP/inflightpos.out" "Release queued: psi=5 seq=2 used=252" "renewal baseline has no gap"
has "$TMP/inflightpos.out" "inner_ip_bytes=504" "positive renewal total 504 exact"

run_case beforeblock valrules/beforeblock.rules 500 12 100 100
has "$TMP/beforeblock.out" "Update queued: psi=5 seq=1 used=900" "pre-block threshold report sent"
has "$TMP/beforeblock.out" "skip Update with unresolved previous outcome" "later reports do not renew ambiguous grant"
has "$TMP/beforeblock.out" "inner_ip_bytes=1000" "forwarding bounded at original 1000 grant"
lacks "$TMP/beforeblock.out" "Release queued" "ambiguous pre-block update suppresses Release"

for spec in "release500:release_outcome_unknown:6" "release503generic:release_outcome_unknown:6" "release403:release_rejected:8" "release410:release_final_usage_unresolved:10" "release410unresolved:release_final_usage_unresolved:10" "release410closed:release_final_usage_unresolved:10"; do
    n="${spec%%:*}"; rest="${spec#*:}"; note="${rest%%:*}"; state="${rest##*:}"
    run_case "$n" "valrules/$n.rules" 400 6 28 100
    has "$TMP/$n.out" "Release response after session removal" "$n release response processed"
    python3 - "$TMP/$n/journal/charging.journal" "$note" "$state" <<'PY' > "$TMP/$n.journalcheck"
import struct,json,sys
p,note,state=sys.argv[1],sys.argv[2],int(sys.argv[3])
d=open(p,'rb').read(); off=0; found=False; rec=False; recusage=False; opusage=False
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln
    if o.get('op_type')==3 and o.get('state')==state and o.get('outcome_note')==note:
        found=True
    if o.get('op_type')==4 and o.get('recovery_class')==11 and o.get('outcome_note')==note:
        rec=True
        if int(o.get('used',0) or 0) > 0: recusage=True
    if o.get('op_type')==3 and int(o.get('used',0) or 0) > 0 and o.get('outcome_note')==note:
        opusage=True
print('ok' if found else 'no_release_op')
print('ok' if (rec or note=='release_completed') else 'no_unresolved_exposure')
print('usageok' if (note=='release_completed' or (recusage and opusage)) else 'no_preserved_usage')
PY
    has "$TMP/$n.journalcheck" "^ok$" "$n journal state matches"
    if [ "$note" != "release_completed" ]; then
        has "$TMP/$n.journalcheck" "^ok$" "$n unresolved Release exposure retained"
        has "$TMP/$n.journalcheck" "usageok" "$n unresolved Release usage preserved"
    fi
done

echo
echo "nchf-regressions: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ] || exit 1
exit 0
