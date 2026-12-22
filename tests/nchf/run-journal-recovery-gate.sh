#!/bin/bash
# run-late-release-handoff.sh — real isolated SMF<->OCS/CHF durable Release handoff.
#
# CASE:
#   restart-unresolved : exact 503 persists across immediate retry budget and SMF
#                        restart; clean OCS returns durable 410 unresolved.
#   after-finish       : OCS writes outcome state=1 then fails after-finish 503;
#                        SMF restart replays same identity/body and receives 410.
#   exhausted          : persistent exact 503 stops at durable attempt limit with
#                        auditable unresolved exposure and no further attempts.
#   detached           : live response is held until SMF session removal, then
#                        detached callback keeps handoff; restart recovers to 410.
set -u
CASE=${CASE:-restart-unresolved}
if [ "${HANDOFF_INNER:-0}" != "1" ] && [ "$(id -u)" = "0" ] && command -v unshare >/dev/null 2>&1; then
    exec env HANDOFF_INNER=1 CASE="$CASE" unshare -n bash "$0" "$@"
fi
ROOT=/usr/local/src/xcloud-5gs
W=${HANDOFF_WORKDIR:-/tmp/ocs-isolated-handoff-$CASE}
MDB_PORT=${HANDOFF_MONGO_PORT:-27118}
CASE=${CASE:-restart-unresolved}
PLAN_QUOTA=${PLAN_QUOTA:-1800}
INITIAL_GRANT=${INITIAL_GRANT:-$PLAN_QUOTA}
BALANCE=${FULLPATH_BALANCE:-10000}
NCHF_RETRIES=${NCHF_RETRIES:-2}
UPF_BIN=${QFX_UPF_BIN:-$ROOT/build/src/upf/upfd}
SMF_BIN=${QFX_SMF_BIN:-$ROOT/build/src/smf/smfd}
case "$CASE" in
  after-finish) NCHF_RETRIES=0 ;;
esac
rm -rf "$W"; mkdir -p "$W/journal"
ip link set lo up
ip -6 addr add 2001:db8::4/128 dev lo 2>/dev/null || true
ip -6 addr add 2001:db8::7/128 dev lo 2>/dev/null || true
ip tuntap add name ogstun mode tun 2>/dev/null || true
ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null || true
ip addr add 2001:db8:cafe::1/48 dev ogstun 2>/dev/null || true
ip link set ogstun up
iptables -A INPUT -i ogstun -p udp --dport 9999 -j DROP 2>/dev/null || true
D="$W/mongo"; mkdir -p "$D"
mongod --dbpath "$D" --bind_ip 127.0.0.1 --port "$MDB_PORT" --nounixsocket --logpath "$W/mongo.log" --fork >/dev/null 2>&1 || { echo mongo_fail; exit 1; }

python3 - "$W" "$PLAN_QUOTA" "$INITIAL_GRANT" "$MDB_PORT" "$NCHF_RETRIES" <<'PY'
import sys
w, plan, initg, port, retries = sys.argv[1:6]
src='/usr/local/src/xcloud-5gs/build/configs/vonr.yaml'
s=open(src).read()
out=[]
section=''
sub=''
subsub=''
for ln in s.splitlines():
    if ln and not ln.startswith(' ') and ln.endswith(':'):
        section=ln.strip()[:-1]; sub=''; subsub=''
    elif ln.startswith('  ') and not ln.startswith('    ') and ln.strip().endswith(':'):
        sub=ln.strip()[:-1]; subsub=''
    elif ln.startswith('    ') and not ln.startswith('      ') and ln.strip().endswith(':'):
        subsub=ln.strip()[:-1]
    line=ln
    out.append(line)
    if ln == 'smf:':
        out.append('  charging:')
        out.append('    path: gy')
        out.append('    journal_dir: %s/journal' % w)
        out.append('    dnn_paths:')
        out.append('      - internet')
        out.append('    nchf:')
        out.append('      scp_uri: http://127.0.0.200:7777')
        out.append('      timeout_ms: 3000')
        out.append('      retries: %s' % retries)
        out.append('      initial_grant_bytes: %s' % initg)
        out.append('      rating_group: 1001')
    if ln == 'nrf:':
        out.append('  serving:')
        out.append('    - plmn_id:')
        out.append('        mcc: 999')
        out.append('        mnc: 70')
