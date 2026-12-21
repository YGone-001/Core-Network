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

start_nf nrf
sleep 1
start_nf scp
sleep 1
start_bin upf "$UPF_BIN"
rm -f "$W/smf.fault.marker" "$W/smf.fault.release"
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
if [ "$CASE" = "after-finish" ]; then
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
rel=sorted([o for o in latest.values() if o.get('op_type')==3], key=lambda x:x.get('created_at',0))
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

case "$CASE" in
  restart-unresolved)
    eq "$ATT0" "0" "handoff starts with attempts 0 after immediate budget"
    eq "$REFUSED0" "3" "immediate retry budget made 3 real 503 attempts"
    stop_proc_config "smfd -c $W/vonr.yaml"
    start_bin smf "$SMF_BIN"; SMF_PID=$LAST_PID
    sleep 0.5
    ATT1=0
    for i in $(seq 1 100); do
      A=$(journal_py field release_handoff_attempts | tr -d '\r')
      [ "$A" = "1" ] && { ATT1=1; break; }
      sleep 0.1
    done
    eq "$ATT1" "1" "post-restart durable attempt 1 persisted (counter not reset)"
    eq "$(journal_py field state)" "11" "handoff still pending after first durable 503"
    eq "$(journal_py field release_handoff_last_status)" "503" "durable attempt still exact 503"
    # Stop the failing OCS and start it clean on the same disposable DB.
    stop_proc_config "ocsd -c $W/ocs.yaml"
    start_ocs_clean || fail "clean OCS restart failed"
    FINAL=0
    for i in $(seq 1 200); do
      st=$(journal_py field state 2>/dev/null | tr -d '\r')
      [ "$st" = "10" ] && { FINAL=1; break; }
      sleep 0.1
    done
    eq "$FINAL" "1" "clean OCS returned durable 410 and SMF stopped handoff"
    ;;
  after-finish)
    eq "$(journal_py field release_handoff_attempts)" "0" "after-finish handoff attempts start at 0"
    OUT_STATE=$(mo "var o=db.ocs_gy_request_outcomes.findOne({imsi:'$IMSI',cc_request_type:3}); print(o?String(o.state)+'/'+o.groups[0].used_octets+'/'+o.groups[0].outcome_note+'/'+o.cca_result:'missing')" | tr -d '\r')
    eq "$OUT_STATE" "1/$TAIL/final_usage_unresolved_after_release/5012" "503 after-finish left durable state=1 outcome"
    stop_proc_config "smfd -c $W/vonr.yaml"
    start_bin smf "$SMF_BIN"; SMF_PID=$LAST_PID
    FINAL=0
    for i in $(seq 1 200); do
      st=$(journal_py field state 2>/dev/null | tr -d '\r')
      [ "$st" = "10" ] && { FINAL=1; break; }
      sleep 0.1
    done
    eq "$FINAL" "1" "restarted SMF replayed same identity and received durable 410"
    ;;
  exhausted)
    FINAL=0
    for i in $(seq 1 300); do
      st=$(journal_py field state 2>/dev/null | tr -d '\r')
      [ "$st" = "13" ] && { FINAL=1; break; }
      sleep 0.1
    done
    eq "$FINAL" "1" "persistent 503 exhausted durable handoff budget"
    eq "$(journal_py field release_handoff_attempts)" "3" "exactly 3 durable attempts performed"
    eq "$(journal_py field release_handoff_max_attempts)" "3" "durable attempt cap recorded"
    eq "$(refused_count)" "6" "total attempts = 3 immediate + 3 durable"
    sleep 2
    eq "$(refused_count)" "6" "no blind retry after budget exhausted"
    stop_proc_config "smfd -c $W/vonr.yaml"
    start_bin smf "$SMF_BIN"; SMF_PID=$LAST_PID
    sleep 2
    eq "$(refused_count)" "6" "restart does not reset or resume exhausted handoff"
    eq "$(journal_py field state)" "13" "exhausted state survives restart"
    ;;
  detached)
    grep -aq 'detached Release handoff pending' "$W/smf.log" && pass "detached callback preserved handoff state" || fail "detached handoff log missing"
    eq "$(journal_py field release_handoff_attempts)" "0" "detached handoff waits before first durable attempt"
    stop_proc_config "smfd -c $W/vonr.yaml"
    stop_proc_config "ocsd -c $W/ocs.yaml"
    start_ocs_clean || fail "clean OCS restart failed"
    start_bin smf "$SMF_BIN"; SMF_PID=$LAST_PID
    FINAL=0
    for i in $(seq 1 200); do
      st=$(journal_py field state 2>/dev/null | tr -d '\r')
      [ "$st" = "10" ] && { FINAL=1; break; }
      sleep 0.1
    done
    eq "$FINAL" "1" "detached handoff completed across restart with durable 410"
    eq "$(journal_py field release_handoff_attempts)" "1" "detached handoff used single-flight one durable attempt"
    ;;
  review-body)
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
    start_bin smf "$SMF_BIN"; SMF_PID=$LAST_PID
    FINAL=0
    for i in $(seq 1 200); do
      st=$(journal_py field state 2>/dev/null | tr -d '\r')
      [ "$st" = "12" ] && { FINAL=1; break; }
      sleep 0.1
    done
    eq "$FINAL" "1" "mismatched immutable body isolated for review"
    eq "$(journal_py field release_handoff_state)" "6" "review handoff state recorded"
    eq "$(journal_py field release_handoff_attempts)" "0" "review isolation sent no redelivery attempt"
    eq "$(journal_py field outcome_note)" "release_handoff_body_mismatch" "review note names immutable body mismatch"
    RSTATE=$(journal_py recovery | python3 -c "import sys,json; d=json.load(sys.stdin); print(str(d.get('state'))+'/'+str(d.get('recovery_class'))+'/'+str(d.get('used'))+'/'+d.get('outcome_note'))" 2>/dev/null)
    eq "$RSTATE" "10/11/$TAIL/release_handoff_body_mismatch" "review keeps unresolved exposure with exact tail"
    sleep 1
    eq "$(grep -ac 'cause=LATE_USAGE_OUTCOME_PERSIST_FAILED' "$W/ocs.log" 2>/dev/null || true)" "$REFUSED0" "review isolation sent no HTTP request to CHF"
    ;;
  *) echo "unknown CASE $CASE"; exit 2 ;;
