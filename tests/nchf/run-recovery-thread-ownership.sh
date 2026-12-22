#!/bin/bash
# Recovery thread-ownership concurrency regression.
# Exercises the SMF event-loop recovery callback and the single Nchf worker
# with disposable netns/MongoDB/journal and a deterministic protocol-valid
# Nchf peer (branch-level peer; real pinned OCS accounting remains covered by
# the existing real-OCS handoff/recovery suites).
set -u
if [ "${REC_THREAD_INNER:-0}" != "1" ] && [ "$(id -u)" = "0" ] && command -v unshare >/dev/null 2>&1; then
    exec env REC_THREAD_INNER=1 unshare -n bash "$0" "$@"
fi
ROOT=/usr/local/src/xcloud-5gs
W=${REC_THREAD_WORKDIR:-/tmp/ocs-isolated-recovery-thread}
MOCK_PORT=${MOCK_PORT:-7777}
MOCK_BIN=${MOCK_BIN:-$ROOT/build/tests/vonr/mock_chf}
SMF_BIN=${QFX_SMF_BIN:-$ROOT/build/src/smf/smfd}
UPF_BIN=${QFX_UPF_BIN:-$ROOT/build/src/upf/upfd}
rm -rf "$W"; mkdir -p "$W/journal"
ip link set lo up
ip -6 addr add 2001:db8::4/128 dev lo 2>/dev/null || true
ip -6 addr add 2001:db8::7/128 dev lo 2>/dev/null || true
ip tuntap add name ogstun mode tun 2>/dev/null || true
ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null || true
ip -6 addr add 2001:db8:cafe::1/48 dev ogstun 2>/dev/null || true
ip link set ogstun up
iptables -A INPUT -i ogstun -p udp --dport 9999 -j DROP 2>/dev/null || true
D="$W/mongo"; mkdir -p "$D"
mongod --dbpath "$D" --bind_ip 127.0.0.1 --port 27017 --nounixsocket --logpath "$W/mongo.log" --fork >/dev/null 2>&1 || { echo mongo_fail; exit 1; }

if [ ! -x "$MOCK_BIN" ] || [ "$ROOT/tests/nchf/mock_chf.c" -nt "$MOCK_BIN" ]; then
  gcc -O2 -o "$MOCK_BIN" "$ROOT/tests/nchf/mock_chf.c" -lnghttp2 || { echo mock_build_fail; exit 1; }
fi
cat > "$W/mock.rules" <<'EOF'
op=create status=201 grant=1000
op=update status=200 grant=1000
op=update status=200 grant=1000
op=update status=200 grant=1000
op=update status=200 grant=1000
op=release status=204
op=release status=204
op=release status=204
op=release status=204
EOF

