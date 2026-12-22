#!/bin/bash
# run-handoff-journal-gate.sh — isolated SMF journal write-failure gate for durable Release handoff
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
  after-finish|terminal-410-before-write|terminal-410-after-write|terminal-410-exposure-fail|terminal-410-exposure-restart) NCHF_RETRIES=0 ;;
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

start_nf nrf
sleep 1
start_nf scp
sleep 1
start_bin upf "$UPF_BIN"
rm -f "$W/smf.fault.marker" "$W/smf.fault.release"
if [ "$CASE" = "reschedule-append-fail" ]; then
  export SMF_TEST_JOURNAL_FAULT_STAGE=before-write
  export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
  export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=11
  export SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=1
  export SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS=1
  export SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_503_late_outcome_persist_failed
  export SMF_TEST_JOURNAL_FAULT_TIMES=0
elif [ "$CASE" = "exhausted-append-fail" ]; then
  export SMF_TEST_JOURNAL_FAULT_STAGE=before-write
  export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
  export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=13
  export SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=4
  export SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS=3
  export SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_503_handoff_exhausted
  export SMF_TEST_JOURNAL_FAULT_TIMES=0
fi
SMF_TEST_FAILPOINT=after-dispatch-release \
SMF_TEST_FAILPOINT_MODE=hold \
SMF_TEST_FAILPOINT_MARKER="$W/smf.fault.marker" \
SMF_TEST_FAILPOINT_RELEASE="$W/smf.fault.release" \
SMF_TEST_FAILPOINT_TIMEOUT=40 \
  start_bin smf "$SMF_BIN"
SMF_PID=$LAST_PID
start_nf amf
start_nf ausf
start_nf udm
start_nf pcf
start_nf nssf
start_nf bsf
start_nf udr
sleep ${QFX_NF_WAIT:-5}