txt='\n'.join(out)+'\n'
txt=txt.replace('mongodb://localhost/xcloud','mongodb://127.0.0.1:%s/xcloud' % port)
txt=txt.replace('mongodb://127.0.0.1:27017/xcloud','mongodb://127.0.0.1:%s/xcloud' % port)
open(w + '/vonr.yaml','w').write(txt)
PY

openssl req -x509 -newkey rsa:2048 -nodes -keyout "$W/ocs.key" -out "$W/ocs.crt" -days 1 -subj "/CN=ocs-e2e.localdomain" >/dev/null 2>&1
cp "$W/ocs.crt" "$W/ca.crt"
cat > "$W/ocs.conf" <<EOF
Identity = "ocs-e2e.localdomain";
Realm = "localdomain";
Port = 5001;
SecPort = 0;
No_SCTP;
NoRelay;
ListenOn = "127.0.0.1";
TLS_Cred = "$W/ocs.crt", "$W/ocs.key";
TLS_CA = "$W/ca.crt";
LoadExtension = "/usr/local/src/xcloud-gnc-ocs/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_rfc5777.fdx";
LoadExtension = "/usr/local/src/xcloud-gnc-ocs/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_mip6i.fdx";
LoadExtension = "/usr/local/src/xcloud-gnc-ocs/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_nasreq.fdx";
LoadExtension = "/usr/local/src/xcloud-gnc-ocs/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_nas_mipv6.fdx";
LoadExtension = "/usr/local/src/xcloud-gnc-ocs/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_dcca.fdx";
LoadExtension = "/usr/local/src/xcloud-gnc-ocs/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_dcca_3gpp.fdx";
EOF
cat > "$W/ocs.yaml" <<EOF
db_uri: mongodb://127.0.0.1:$MDB_PORT/ocs_nchf_e2e
logger:
  file:
    path: $W/ocs.log
  level: info
global:
  max:
    ue: 64
ocs:
  freeDiameter: $W/ocs.conf
  session_lifecycle:
    enabled: true
    scan:
      startup: true
      interval: 1
    execution:
      dry_run: false
      manual_enabled: true
      automatic_enabled: true
      max_per_scan: 2
      activation_budget:
        mode: unlimited
    thresholds:
      inactivity: 600
      very_stale: 1200
      max_lifetime: 2400
      confirmation_scans: 1
    recovery:
      closing_timeout: 60
    scope:
      automatic_imsi_mode: allowlist
      automatic_imsi_allowlist:
        - "999700000021309"
    policies:
      session_only:
        enabled: true
        automatic: false
        apns:
          - internet
      safe:
        enabled: true
        automatic: true
        apns:
          - internet
    advanced:
      initial_periodic_delay: 1
      cleanup_cooldown: 0
  chf:
    enabled: true
    max_request_bytes: 65536
    max_services: 8
    consumer_allowlist: []
    sbi:
      server:
        - address: 127.0.0.1
          port: 7777
          scheme: http
    nrf:
      enabled: true
      mode: scp
      uri: http://127.0.0.10:7777
      scp:
        uri: http://127.0.0.200:7777
      heartbeat: 2
      retry_interval: 1
      api_version: v1
      fqdn: localhost
      plmn_mcc: "999"
      plmn_mnc: "70"
  metrics:
    server:
      - address: 127.0.0.1
        port: 9091
EOF