python3 - "$W/journal/charging.journal" "$W/ids.env" <<'PY'
import hashlib, json, struct, sys, zlib
out_path, ids_path = sys.argv[1], sys.argv[2]
sessions = []
for idx, tag in enumerate(('A', 'B')):
    sess = hashlib.sha256(('thread-ownership-session-%s' % tag).encode()).hexdigest()
    ref = hashlib.sha256(('thread-ownership-ref-%s' % tag).encode()).hexdigest()[:32]
    rel_id = hashlib.sha256((sess + '|3|2').encode()).hexdigest()
    cr_id = hashlib.sha256((sess + '|1|0').encode()).hexdigest()
    sum_id = hashlib.sha256((sess + '|URSEQN|0').encode()).hexdigest()
    charging_id = 2021 + idx
    cp_seid = 356 + idx
    up_seid = 1070 + idx
    base = {
        'schema_version': 2, 'charging_session_id': sess,
        'subscriber_ref': hashlib.sha256(b'thread-ownership-subscriber').hexdigest(),
        'psi': 5, 'dnn': 'internet', 'charging_path': 'nchf',
        'ref': ref, 'producer_id': 'chf-mock-1',
        'target_apiroot': 'http://127.0.0.1:7777', 'api_version': 'v3',
        'charging_id': charging_id, 'urr_id': 1,
        'pfcp_cp_seid': str(cp_seid), 'pfcp_up_seid': str(up_seid),
        'pfcp_node_addr': '[127.0.0.7]:8805',
        'pfcp_upf_recovery': 4006900635, 'pfcp_assoc_generation': 4006900635,
        'pfcp_node_id_type': 0, 'pfcp_node_id_value': '127.0.0.7',
        'pfcp_cp_node_id_type': 0, 'pfcp_cp_node_id_value': '127.0.0.4',
        'pfcp_ul_far_id': 2, 'pfcp_dl_far_id': 1,
    }
    body = json.dumps({
        'invocationTimeStamp': '2026-12-22T05:00:00Z',
        'invocationSequenceNumber': 2,
        'subscriberIdentifier': 'imsi-999700000021309',
        'nfConsumerIdentification': {'nFName': 'thread-ownership-smf', 'nodeFunctionality': 'SMF'},
        'multipleUnitUsage': [{'ratingGroup': 1001, 'requestedUnit': {'totalVolume': 0},
            'usedUnitContainer': [{'totalVolume': 84, 'localSequenceNumber': 1}]}],
        'pDUSessionChargingInformation': {'chargingId': charging_id,
            'pduSessionInformation': {'pduSessionID': 5, 'dnnId': 'internet'}},
    }, separators=(',', ':'))
    create = dict(base)
    create.update({'op_id': cr_id, 'op_type': 1, 'state': 5, 'seq': 0,
        'outcome_note': 'completed', 'session_state': 'open',
        'http_status': 201, 'result_code': 2001, 'granted': '1800',
        'requested': '1800', 'used': '0', 'ul_octets': '0', 'dl_octets': '0',
        'pfcp_op_id': cr_id, 'created_at': '1797911842', 'updated_at': '1797911842'})
    summary = dict(base)
    summary.update({'op_id': sum_id, 'op_type': 5, 'state': 7,
        'outcome_note': 'ur_seqn_summary_init', 'created_at': '1797911842',
        'updated_at': '1797911842'})
    rel = dict(base)
    rel.update({'op_id': rel_id, 'op_type': 3, 'state': 1, 'seq': 2,
        'last_confirmed_seq': 2, 'outcome_note': 'prepared',
        'session_state': 'closing', 'http_status': 0, 'result_code': 0,
        'used': '84', 'ul_octets': '1708', 'dl_octets': '0',
        'requested': '0', 'granted': '0', 'validity_time': 0,
        'final_unit': False, 'request_body': body,
        'pfcp_op_id': rel_id, 'created_at': '1797911842', 'updated_at': '1797911960'})
    sessions.append((tag, sess, cr_id, sum_id, rel_id, create, summary, rel))
with open(out_path, 'wb') as f:
    seq = 0
    for tag, sess, cr_id, sum_id, rel_id, create, summary, rel in sessions:
        for o in (summary, create, rel):
            seq += 1
            js = json.dumps(o, separators=(',', ':')).encode()
            hdr = b'SMFJ' + bytes([2, 1, 0, 0]) + struct.pack('>I', len(js)) + \
                  struct.pack('>I', zlib.crc32(js) & 0xffffffff) + \
                  struct.pack('>Q', seq) + struct.pack('>Q', 1797911842 + seq)
            f.write(hdr + js)
with open(ids_path, 'w') as f:
    a = sessions[0]; b = sessions[1]
    f.write('A_SESSION=%s\nA_CREATE=%s\nA_SUMMARY=%s\nA_OP=%s\n' % (a[1], a[2], a[3], a[4]))
    f.write('B_SESSION=%s\nB_CREATE=%s\nB_SUMMARY=%s\nB_OP=%s\n' % (b[1], b[2], b[3], b[4]))
PY
. "$W/ids.env"

python3 - "$W" "$MOCK_PORT" <<'PY'
import sys
w, port = sys.argv[1], sys.argv[2]
src = '/usr/local/src/xcloud-5gs/build/configs/vonr.yaml'
s = open(src).read()
out = []
for ln in s.splitlines():
    out.append(ln)
    if ln == 'smf:':
        out += ['  charging:', '    path: gy',
                '    journal_dir: %s/journal' % w,
                '    dnn_paths:', '      - internet',
                '    nchf:',
                '      uri: http://127.0.0.1:%s' % port,
                '      timeout_ms: 3000', '      retries: 0',
                '      initial_grant_bytes: 1800', '      rating_group: 1001']
    if ln == 'nrf:':
        out += ['  serving:', '    - plmn_id:', '        mcc: 999', '        mnc: 70']
