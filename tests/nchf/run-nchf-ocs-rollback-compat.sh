#!/bin/bash
# run-nchf-ocs-rollback-compat.sh — isolated old/new OCS binary read/write probes.
#
# Cases:
#   old-new    old production OCS writes active/settled/sibling state; candidate continues
#   new-old    candidate writes active/settled/sibling/archive state; old continues
#   old-crash  old OCS crashes at after-archive (token present); candidate recovers
#   new-crash  candidate crashes at after-archive (token present); old rollback probe
set -u

CASE=${CASE:-old-new}
if [ "${ORC_INNER:-0}" != "1" ]; then
    exec env ORC_INNER=1 unshare -n bash "$0" "$@"
fi

ROOT=${TC_CORE_ROOT:-/usr/local/src/xcloud-5gs}
OCS_ROOT=${TC_OCS_ROOT:-/usr/local/src/xcloud-gnc-ocs}
W=${TC_WORKDIR:-/tmp/ocs-isolated-nchf-ocscompat-${CASE}-$$}
MDB_PORT=${TC_MDB_PORT:-27219}
OCS_URI="mongodb://127.0.0.1:$MDB_PORT/ocs_nchf_e2e"
IMSI=999700000021309
BALANCE=100000
PLAN_QUOTA=1000
CAND_BIN=${TC_OCS_CAND_BIN:-$OCS_ROOT/install-isolated/bin/ocsd}
OLD_SRC=${TC_OCS_OLD_BIN:-$OCS_ROOT/install/bin/ocsd}
OLD_ORIG_SHA=$(sha256sum "$OLD_SRC" | awk '{print $1}')
CAND_SHA=$(sha256sum "$CAND_BIN" | awk '{print $1}')
PASS=0
FAIL=0

pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){
    echo "FAIL  $1"
    FAIL=$((FAIL + 1))
    if [ -n "${GITHUB_ACTIONS:-}" ]; then
        printf '::error title=ocs-rollback-compat::%s\n' "$(printf '%s' "$1" | tr '\n' ' ')"
    fi
}
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }

rm -rf "$W"
mkdir -p "$W/mongo" "$W/install-isolated/bin"
cp "$OLD_SRC" "$W/install-isolated/bin/ocsd"
chmod +x "$W/install-isolated/bin/ocsd"
OLD_BIN="$W/install-isolated/bin/ocsd"

cleanup(){
    local p
    for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do
        kill -TERM "$p" 2>/dev/null
    done
    sleep 0.2
    for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do
        kill -KILL "$p" 2>/dev/null
    done
    mongod --dbpath "$W/mongo" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT

ip link set lo up
ip -6 addr add ::1/128 dev lo 2>/dev/null || true
mongod --dbpath "$W/mongo" --bind_ip 127.0.0.1 --port "$MDB_PORT" \
    --nounixsocket --logpath "$W/mongo.log" --fork >/dev/null 2>&1 || {
    echo "mongo_fail"; exit 1;
}

openssl req -x509 -newkey rsa:2048 -nodes -keyout "$W/ocs.key" -out "$W/ocs.crt" \
    -days 1 -subj "/CN=ocs-e2e.localdomain" >/dev/null 2>&1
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
LoadExtension = "$OCS_ROOT/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_rfc5777.fdx";
LoadExtension = "$OCS_ROOT/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_mip6i.fdx";
LoadExtension = "$OCS_ROOT/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_nasreq.fdx";
LoadExtension = "$OCS_ROOT/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_nas_mipv6.fdx";
LoadExtension = "$OCS_ROOT/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_dcca.fdx";
LoadExtension = "$OCS_ROOT/install-isolated/lib/x86_64-linux-gnu/freeDiameter/dict_dcca_3gpp.fdx";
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

mongosh "$OCS_URI" --quiet --eval "
db.ocs_subscribers.deleteMany({imsi:'$IMSI'});
db.ocs_balances.deleteMany({imsi:'$IMSI'});
db.ocs_sessions.deleteMany({imsi:'$IMSI'});
db.ocs_reservations.deleteMany({imsi:'$IMSI'});
db.ocs_usage_records.deleteMany({imsi:'$IMSI'});
db.ocs_gy_allocations.deleteMany({imsi:'$IMSI'});
db.ocs_gy_request_outcomes.deleteMany({imsi:'$IMSI'});
db.ocs_gy_operation_archive.deleteMany({imsi:'$IMSI'});
db.ocs_charging_operations.deleteMany({imsi:'$IMSI'});
db.ocs_tariff_plans.deleteMany({plan_id:'compat_plan'});
db.ocs_subscribers.insertOne({imsi:'$IMSI', msisdn:'999000000000', status:'active', plan_id:'compat_plan'});
db.ocs_balances.insertOne({imsi:'$IMSI', data_total:NumberLong('$BALANCE'), data_used:NumberLong('0'), data_reserved:NumberLong('0'), data_available:NumberLong('$BALANCE'), version:NumberInt(1)});
db.ocs_tariff_plans.insertOne({plan_id:'compat_plan', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), rules:[{rule_id:'r1', apn:'internet', rating_group:NumberInt(1001), unit:'octets', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), charging_type:'data_volume'}]});
" >/dev/null 2>&1