export LD_LIBRARY_PATH=$(python3 -c "import json;d=json.load(open('$ROOT/build/meson-info/intro-tests.json'));print(d[4]['env']['LD_LIBRARY_PATH'])")
cd "$ROOT"
PIDS=""
start_nf() {
  local name=$1; shift
  setsid "./build/src/$name/${name}d" -c "$W/vonr.yaml" -e info </dev/null >>"$W/$name.log" 2>&1 &
  PIDS="$PIDS $!"
}
start_bin() {
  local name=$1; local bin=$2; shift 2
  setsid "$bin" -c "$W/vonr.yaml" -e info </dev/null >>"$W/$name.log" 2>&1 &
  PIDS="$PIDS $!"
  LAST_PID=$!
}
cleanup() {
  for p in $PIDS; do kill -TERM $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  sleep 0.5
  for p in $PIDS; do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  mongod --dbpath "$D" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT

PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
mo(){ mongosh "mongodb://127.0.0.1:$MDB_PORT/ocs_nchf_e2e" --quiet --eval "$1"; }

stop_proc_config() {
  local pat=$1
  local p
  for p in $(pgrep -f -- "$pat" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  sleep 0.3
  for p in $(pgrep -f -- "$pat" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  sleep 0.2
}
start_smf_clean() {
  ( cd "$ROOT" && exec setsid env -u SMF_TEST_JOURNAL_FAULT_STAGE \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_OP \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_STATE \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_NOTE \
      -u SMF_TEST_JOURNAL_FAULT_TIMES \
      -u SMF_TEST_JOURNAL_FAULT_RELOAD_FAIL_TIMES \
      -u SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES \
      -u SMF_TEST_JOURNAL_FAULT_CONFIRM_SKIP \
      "$SMF_BIN" -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf.log" 2>&1 ) &
  SMF_PID=$!
}
start_ocs_clean() {
  ( cd /usr/local/src/xcloud-gnc-ocs/install-isolated/bin \
    && exec setsid env -u OCS_TEST_FAULT_POINT -u OCS_TEST_FAULT_ACTION \
       -u OCS_TEST_FAULT_REPEAT -u OCS_TEST_FAULT_MARKER \
       -u OCS_TEST_FAULT_RELEASE ./ocsd -c "$W/ocs.yaml" </dev/null >>"$W/ocsd.out" 2>&1 ) &
  OCSPID=$!
  echo $OCSPID > "$W/ocsd.pid"
  cd "$ROOT"
  local i
  for i in $(seq 1 80); do
    curl -sf -m 1 http://127.0.0.1:9091/chf-info >/dev/null 2>&1 && break
    sleep 0.25
  done
  for i in $(seq 1 80); do
    local j
    j=$(curl -s -m 1 http://127.0.0.1:9091/chf-info)
    echo "$j" | grep -q '"nrfRegistration":true' && return 0
    sleep 0.25
  done
  return 1
}





CASE=${CASE:-recovery-baseline}
REC_MODE=${REC_MODE:-baseline}
REC_KIND=${REC_KIND:-generic}
FIXTURE=${REC_FIXTURE:-}
if [ -z "$FIXTURE" ]; then
  FIXTURE="$W/fixture.journal"
  python3 - "$FIXTURE" "$REC_KIND" <<'PY'
import hashlib, json, struct, sys, zlib
out_path, kind = sys.argv[1], sys.argv[2]
session = "21a68be56f6fb3785545bae3abf425fe323662309535db5e61cd3db7b70798dd"
ref = "68ea052fed788441369d67c2765f1dc1"
rel_id = hashlib.sha256((session + "|3|1").encode()).hexdigest()
sum_id = hashlib.sha256((session + "|URSEQN|0").encode()).hexdigest()
rec_id = hashlib.sha256((session + "|4|0").encode()).hexdigest()
used = "168"
pfcp = kind != "generic"
base = {
    "schema_version": 2, "charging_session_id": session,
    "subscriber_ref": "e4a1bb807e1d6bee04bf9dcf8a822e1fcf2f1f48fce1398aec4aed6607759067",
    "psi": 5, "dnn": "internet", "charging_path": "nchf",
    "ref": ref, "producer_id": "f1106e10-ccde-447c-abd2-db811098a7a6",
    "target_apiroot": "http://127.0.0.1:7777", "api_version": "v3",
    "charging_id": 356, "urr_id": 1, "pfcp_applied": False,
    "created_at": "1797911842", "updated_at": "1797911842",
}
rel = dict(base)
rel.update({
    "op_id": rel_id, "op_type": 3, "state": 3, "seq": 1,
    "last_confirmed_seq": 1, "outcome_note": "prepared",
    "session_state": "closing", "http_status": 204, "result_code": 2001,
    "used": used, "ul_octets": used, "dl_octets": "0",
    "requested": "0", "granted": "0", "validity_time": 0, "final_unit": False,
    "release_handoff_version": 0, "release_handoff_state": 0,
    "release_handoff_attempts": 0, "release_handoff_max_attempts": 0,
    "pfcp_cp_seid": "356" if pfcp else "0",
    "pfcp_up_seid": "1070" if pfcp else "0",
    "pfcp_node_addr": "[127.0.0.7]:8805" if pfcp else "",
    "pfcp_upf_recovery": 4006900635 if pfcp else 0,
    "pfcp_assoc_generation": 4006900635 if pfcp else 0,
    "pfcp_node_id_type": 0,
    "pfcp_node_id_value": "127.0.0.7" if pfcp else "",
    "pfcp_cp_node_id_type": 0,
    "pfcp_cp_node_id_value": "127.0.0.4" if pfcp else "",
    "pfcp_ul_far_id": 2, "pfcp_dl_far_id": 1,
    "pfcp_op_id": rel_id,
    "recovery_financial_settled": False, "recovery_final_usage_frozen": False,
    "recovery_pfcp_deleted": False, "pfcp_pending": 0,
})
summary = dict(base)
summary.update({
    "op_id": sum_id, "op_type": 5, "state": 7,
    "outcome_note": "ur_seqn_summary_init",
})
records = [summary, rel]
if kind == "pfcp-release-pending":
    rec = dict(rel)
    rec.update({
        "op_id": rec_id, "op_type": 4, "state": 7,
        "session_state": "recovery", "outcome_note": "recovery_release_plan",
        "recovery_stage": 9, "recovery_class": 1,
        "recovery_release_op_id": rel_id, "pfcp_op_id": rec_id,
        "recovery_financial_settled": False,
        "recovery_final_usage_frozen": False,
        "recovery_pfcp_deleted": False, "recovery_attempts": 0,
        "used": "0", "ul_octets": "0", "dl_octets": "0",
    })
    records.append(rec)
with open(out_path, "wb") as f:
    seq = 1
    for rec in records:
        js = json.dumps(rec, separators=(",", ":")).encode()
        hdr = b"SMFJ" + bytes([2, 1, 0, 0]) + struct.pack(">I", len(js)) + \
              struct.pack(">I", zlib.crc32(js) & 0xffffffff) + \
              struct.pack(">Q", seq) + struct.pack(">Q", 1797911842)
        f.write(hdr + js)
        seq += 1
PY
fi
cp "$FIXTURE" "$W/journal/charging.journal"
BEFORE_BYTES=$(stat -c '%s' "$W/journal/charging.journal")
echo "CASE=$CASE MODE=$REC_MODE KIND=$REC_KIND FIXTURE=$FIXTURE BEFORE_BYTES=$BEFORE_BYTES"
start_nf nrf
sleep 1
start_nf scp
sleep 1
start_ocs_clean || { echo "OCS_START_FAILED"; exit 1; }
start_bin upf "$UPF_BIN"
UPF_REC=""
for i in $(seq 1 50); do
  UPF_REC=$(grep -aoE 'PFCP local recovery timestamp \[[0-9]+\]' "$W/upf.log" 2>/dev/null | tail -1 | grep -oE '[0-9]+' || true)
  [ -n "$UPF_REC" ] && break
  sleep 0.1
done
if [ -n "$UPF_REC" ]; then
  python3 - "$W/journal/charging.journal" "$UPF_REC" <<'PY'
import struct, json, zlib, sys
p, rec = sys.argv[1], int(sys.argv[2])
d = open(p, 'rb').read(); off = 0; out = bytearray()
while off + 32 <= len(d):
    if d[off:off+4] != b'SMFJ': break
    ln = struct.unpack('>I', d[off+8:off+12])[0]
    if off + 32 + ln > len(d): break
    o = json.loads(d[off+32:off+32+ln]); off += 32 + ln
    for k in ('pfcp_upf_recovery', 'pfcp_assoc_generation'):
        if k in o and o[k]: o[k] = rec
    js = json.dumps(o, separators=(',', ':')).encode()
    out += b'SMFJ' + bytes([2, 1, 0, 0]) + struct.pack('>I', len(js)) + \
           struct.pack('>I', zlib.crc32(js) & 0xffffffff) + \
           struct.pack('>Q', int(o.get('seq', 0)) + 1) + struct.pack('>Q', 1797911842) + js
open(p, 'wb').write(out)
PY
fi
case "$REC_MODE" in
  baseline) ;;
  before-write-temp)
    export SMF_TEST_JOURNAL_FAULT_STAGE=before-write
    export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
    export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5
    export SMF_TEST_JOURNAL_FAULT_TIMES=2 ;;
  before-write-persist)
    export SMF_TEST_JOURNAL_FAULT_STAGE=before-write
    export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
    export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5
    export SMF_TEST_JOURNAL_FAULT_TIMES=1000 ;;
  uncertain-temp)
    export SMF_TEST_JOURNAL_FAULT_STAGE=after-write
    export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
    export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5
    export SMF_TEST_JOURNAL_FAULT_TIMES=1
    export SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES=1 ;;
  uncertain-persist)
    export SMF_TEST_JOURNAL_FAULT_STAGE=after-write
    export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
    export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5
    export SMF_TEST_JOURNAL_FAULT_TIMES=1
    export SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES=1000 ;;
  *) echo "unknown REC_MODE $REC_MODE"; exit 2 ;;