open(w + '/vonr.yaml', 'w').write('\n'.join(out) + '\n')
PY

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
  for p in $(cat "$W/mock.pid" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  sleep 0.5
  for p in $PIDS; do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  mongod --dbpath "$D" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT

: > "$W/mock_chf.log"
setsid "$MOCK_BIN" "$W/mock.rules" "$W/mock_chf.log" "$MOCK_PORT" </dev/null >>"$W/mock_chf.out" 2>&1 &
echo $! > "$W/mock.pid"
sleep 0.4
start_nf nrf
sleep 0.7
start_nf scp
sleep 0.7
start_nf upf
UPF_REC=""
for i in $(seq 1 50); do
  UPF_REC=$(grep -aoE 'PFCP local recovery timestamp \[[0-9]+\]' "$W/upf.log" 2>/dev/null | tail -1 | grep -oE '[0-9]+' || true)
  [ -n "$UPF_REC" ] && break
  sleep 0.1
done
[ -n "$UPF_REC" ] || { echo "upf_recovery_missing"; exit 1; }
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
           struct.pack('>Q', 1 + len(out) // 1000) + struct.pack('>Q', 1797911842) + js
open(p, 'wb').write(out)
PY
start_nf amf
start_nf ausf
start_nf udm
start_nf pcf
start_nf nssf
start_nf bsf
start_nf udr
sleep 3

snap_json() {
python3 - "$W/journal/charging.journal" "$A_OP" "$B_OP" "$A_SESSION" "$B_SESSION" <<'PY'
import json, struct, sys
p,aop,bop,asess,bsess=sys.argv[1:6]
d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
def rel(oid):
    o=latest.get(oid,{})
    return {k:o.get(k) for k in ['op_id','state','used','ul_octets','dl_octets','seq','outcome_note','http_status','result_code','request_body','release_handoff_version']}
def create(sess):
    xs=[o for o in latest.values() if o.get('op_type')==1 and o.get('charging_session_id')==sess]
    x=sorted(xs,key=lambda x:x.get('created_at',0))[-1] if xs else {}
    return {k:x.get(k) for k in ['op_id','state','granted','requested','used','ul_octets','dl_octets','result_code','http_status','outcome_note','ref']}
def summary(sess):
    xs=[o for o in latest.values() if o.get('op_type')==5 and o.get('charging_session_id')==sess]
    x=sorted(xs,key=lambda x:x.get('updated_at',0))[-1] if xs else {}
    return {k:x.get(k) for k in ['op_id','state','outcome_note']}
def rec(sess):
    xs=[o for o in latest.values() if o.get('op_type')==4 and o.get('charging_session_id')==sess]
    x=sorted(xs,key=lambda x:x.get('updated_at',0))[-1] if xs else {}
    return {k:x.get(k) for k in ['op_id','state','recovery_stage','outcome_note','recovery_financial_settled','used','ul_octets','dl_octets']}
normal=[o for o in latest.values() if o.get('op_type')==3 and o.get('release_handoff_version',0)!=1 and o.get('charging_session_id') not in (asess,bsess)]
nr=sorted(normal,key=lambda x:x.get('created_at',0))[-1] if normal else {}
out={'A_REL':rel(aop),'B_REL':rel(bop),'A_CREATE':create(asess),'B_CREATE':create(bsess),
     'A_SUMMARY':summary(asess),'B_SUMMARY':summary(bsess),'A_REC':rec(asess),'B_REC':rec(bsess),
     'NORMAL_REL':{k:nr.get(k) for k in ['op_id','state','used','ul_octets','dl_octets','outcome_note','http_status','result_code','request_body']},
     'OPS':len(latest),
     'CREATE_COUNT':len([o for o in latest.values() if o.get('op_type')==1]),
     'REL_COUNT':len([o for o in latest.values() if o.get('op_type')==3])}
print(json.dumps(out,sort_keys=True,separators=(',',':')))
PY
}
jget() {
python3 - "$1" "$2" <<'PY'
import json,sys
d=json.load(open(sys.argv[1]))
for k in sys.argv[2].split('.'):
    d=d[k]
if isinstance(d,bool): print('true' if d else 'false')
else: print(d)
PY
}
snap_json > "$W/pre.json"

start_smf_fault() {
  ( cd "$ROOT" && exec setsid env \
      SMF_TEST_JOURNAL_FAULT_STAGE=before-write \
      SMF_TEST_JOURNAL_FAULT_MATCH_OP="$A_OP" \
      SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3 \
      SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5 \
      SMF_TEST_JOURNAL_FAULT_TIMES=0 \
      "$SMF_BIN" -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf.log" 2>&1 ) &
  SMF_PID=$!
  PIDS="$PIDS $SMF_PID"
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
      "$SMF_BIN" -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf.log" 2>&1 ) &
  SMF2_PID=$!
  PIDS="$PIDS $SMF2_PID"
}
start_smf_fault
for i in $(seq 1 80); do
  (exec 3<>/dev/tcp/127.0.0.4/7777) 2>/dev/null && break
  sleep 0.1
done
export NCHF_EXTERNAL_NFS=1
export QFX_UL_COUNT=${QFX_UL_COUNT:-34}
export QFX_UL_SIZE=${QFX_UL_SIZE:-28}
export QFX_UL_INTERVAL_MS=${QFX_UL_INTERVAL_MS:-15}
rm -f "$W/ready.flag"
timeout 40 build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$W/fixture.log" 2>&1 &
FPID=$!
PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
has(){ grep -aqF -- "$1" "$W/smf.log" && pass "$2" || fail "$2 (missing $1)"; }
wait_log(){ local pat=$1 n=$2 i; for i in $(seq 1 $n); do grep -Fa -- "$pat" "$W/smf.log" >/dev/null 2>&1 && return 0; sleep 0.1; done; return 1; }
wait_journal_cond(){ python3 - "$W/journal/charging.journal" "$@" <<'PY'
import struct,json,sys
p=sys.argv[1]; checks=sys.argv[2:]
d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
for c in checks:
    oid,field,want=c.split(':',2)
    o=latest.get(oid,{})
    if str(o.get(field))!=want: raise SystemExit(1)
PY
}
wait_journal_cond "$A_OP:state:3" "$B_OP:state:5" || true
for i in $(seq 1 100); do wait_journal_cond "$A_OP:state:3" "$B_OP:state:5" && break; sleep 0.1; done
wait "$FPID"; FRC=$?
eq "$FRC" "0" "ordinary quota session fixture completes during recovery concurrency"
W1=0; wait_log "local task queued kind=receipt-complete op=$A_OP" 100 && W1=1
eq "$W1" "1" "event-loop queued receipt completion for operation A"
W2=0; wait_log "local task ran kind=receipt-complete op=$A_OP" 100 && W2=1
eq "$W2" "1" "worker executed queued receipt completion for operation A"
W3=0; wait_log "local task queued kind=finalize-session op= session=$B_SESSION" 100 && W3=1
eq "$W3" "1" "event-loop queued local finalize for operation B"
W4=0; wait_log "local task ran kind=finalize-session session=$B_SESSION" 100 && W4=1
eq "$W4" "1" "worker executed queued local finalize for operation B"
W5=0; wait_log "pending append deduplicated without replacing identity" 100 && W5=1
eq "$W5" "1" "pending append deduplicated without replacing identity"
eq "$(grep -ac 'pending append deduplicated without replacing identity' "$W/smf.log" 2>/dev/null || true)" "1" "pending deduplication happened once for operation A"
sleep 0.8
snap_json > "$W/phase1.json"
echo "PHASE1 $(cat "$W/phase1.json")"
eq "$(jget "$W/phase1.json" A_REL.state)" "3" "operation A remains trusted receipt pending after ordinary completion"
eq "$(jget "$W/phase1.json" A_REL.used)" "84" "operation A preserves exact tail while deferred"
eq "$(jget "$W/phase1.json" A_REL.ul_octets)" "1708" "operation A preserves UL while deferred"
eq "$(jget "$W/phase1.json" A_REL.dl_octets)" "0" "operation A preserves DL while deferred"
eq "$(jget "$W/phase1.json" A_SUMMARY.state)" "7" "operation A UR summary remains open before durable terminal"
eq "$(jget "$W/phase1.json" A_SUMMARY.outcome_note)" "ur_seqn_summary_init" "operation A summary not prematurely closed"
eq "$(jget "$W/phase1.json" A_REC.recovery_financial_settled)" "false" "operation A recovery not prematurely settled"
eq "$(jget "$W/phase1.json" B_REL.state)" "5" "operation B reaches COMPLETED once"
eq "$(jget "$W/phase1.json" B_SUMMARY.outcome_note)" "session_closed" "operation B summary closed locally once"
eq "$(jget "$W/phase1.json" B_REC.outcome_note)" "recovery_completed" "operation B recovery record completed"
eq "$(jget "$W/phase1.json" NORMAL_REL.state)" "5" "ordinary session Release reaches COMPLETED"
eq "$(jget "$W/phase1.json" REL_COUNT)" "3" "exactly three release operations exist (A, B, ordinary)"
eq "$(jget "$W/phase1.json" CREATE_COUNT)" "3" "two fixture sessions plus ordinary session each have one Create operation"
echo "LOG_CONTEXTS:"
grep -aE 'local task (queued|ran|deduplicated)|pending append deduplicated|receipt-local-complete append failed' "$W/smf.log" | tail -30
python3 - "$W/mock_chf.log" > "$W/mock-counts.env" <<'PY'
import re,sys
lines=open(sys.argv[1]).read().splitlines()
reqs=[l for l in lines if l.startswith('REQ op=')]
out={
 'release': sum(1 for l in reqs if l.startswith('REQ op=release ')),
 'create': sum(1 for l in reqs if l.startswith('REQ op=create ')),
 'update': sum(1 for l in reqs if l.startswith('REQ op=update ')),
}
chg=[]
for l in reqs:
    if l.startswith('REQ op=release '):
        m=re.search(r'"chargingId":(\d+)',l)
        chg.append(m.group(1) if m else 'unknown')
out['charging_2021']=chg.count('2021')
out['charging_2022']=chg.count('2022')
out['ordinary_release']=sum(1 for x in chg if x not in ('2021','2022'))
for k,v in out.items(): print('%s=%s'%(k,v))
PY
cat "$W/mock-counts.env"
kvget(){ grep "^$2=" "$1" | cut -d= -f2-; }
eq "$(kvget "$W/mock-counts.env" create)" "1" "ordinary session issued exactly one CHF Create"
[ "$(kvget "$W/mock-counts.env" update)" -ge 1 ] && pass "ordinary session issued CHF Update" || fail "ordinary session missing CHF Update"
eq "$(kvget "$W/mock-counts.env" release)" "3" "exactly one CHF Release per operation, none resent after trusted receipt"
eq "$(kvget "$W/mock-counts.env" charging_2021)" "1" "operation A sent exactly one CHF Release"
eq "$(kvget "$W/mock-counts.env" charging_2022)" "1" "operation B sent exactly one CHF Release"
eq "$(kvget "$W/mock-counts.env" ordinary_release)" "1" "ordinary session sent exactly one CHF Release"
NORMAL_USED=$(jget "$W/phase1.json" NORMAL_REL.used)
[ "$NORMAL_USED" -gt 0 ] 2>/dev/null && pass "ordinary session settled positive usage while recovery work overlapped" || fail "ordinary session usage not positive ($NORMAL_USED)"
A_FATAL=$(grep -ac '\[nchf\] Release handoff receipt-local-complete append failed' "$W/smf.log" 2>/dev/null || true)
[ "$A_FATAL" -ge 2 ] && pass "operation A local persistence retries ran while ordinary session completed" || fail "operation A retry not observed (count=$A_FATAL)"
NORMAL_OP=$(jget "$W/phase1.json" NORMAL_REL.op_id)
OVERLAP_OK=0
for i in $(seq 1 30); do
  OVERLAP_OK=$(python3 - "$W/smf.log" "$NORMAL_OP" "$A_OP" <<'PY'
import re,sys
lines=open(sys.argv[1]).read().splitlines()
nop,aop=sys.argv[2],sys.argv[3]
normal_ts=None
a_ts=[]
for l in lines:
    m=re.search(r'([0-9]{2}:[0-9]{2}:[0-9]{2}[.][0-9]+)',l)
    if not m: continue
    ts=m.group(1)
    if ('Release terminal committed op='+nop) in l:
        normal_ts=ts
    if ('Release handoff receipt-local-complete append failed op='+aop) in l:
        a_ts.append(ts)
if normal_ts and any(t < normal_ts for t in a_ts) and any(t > normal_ts for t in a_ts):
    print('1')
else:
    print('0')
PY
)
  [ "$OVERLAP_OK" = "1" ] && break
  sleep 0.1
done
eq "$OVERLAP_OK" "1" "operation A failed-write retries bracket ordinary session Release completion"

jcmp(){ python3 - "$1" "$2" "$3" "$4" <<'PY'
import json,sys
def get(p,path):
    d=json.load(open(p))
    for k in path.split('.'): d=d[k]
    return d
print('yes' if get(sys.argv[1],sys.argv[2]) == get(sys.argv[3],sys.argv[4]) else 'no')
PY
}
eq "$(jcmp "$W/pre.json" A_CREATE "$W/phase1.json" A_CREATE)" "yes" "operation A accounting Create snapshot unchanged"
eq "$(jcmp "$W/pre.json" B_CREATE "$W/phase1.json" B_CREATE)" "yes" "operation B accounting Create snapshot unchanged"
eq "$(jcmp "$W/pre.json" A_REL.request_body "$W/phase1.json" A_REL.request_body)" "yes" "operation A immutable request body preserved"
eq "$(jcmp "$W/pre.json" B_REL.request_body "$W/phase1.json" B_REL.request_body)" "yes" "operation B immutable request body preserved"
eq "$(jcmp "$W/pre.json" B_REL.used "$W/phase1.json" B_REL.used)" "yes" "operation B tail preserved"
eq "$(jcmp "$W/pre.json" B_REL.ul_octets "$W/phase1.json" B_REL.ul_octets)" "yes" "operation B UL preserved"

kill -TERM "$SMF_PID" 2>/dev/null || true
DOWN=0
for i in $(seq 1 60); do kill -0 "$SMF_PID" 2>/dev/null || { DOWN=1; break; }; sleep 0.1; done
eq "$DOWN" "1" "SMF shuts down cleanly with deferred local retry pending"
grep -aqE 'Segmentation fault|double free|corruption|core dumped' "$W/smf.log" && fail "shutdown log reports memory error" || pass "no memory error observed during shutdown"
start_smf_clean
for i in $(seq 1 100); do wait_journal_cond "$A_OP:state:5" && break; sleep 0.1; done
sleep 0.8
snap_json > "$W/phase2.json"
echo "PHASE2 $(cat "$W/phase2.json")"
eq "$(jget "$W/phase2.json" A_REL.state)" "5" "restart completes deferred operation A once"
eq "$(jget "$W/phase2.json" A_REL.outcome_note)" "release_completed" "restart operation A terminal note exact"
eq "$(jget "$W/phase2.json" A_SUMMARY.outcome_note)" "session_closed" "restart closes operation A summary exactly once"
eq "$(jget "$W/phase2.json" A_REC.outcome_note)" "recovery_completed" "restart completes operation A recovery record"
eq "$(jget "$W/phase2.json" A_REL.used)" "84" "restart preserves operation A tail"
eq "$(jget "$W/phase2.json" A_REL.ul_octets)" "1708" "restart preserves operation A UL"
eq "$(jcmp "$W/phase1.json" A_REL.request_body "$W/phase2.json" A_REL.request_body)" "yes" "restart preserves operation A immutable body"
eq "$(jget "$W/phase2.json" REL_COUNT)" "3" "no duplicate release operation after restart"
eq "$(jget "$W/phase2.json" OPS)" "$(jget "$W/phase1.json" OPS)" "restart adds no duplicate operation identity"
eq "$(jcmp "$W/phase1.json" NORMAL_REL "$W/phase2.json" NORMAL_REL)" "yes" "ordinary session accounting snapshot unchanged across recovery restart"
eq "$(jcmp "$W/phase1.json" B_REL "$W/phase2.json" B_REL)" "yes" "operation B completed accounting snapshot unchanged across restart"
eq "$(grep -ac '^REQ op=release ' "$W/mock_chf.log" || true)" "3" "zero extra CHF Release after restart trusted receipt"
echo "recovery-thread-ownership: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ]