start_ocs(){ # binary tag [env...]
    local bin="$1" tag="$2"; shift 2
    local log="$W/ocsd-$tag.out" i j
    ( cd "$(dirname "$bin")" && exec setsid env "$@" "$bin" -c "$W/ocs.yaml" </dev/null >>"$log" 2>&1 ) &
    OCS_PID=$!
    for i in $(seq 1 300); do
        if curl -sf -m 1 http://127.0.0.1:9091/chf-info >/dev/null 2>&1 && \
           curl -s --http2-prior-knowledge -m 1 -o /dev/null http://127.0.0.1:7777/ 2>/dev/null; then
            return 0
        fi
        kill -0 "$OCS_PID" 2>/dev/null || return 1
        sleep 0.005
    done
    return 1
}
stop_ocs(){
    local p
    for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -TERM "$p" 2>/dev/null; done
    sleep 0.15
    for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
    for i in $(seq 1 200); do
        [ -z "$(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null)" ] && return 0
        sleep 0.005
    done
    return 1
}
wait_ocs_gone(){
    local i
    for i in $(seq 1 300); do
        [ -z "$(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null)" ] && return 0
        sleep 0.01
    done
    return 1
}
wait_file(){ local f="$1" pat="$2" n="${3:-600}" i; for i in $(seq 1 "$n"); do [ -s "$f" ] && grep -aq "$pat" "$f" && return 0; sleep 0.01; done; return 1; }

body(){ # out seq used requested ts chg psi
    python3 - "$1" "$IMSI" "$2" "$3" "$4" "$5" "$6" "$7" <<'PY'
import json,sys
out,imsi,seq,used,req,ts,chg,psi=sys.argv[1:9]
unit={"ratingGroup":1001,"requestedUnit":{"totalVolume":int(req)},
      "usedUnitContainer":[{"totalVolume":int(used),"localSequenceNumber":1}]}
doc={"invocationTimeStamp":ts,"invocationSequenceNumber":int(seq),
     "subscriberIdentifier":"imsi-"+imsi,
     "nfConsumerIdentification":{"nFName":"11111111-2222-4333-8444-555555555555","nodeFunctionality":"SMF"},
     "multipleUnitUsage":[unit],
     "pDUSessionChargingInformation":{"chargingId":int(chg),
        "pduSessionInformation":{"pduSessionID":int(psi),"dnnId":"internet"}}}
json.dump(doc,open(out,"w"))
PY
}
post(){ # path body
    HTTP_CODE=$(curl -sS --http2-prior-knowledge -m 10 -o "$W/http.out" -D "$W/http.hdr" -w '%{http_code}' -H 'Content-Type: application/json' -X POST --data-binary @"$2" "http://127.0.0.1:7777$1" 2>/dev/null || true)
}
cause(){ python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d.get("cause",""))' "$W/http.out" 2>/dev/null; }
loc_ref(){ awk 'tolower($1)=="location:" {print $2}' "$W/http.hdr" | tr -d '\r' | awk -F/ '{print $NF}'; }