esac
start_bin smf "$SMF_BIN"
SMF_PID=$LAST_PID
start_nf amf
start_nf ausf
start_nf udm
start_nf pcf
start_nf nssf
start_nf bsf
start_nf udr
sleep ${RECOVERY_WAIT:-6}

snap() {
python3 - "$W/journal/charging.journal" <<'PY'
import struct, json, sys
p = sys.argv[1]
d = open(p, 'rb').read(); off = 0; latest = {}
while off + 32 <= len(d):
    if d[off:off+4] != b'SMFJ': break
    ln = struct.unpack('>I', d[off+8:off+12])[0]
    if off + 32 + ln > len(d): break
    o = json.loads(d[off+32:off+32+ln]); off += 32 + ln
    latest[o['op_id']] = o
def latest_type(t):
    xs = [o for o in latest.values() if o.get('op_type') == t]
    if not xs: return None
    return sorted(xs, key=lambda x: (x.get('created_at', 0), x.get('updated_at', 0)))[-1]
rel = latest_type(3); sm = latest_type(5); rec = latest_type(4)
def emit(prefix, obj, keys):
    for k in keys:
        v = 'missing' if obj is None else obj.get(k, 'missing')
        if isinstance(v, bool): v = 'true' if v else 'false'
        print('%s_%s=%s' % (prefix, k.upper(), str(v).replace(' ', '_')))
emit('REL', rel, ['state','outcome_note','http_status','result_code','used','ul_octets','dl_octets','last_confirmed_seq','session_state'])
emit('SUM', sm, ['state','outcome_note'])
emit('REC', rec, ['state','recovery_stage','outcome_note','recovery_financial_settled'])
print('REC_EXISTS=%d' % (1 if rec is not None else 0))
print('REL_COUNT=%d' % len([o for o in latest.values() if o.get('op_type') == 3]))
print('SUM_COUNT=%d' % len([o for o in latest.values() if o.get('op_type') == 5]))
PY
}
journal_records() {
  python3 - "$W/journal/charging.journal" <<'PY'
import struct, sys
p = sys.argv[1]; d = open(p, 'rb').read(); off = 0; n = 0
while off + 32 <= len(d):
    if d[off:off+4] != b'SMFJ': break
    ln = struct.unpack('>I', d[off+8:off+12])[0]
    if off + 32 + ln > len(d): break
    off += 32 + ln; n += 1
print(n)
PY
}
PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
ge(){ if [ "$1" -ge "$2" ] 2>/dev/null; then pass "$3"; else fail "$3 (expected >= $2, got $1)"; fi; }
has(){ grep -aqE -- "$1" "$W/smf.log" && pass "$2" || fail "$2 (pattern $1)"; }
lacks(){ grep -aqE -- "$1" "$W/smf.log" && fail "$2 (pattern $1)" || pass "$2"; }