esac

# Common final disposition checks for cases that should stop unresolved.
if [ "$CASE" != "exhausted" ] && [ "$CASE" != "review-body" ]; then
  eq "$(journal_py field release_handoff_state)" "3" "handoff stopped at durable unresolved"
  eq "$(journal_py field outcome_note)" "release_final_usage_unresolved" "final release outcome note"
  eq "$(journal_py field release_handoff_last_status)" "410" "final status 410 recorded"
  eq "$(journal_py field release_handoff_last_cause)" "FINAL_USAGE_UNRESOLVED_AFTER_RELEASE" "final cause recorded"
  RSTATE=$(journal_py recovery | python3 -c "import sys,json; d=json.load(sys.stdin); print(str(d.get('state'))+'/'+str(d.get('recovery_class'))+'/'+str(d.get('used'))+'/'+d.get('outcome_note'))" 2>/dev/null)
  eq "$RSTATE" "10/11/$TAIL/release_final_usage_unresolved" "recovery UNRESOLVED preserves exact tail and class"
  OUT=$(mo "var o=db.ocs_gy_request_outcomes.findOne({imsi:'$IMSI',cc_request_type:3}); var n=db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI',cc_request_type:3}); print(n+'/'+(o?String(o.state)+'/'+o.groups[0].used_octets+'/'+o.groups[0].outcome_note+'/'+o.cca_result:'missing'))" | tr -d '\r')
  eq "$OUT" "1/1/$TAIL/final_usage_unresolved_after_release/5012" "OCS has exactly one durable unresolved outcome with exact tail"
elif [ "$CASE" = "exhausted" ]; then
  eq "$(journal_py field release_handoff_state)" "4" "handoff state exhausted recorded"
  eq "$(journal_py field outcome_note)" "release_503_handoff_exhausted" "exhausted audit note"
  RSTATE=$(journal_py recovery | python3 -c "import sys,json; d=json.load(sys.stdin); print(str(d.get('state'))+'/'+str(d.get('recovery_class'))+'/'+str(d.get('used'))+'/'+d.get('outcome_note'))" 2>/dev/null)
  eq "$RSTATE" "10/11/$TAIL/release_503_handoff_exhausted" "exhausted recovery exposure preserves exact tail"
  eq "$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI',cc_request_type:3}))" | tr -d '\r')" "0" "persistent 503 left no fabricated OCS outcome"
else
  eq "$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'$IMSI',cc_request_type:3}))" | tr -d '\r')" "0" "review isolation left no fabricated OCS outcome"
fi

BAL_FINAL=$(mo "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
eq "$BAL_FINAL" "$BAL_CLEAN" "late tail never debits or changes balance after cleanup"
eq "$(mo "print(db.ocs_reservations.countDocuments({imsi:'$IMSI',state:'active'}))" | tr -d '\r')" "0" "no active reservation recreated"
echo "handoff-$CASE: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ] || exit 1
exit 0