snap(){ # tag
    mongosh "$OCS_URI" --quiet --eval '
    var imsi="'"$IMSI"'";
    var b=db.ocs_balances.findOne({imsi:imsi});
    var ss=db.ocs_sessions.find({imsi:imsi}).toArray();
    var rs=db.ocs_reservations.find({imsi:imsi}).toArray();
    var os=db.ocs_gy_request_outcomes.find({imsi:imsi}).toArray();
    var us=db.ocs_usage_records.find({imsi:imsi}).toArray();
    var ars=db.ocs_gy_operation_archive.find({imsi:imsi}).toArray();
    var als=db.ocs_gy_allocations.find({imsi:imsi}).toArray();
    var sum=0; us.forEach(function(x){sum+=Number(x.total_octets||0);});
    print(JSON.stringify({
      bal:{used:String(b.data_used),reserved:String(b.data_reserved),available:String(b.data_available),total:String(b.data_total)},
      sessions:ss.map(function(x){return {session_id:x.session_id,state:x.state,admission_count:Number(x.admission_count||0),admissions:Object.keys(x.admissions||{})};}),
      reservations:rs.map(function(x){return {_id:String(x._id),session_id:x.session_id,state:x.state,grant:x.grant_cc_request_type,num:Number(x.grant_cc_request_number),reserved:String(x.reserved_octets),used:String(x.used_octets),released:String(x.released_octets||0),settle_state:x.settle_state||"",protocol:Number(x.settle_protocol||0)};}),
      outcomes:os.map(function(x){return {id:x._id,session_id:x.session_id,type:Number(x.cc_request_type),num:Number(x.cc_request_number),state:Number(x.state),cca:Number(x.cca_result),fp:x.fingerprint||"",groups:(x.groups||[]).length};}),
      usage_count:us.length,usage_sum:String(sum),
      usage:us.map(function(x){return {session_id:x.session_id,type:x.cc_request_type,num:Number(x.cc_request_number),used:String(x.total_octets||0)};}),
      archive:ars.map(function(x){return {id:x._id,kind:x.kind,state:x.terminal_state,used:String(x.used_octets||0),service_key:x.service_key||""};}),
      allocations:als.map(function(x){return {state:x.state};})
    }));
    ' > "$W/snap-$1.json" 2>/dev/null
}
cat > "$W/check.py" <<'PY'
import json,sys
case, before_path, after_path, crash_path, extra = sys.argv[1:6]
PASS=0; FAIL=0
def pass_(m):
    global PASS; PASS+=1; print('PASS  '+m)
def fail(m):
    global FAIL; FAIL+=1; print('FAIL  '+m)
def eq(a,b,m):
    if a==b: pass_(m)
    else: fail(m+' (expected %s, got %s)' % (b,a))
def load(p):
    return json.load(open(p)) if p not in ('','-') else {}
def sess(d,sid):
    return next((x for x in d.get('sessions',[]) if x['session_id']==sid), None)
def resv(d,sid,state=None):
    return [x for x in d.get('reservations',[]) if x['session_id']==sid and (state is None or x['state']==state)]
def out(d,sid,typ,num):
    return next((x for x in d.get('outcomes',[]) if x['session_id']==sid and x['type']==typ and x['num']==num), None)
def arch_ids(d):
    return sorted(x['id'] for x in d.get('archive',[]))