ALIVE1=$(kill -0 "$SMF_PID" 2>/dev/null && echo 1 || echo 0)
OCS1=$(grep -acE 'RELEASE refused:|multi-service request=' "$W/ocs.log" 2>/dev/null || true)
FAULT1=$(grep -ac 'smf-journal-fault.*trigger' "$W/smf.log" 2>/dev/null || true)
LOCAL1=$(grep -ac 'Release terminal committed' "$W/smf.log" 2>/dev/null || true)
eval "$(snap)"
RECORDS1=$(journal_records)
eq "$ALIVE1" "1" "phase1 SMF alive"
eq "$REL_USED" "168" "release preserves exact used tail"
eq "$REL_UL_OCTETS" "168" "release preserves exact UL"
eq "$REL_DL_OCTETS" "0" "release preserves exact DL"
eq "$REL_HTTP_STATUS" "204" "release preserves trusted 204 receipt"
eq "$REL_RESULT_CODE" "2001" "release preserves result 2001"

case "$REC_MODE" in
  baseline)
    eq "$FAULT1" "0" "baseline has no injected fault"
    eq "$REL_STATE" "5" "baseline release completed locally"
    eq "$SUM_STATE" "5" "baseline UR summary closed"
    eq "$SUM_OUTCOME_NOTE" "session_closed" "baseline summary note session_closed"
    eq "$LOCAL1" "1" "baseline exactly one local completion"
    eq "$OCS1" "0" "baseline sends no CHF request" ;;
  before-write-temp)
    ge "$FAULT1" "2" "before-write fault hit resume and recovery paths"
    eq "$REL_STATE" "5" "release completes after temporary before-write fault"
    eq "$SUM_STATE" "5" "UR summary closes after local repair"
    eq "$SUM_OUTCOME_NOTE" "session_closed" "summary closed only by local finalize"
    eq "$LOCAL1" "1" "single local completion after temporary failure"
    eq "$OCS1" "0" "temporary before-write recovery sends no CHF request"
    if [ "$REC_KIND" = "generic" ]; then
      has '\[journal\] recovery trusted Release receipt' "generic recovery recognizes trusted receipt"
      has 'waits for local durable terminal completion' "generic recovery waits for durable terminal"
    elif [ "$REC_KIND" = "pfcp-release-pending" ]; then
      has 'trusted Release receipt .*local completion only' "pfcp release-pending receipt completed locally only"
    else
      has '\[recovery\] trusted Release receipt' "pfcp recovery recognizes trusted receipt"
      has 'awaits local terminal persistence; no settlement/teardown marker' "pfcp recovery withholds settlement marker"
    fi ;;
  before-write-persist)
    ge "$FAULT1" "1" "persistent before-write fault observed"
    eq "$REL_STATE" "3" "unconfirmed terminal write leaves durable receipt state 3"
    eq "$REL_OUTCOME_NOTE" "prepared" "durable receipt keeps prepared note"
    eq "$SUM_STATE" "7" "summary remains open while terminal write fails"
    eq "$LOCAL1" "0" "no local completion while terminal persistence fails"
    eq "$OCS1" "0" "persistent before-write failure sends no CHF request"
    if [ "$REC_KIND" = "generic" ]; then
      has 'waits for local durable terminal completion' "generic recovery waits during persistent failure"
    elif [ "$REC_KIND" = "pfcp-release-pending" ]; then
      eq "$REC_OUTCOME_NOTE" "release_receipt_local_completion_pending" "release-pending record records pending local completion"
      eq "$REC_STATE" "7" "recovery record remains unsettled during persistent failure"
    else
      has 'awaits local terminal persistence; no settlement/teardown marker' "pfcp recovery waits during persistent failure"
      eq "$REC_STATE" "7" "pfcp recovery record remains unsettled"
    fi ;;
  uncertain-temp)
    ge "$FAULT1" "1" "uncertain-write fault observed"
    eq "$REL_STATE" "5" "confirmed tail becomes completed after retry"
    eq "$SUM_STATE" "5" "summary closes after confirmation fsync"
    eq "$LOCAL1" "1" "single local completion after confirm retry"
    eq "$OCS1" "0" "uncertain fsync recovery sends no CHF request"
    has 'result=uncertain-write' "append reported uncertain-write"
    has 'unconfirmed tail confirm failed' "confirmation fsync failure injected"
    has 'unconfirmed tail confirmed' "unconfirmed tail later confirmed"
    if [ "$REC_KIND" = "generic" ]; then
      has 'recovery sees readable but unconfirmed COMPLETED Release' "generic recovery rejects unconfirmed COMPLETED"
    fi ;;
  uncertain-persist)
    ge "$FAULT1" "1" "uncertain-write fault observed"
    eq "$REL_STATE" "5" "page-cache record readable as COMPLETED"
    eq "$SUM_STATE" "7" "unconfirmed terminal write does not close summary"
    eq "$LOCAL1" "0" "no finalize before confirmation fsync"
    eq "$OCS1" "0" "persistent unconfirmed tail sends no CHF request"
    has 'result=uncertain-write' "append reported uncertain-write"
    has 'unconfirmed tail confirm failed' "confirmation fsync failure injected"
    if [ "$REC_KIND" = "generic" ]; then
      has 'recovery sees readable but unconfirmed COMPLETED Release' "generic recovery rejects unconfirmed COMPLETED"
    elif [ "$REC_KIND" = "pfcp-release-pending" ]; then
      eq "$REC_STATE" "7" "recovery record awaits confirmed terminal"
    fi ;;