stop_proc_config() {
  local pat=$1
  local p
  for p in $(pgrep -f -- "$pat" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  sleep 0.3
  for p in $(pgrep -f -- "$pat" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  sleep 0.2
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

OCS_POINT=late-outcome-begin
OCS_REPEAT=0
if [ "$CASE" = "after-finish" ] || [ "$CASE" = "terminal-410-before-write" ] || [ "$CASE" = "terminal-410-after-write" ] || [ "$CASE" = "terminal-410-exposure-fail" ] || [ "$CASE" = "terminal-410-exposure-restart" ]; then
  OCS_POINT=late-outcome-after-finish
  OCS_REPEAT=1
fi
( cd /usr/local/src/xcloud-gnc-ocs/install-isolated/bin \
  && exec setsid env OCS_TEST_FAULT_POINT=$OCS_POINT \
     OCS_TEST_FAULT_ACTION=fail OCS_TEST_FAULT_REPEAT=$OCS_REPEAT \
     OCS_TEST_FAULT_MARKER="$W/ocs.fault.marker" \
     OCS_TEST_FAULT_RELEASE="$W/ocs.fault.release" \
     ./ocsd -c "$W/ocs.yaml" </dev/null >>"$W/ocsd.out" 2>&1 ) &
OCSPID=$!
echo $OCSPID > "$W/ocsd.pid"
cd "$ROOT"
for i in $(seq 1 80); do
  curl -sf -m 1 http://127.0.0.1:9091/chf-info >/dev/null 2>&1 && break
  sleep 0.25
done
for i in $(seq 1 80); do
  J=$(curl -s -m 1 http://127.0.0.1:9091/chf-info)
  echo "$J" | grep -q '"nrfRegistration":true' && break
  sleep 0.25
done
grep -aq '\[ocs-fault\] armed' "$W/ocsd.out" && pass "OCS isolated fault armed ($OCS_POINT repeat=$OCS_REPEAT)" || fail "OCS fault not armed"

IMSI=999700000021309
mo "
db.ocs_subscribers.deleteMany({imsi:'$IMSI'});
db.ocs_balances.deleteMany({imsi:'$IMSI'});
db.ocs_sessions.deleteMany({imsi:'$IMSI'});
db.ocs_reservations.deleteMany({imsi:'$IMSI'});
db.ocs_usage_records.deleteMany({imsi:'$IMSI'});
db.ocs_gy_allocations.deleteMany({imsi:'$IMSI'});
db.ocs_gy_request_outcomes.deleteMany({imsi:'$IMSI'});
db.ocs_gy_operation_archive.deleteMany({imsi:'$IMSI'});
db.ocs_tariff_plans.deleteMany({plan_id:'nchf_plan'});
db.ocs_subscribers.insertOne({imsi:'$IMSI', msisdn:'999000000000', status:'active', plan_id:'nchf_plan'});
db.ocs_balances.insertOne({imsi:'$IMSI', data_total:NumberLong('$BALANCE'), data_used:NumberLong('0'), data_reserved:NumberLong('0'), data_available:NumberLong('$BALANCE'), version:NumberInt(1)});
db.ocs_tariff_plans.insertOne({plan_id:'nchf_plan', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), rules:[{rule_id:'r1', apn:'internet', rating_group:NumberInt(1001), unit:'octets', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), charging_type:'data_volume'}]});
" >/dev/null 2>&1

( for i in $(seq 1 500); do
    ACT=$(mo "print(db.ocs_reservations.countDocuments({imsi:'$IMSI',state:'active',grant_cc_request_type:'INITIAL'}))" 2>/dev/null | tr -d '\r')
    if [ "$ACT" = "1" ]; then
      mo "db.ocs_tariff_plans.updateOne({plan_id:'nchf_plan'},{\$set:{quota_per_grant:NumberLong('0'),'rules.0.quota_per_grant':NumberLong('0')}})" >/dev/null 2>&1
      echo POLICY_ZEROED > "$W/policy.zeroed"
      break
    fi
    sleep 0.02
  done ) &
POLICY_JOB=$!
( for i in $(seq 1 400); do
    if grep -aq 'hold reservation created' "$W/ocs.log" 2>/dev/null; then
      OLD=$(date -u -d '3 hours ago' +%FT%TZ)
      mo "db.ocs_sessions.updateMany({imsi:'$IMSI'},{\$set:{started_at:'$OLD',last_update_at:'$OLD'}})" >/dev/null 2>&1
      echo BACKDATED > "$W/backdated.flag"
      break
    fi
    sleep 0.05
  done ) &
BACKDATE_JOB=$!

export NCHF_EXTERNAL_NFS=1
FIXTURE_OUT="$W/fixture.log"
export QFX_UL_COUNT="${QFX_UL_COUNT:-64}"
export QFX_UL_SIZE="${QFX_UL_SIZE:-28}"
export QFX_UL_INTERVAL_MS="${QFX_UL_INTERVAL_MS:-15}"
export QFX_HOLD_MS="${QFX_HOLD_MS:-0}"
timeout 45 "$ROOT/build/tests/vonr/quota-fixture" -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1 &
FPID=$!

for i in $(seq 1 200); do [ -f "$W/backdated.flag" ] && break; sleep 0.05; done
[ -f "$W/backdated.flag" ] && pass "OCS HOLD observed and session backdated" || fail "OCS HOLD/backdate marker missing"
CLOSED=0
for i in $(seq 1 100); do
  st=$(mo "var s=db.ocs_sessions.findOne({imsi:'$IMSI'}); print(s?s.state:'missing')" | tr -d '\r')
  [ "$st" = "closed" ] && { CLOSED=1; break; }
  sleep 0.1
done
eq "$CLOSED" "1" "OCS stale cleanup closed resource before Release"
BAL_CLEAN=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
echo "BAL_CLEAN=$BAL_CLEAN"

journal_py() {
python3 - "$W/journal/charging.journal" "$@" <<'PY'
import struct,json,sys
p=sys.argv[1]; cmd=sys.argv[2]; args=sys.argv[3:]
d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
rel=sorted([o for o in latest.values() if o.get('op_type')==3 and o.get('release_handoff_version')==1], key=lambda x:x.get('created_at',0))
if cmd=='handoff_pending':
    ok=any(o.get('release_handoff_version')==1 and o.get('state')==11 for o in rel)
    print('yes' if ok else 'no'); sys.exit(0 if ok else 1)
if cmd=='op':
    if not rel: print('missing'); sys.exit(1)
    o=rel[-1]
    keys=['op_id','ref','seq','state','used','ul_octets','dl_octets','http_status','outcome_note','release_handoff_version','release_handoff_state','release_handoff_attempts','release_handoff_max_attempts','release_handoff_http_status','release_handoff_last_status','release_handoff_cause','release_handoff_last_cause','release_handoff_body_hash','request_body']
    print(json.dumps({k:o.get(k) for k in keys},sort_keys=True)); sys.exit(0)
if cmd=='field':
    if not rel: print('missing'); sys.exit(1)
    print(str(rel[-1].get(args[0],''))); sys.exit(0)
if cmd=='recovery':
    recs=[o for o in latest.values() if o.get('op_type')==4]
    if not recs: print('missing'); sys.exit(1)
    o=sorted(recs,key=lambda x:x.get('updated_at',0))[-1]
    keys=['state','recovery_class','recovery_stage','outcome_note','used','ul_octets','dl_octets','http_status','recovery_finish']
    print(json.dumps({k:o.get(k) for k in keys},sort_keys=True)); sys.exit(0)
if cmd=='count':
    print(len([o for o in rel if o.get('release_handoff_version')==1])); sys.exit(0)
PY
}

wait_pending() {
  local i
  for i in $(seq 1 400); do
    journal_py handoff_pending >/dev/null 2>&1 && return 0
    sleep 0.05
  done
  return 1
}

MARK=0
for i in $(seq 1 300); do [ -s "$W/smf.fault.marker" ] && { MARK=1; break; }; sleep 0.05; done
eq "$MARK" "1" "SMF held Release before HTTP dispatch"
CLOSED=0
for i in $(seq 1 150); do
  st=$(mo "var s=db.ocs_sessions.findOne({imsi:'$IMSI'}); print(s?s.state:'missing')" | tr -d '\r')
  [ "$st" = "closed" ] && { CLOSED=1; break; }
  sleep 0.1
done
eq "$CLOSED" "1" "OCS stale cleanup closed resource before Release dispatch"
if [ "$CASE" = "detached" ]; then
  rm=0
  for i in $(seq 1 200); do
    grep -aq 'Removed Session: UE IMSI:.*999700000021309' "$W/smf.log" 2>/dev/null && { rm=1; break; }
    sleep 0.05
  done
  eq "$rm" "1" "SMF session removed while Release dispatch held"
else
  sleep 0.3
fi
: > "$W/smf.fault.release"
if wait_pending; then pass "durable Release handoff persisted"; else fail "durable Release handoff missing"; fi
TAIL=$(journal_py field used | tr -d '\r')
REL_UL=$(journal_py field ul_octets | tr -d '\r')
REL_DL=$(journal_py field dl_octets | tr -d '\r')
ATT0=$(journal_py field release_handoff_attempts | tr -d '\r')
REFUSED0=$(grep -ac 'cause=LATE_USAGE_OUTCOME_PERSIST_FAILED' "$W/ocs.log" 2>/dev/null || true)
kill "$FPID" 2>/dev/null || true
wait "$FPID" 2>/dev/null || true
wait "$POLICY_JOB" 2>/dev/null || true
wait "$BACKDATE_JOB" 2>/dev/null || true
echo "TAIL=$TAIL ATT0=$ATT0 REFUSED0=$REFUSED0"
eq "$(journal_py field release_handoff_version)" "1" "handoff version 1 durable"
eq "$(journal_py field release_handoff_http_status)" "503" "original 503 status preserved"
eq "$(journal_py field release_handoff_cause)" "LATE_USAGE_OUTCOME_PERSIST_FAILED" "original exact cause preserved"
eq "$(journal_py field release_handoff_body_hash | wc -c)" "65" "immutable body hash present"
if [ "$TAIL" -gt 0 ] 2>/dev/null; then pass "positive final usage tail preserved in handoff"; else fail "tail not positive: $TAIL"; fi

refused_count() {
  grep -ac 'cause=LATE_USAGE_OUTCOME_PERSIST_FAILED' "$W/ocs.log" 2>/dev/null || true
}

wait_field() {
  local f=$1 w=$2 n=$3 i v
  for i in $(seq 1 $n); do
    v=$(journal_py field "$f" 2>/dev/null | tr -d '\r')
    [ "$v" = "$w" ] && return 0
    sleep 0.1
  done
  return 1
}
wait_log() {
  local pat=$1 n=$2 i
  for i in $(seq 1 $n); do
    grep -Faq -- "$pat" "$W/smf.log" 2>/dev/null && return 0
    sleep 0.1
  done
  return 1
}
log_count() {
  grep -Fac -- "$1" "$W/smf.log" 2>/dev/null || true
}
start_smf_clean() {
  ( cd "$ROOT" && exec setsid env -u SMF_TEST_JOURNAL_FAULT_STAGE \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_OP \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_STATE \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_NOTE \
      -u SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE \
      -u SMF_TEST_JOURNAL_FAULT_TIMES \
      -u SMF_TEST_JOURNAL_FAULT_RELOAD_FAIL_TIMES \
      -u SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES \
      -u SMF_TEST_JOURNAL_FAULT_CONFIRM_SKIP \
      -u SMF_TEST_JOURNAL_FAULT_READ \
      -u SMF_TEST_JOURNAL_FAULT_READ_SKIP \
      -u SMF_TEST_JOURNAL_FAULT_READ_TIMES \
      "$SMF_BIN" -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf.log" 2>&1 ) &
  SMF_PID=$!
  LAST_PID=$SMF_PID
}
wait_final_state() {
  local want=$1 n=$2 i st
  for i in $(seq 1 $n); do
    st=$(journal_py field state 2>/dev/null | tr -d '\r')
    [ "$st" = "$want" ] && return 0
    sleep 0.1
  done
  return 1
}
recovery_text() {
  journal_py recovery 2>/dev/null || echo missing
}
wait_recovery_has() {
  local pat=$1 n=$2 i r
  for i in $(seq 1 $n); do
    r=$(recovery_text)
    echo "$r" | grep -Fq -- "$pat" && return 0
    sleep 0.1
  done
  return 1
}

case "$CASE" in
  claim-before-once|claim-before-persistent|claim-after-write|claim-after-fsync)
    eq "$ATT0" "0" "handoff starts at attempts 0 before claim fault test"
    stop_proc_config "smfd -c $W/vonr.yaml"
    stop_proc_config "ocsd -c $W/ocs.yaml"
    start_ocs_clean || fail "clean OCS restart failed"
    FTIMES=1; FSTAGE=before-write
    if [ "$CASE" = "claim-before-persistent" ]; then FTIMES=0; fi
    if [ "$CASE" = "claim-after-write" ]; then FSTAGE=after-write; fi
    if [ "$CASE" = "claim-after-fsync" ]; then FSTAGE=after-fsync; fi
    SMF_TEST_JOURNAL_FAULT_STAGE=$FSTAGE \
    SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3 \
    SMF_TEST_JOURNAL_FAULT_MATCH_STATE=11 \
    SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=2 \
    SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS=1 \
    SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_handoff_attempt \
    SMF_TEST_JOURNAL_FAULT_TIMES=$FTIMES \
      start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
    OK=$(wait_log "[smf-journal-fault] trigger" 100 && echo 1 || echo 0)
    eq "$OK" "1" "claim journal fault trigger logged"
    DEF=$(wait_log "handoff claim write deferred" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "claim write deferred logged"
    if [ "$CASE" = "claim-before-once" ]; then
      F=0
      wait_final_state 10 200 && F=1
      eq "$F" "1" "one-shot claim fault cleared and original handoff completed 410"
      eq "$(journal_py field release_handoff_attempts)" "1" "one-shot failure consumed exactly one durable attempt"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "one-shot claim fault sent exactly one HTTP after retry"
    elif [ "$CASE" = "claim-before-persistent" ]; then
      sleep 2
      eq "$(journal_py field state)" "11" "persistent claim failure leaves durable PENDING state"
      eq "$(journal_py field release_handoff_attempts)" "0" "persistent claim failure consumes no durable attempt"
      eq "$(journal_py field release_handoff_state)" "1" "handoff remains durable PENDING"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "0" "no HTTP sent while claim persistence fails"
      eq "$(log_count 'degraded=1')" "1" "persistent claim failure entered explicit degraded log" 2>/dev/null || true
      eq "$(log_count 'handoff claim write deferred')" "3" "claim deferral logs are rate limited (3 failures in 2s)"
      mo "db.ocs_tariff_plans.updateOne({plan_id:'nchf_plan'},{\$set:{quota_per_grant:NumberLong('$PLAN_QUOTA'),'rules.0.quota_per_grant':NumberLong('$PLAN_QUOTA')}})" >/dev/null 2>&1
      OCSREQ0=$(grep -ac 'multi-service request=' "$W/ocs.log" 2>/dev/null || true)
      OUT0=$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI'}))" | tr -d '\r')
      USED0=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(String(b.data_used))" | tr -d '\r')
      NCHF_EXTERNAL_NFS=1 QFX_UL_COUNT=2 QFX_UL_SIZE=28 QFX_UL_INTERVAL_MS=15 timeout 35 "$ROOT/build/tests/vonr/quota-fixture" -c "$W/vonr.yaml" > "$W/normal_task.log" 2>&1
      NRC=$?
      eq "$NRC" "0" "ordinary quota session completes while handoff claim write is blocked"
      OCSREQ1=$(grep -ac 'multi-service request=' "$W/ocs.log" 2>/dev/null || true)
      OUT1=$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI'}))" | tr -d '\r')
      USED1=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(String(b.data_used))" | tr -d '\r')
      [ "$OCSREQ1" -gt "$OCSREQ0" ] && pass "ordinary session reached OCS while handoff claim deferred" || fail "ordinary session did not reach OCS"
      [ "$OUT1" -gt "$OUT0" ] && pass "ordinary task produced new OCS outcomes while handoff blocked" || fail "ordinary task produced no new outcome"
      [ "$USED1" -gt "$USED0" ] && pass "ordinary session settled positive usage while handoff blocked" || fail "ordinary usage not settled ($USED0 -> $USED1)"
      NR=$(python3 - "$W/journal/charging.journal" <<'JPY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
arr=[o for o in latest.values() if o.get('op_type')==3 and o.get('release_handoff_version',0)!=1]
arr=sorted(arr,key=lambda x:x.get('created_at',0))
print(str(arr[-1].get('state'))+'/'+str(arr[-1].get('outcome_note')) if arr else 'missing')
JPY
)
      eq "$NR" "5/release_completed" "ordinary Release terminal persisted while handoff op still deferred"
      eq "$(journal_py field state)" "11" "handoff op still pending after ordinary task"
      eq "$(journal_py field release_handoff_attempts)" "0" "ordinary task did not consume handoff budget"
      BALN=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
      [ "$(echo "$BALN" | awk -F/ '{print $4}')" = "true" ] && pass "balance invariant holds after ordinary task" || fail "balance invariant broken: $BALN"
      stop_proc_config "smfd -c $W/vonr.yaml"
      start_smf_clean
      F=0
      wait_final_state 10 200 && F=1
      eq "$F" "1" "clean restart after claim failure completes original handoff 410"
      eq "$(journal_py field release_handoff_attempts)" "1" "restart preserves consumed budget at attempt 1"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "recovery sent one original HTTP only"
      eq "$(journal_py field outcome_note)" "release_final_usage_unresolved" "durable terminal note preserved"
    else
      eq "$(journal_py field state)" "11" "uncertain claim keeps durable HANDOFF_PENDING"
      eq "$(journal_py field release_handoff_attempts)" "1" "uncertain claim consumed durable attempt 1"
      eq "$(journal_py field release_handoff_state)" "2" "durable claim state IN_FLIGHT observed"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "0" "no HTTP sent on unconfirmed/index-failed claim"
      if [ "$CASE" = "claim-after-write" ]; then
        eq "$(log_count '[journal] append failed for op=')" "1" "after-write sync failure classified uncertain-write"
        grep -Faq "result=uncertain-write" "$W/smf.log" && pass "journal logged uncertain-write stage" || fail "uncertain-write stage log missing"
      else
        grep -Faq "result=index-failed" "$W/smf.log" && pass "journal logged index-failed stage" || fail "index-failed stage log missing"
      fi
      stop_proc_config "smfd -c $W/vonr.yaml"
      start_smf_clean
      F=0
      wait_final_state 10 300 && F=1
      eq "$F" "1" "restart from durable IN_FLIGHT reaches unresolved 410 without resetting budget"
      eq "$(journal_py field release_handoff_attempts)" "2" "restart consumes next attempt from durable state (2)"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "exactly one HTTP after durable-state recovery"
    fi
    ;;

  reschedule-append-fail)
    eq "$REFUSED0" "3" "immediate retry budget made 3 real 503 attempts"
    OK=$(wait_log "[smf-journal-fault] trigger" 200 && echo 1 || echo 0)
    eq "$OK" "1" "reschedule journal fault trigger logged"
    DEF=$(wait_log "not yet durable" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "reschedule write failure queued local retry"
    eq "$(journal_py field state)" "11" "reschedule failure keeps durable HANDOFF_PENDING"
    eq "$(journal_py field release_handoff_state)" "2" "reschedule failure keeps durable IN_FLIGHT claim"
    eq "$(journal_py field release_handoff_attempts)" "1" "reschedule failure keeps attempt 1"
    eq "$(journal_py field outcome_note)" "release_handoff_attempt" "reschedule failure does not regress durable claim snapshot"
    sleep 1.5
    eq "$(journal_py field release_handoff_attempts)" "1" "deferred reschedule does not resend HTTP"
    eq "$(refused_count)" "4" "reschedule failure made exactly one durable 503 request"
    stop_proc_config "smfd -c $W/vonr.yaml"
    start_smf_clean
    F=0
    wait_final_state 13 300 && F=1
    eq "$F" "1" "restart from durable IN_FLIGHT exhausts bounded budget"
    eq "$(journal_py field release_handoff_attempts)" "3" "bounded durable attempts finish at 3"
    eq "$(refused_count)" "6" "total attempts 3 immediate + 3 durable with no extra replay"
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_503_handoff_exhausted" && pass "exhausted recovery exposure recorded" || fail "exhausted recovery exposure missing"
    ;;

  exhausted-append-fail)
    eq "$REFUSED0" "3" "immediate retry budget made 3 real 503 attempts"
    OK=$(wait_log "[smf-journal-fault] trigger" 300 && echo 1 || echo 0)
    eq "$OK" "1" "exhausted terminal journal fault trigger logged"
    DEF=$(wait_log "not yet durable" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "exhausted write failure queued local retry"
    eq "$(journal_py field state)" "11" "exhausted append failure keeps durable pending/IN_FLIGHT"
    eq "$(journal_py field release_handoff_state)" "2" "exhausted append failure keeps durable IN_FLIGHT"
    eq "$(journal_py field release_handoff_attempts)" "3" "exhausted append failure preserves attempts 3"
    eq "$(refused_count)" "6" "exhausted terminal failure made no extra HTTP"
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_503_handoff_exhausted" && fail "recovery exposure written before durable exhausted record" || pass "no premature unresolved exposure for failed exhausted append"
    sleep 1.5
    eq "$(refused_count)" "6" "no blind retry while exhausted append is deferred"
    eq "$(journal_py field release_handoff_attempts)" "3" "attempt budget unchanged during deferred exhausted write"
    stop_proc_config "smfd -c $W/vonr.yaml"
    start_smf_clean
    F=0
    wait_final_state 13 200 && F=1
    eq "$F" "1" "restart persists durable exhausted state without sending"
    eq "$(refused_count)" "6" "restart does not add HTTP when attempts already exhausted"
    wait_recovery_has "release_503_handoff_exhausted" 100 || true
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_503_handoff_exhausted" && pass "exhausted recovery exposure recorded after durable write" || fail "exhausted recovery exposure missing after durable write"
    ;;

  terminal-410-before-write|terminal-410-after-write)
    eq "$ATT0" "0" "after-finish handoff starts at attempts 0"
    OUT_STATE=$(mo "var o=db.ocs_gy_request_outcomes.findOne({imsi:'$IMSI',cc_request_type:3}); print(o?String(o.state)+'/'+o.groups[0].used_octets+'/'+o.groups[0].outcome_note:'missing')" | tr -d '\r')
    echo "$OUT_STATE" | grep -q "^1/$TAIL/final_usage_unresolved_after_release$" && pass "OCS durable state=1 unresolved outcome exists" || fail "OCS durable outcome unexpected: $OUT_STATE"
    stop_proc_config "smfd -c $W/vonr.yaml"
    FSTAGE=before-write
    if [ "$CASE" = "terminal-410-after-write" ]; then FSTAGE=after-write; fi
    SMF_TEST_JOURNAL_FAULT_STAGE=$FSTAGE \
    SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3 \
    SMF_TEST_JOURNAL_FAULT_MATCH_STATE=10 \
    SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=3 \
    SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS=1 \
    SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_final_usage_unresolved \
    SMF_TEST_JOURNAL_FAULT_TIMES=$([ "$CASE" = "terminal-410-before-write" ] && echo 0 || echo 1) \
    SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES=$([ "$CASE" = "terminal-410-after-write" ] && echo 0 || echo "") \
      start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
    OK=$(wait_log "[smf-journal-fault] trigger" 200 && echo 1 || echo 0)
    eq "$OK" "1" "410 terminal journal fault trigger logged"
    DEF=$(wait_log "not yet durable" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "410 terminal write failure queued local retry"
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_final_usage_unresolved" && fail "recovery unresolved written before durable terminal" || pass "no premature unresolved exposure for failed 410 terminal"
    if [ "$CASE" = "terminal-410-before-write" ]; then
      eq "$(journal_py field state)" "11" "410 before-write failure keeps durable IN_FLIGHT"
      eq "$(journal_py field release_handoff_state)" "2" "410 before-write failure keeps durable IN_FLIGHT state"
      eq "$(journal_py field release_handoff_attempts)" "1" "410 before-write failure keeps consumed attempt"
      eq "$(journal_py field outcome_note)" "release_handoff_attempt" "410 before-write keeps prior durable claim snapshot"
      sleep 1
      eq "$(journal_py field state)" "11" "410 failure does not fake completed/unresolved durable state"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "exactly one 410 received during failure"
      stop_proc_config "smfd -c $W/vonr.yaml"
      start_smf_clean
      F=0
      wait_final_state 10 300 && F=1
      eq "$F" "1" "restart from durable IN_FLIGHT reaches terminal unresolved 410"
      eq "$(journal_py field release_handoff_attempts)" "2" "same-identity replay consumes next bounded attempt"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "2" "same-identity replay sent at most one additional 410 request"
    else
      # The complete unconfirmed record is readable on disk after the simulated
      # fsync failure; the process still must not finalize before confirmation.
      eq "$(grep -ac 'not yet durable' "$W/smf.log" 2>/dev/null || true)" "1" "after-write 410 append was deferred"
      grep -Faq "result=uncertain-write" "$W/smf.log" && pass "410 terminal after-write classified uncertain-write" || fail "410 after-write uncertain-write log missing"
      OUT2=$(mo "var o=db.ocs_gy_request_outcomes.findOne({imsi:'$IMSI',cc_request_type:3}); print(o?String(o.state)+'/'+o.groups[0].used_octets+'/'+o.groups[0].outcome_note:'missing')" | tr -d '\r')
      echo "$OUT2" | grep -q "^1/$TAIL/final_usage_unresolved_after_release$" && pass "failed 410 terminal append did not alter OCS outcome" || fail "OCS outcome changed during failed 410 terminal append"
      stop_proc_config "smfd -c $W/vonr.yaml"
      start_smf_clean
      F=0
      wait_final_state 10 200 && F=1
      eq "$F" "1" "restart reads actual durable terminal bytes and resumes local exposure"
      eq "$(journal_py field release_handoff_attempts)" "1" "resumed durable 410 terminal does not consume another attempt"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "durable 410 terminal recovery sends no new HTTP"
    fi
    wait_recovery_has "release_final_usage_unresolved" 100 || true
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_final_usage_unresolved" && pass "terminal unresolved recovery exposure present" || fail "terminal unresolved recovery exposure missing"
    echo "$R" | grep -Fq "$TAIL" && pass "recovery exposure preserves exact tail" || fail "recovery exposure tail mismatch: $R"
    eq "$(journal_py field release_handoff_state)" "3" "final handoff state stopped unresolved"
    eq "$(journal_py field release_handoff_last_status)" "410" "final durable status 410"
    eq "$(journal_py field release_handoff_last_cause)" "FINAL_USAGE_UNRESOLVED_AFTER_RELEASE" "final durable cause recorded"
    OUT=$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI',cc_request_type:3}))" | tr -d '\r')
    eq "$OUT" "1" "OCS still has exactly one unresolved release outcome"
    BAL_FINAL=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
    eq "$BAL_FINAL" "$BAL_CLEAN" "late 410 never debits or changes balance"
    eq "$(mo "print(db.ocs_reservations.countDocuments({imsi:'$IMSI',state:'active'}))" | tr -d '\r')" "0" "no active reservation recreated"
    ;;

  review-append-fail)
    stop_proc_config "smfd -c $W/vonr.yaml"
    python3 - "$W/journal/charging.journal" <<'JPY'
import struct, json, zlib, time, sys
p = sys.argv[1]
d = open(p, 'rb').read(); off = 0; latest = {}; maxseq = 0
while off + 32 <= len(d):
    if d[off:off+4] != b'SMFJ': break
    ln = struct.unpack('>I', d[off+8:off+12])[0]
    if off + 32 + ln > len(d): break
    maxseq = max(maxseq, struct.unpack('>Q', d[off+16:off+24])[0])
    o = json.loads(d[off+32:off+32+ln]); off += 32 + ln; latest[o['op_id']] = o
rel = [o for o in latest.values() if o.get('op_type') == 3 and o.get('release_handoff_version') == 1]
assert rel, 'no handoff release'
o = sorted(rel, key=lambda x: x.get('created_at', 0))[-1]
o['release_handoff_body_hash'] = '0' * 64
js = json.dumps(o, separators=(',', ':')).encode()
h = b'SMFJ' + bytes([2, 1, 0, 0]) + struct.pack('>I', len(js)) + struct.pack('>I', zlib.crc32(js) & 0xffffffff) + struct.pack('>Q', maxseq + 1) + struct.pack('>Q', int(time.time()))
with open(p, 'ab') as f:
    f.write(h + js); f.flush()
    import os; os.fsync(f.fileno())
print('mutated body hash')
JPY
    SMF_TEST_JOURNAL_FAULT_STAGE=before-write \
    SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3 \
    SMF_TEST_JOURNAL_FAULT_MATCH_STATE=12 \
    SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=6 \
    SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS=0 \
    SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_handoff_body_mismatch \
    SMF_TEST_JOURNAL_FAULT_TIMES=0 \
      start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
    OK=$(wait_log "[smf-journal-fault] trigger" 200 && echo 1 || echo 0)
    eq "$OK" "1" "review journal fault trigger logged"
    DEF=$(wait_log "not yet durable" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "review write failure queued local retry"
    eq "$(journal_py field state)" "11" "review append failure keeps durable handoff pending state"
    eq "$(journal_py field release_handoff_state)" "1" "review append failure does not jump durable state"
    eq "$(journal_py field release_handoff_attempts)" "0" "review append failure consumes no redelivery attempt"
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_handoff_body_mismatch" && fail "review recovery exposure written before durable review" || pass "no premature review recovery exposure"
    sleep 1
    eq "$(refused_count)" "3" "review append failure sent no new HTTP"
    stop_proc_config "smfd -c $W/vonr.yaml"
    start_smf_clean
    F=0
    wait_final_state 12 200 && F=1
    eq "$F" "1" "clean restart persists review isolation"
    eq "$(journal_py field release_handoff_state)" "6" "review handoff state recorded"
    eq "$(journal_py field release_handoff_attempts)" "0" "review isolation sent no redelivery attempt"
    eq "$(journal_py field outcome_note)" "release_handoff_body_mismatch" "review note names immutable body mismatch"
    wait_recovery_has "release_handoff_body_mismatch" 100 || true
    R=$(recovery_text)
    echo "$R" | grep -Fq "release_handoff_body_mismatch" && pass "review recovery exposure recorded after durable review" || fail "review recovery exposure missing"
    echo "$R" | grep -Fq "$TAIL" && pass "review recovery preserves exact tail" || fail "review recovery tail mismatch"
    eq "$(refused_count)" "3" "review restart sent no new HTTP"
    ;;

  claim-reload-fail)
    eq "$ATT0" "0" "handoff starts at attempts 0 before reload fault test"
    stop_proc_config "smfd -c $W/vonr.yaml"
    stop_proc_config "ocsd -c $W/ocs.yaml"
    start_ocs_clean || fail "clean OCS restart failed"
    SMF_TEST_JOURNAL_FAULT_STAGE=after-fsync \
    SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3 \
    SMF_TEST_JOURNAL_FAULT_MATCH_STATE=11 \
    SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=2 \
    SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS=1 \
    SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_handoff_attempt \
    SMF_TEST_JOURNAL_FAULT_TIMES=1 \
    SMF_TEST_JOURNAL_FAULT_RELOAD_FAIL_TIMES=1 \
      start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
    OK=$(wait_log "[smf-journal-fault] trigger" 100 && echo 1 || echo 0)
    eq "$OK" "1" "claim index-failed journal fault trigger logged"
    RF=$(wait_log "[smf-journal-fault] reload failure injected" 100 && echo 1 || echo 0)
    eq "$RF" "1" "temporary reload failure injected after durable claim"
    DEF=$(wait_log "handoff claim write deferred" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "claim deferred after failed reload verification"
    eq "$(journal_py field state)" "11" "durable claim remains HANDOFF_PENDING"
    eq "$(journal_py field release_handoff_state)" "2" "durable claim remains IN_FLIGHT"
    eq "$(journal_py field release_handoff_attempts)" "1" "durable claim consumed attempt 1"
    eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "0" "no HTTP sent from failed claim path"
    sleep 1
    eq "$(journal_py field release_handoff_attempts)" "1" "no early retry before claim deadline"
    eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "0" "no HTTP before durable claim deadline"
    F=0
    wait_final_state 10 300 && F=1
    eq "$F" "1" "recovery without restart reaches terminal unresolved 410"
    eq "$(journal_py field release_handoff_attempts)" "2" "fresh decision consumes exact next attempt 2"
    eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "exactly one HTTP after fresh claim"
    ATTSEQ=$(python3 - "$W/journal/charging.journal" <<'JPY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; vals=[]; opid=None
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln
    if o.get('op_type')==3 and o.get('release_handoff_version')==1 and opid is None:
        opid=o.get('op_id')
    if opid and o.get('op_id')==opid and 'release_handoff_attempts' in o:
        vals.append(o.get('release_handoff_attempts'))
print(','.join(str(x) for x in vals))
JPY
)
    echo "ATTEMPT_SEQUENCE=$ATTSEQ"
    echo "$ATTSEQ" | grep -q '0' && pass "attempt sequence retains initial 0" || fail "initial attempt missing: $ATTSEQ"
    echo "$ATTSEQ" | grep -q '1' && pass "attempt sequence shows durable claim 1" || fail "durable claim attempt missing: $ATTSEQ"
    echo "$ATTSEQ" | grep -q '2' && pass "attempt sequence shows fresh claim 2" || fail "fresh claim attempt missing: $ATTSEQ"
    echo "$ATTSEQ" | grep -q '3' && fail "attempt sequence skipped/repeated to 3: $ATTSEQ" || pass "attempt sequence did not reset or overshoot"
    ;;

  terminal-410-exposure-fail|terminal-410-exposure-restart)
    eq "$ATT0" "0" "after-finish handoff starts at attempts 0 for exposure test"
    OUT_STATE=$(mo "var o=db.ocs_gy_request_outcomes.findOne({imsi:'$IMSI',cc_request_type:3}); print(o?String(o.state)+'/'+o.groups[0].used_octets+'/'+o.groups[0].outcome_note:'missing')" | tr -d '\r')
    echo "$OUT_STATE" | grep -q "^1/$TAIL/final_usage_unresolved_after_release$" && pass "OCS durable state=1 unresolved outcome exists" || fail "OCS durable outcome unexpected: $OUT_STATE"
    stop_proc_config "smfd -c $W/vonr.yaml"
    if [ "$CASE" = "terminal-410-exposure-fail" ]; then
      SMF_TEST_JOURNAL_FAULT_STAGE=before-write \
      SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=4 \
      SMF_TEST_JOURNAL_FAULT_MATCH_STATE=10 \
      SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_final_usage_unresolved \
      SMF_TEST_JOURNAL_FAULT_TIMES=1 \
        start_bin smf "$SMF_BIN"
    else
      SMF_TEST_JOURNAL_FAULT_STAGE=before-write \
      SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=4 \
      SMF_TEST_JOURNAL_FAULT_MATCH_STATE=10 \
      SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_final_usage_unresolved \
      SMF_TEST_JOURNAL_FAULT_TIMES=1000 \
        start_bin smf "$SMF_BIN"
    fi
    SMF_PID=$LAST_PID
    OK=$(wait_log "exposure append failed" 200 && echo 1 || echo 0)
    eq "$OK" "1" "recovery exposure append failure observed"
    DEF=$(wait_log "Release unresolved exposure write pending" 100 && echo 1 || echo 0)
    eq "$DEF" "1" "failed exposure queued local retry"
    eq "$(journal_py field state)" "10" "Release terminal UNRESOLVED remains durable"
    eq "$(journal_py field release_handoff_state)" "3" "release handoff stopped unresolved"
    eq "$(journal_py field release_handoff_attempts)" "1" "exposure failure does not consume another attempt"
    eq "$(journal_py field release_handoff_last_status)" "410" "terminal status remains 410"
    eq "$(journal_py field used)" "$TAIL" "Release terminal preserves exact tail"
    eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "only one CHF 410 request during exposure failure"
    if [ "$CASE" = "terminal-410-exposure-fail" ]; then
      F=0
      wait_recovery_has "release_final_usage_unresolved" 100 || true
      RJ=$(python3 - "$W/journal/charging.journal" <<'JPY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
recs=[o for o in latest.values() if o.get('op_type')==4]
if not recs: print('missing'); raise SystemExit
r=sorted(recs,key=lambda x:x.get('updated_at',0))[-1]
keys=['state','recovery_stage','recovery_class','used','ul_octets','dl_octets','http_status','outcome_note','recovery_financial_settled','pfcp_pending']
print(json.dumps({k:r.get(k) for k in keys},sort_keys=True))
JPY
)
      echo "RECOVERY_PERSISTED=$RJ"
      echo "$RJ" | grep -Fq '"state": 10' && echo "$RJ" | grep -Fq '"recovery_stage": 11' && echo "$RJ" | grep -Fq '"recovery_class": 11' && pass "repaired exposure state/stage/class unresolved" || fail "repaired exposure state mismatch: $RJ"
      echo "$RJ" | grep -Fq '"used": "'"$TAIL"'"' && echo "$RJ" | grep -Fq '"ul_octets": "'"$REL_UL"'"' && echo "$RJ" | grep -Fq '"dl_octets": "'"$REL_DL"'"' && pass "repaired exposure preserves used/UL/DL" || fail "repaired exposure usage mismatch: $RJ"
      echo "$RJ" | grep -Fq '"http_status": 410' && echo "$RJ" | grep -Fq '"outcome_note": "release_final_usage_unresolved"' && pass "repaired exposure status/note exact" || fail "repaired exposure status/note mismatch: $RJ"
      echo "$RJ" | grep -Fq '"recovery_financial_settled": false' && echo "$RJ" | grep -Fq '"pfcp_pending": 0' && pass "repaired exposure remains unsettled" || fail "repaired exposure settled flag wrong: $RJ"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "exposure repair sends no new CHF request"
    else
      # Persistent exposure write failure: verify absent durable exposure and recovery after clean restart.
      R=$(recovery_text)
      echo "$R" | grep -Fq "release_final_usage_unresolved" && fail "exposure unexpectedly durable before restart" || pass "exposure remains absent under persistent write failure"
      sleep 0.8
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "persistent exposure failure makes no new CHF request"
      stop_proc_config "smfd -c $W/vonr.yaml"
      start_smf_clean
      F=0
      wait_recovery_has "release_final_usage_unresolved" 200 && F=1
      eq "$F" "1" "restart repairs unresolved exposure without CHF"
      RJ=$(python3 - "$W/journal/charging.journal" <<'JPY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
recs=[o for o in latest.values() if o.get('op_type')==4]
if not recs: print('missing'); raise SystemExit
r=sorted(recs,key=lambda x:x.get('updated_at',0))[-1]
keys=['state','recovery_stage','recovery_class','used','ul_octets','dl_octets','http_status','outcome_note','recovery_financial_settled','pfcp_pending']
print(json.dumps({k:r.get(k) for k in keys},sort_keys=True))
JPY
)
      echo "RECOVERY_RESTART=$RJ"
      echo "$RJ" | grep -Fq '"state": 10' && echo "$RJ" | grep -Fq '"recovery_stage": 11' && echo "$RJ" | grep -Fq '"recovery_class": 11' && pass "restart-repaired exposure state/stage/class unresolved" || fail "restart-repaired exposure state mismatch: $RJ"
      echo "$RJ" | grep -Fq '"used": "'"$TAIL"'"' && echo "$RJ" | grep -Fq '"ul_octets": "'"$REL_UL"'"' && echo "$RJ" | grep -Fq '"dl_octets": "'"$REL_DL"'"' && pass "restart-repaired exposure preserves used/UL/DL" || fail "restart-repaired exposure usage mismatch: $RJ"
      echo "$RJ" | grep -Fq '"http_status": 410' && echo "$RJ" | grep -Fq '"outcome_note": "release_final_usage_unresolved"' && pass "restart-repaired exposure status/note exact" || fail "restart-repaired exposure status/note mismatch: $RJ"
      echo "$RJ" | grep -Fq '"recovery_financial_settled": false' && echo "$RJ" | grep -Fq '"pfcp_pending": 0' && pass "restart-repaired exposure remains unsettled" || fail "restart-repaired exposure settled flag wrong: $RJ"
      eq "$(grep -ac 'cause=FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" 2>/dev/null || true)" "1" "restart exposure repair sends no new CHF request"
    fi
    OUT=$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI',cc_request_type:3}))" | tr -d '\r')
    eq "$OUT" "1" "OCS still has exactly one unresolved outcome"
    BAL_FINAL=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
    eq "$BAL_FINAL" "$BAL_CLEAN" "exposure repair leaves balance unchanged"
    eq "$(mo "print(db.ocs_reservations.countDocuments({imsi:'$IMSI',state:'active'}))" | tr -d '\r')" "0" "exposure repair creates no active reservation"
    ;;

  *) echo "unknown CASE $CASE"; exit 2 ;;
esac

echo "journal-gate-$CASE: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ] || exit 1
exit 0