b=load(before_path); a=load(after_path); c=load(crash_path)
main_sid=extra.split(',')[0] if ',' in extra else extra
sib_sid=extra.split(',')[1] if ',' in extra else ''
if case in ('old-new','new-old'):
    eq(a['bal']['used'],'556',case+': final ledger used 400+100+56')
    eq(a['bal']['reserved'],'1000',case+': sibling reservation stays reserved 1000')
    eq(a['bal']['available'],'98444',case+': final ledger available exact')
    eq(a['usage_sum'],'556',case+': usage rows sum 556')
    ms=sess(a,main_sid); ss=sess(a,sib_sid)
    eq(ms and ms['state'],'closed',case+': main charging session closed')
    eq(ms and ms['admission_count'],0,case+': main exact admission released')
    eq(len(resv(a,main_sid,'settled')),3,case+': main three settled reservations')
    eq(len(resv(a,main_sid,'active')),0,case+': main no active reservation')
    for typ,num in ((1,0),(2,1),(2,2),(3,3)):
        o=out(a,main_sid,typ,num)
        eq(o and o['state'],1,case+': main outcome type %d/%d complete' % (typ,num))
        eq(o and o['cca'],2001,case+': main outcome type %d/%d 2001' % (typ,num))
    eq(ss and ss['state'],'active',case+': sibling session active')
    eq(ss and ss['admission_count'],0,case+': sibling admission untouched')
    sres=resv(a,sib_sid,'active')
    eq(len(sres),1,case+': sibling one active reservation')
    if sres:
        eq(sres[0]['reserved'],'1000',case+': sibling reservation untouched')
        eq(sres[0]['used'],'0',case+': sibling reservation not debited')
    sb_b=resv(b,sib_sid); sb_a=resv(a,sib_sid)
    eq(sb_b, sb_a, case+': sibling reservation identity/state byte-equivalent')
    sb_ob=out(b,sib_sid,1,0); sb_oa=out(a,sib_sid,1,0)
    eq(sb_ob, sb_oa, case+': sibling outcome identity unchanged')
    if case=='new-old':
        b_arch={x['id']:x for x in b.get('archive',[])}
        a_arch={x['id']:x for x in a.get('archive',[])}
        missing=[i for i in b_arch if i not in a_arch]
        eq(missing, [], 'new-old: old OCS preserves every candidate archive record')
        for i in b_arch:
            eq(a_arch.get(i), b_arch[i], 'new-old: candidate archive record unchanged id=%s' % i)
    # first Update outcome identity preserved from before switch
    ob=out(b,main_sid,2,1); oa=out(a,main_sid,2,1)
    eq(ob and ob['id'], oa and oa['id'], case+': Update seq1 outcome id preserved')
    eq(ob and ob['fp'], oa and oa['fp'], case+': Update seq1 fingerprint preserved')
elif case=='old-crash':
    eq(c['bal']['used'],'400', 'old-crash: pre-recovery ledger used 400')
    eq(c['bal']['reserved'],'1000', 'old-crash: pre-recovery target reserved 1000')
    cs=sess(c,main_sid)
    eq(cs and cs['admission_count'],0,'old-crash: older deployed binary predates admission token')
    eq(cs and cs['admissions'],[],'old-crash: no admission token in old-binary crash state')
    eq(len(resv(c,main_sid,'settled')),1,'old-crash: pre-recovery source settled')
    eq(len(resv(c,main_sid,'active')),1,'old-crash: pre-recovery target active')
    eq(a['bal']['used'],'460','old-crash: candidate recovers 400+60 tail')
    eq(a['bal']['reserved'],'0','old-crash: candidate releases reservation')
    eq(a['bal']['available'],'99540','old-crash: candidate final available')
    eq(a['usage_sum'],'460','old-crash: candidate usage sum 460')
    as_=sess(a,main_sid)
    eq(as_ and as_['state'],'closed','old-crash: candidate closes session')
    eq(as_ and as_['admission_count'],0,'old-crash: candidate retires exact admission')
    eq(len(resv(a,main_sid,'settled')),2,'old-crash: both reservations settled')
    eq(out(a,main_sid,2,1)['state'],1,'old-crash: Update outcome complete')
    eq(out(a,main_sid,3,2)['state'],1,'old-crash: Release outcome complete')
elif case=='new-crash':
    eq(c['bal']['used'],'400','new-crash: pre-rollback ledger used 400')
    eq(c['bal']['reserved'],'1000','new-crash: pre-rollback target reserved 1000')
    cs=sess(c,main_sid)
    eq(cs and cs['admission_count'],1,'new-crash: candidate crash leaves exact admission token')
    print('ROLLBACK_BLOCKED_STATE: candidate after-archive token present before old binary')
print('check-summary: passed=%d failed=%d case=%s' % (PASS,FAIL,case))
sys.exit(0 if FAIL==0 else 1)
PY

echo "== nchf ocs rollback compat case=$CASE =="
echo "old_ocs_sha256=$OLD_ORIG_SHA candidate_ocs_sha256=$CAND_SHA"
TS_MAIN="2026-12-23T00:00:00Z"
TS_SIB="2026-12-23T00:00:01Z"
CHG_MAIN=810001
CHG_SIB=810002