esac

stop_proc_config "smfd -c $W/vonr.yaml"
start_smf_clean
sleep ${RECOVERY_FINAL_WAIT:-3}
ALIVE2=$(pgrep -f -- "smfd -c $W/vonr.yaml" >/dev/null && echo 1 || echo 0)
OCS_TOTAL=$(grep -acE 'RELEASE refused:|multi-service request=' "$W/ocs.log" 2>/dev/null || true)
LOCAL_TOTAL=$(grep -ac 'Release terminal committed' "$W/smf.log" 2>/dev/null || true)
eval "$(snap)"
eq "$ALIVE2" "1" "phase2 SMF alive after clean restart"
eq "$OCS_TOTAL" "0" "clean restart sends no CHF request"
eq "$REL_STATE" "5" "release completed after restart or local repair"
eq "$SUM_STATE" "5" "UR summary closed after restart or local repair"
eq "$SUM_OUTCOME_NOTE" "session_closed" "summary note session_closed after restart"
RECORDS2=$(journal_records)
case "$REC_MODE" in
  before-write-persist|uncertain-persist)
    eq "$LOCAL_TOTAL" "1" "exactly one local completion after restart repair" ;;
  *)
    eq "$LOCAL1" "1" "exactly one local completion in phase1"
    eq "$RECORDS2" "$RECORDS1" "idempotent restart appends no journal record" ;;
esac
if [ "$REC_KIND" = "pfcp-release-pending" ] || \
   { [ "$REC_KIND" = "pfcp" ] && { [ "$REC_MODE" = "before-write-temp" ] || [ "$REC_MODE" = "before-write-persist" ]; }; }; then
  eq "$REC_STATE" "5" "recovery record completed after repair"
  eq "$REC_RECOVERY_STAGE" "10" "recovery record stage completed"
  eq "$REC_OUTCOME_NOTE" "recovery_completed" "recovery record note recovery_completed"
  eq "$REC_RECOVERY_FINANCIAL_SETTLED" "true" "recovery record settled only after completion"
fi
case "$REC_MODE" in
  before-write-persist|uncertain-persist)
    has 'local finalize' "restart performs local finalize" ;;
esac

echo "journal-gate-$CASE: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ]