if [ "$CASE" = "old-new" ] || [ "$CASE" = "new-old" ]; then
    if [ "$CASE" = "old-new" ]; then FIRST_BIN="$OLD_BIN"; NEXT_BIN="$CAND_BIN"; FIRST_TAG=old; NEXT_TAG=cand;
    else FIRST_BIN="$CAND_BIN"; NEXT_BIN="$OLD_BIN"; FIRST_TAG=cand; NEXT_TAG=old; fi
    start_ocs "$FIRST_BIN" "$FIRST_TAG" || { fail "first OCS ($FIRST_TAG) start failed"; exit 1; }
    body "$W/main-c.json" 0 0 1000 "$TS_MAIN" "$CHG_MAIN" 7
    post "/nchf-convergedcharging/v3/chargingdata" "$W/main-c.json"
    eq "$HTTP_CODE" "201" "$CASE first-binary main Create 201"
    MAIN_REF=$(loc_ref)
    body "$W/sib-c.json" 0 0 1000 "$TS_SIB" "$CHG_SIB" 8
    post "/nchf-convergedcharging/v3/chargingdata" "$W/sib-c.json"
    eq "$HTTP_CODE" "201" "$CASE first-binary sibling Create 201"
    SIB_REF=$(loc_ref)
    body "$W/main-u1.json" 1 400 1000 "$TS_MAIN" "$CHG_MAIN" 7
    post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF" "$W/main-u1.json"
    eq "$HTTP_CODE" "200" "$CASE first-binary main Update seq1 200"
    snap "$CASE-before"
    stop_ocs && pass "$CASE first OCS stopped cleanly" || fail "$CASE first OCS stop failed"
    start_ocs "$NEXT_BIN" "$NEXT_TAG" || { fail "next OCS ($NEXT_TAG) start failed"; exit 1; }
    body "$W/main-u2.json" 2 100 1000 "$TS_MAIN" "$CHG_MAIN" 7
    post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF" "$W/main-u2.json"
    eq "$HTTP_CODE" "200" "$CASE next-binary main Update seq2 200"
    body "$W/main-r.json" 3 56 0 "$TS_MAIN" "$CHG_MAIN" 7
    post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF/release" "$W/main-r.json"
    eq "$HTTP_CODE" "204" "$CASE next-binary main Release 204"
    snap "$CASE-after"
    python3 "$W/check.py" "$CASE" "$W/snap-$CASE-before.json" "$W/snap-$CASE-after.json" "-" "chf-$MAIN_REF,chf-$SIB_REF"
    RC=$?
    [ "$RC" = "0" ] && pass "$CASE snapshot compatibility assertions" || fail "$CASE snapshot compatibility assertions"
elif [ "$CASE" = "old-crash" ] || [ "$CASE" = "new-crash" ]; then
    if [ "$CASE" = "old-crash" ]; then CRASH_BIN="$OLD_BIN"; NEXT_BIN="$CAND_BIN"; else CRASH_BIN="$CAND_BIN"; NEXT_BIN="$OLD_BIN"; fi
    start_ocs "$CRASH_BIN" crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash OCS_TEST_FAULT_MARKER="$W/fault.marker" || { fail "$CASE crash OCS start failed"; exit 1; }
    body "$W/main-c.json" 0 0 1000 "$TS_MAIN" "$CHG_MAIN" 7
    post "/nchf-convergedcharging/v3/chargingdata" "$W/main-c.json"
    eq "$HTTP_CODE" "201" "$CASE main Create 201"
    MAIN_REF=$(loc_ref)
    body "$W/main-u1.json" 1 400 1000 "$TS_MAIN" "$CHG_MAIN" 7
    post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF" "$W/main-u1.json"
    wait_file "$W/fault.marker" 'point=after-archive' 1000 || fail "$CASE after-archive marker not reached"
    wait_ocs_gone || fail "$CASE crashed OCS still present"
    snap "$CASE-crash"
    start_ocs "$NEXT_BIN" next || { fail "$CASE next OCS start failed"; exit 1; }
    if [ "$CASE" = "old-crash" ]; then
        post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF" "$W/main-u1.json"
        eq "$HTTP_CODE" "200" "old-crash candidate replay of old settled Update 200"
        body "$W/main-r.json" 2 60 0 "$TS_MAIN" "$CHG_MAIN" 7
        post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF/release" "$W/main-r.json"
        eq "$HTTP_CODE" "204" "old-crash candidate Release 204"
        snap "$CASE-after"
        python3 "$W/check.py" "$CASE" "-" "$W/snap-$CASE-after.json" "$W/snap-$CASE-crash.json" "chf-$MAIN_REF"
        RC=$?
        [ "$RC" = "0" ] && pass "old-crash candidate recovery assertions" || fail "old-crash candidate recovery assertions"
    else
        post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF" "$W/main-u1.json"
        echo "NEW_CRASH_OLD_REPLAY_HTTP=$HTTP_CODE cause=$(cause)"
        snap new-crash-old-replay
        eq "$HTTP_CODE" "200" "new-crash old binary returns stored replay without crash"
        TOKEN1=$(mongosh "$OCS_URI" --quiet --eval "var s=db.ocs_sessions.findOne({session_id:'chf-$MAIN_REF'}); print(Object.keys(s.admissions||{}).join(','))" 2>/dev/null | tr -d '\r')
        [ -n "$TOKEN1" ] && pass "new-crash old replay leaves exact admission token installed" || fail "new-crash token unexpectedly retired"
        body "$W/main-r.json" 2 60 0 "$TS_MAIN" "$CHG_MAIN" 7
        post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF/release" "$W/main-r.json"
        echo "NEW_CRASH_OLD_RELEASE_HTTP=$HTTP_CODE cause=$(cause)"
        eq "$HTTP_CODE" "503" "new-crash old Release blocked by exact renewal admission"
        eq "$(cause)" "SESSION_HAS_OUTSTANDING_GRANT" "new-crash old Release explicit blocked cause"
        snap new-crash-old-blocked
        python3 "$W/check.py" "$CASE" "-" "$W/snap-new-crash-old-blocked.json" "$W/snap-$CASE-crash.json" "chf-$MAIN_REF"
        RC=$?
        [ "$RC" = "0" ] && pass "new-crash rollback-blocked state assertions" || fail "new-crash rollback-blocked assertions"
        # Restoring candidate cannot auto-retire the old-binary-completed
        # outcome token through a normal replay; prove this rollback state is
        # unsafe and must be avoided (complete candidate recovery first).
        stop_ocs || fail "new-crash old OCS stop failed"
        start_ocs "$CAND_BIN" restored || fail "new-crash candidate restore failed"
        post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF" "$W/main-u1.json"
        eq "$HTTP_CODE" "200" "new-crash restored candidate exact Update replay 200"
        post "/nchf-convergedcharging/v3/chargingdata/$MAIN_REF/release" "$W/main-r.json"
        eq "$HTTP_CODE" "503" "new-crash stale exact admission still blocks Release after restore"
        eq "$(cause)" "SESSION_HAS_OUTSTANDING_GRANT" "new-crash stale token explicit blocked cause"
        snap new-crash-restored-blocked
        eq "$(mongosh "$OCS_URI" --quiet --eval "var b=db.ocs_balances.findOne({imsi:'$IMSI'}); print(String(b.data_used)+'/'+String(b.data_reserved)+'/'+String(b.data_available))" 2>/dev/null | tr -d '\r')" "400/1000/98600" "new-crash unsafe rollback leaves ledger unchanged 400/1000/98600"
        TOKEN2=$(mongosh "$OCS_URI" --quiet --eval "var s=db.ocs_sessions.findOne({session_id:'chf-$MAIN_REF'}); print(Object.keys(s.admissions||{}).join(','))" 2>/dev/null | tr -d '\r')
        [ -n "$TOKEN2" ] && pass "new-crash stale exact admission remains after restore" || fail "new-crash stale token disappeared"
        echo "ROLLBACK_UNSAFE_CONFIRMED: old binary completed outcome without retiring exact token; avoid rollback while token present"
    fi
else
    fail "unknown case $CASE"
fi

echo
echo "nchf-ocs-rollback-compat: case=$CASE passed=$PASS failed=$FAIL"
[ "$FAIL" = "0" ]
