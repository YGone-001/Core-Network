#!/bin/bash
# run-nchf-update-recovery.sh — real isolated SMF/CHF/UPF Nchf positive
# UPDATE renewal recovery qualification.
#
# Cases:
#   n01          no-fault Create -> positive Update -> tail -> Release control
#   n02          CHF after-archive crash + cold restart while SMF stays alive
#   n03-before   replay admission retirement fails before release, SMF alive
#   n03-after    replay admission retirement fails after release, SMF alive
#   n04          in-flight retry budget exhausted, SMF alive, OCS returns
#   n05          N04 then cold SMF restart with UPF alive; real tail + Release
#   n06          N04 then UPF generation mismatch; named unresolved negative
#
# Every case runs in its own private netns, loopback MongoDB and journal.
set -u

CASE=${CASE:-n01}
if [ "${TC_INNER:-0}" != "1" ]; then
    exec env TC_INNER=1 unshare -n bash "$0" "$@"
fi

ROOT=${TC_CORE_ROOT:-/usr/local/src/xcloud-5gs}
OCS_ROOT=${TC_OCS_ROOT:-/usr/local/src/xcloud-gnc-ocs}
W=${TC_WORKDIR:-/tmp/ocs-isolated-nchf-${CASE}-$$}
MDB_PORT=${TC_MDB_PORT:-27218}
IMSI=999700000021309
OCS_URI="mongodb://127.0.0.1:$MDB_PORT/ocs_nchf_e2e"
PLAN_QUOTA=${PLAN_QUOTA:-1000}
INITIAL_GRANT=${INITIAL_GRANT:-1000}
BALANCE=${BALANCE:-100000}
NCHF_RETRIES=${NCHF_RETRIES:-2}
SMF_BIN=${TC_SMF_BIN:-$ROOT/build/src/smf/smfd}
START_SMF_BIN=${TC_SMF_BOOT_BIN:-$SMF_BIN}
OLD_SMF_BIN=${TC_SMF_OLD_BIN:-$ROOT/install/bin/smfd}
UPF_BIN=${TC_UPF_BIN:-$ROOT/build/src/upf/upfd}
FIXTURE_BIN=${TC_FIXTURE_BIN:-$ROOT/build/tests/vonr/quota-fixture}
OCS_BIN=${TC_OCS_BIN:-$OCS_ROOT/install-isolated/bin/ocsd}
PASS=0
FAIL=0
EXIT_RC=0

pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){
    echo "FAIL  $1"
    FAIL=$((FAIL + 1))
    if [ -n "${GITHUB_ACTIONS:-}" ]; then
        printf '::error title=nchf-update-recovery::%s\n' "$(printf '%s' "$1" | tr '\n' ' ')"
    fi
}
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
haslog(){ if grep -aq -- "$1" "$2" 2>/dev/null; then pass "$3"; else fail "$3"; fi; }
countlog(){ local n; n=$(grep -ac -- "$1" "$2" 2>/dev/null) || true; echo "${n:-0}"; }

rm -rf "$W"
mkdir -p "$W/journal" "$W/mongo"

cleanup() {
    local p
    for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -TERM "$p" 2>/dev/null; done
    for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -TERM "$p" 2>/dev/null; done
    sleep 0.3
    for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
    for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
    mongod --dbpath "$W/mongo" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT

ip link set lo up
ip -6 addr add 2001:db8::4/128 dev lo 2>/dev/null || true
ip -6 addr add 2001:db8::7/128 dev lo 2>/dev/null || true
ip tuntap add name ogstun mode tun 2>/dev/null || true
ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null || true
ip addr add 2001:db8:cafe::1/48 dev ogstun 2>/dev/null || true
ip link set ogstun up
iptables -A INPUT -i ogstun -p udp --dport 9999 -j DROP 2>/dev/null || true

mongod --dbpath "$W/mongo" --bind_ip 127.0.0.1 --port "$MDB_PORT" \
    --nounixsocket --logpath "$W/mongo.log" --fork >/dev/null 2>&1 || {
    echo "mongo_fail"; EXIT_RC=1; exit 1;
}

python3 - "$W" "$PLAN_QUOTA" "$INITIAL_GRANT" "$MDB_PORT" "$NCHF_RETRIES" <<'PY'
import sys
w, plan, initg, port, retries = sys.argv[1:6]
src='/usr/local/src/xcloud-5gs/build/configs/vonr.yaml'
s=open(src).read()
out=[]
for ln in s.splitlines():
    out.append(ln)
    if ln == 'smf:':
        out += ['  charging:', '    path: gy',
                '    journal_dir: %s/journal' % w,
                '    dnn_paths:', '      - internet',
                '    nchf:',
                '      scp_uri: http://127.0.0.200:7777',
                '      timeout_ms: 3000',
                '      retries: %s' % retries,
                '      initial_grant_bytes: %s' % initg,
                '      rating_group: 1001']
    if ln == 'nrf:':
        out += ['  serving:', '    - plmn_id:', '        mcc: 999', '        mnc: 70']
txt='\n'.join(out)+'\n'
txt=txt.replace('mongodb://localhost/xcloud','mongodb://127.0.0.1:%s/xcloud' % port)
txt=txt.replace('mongodb://127.0.0.1:27017/xcloud','mongodb://127.0.0.1:%s/xcloud' % port)
open(w + '/vonr.yaml','w').write(txt)
PY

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

cat > "$W/journal_helper.py" <<'PY'
import hashlib, json, struct, sys, os

def load(path):
    if not os.path.exists(path):
        return []
    d = open(path, 'rb').read()
    off = 0
    latest = {}
    while off + 32 <= len(d):
        if d[off:off+4] != b'SMFJ':
            break
        ln = struct.unpack('>I', d[off+8:off+12])[0]
        if off + 32 + ln > len(d):
            break
        try:
            o = json.loads(d[off+32:off+32+ln])
        except Exception:
            break
        off += 32 + ln
        if isinstance(o, dict) and o.get('op_id'):
            latest[o['op_id']] = o
    return sorted(latest.values(), key=lambda x: (x.get('created_at', 0), x.get('op_id', '')))

def fmt(v):
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if v is None:
        return ''
    if isinstance(v, (dict, list)):
        return json.dumps(v, sort_keys=True)
    return str(v)

path = sys.argv[1]
cmd = sys.argv[2]
if cmd == 'ops':
    out = []
    for o in load(path):
        r = {k: o.get(k) for k in o if k != 'request_body'}
        body = o.get('request_body', '')
        r['body_sha256'] = hashlib.sha256(body.encode()).hexdigest() if body else ''
        r['body_len'] = len(body)
        out.append(r)
    print(json.dumps(out, sort_keys=True))
    raise SystemExit(0)
if cmd == 'field':
    typ = int(sys.argv[3]); seq = sys.argv[4]; key = sys.argv[5]
    arr = [o for o in load(path) if int(o.get('op_type', 0)) == typ and
           (seq == '*' or int(o.get('seq', -1)) == int(seq))]
    if not arr:
        print('MISSING'); raise SystemExit(0)
    o = arr[-1]
    if key == 'body_sha256':
        b = o.get('request_body', '')
        print(hashlib.sha256(b.encode()).hexdigest() if b else '')
    elif key == 'body_len':
        print(len(o.get('request_body', '')))
    else:
        print(fmt(o.get(key)))
    raise SystemExit(0)
if cmd == 'count':
    typ = int(sys.argv[3])
    print(len([o for o in load(path) if int(o.get('op_type', 0)) == typ]))
    raise SystemExit(0)
if cmd == 'states':
    for o in load(path):
        if int(o.get('op_type', 0)) in (1, 2, 3, 4, 5):
            print('JOP type=%s seq=%s state=%s http=%s rc=%s used=%s ul=%s dl=%s granted=%s note=%s rec_stage=%s rec_class=%s pfcp=%s' % (
                o.get('op_type'), o.get('seq'), o.get('state'), o.get('http_status'),
                o.get('result_code'), o.get('used'), o.get('ul_octets'), o.get('dl_octets'),
                o.get('granted'), o.get('outcome_note'), o.get('recovery_stage'),
                o.get('recovery_class'), o.get('pfcp_applied')))
    raise SystemExit(0)
PY

jget(){ python3 "$W/journal_helper.py" "$W/journal/charging.journal" field "$1" "$2" "$3"; }
jcount(){ python3 "$W/journal_helper.py" "$W/journal/charging.journal" count "$1"; }
journal_summary(){ python3 "$W/journal_helper.py" "$W/journal/charging.journal" ops > "$W/journal-ops-$1.json"; }

cat > "$W/snap_helper.py" <<'PY'
import json, sys
f, cmd = sys.argv[1], sys.argv[2]
d = json.load(open(f))
if cmd == 'path':
    cur = d
    for tok in sys.argv[3].split('.'):
        if not tok:
            continue
        if '[' in tok:
            name, idx = tok[:-1].split('[')
            cur = cur[name][int(idx)]
        else:
            cur = cur[tok]
    if isinstance(cur, bool):
        print('true' if cur else 'false')
    elif cur is None:
        print('null')
    else:
        print(cur)
elif cmd == 'outcome':
    typ, num, key = int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
    arr = [o for o in d.get('outcomes', []) if int(o.get('type', -1)) == typ and int(o.get('num', -1)) == num]
    if not arr:
        print('MISSING')
    else:
        v = arr[-1].get(key, '')
        print('true' if v is True else 'false' if v is False else v)
elif cmd == 'count':
    print(len(d.get(sys.argv[3], [])))
PY

ocs_snap(){
    local tag="$1"
    mongosh "$OCS_URI" --quiet --eval '
    var b=db.ocs_balances.findOne({imsi:"'"$IMSI"'"});
    var r=db.ocs_reservations.find({imsi:"'"$IMSI"'"}).toArray();
    var o=db.ocs_gy_request_outcomes.find({imsi:"'"$IMSI"'"}).toArray();
    var u=db.ocs_usage_records.find({imsi:"'"$IMSI"'"}).toArray();
    var s=db.ocs_sessions.findOne({imsi:"'"$IMSI"'"});
    var a=db.ocs_gy_allocations.find({imsi:"'"$IMSI"'"}).toArray();
    var sum=0; u.forEach(function(x){sum+=Number(x.total_octets||0);});
    print(JSON.stringify({
      bal:{used:String(b.data_used),reserved:String(b.data_reserved),available:String(b.data_available),total:String(b.data_total),version:String(b.version)},
      resv_total:r.length,
      resv_active:r.filter(function(x){return x.state==="active";}).length,
      resv_settled:r.filter(function(x){return x.state==="settled";}).length,
      resv:r.map(function(x){return {state:x.state,grant:x.grant_cc_request_type,num:x.grant_cc_request_number,reserved:String(x.reserved_octets),used:String(x.used_octets),settle_state:x.settle_state||"",settle_protocol:x.settle_protocol||0};}),
      outcomes:o.map(function(x){return {id:x._id,type:x.cc_request_type,num:x.cc_request_number,state:x.state,cca:x.cca_result,fp:x.fingerprint||"",groups:(x.groups||[]).length};}),
      usage_count:u.length,
      usage_sum:String(sum),
      usage:u.map(function(x){return {type:x.cc_request_type,num:x.cc_request_number,used:String(x.total_octets),granted:String(x.granted_octets||0)};}),
      session:s?{state:s.state,admission_count:s.admission_count||0,admissions:Object.keys(s.admissions||{})}:null,
      allocations:a.map(function(x){return x.state;})
    }));
    ' > "$W/snap-$tag.json" 2>/dev/null
}
sval(){ python3 "$W/snap_helper.py" "$W/snap-$1.json" path "$2"; }
oval(){ python3 "$W/snap_helper.py" "$W/snap-$1.json" outcome "$2" "$3" "$4"; }

export LD_LIBRARY_PATH=$(python3 -c "import json;d=json.load(open('$ROOT/build/meson-info/intro-tests.json'));print(d[4]['env']['LD_LIBRARY_PATH'])")

wait_log_increase(){ # file pattern baseline timeout_s
    local f="$1" pat="$2" base="$3" max="${4:-100}" i
    for i in $(seq 1 "$max"); do
        [ "$(countlog "$pat" "$f")" -gt "$base" ] && return 0
        sleep 0.05
    done
    return 1
}

start_nf(){
    local name="$1"
    setsid "$ROOT/build/src/$name/${name}d" -c "$W/vonr.yaml" -e info \
        </dev/null >>"$W/$name.log" 2>&1 &
    NF_PIDS="$NF_PIDS $!"
}
start_upf(){
    local pre
    pre=$(countlog 'PFCP local recovery timestamp' "$W/upf.log")
    setsid "$UPF_BIN" -c "$W/vonr.yaml" -e info </dev/null >>"$W/upf.log" 2>&1 &
    UPF_PID=$!
    wait_log_increase "$W/upf.log" 'PFCP local recovery timestamp' "$pre" 100
}
start_smf(){
    local bin="${1:-$SMF_BIN}" pre
    pre=$(countlog 'PFCP associated' "$W/smf.log")
    setsid "$bin" -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf.log" 2>&1 &
    SMF_PID=$!
    wait_log_increase "$W/smf.log" 'PFCP associated' "$pre" 200
}
start_ocs(){
    local tag="$1"; shift
    local log="$W/ocsd-$tag.out" start_ms rc
    ( cd "$(dirname "$OCS_BIN")" && exec setsid env "$@" "$OCS_BIN" -c "$W/ocs.yaml" </dev/null >>"$log" 2>&1 ) &
    OCS_PID=$!
    start_ms=$(date +%s%3N)
    local i j
    for i in $(seq 1 300); do
        if curl -sf -m 1 http://127.0.0.1:9091/chf-info >/dev/null 2>&1; then
            j=$(curl -s -m 1 http://127.0.0.1:9091/chf-info)
            case "$j" in
                *'"nrfRegistration":true'*)
                    OCS_READY_MS=$(( $(date +%s%3N) - start_ms ))
                    return 0;;
            esac
        fi
        kill -0 "$OCS_PID" 2>/dev/null || return 1
        sleep 0.005
    done
    return 1
}
wait_pids_gone(){
    local pat="$1" i
    for i in $(seq 1 300); do
        [ -z "$(pgrep -f -- "$pat" 2>/dev/null)" ] && return 0
        sleep 0.01
    done
    return 1
}
wait_file(){ # file pattern timeout_iterations
    local f="$1" pat="$2" n="${3:-600}" i
    for i in $(seq 1 "$n"); do
        [ -s "$f" ] && { [ -z "$pat" ] || grep -aq -- "$pat" "$f"; } && return 0
        sleep 0.01
    done
    return 1
}
wait_jget(){ # type seq field expected max_iter
    local typ="$1" seq="$2" field="$3" exp="$4" max="${5:-400}" i
    for i in $(seq 1 "$max"); do
        [ "$(jget "$typ" "$seq" "$field")" = "$exp" ] && return 0
        sleep 0.01
    done
    return 1
}

export NCHF_EXTERNAL_NFS=1
export QFX_UL_COUNT=35
export QFX_UL_SIZE=28
export QFX_UL_INTERVAL_MS=30
export QFX_DRAIN_MS=100

NF_PIDS=""
START_OCS_CASE=1
seed_ocs_db(){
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
    db.ocs_tariff_plans.deleteMany({plan_id:'nchf_plan'});
    db.ocs_subscribers.insertOne({imsi:'$IMSI', msisdn:'999000000000', status:'active', plan_id:'nchf_plan'});
    db.ocs_balances.insertOne({imsi:'$IMSI', data_total:NumberLong('$BALANCE'), data_used:NumberLong('0'), data_reserved:NumberLong('0'), data_available:NumberLong('$BALANCE'), version:NumberInt(1)});
    db.ocs_tariff_plans.insertOne({plan_id:'nchf_plan', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), rules:[{rule_id:'r1', apn:'internet', rating_group:NumberInt(1001), unit:'octets', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), charging_type:'data_volume'}]});
    " >/dev/null 2>&1
}

start_fixture(){ # hold(1/0)
    if [ "$1" = "1" ]; then
        export QFX_POST_READY_FILE="$W/post.ready"
        export QFX_POST_RELEASE_FILE="$W/post.release"
        export QFX_POST_WAIT_MS=60000
    else
        unset QFX_POST_READY_FILE QFX_POST_RELEASE_FILE QFX_POST_WAIT_MS || true
    fi
    : > "$W/fixture.log"
    timeout 70 "$FIXTURE_BIN" -c "$W/vonr.yaml" > "$W/fixture.log" 2>&1 &
    FIXTURE_PID=$!
}

boot_stack(){
    start_nf nrf
    sleep 0.5
    start_nf scp
    sleep 0.5
    start_upf || { fail "UPF start"; return 1; }
    start_smf "$START_SMF_BIN" || { fail "SMF start"; return 1; }
    start_nf amf
    start_nf ausf
    start_nf udm
    start_nf pcf
    start_nf nssf
    start_nf bsf
    start_nf udr
    sleep 2
    seed_ocs_db
    return 0
}

stop_smf_cold(){
    local old="$SMF_PID" i
    kill -9 "$old" 2>/dev/null || true
    wait_pids_gone "smfd -c $W/vonr.yaml" || return 1
    return 0
}
stop_upf_cold(){
    kill -9 "$UPF_PID" 2>/dev/null || true
    wait_pids_gone "upfd -c $W/vonr.yaml" || return 1
    return 0
}

nchf_body(){ # out seq used requested
    python3 - "$1" "$IMSI" "$2" "$3" "$4" <<'PY'
import json,sys
out,imsi,seq,used,requested=sys.argv[1:6]
unit={"ratingGroup":1001,"requestedUnit":{"totalVolume":int(requested)}}
unit["usedUnitContainer"]=[{"totalVolume":int(used),"localSequenceNumber":1}]
doc={"invocationTimeStamp":"2026-12-23T00:00:00Z",
     "invocationSequenceNumber":int(seq),
     "subscriberIdentifier":"imsi-"+imsi,
     "nfConsumerIdentification":{"nFName":"11111111-2222-4333-8444-555555555555","nodeFunctionality":"SMF"},
     "multipleUnitUsage":[unit],
     "pDUSessionChargingInformation":{"chargingId":737301,
        "pduSessionInformation":{"pduSessionID":7,"dnnId":"internet"}}}
json.dump(doc,open(out,"w"))
PY
}
nchf_post(){ # path body
    NCHF_CODE=$(curl -sS --http2-prior-knowledge -m 10 -o "$W/nchf.out" -D "$W/nchf.hdr" -w '%{http_code}' -H 'Content-Type: application/json' -X POST --data-binary @"$2" "http://127.0.0.1:7777$1" 2>/dev/null || true)
}
nchf_cause(){
    python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d.get("cause",""))' "$W/nchf.out" 2>/dev/null
}

echo "== nchf update recovery case=$CASE workdir=$W =="
echo "binary smfd=$SMF_BIN sha256=$(sha256sum "$SMF_BIN" | awk '{print $1}')"
echo "binary upfd=$UPF_BIN sha256=$(sha256sum "$UPF_BIN" | awk '{print $1}')"
echo "binary ocsd=$OCS_BIN sha256=$(sha256sum "$OCS_BIN" | awk '{print $1}')"

boot_stack || { EXIT_RC=1; exit 1; }

case "$CASE" in
n01)
    start_ocs clean || { fail "OCS start"; EXIT_RC=1; exit 1; }
    echo "OCS_READY_MS=$OCS_READY_MS"
    start_fixture 1
    wait_jget 2 1 state 5 1200 || fail "n01 Update did not complete"
    wait_jget 2 1 pfcp_applied true 300 || fail "n01 Update PFCP not applied"
    wait_file "$W/post.ready" '' 1200 || fail "n01 fixture hold marker missing"
    touch "$W/post.release"
    wait "$FIXTURE_PID"; FRC=$?
    eq "$FRC" "0" "n01 fixture completed"
    for i in $(seq 1 400); do
        [ "$(jget 3 2 state)" = "5" ] && break
        sleep 0.02
    done
    ocs_snap n01-final
    journal_summary n01-final
    eq "$(jget 1 0 state)" "5" "n01 Create completed"
    eq "$(jget 1 0 http_status)" "201" "n01 Create HTTP 201"
    eq "$(jget 2 1 state)" "5" "n01 Update completed"
    eq "$(jget 2 1 http_status)" "200" "n01 Update HTTP 200"
    eq "$(jget 2 1 result_code)" "2001" "n01 Update unit resultCode 2001"
    eq "$(jget 2 1 used)" "924" "n01 Update reported real used 924"
    eq "$(jget 2 1 granted)" "1000" "n01 Update durable positive renewal grant 1000"
    eq "$(jget 2 1 pfcp_applied)" "true" "n01 Update PFCP apply persisted"
    eq "$(jget 2 1 outcome_note)" "completed" "n01 Update completed note"
    eq "$(jget 3 2 state)" "5" "n01 Release completed"
    eq "$(jget 3 2 http_status)" "204" "n01 Release HTTP 204"
    eq "$(jget 3 2 used)" "56" "n01 Release nonzero verified tail 56"
    eq "$(sval n01-final bal.used)" "980" "n01 final used 980"
    eq "$(sval n01-final bal.reserved)" "0" "n01 final reserved 0"
    eq "$(sval n01-final bal.available)" "99020" "n01 final available 99020"
    eq "$(sval n01-final usage_sum)" "980" "n01 usage rows sum 980"
    eq "$(oval n01-final 2 1 state)" "1" "n01 OCS Update outcome complete"
    eq "$(oval n01-final 2 1 cca)" "2001" "n01 OCS Update outcome 2001"
    eq "$(oval n01-final 3 2 state)" "1" "n01 OCS Release outcome complete"
    eq "$(sval n01-final session.state)" "closed" "n01 charging session closed"
    eq "$(sval n01-final resv_active)" "0" "n01 no active reservation"
    eq "$(sval n01-final resv_settled)" "2" "n01 two settled reservations"
    eq "$(sval n01-final usage_count)" "2" "n01 two usage rows"
    haslog 'Nchf Update' "$W/smf.log" "n01 SMF applied positive Nchf Update"
    eq "$(countlog 'Nchf Update.*granted=1000 threshold=100 final_unit=0' "$W/smf.log")" "1" "n01 SMF installed positive renewal grant once"
    if grep -aqE 'unresolved|unmatched_positive_tail|settlement_error' "$W/smf.log" "$W/ocs.log"; then
        fail "n01 unexpected unresolved accounting"
    else
        pass "n01 no unresolved/unmatched accounting"
    fi
    ;;

n02)
    start_ocs crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash \
        OCS_TEST_FAULT_MARKER="$W/fault.marker" || { fail "n02 initial OCS start"; EXIT_RC=1; exit 1; }
    echo "OCS_READY_MS=$OCS_READY_MS"
    start_fixture 1
    wait_file "$W/fault.marker" 'point=after-archive' 1000 || fail "n02 after-archive marker not reached"
    T_CRASH=$(date +%s%3N)
    wait_pids_gone "ocsd -c $W/ocs.yaml" || fail "n02 crashed OCS pid still present"
    start_ocs clean || fail "n02 restarted OCS not ready"
    T_READY=$(date +%s%3N)
    echo "OCS_RESTART_MS=$((T_READY - T_CRASH))"
    ocs_snap n02-crash
    journal_summary n02-crash
    OLD_OP=$(jget 2 1 op_id)
    OLD_BODY=$(jget 2 1 body_sha256)
    OLD_REF=$(jget 2 1 ref)
    eq "$(jget 2 1 state)" "2" "n02 Update dispatched awaiting original response at crash"
    eq "$(jget 2 1 used)" "924" "n02 persisted original Update used 924"
    eq "$(sval n02-crash bal.used)" "924" "n02 crash ledger used 924"
    eq "$(sval n02-crash bal.reserved)" "1000" "n02 crash ledger reserved 1000 target"
    eq "$(sval n02-crash bal.available)" "98076" "n02 crash ledger available"
    eq "$(sval n02-crash session.admission_count)" "1" "n02 crash ledger retains exact renewal admission"
    CRASH_TOKEN=$(sval n02-crash session.admissions[0])
    echo "CRASH_TOKEN=$CRASH_TOKEN"
    wait_jget 2 1 state 5 600 || fail "n02 Update did not recover to persisted COMPLETED"
    wait_jget 2 1 pfcp_applied true 200 || fail "n02 Update PFCP not applied"
    ocs_snap n02-recovered
    journal_summary n02-recovered
    eq "$(jget 2 1 op_id)" "$OLD_OP" "n02 same immutable Update op id on replay"
    eq "$(jget 2 1 body_sha256)" "$OLD_BODY" "n02 same original request body digest"
    eq "$(jget 2 1 ref)" "$OLD_REF" "n02 same ChargingDataRef"
    eq "$(jget 2 1 seq)" "1" "n02 same invocationSequenceNumber 1"
    eq "$(jget 2 1 http_status)" "200" "n02 replayed Update HTTP 200"
    eq "$(jget 2 1 result_code)" "2001" "n02 replayed Update 2001"
    eq "$(jget 2 1 granted)" "1000" "n02 recovered original positive grant 1000"
    eq "$(sval n02-recovered bal.used)" "924" "n02 recovered ledger not double-debited"
    eq "$(sval n02-recovered bal.reserved)" "1000" "n02 recovered ledger target reserved once"
    eq "$(sval n02-recovered session.admission_count)" "0" "n02 exact admission retired by replay"
    eq "$(oval n02-recovered 2 1 state)" "1" "n02 OCS Update outcome completed once"
    eq "$(oval n02-recovered 2 1 cca)" "2001" "n02 OCS Update outcome 2001"
    N02_FAILS=$(countlog 'Update HTTP 500' "$W/smf.log")
    echo "N02_FAILED_ATTEMPTS_BEFORE_SUCCESS=$N02_FAILS"
    if [ "$N02_FAILS" -ge 1 ] && [ "$N02_FAILS" -le 2 ]; then
        pass "n02 SMF recovered within existing 3-attempt budget"
    else
        fail "n02 SMF failed-attempt count out of budget ($N02_FAILS)"
    fi
    [ "$(countlog 'Release queued' "$W/smf.log")" = "0" ] && pass "n02 no premature Release during Update recovery" \
        || fail "n02 premature Release before recovered Update applied"
    eq "$(jget 3 2 state)" "MISSING" "n02 no Release op yet before tail gate"
    [ -f "$W/post.ready" ] && pass "n02 live PDU held after traffic" || fail "n02 fixture hold marker missing"
    touch "$W/post.release"
    wait "$FIXTURE_PID"; FRC=$?
    eq "$FRC" "0" "n02 fixture completed after real Release"
    for i in $(seq 1 500); do
        [ "$(jget 3 2 state)" = "5" ] && break
        sleep 0.01
    done
    ocs_snap n02-final
    journal_summary n02-final
    eq "$(jget 3 2 state)" "5" "n02 Release completed"
    eq "$(jget 3 2 http_status)" "204" "n02 Release HTTP 204"
    eq "$(jget 3 2 used)" "56" "n02 Release tail 56"
    eq "$(sval n02-final bal.used)" "980" "n02 final used 980"
    eq "$(sval n02-final bal.reserved)" "0" "n02 final reserved 0"
    eq "$(sval n02-final bal.available)" "99020" "n02 final available"
    eq "$(sval n02-final usage_sum)" "980" "n02 final usage sum 980"
    eq "$(oval n02-final 3 2 state)" "1" "n02 OCS Release outcome complete"
    eq "$(sval n02-final session.state)" "closed" "n02 OCS session closed"
    eq "$(sval n02-final resv_settled)" "2" "n02 two settled reservations"
    haslog 'renew replay retired completed admission' "$W/ocs.log" "n02 OCS retired exact admission"
    haslog 'renew_reservation replay' "$W/ocs.log" "n02 OCS replayed durable renewal"
    if grep -aqE 'unresolved|unmatched_positive_tail|settlement_error' "$W/smf.log" "$W/ocs.log"; then
        fail "n02 unexpected unresolved accounting"
    else
        pass "n02 no unresolved/unmatched accounting"
    fi
    ;;

n03-before|n03-after)
    if [ "$CASE" = "n03-before" ]; then
        REPLAY_POINT=renew-replay-before-admission-release
    else
        REPLAY_POINT=renew-replay-after-admission-release
    fi
    start_ocs crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash \
        OCS_TEST_FAULT_MARKER="$W/fault-crash.marker" || { fail "n03 initial OCS start"; EXIT_RC=1; exit 1; }
    start_fixture 1
    wait_file "$W/fault-crash.marker" 'point=after-archive' 1000 || fail "n03 after-archive marker not reached"
    T_CRASH=$(date +%s%3N)
    wait_pids_gone "ocsd -c $W/ocs.yaml" || fail "n03 crashed OCS still present"
    start_ocs replay OCS_TEST_FAULT_POINT="$REPLAY_POINT" OCS_TEST_FAULT_ACTION=fail \
        OCS_TEST_FAULT_REPEAT=1 OCS_TEST_FAULT_MARKER="$W/fault-replay.marker" \
        || fail "n03 replay-fault OCS not ready"
    T_READY=$(date +%s%3N)
    echo "OCS_RESTART_MS=$((T_READY - T_CRASH))"
    ocs_snap n03-crash
    OLD_OP=$(jget 2 1 op_id)
    OLD_BODY=$(jget 2 1 body_sha256)
    CRASH_TOKEN=$(sval n03-crash session.admissions[0])
    eq "$(sval n03-crash session.admission_count)" "1" "n03 crash retains exact renewal admission"
    echo "CRASH_TOKEN=$CRASH_TOKEN"
    wait_file "$W/fault-replay.marker" "point=$REPLAY_POINT" 1500 || fail "n03 replay fault point not reached"
    for i in $(seq 1 300); do
        grep -aq "UPDATE refused:.*cause=CHARGING_EXECUTION_FAILED" "$W/ocs.log" && break
        sleep 0.005
    done
    ocs_snap n03-mid
    journal_summary n03-mid
    eq "$(oval n03-mid 2 1 state)" "0" "n03 mid OCS Update outcome remains pending"
    eq "$(sval n03-mid bal.used)" "924" "n03 mid ledger used unchanged"
    eq "$(sval n03-mid bal.reserved)" "1000" "n03 mid ledger reserved unchanged"
    if [ "$CASE" = "n03-before" ]; then
        eq "$(sval n03-mid session.admission_count)" "1" "n03-before exact token remains before release fault"
        eq "$(sval n03-mid session.admissions[0])" "$CRASH_TOKEN" "n03-before token identity preserved"
    else
        eq "$(sval n03-mid session.admission_count)" "0" "n03-after exact token already retired once"
    fi
    haslog "failing operation at $REPLAY_POINT" "$W/ocsd-replay.out" "n03 injected admission retirement fault"
    haslog 'UPDATE refused:.*cause=CHARGING_EXECUTION_FAILED' "$W/ocs.log" "n03 OCS returned generic 500 cause"
    eq "$(countlog 'UPDATE refused:.*cause=CHARGING_EXECUTION_FAILED' "$W/ocs.log")" "1" "n03 exactly one 500 from admission fault"
    wait_jget 2 1 state 5 1000 || fail "n03 retry did not recover to COMPLETED"
    wait_jget 2 1 pfcp_applied true 300 || fail "n03 recovered Update not PFCP applied"
    ocs_snap n03-recovered
    journal_summary n03-recovered
    eq "$(jget 2 1 op_id)" "$OLD_OP" "n03 same immutable Update op id"
    eq "$(jget 2 1 body_sha256)" "$OLD_BODY" "n03 same original request body digest"
    eq "$(jget 2 1 http_status)" "200" "n03 recovered Update HTTP 200"
    eq "$(jget 2 1 used)" "924" "n03 recovered Update used 924"
    eq "$(jget 2 1 granted)" "1000" "n03 single original grant 1000"
    eq "$(sval n03-recovered session.admission_count)" "0" "n03 exact token retired at recovery"
    eq "$(oval n03-recovered 2 1 state)" "1" "n03 OCS Update outcome completed once"
    eq "$(oval n03-recovered 2 1 cca)" "2001" "n03 OCS Update outcome 2001"
    eq "$(countlog 'Update HTTP 500' "$W/smf.log")" "2" "n03 SMF saw SCP 500 and OCS 500 only"
    eq "$(countlog 'renew replay retired completed admission' "$W/ocs.log")" "1" "n03 admission retirement recorded exactly once"
    if grep -aq "renew replay retired completed admission.*admission=$CRASH_TOKEN" "$W/ocs.log"; then
        pass "n03 retired exact owning admission token"
    else
        fail "n03 retired token does not match crash admission"
    fi
    touch "$W/post.release"
    wait "$FIXTURE_PID"; FRC=$?
    eq "$FRC" "0" "n03 fixture completed after recovered Update"
    for i in $(seq 1 500); do
        [ "$(jget 3 2 state)" = "5" ] && break
        sleep 0.01
    done
    ocs_snap n03-final
    eq "$(jget 3 2 http_status)" "204" "n03 real Release HTTP 204"
    eq "$(jget 3 2 used)" "56" "n03 Release tail 56"
    eq "$(sval n03-final bal.used)" "980" "n03 final used 980 once"
    eq "$(sval n03-final bal.reserved)" "0" "n03 final reserved 0"
    eq "$(sval n03-final bal.available)" "99020" "n03 final available"
    eq "$(sval n03-final usage_sum)" "980" "n03 usage sum 980"
    eq "$(sval n03-final resv_settled)" "2" "n03 two settled reservations"
    eq "$(sval n03-final session.state)" "closed" "n03 session closed"
    eq "$(oval n03-final 3 2 state)" "1" "n03 OCS Release outcome complete"
    ;;

n04)
    start_ocs crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash \
        OCS_TEST_FAULT_MARKER="$W/fault.marker" || { fail "n04 initial OCS start"; EXIT_RC=1; exit 1; }
    start_fixture 1
    wait_file "$W/fault.marker" 'point=after-archive' 1000 || fail "n04 after-archive marker not reached"
    wait_pids_gone "ocsd -c $W/ocs.yaml" || fail "n04 crashed OCS still present"
    wait_jget 2 1 state 6 1200 || fail "n04 retry budget did not stop at OUTCOME_UNKNOWN"
    ocs_snap n04-exhausted
    journal_summary n04-exhausted
    eq "$(jget 2 1 state)" "6" "n04 Update durable OUTCOME_UNKNOWN"
    eq "$(jget 2 1 used)" "924" "n04 Update retains original persisted usage 924"
    eq "$(jget 2 1 http_status)" "500" "n04 recorded HTTP 500 as unknown, not success"
    eq "$(countlog 'Update HTTP 500' "$W/smf.log")" "3" "n04 existing retry budget = 3 attempts"
    eq "$(countlog 'Couldn.t connect to server' "$W/scp.log")" "3" "n04 SCP forwarded three failed attempts"
    haslog 'keeping quota blocked and reservation exposure unresolved' "$W/smf.log" "n04 SMF keeps quota blocked and exposure unresolved"
    eq "$(jcount 3)" "0" "n04 no blind Release operation"
    eq "$(sval n04-exhausted bal.used)" "924" "n04 ledger used 924 unchanged"
    eq "$(sval n04-exhausted bal.reserved)" "1000" "n04 target reservation still held 1000"
    eq "$(sval n04-exhausted session.admission_count)" "1" "n04 exact admission still present"
    start_ocs clean || fail "n04 OCS restart failed"
    OCS_REQ_BEFORE=$(countlog 'multi-service request=' "$W/ocs.log")
    sleep 1.2
    eq "$(countlog 'multi-service request=' "$W/ocs.log")" "$OCS_REQ_BEFORE" "n04 SMF sends no automatic new Nchf request after service returns"
    eq "$(jget 2 1 state)" "6" "n04 journal remains OUTCOME_UNKNOWN"
    eq "$(oval n04-exhausted 2 1 state)" "0" "n04 OCS Update outcome remains pending"
    touch "$W/post.release"
    wait "$FIXTURE_PID"; FRC=$?
    eq "$FRC" "0" "n04 fixture release completed locally"
    for i in $(seq 1 300); do
        grep -aq 'Release suppressed: prior Update outcome unresolved' "$W/smf.log" && break
        sleep 0.01
    done
    haslog 'Release suppressed: prior Update outcome unresolved' "$W/smf.log" "n04 blind zero-tail Release suppressed"
    ocs_snap n04-final
    eq "$(oval n04-final 3 2 state)" "MISSING" "n04 no OCS Release outcome was sent"
    eq "$(sval n04-final bal.used)" "924" "n04 final used unchanged"
    eq "$(sval n04-final bal.reserved)" "1000" "n04 final reserved unchanged"
    eq "$(sval n04-final session.state)" "active" "n04 OCS session remains active"
    ;;

n05)
    start_ocs crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash \
        OCS_TEST_FAULT_MARKER="$W/fault.marker" || { fail "n05 initial OCS start"; EXIT_RC=1; exit 1; }
    start_fixture 1
    wait_file "$W/fault.marker" 'point=after-archive' 1000 || fail "n05 after-archive marker not reached"
    wait_pids_gone "ocsd -c $W/ocs.yaml" || fail "n05 crashed OCS still present"
    wait_jget 2 1 state 6 1200 || fail "n05 retry budget did not stop at OUTCOME_UNKNOWN"
    ocs_snap n05-exhausted
    journal_summary n05-exhausted
    OLD_OP=$(jget 2 1 op_id)
    OLD_BODY=$(jget 2 1 body_sha256)
    OLD_REF=$(jget 2 1 ref)
    start_ocs clean || fail "n05 OCS restart failed"
    OCS_REQ_BEFORE=$(countlog 'multi-service request=' "$W/ocs.log")
    sleep 1.2
    eq "$(countlog 'multi-service request=' "$W/ocs.log")" "$OCS_REQ_BEFORE" "n05 no auto recovery without explicit restart"
    [ -f "$W/post.ready" ] && pass "n05 live PDU held while SMF restarts" || fail "n05 fixture hold marker missing"
    OLD_SMF_PID=$SMF_PID
    OLD_SMF_START=$(awk '{print $22}' "/proc/$OLD_SMF_PID/stat" 2>/dev/null || true)
    OLD_UPF_PID=$UPF_PID
    OLD_UPF_START=$(awk '{print $22}' "/proc/$OLD_UPF_PID/stat" 2>/dev/null || true)
    OLD_UPF_REC=$(grep -aoE 'PFCP local recovery timestamp \[[0-9]+\]' "$W/upf.log" | tail -1)
    echo "OLD_SMF pid=$OLD_SMF_PID start=$OLD_SMF_START"
    echo "OLD_UPF pid=$OLD_UPF_PID start=$OLD_UPF_START recovery=$OLD_UPF_REC"
    SMF_LOG_MARK=$(wc -l < "$W/smf.log")
    stop_smf_cold && pass "n05 cold SMF stop changed process identity" || fail "n05 SMF did not stop cold"
    start_smf || fail "n05 fresh SMF did not associate"
    NEW_SMF_START=$(awk '{print $22}' "/proc/$SMF_PID/stat" 2>/dev/null || true)
    [ "$SMF_PID" != "$OLD_SMF_PID" ] && [ "$NEW_SMF_START" != "$OLD_SMF_START" ] \
        && pass "n05 SMF restarted with new PID/start identity" \
        || fail "n05 SMF PID/start identity unchanged"
    echo "NEW_SMF pid=$SMF_PID start=$NEW_SMF_START"
    for i in $(seq 1 2500); do
        [ "$(jget 4 '*' state)" = "5" ] && [ "$(jget 3 '*' http_status)" = "204" ] && break
        sleep 0.01
    done
    ocs_snap n05-final
    journal_summary n05-final
    echo "--- n05 journal states ---"
    python3 "$W/journal_helper.py" "$W/journal/charging.journal" states
    eq "$(jget 2 1 op_id)" "$OLD_OP" "n05 replayed exact original Update op id"
    eq "$(jget 2 1 body_sha256)" "$OLD_BODY" "n05 replayed exact original Update body digest"
    eq "$(jget 2 1 ref)" "$OLD_REF" "n05 replayed exact original ref"
    eq "$(jget 2 1 seq)" "1" "n05 replayed exact original seq 1"
    eq "$(jget 2 1 state)" "5" "n05 original Update completed after replay"
    eq "$(jget 2 1 http_status)" "200" "n05 original Update replay HTTP 200"
    eq "$(jget 2 1 granted)" "1000" "n05 original Update grant 1000 recovered"
    eq "$(jget 2 2 state)" "5" "n05 real tail Update seq 2 completed"
    eq "$(jget 2 2 http_status)" "200" "n05 tail Update HTTP 200"
    eq "$(jget 2 2 used)" "56" "n05 real UPF tail 56 settled once"
    eq "$(jget 2 2 ul_octets)" "980" "n05 cumulative UL 980"
    eq "$(jget 3 3 state)" "5" "n05 real Release seq 3 completed"
    eq "$(jget 3 3 http_status)" "204" "n05 real Release HTTP 204"
    eq "$(jget 3 3 used)" "0" "n05 Release reported zero remaining tail"
    eq "$(jget 4 '*' state)" "5" "n05 recovery record completed"
    eq "$(jget 4 '*' recovery_stage)" "10" "n05 recovery stage completed"
    eq "$(jget 4 '*' recovery_class)" "8" "n05 recovery class recovered"
    eq "$(jget 4 '*' recovered_ul_octets)" "56" "n05 recovery persisted UPF tail 56"
    eq "$(sval n05-final bal.used)" "980" "n05 final ledger used 980"
    eq "$(sval n05-final bal.reserved)" "0" "n05 final ledger reserved 0"
    eq "$(sval n05-final bal.available)" "99020" "n05 final ledger available"
    eq "$(sval n05-final usage_sum)" "980" "n05 usage rows sum 980"
    eq "$(sval n05-final usage_count)" "3" "n05 three usage rows (Update1, Update2, Release)"
    eq "$(sval n05-final resv_total)" "3" "n05 three reservations for three grants"
    eq "$(sval n05-final resv_settled)" "3" "n05 all three reservations settled"
    eq "$(sval n05-final resv_active)" "0" "n05 no active reservation"
    eq "$(sval n05-final session.state)" "closed" "n05 charging session closed"
    eq "$(sval n05-final session.admission_count)" "0" "n05 no admission token remains"
    eq "$(oval n05-final 2 1 state)" "1" "n05 OCS original Update outcome complete"
    eq "$(oval n05-final 2 2 state)" "1" "n05 OCS tail Update outcome complete"
    eq "$(oval n05-final 3 3 state)" "1" "n05 OCS Release outcome complete"
    haslog 'recovered ul=56 dl=0' "$W/smf.log" "n05 SMF recorded real UPF Query URR tail 56"
    haslog 'resuming retry-exhausted UNRESOLVED.*on cold start' "$W/smf.log" "n05 cold start resumed retry-exhausted recovery once"
    UPF_PID_NOW=$(pgrep -f -- "upfd -c $W/vonr.yaml" | head -1)
    UPF_START_NOW=$(awk '{print $22}' "/proc/$UPF_PID_NOW/stat" 2>/dev/null || true)
    eq "$UPF_PID_NOW" "$OLD_UPF_PID" "n05 UPF PID unchanged during recovery"
    eq "$UPF_START_NOW" "$OLD_UPF_START" "n05 UPF start time unchanged"
    UPF_REC_NOW=$(grep -aoE 'PFCP local recovery timestamp \[[0-9]+\]' "$W/upf.log" | tail -1)
    eq "$UPF_REC_NOW" "$OLD_UPF_REC" "n05 UPF recovery generation unchanged"
    haslog 'stored deletion tombstone' "$W/upf.log" "n05 real UPF session deleted with tombstone"
    tail -n +$((SMF_LOG_MARK + 1)) "$W/smf.log" > "$W/smf-after-restart.log"
    if grep -aqE 'ERROR:.*UNRESOLVED|unmatched_positive_tail|settlement_error|recovery_update_rejected|recovery_release_rejected' "$W/smf-after-restart.log" "$W/ocs.log"; then
        fail "n05 unexpected unresolved accounting after restart"
    else
        pass "n05 no unresolved/unmatched accounting after restart"
    fi
    # Stop the synthetic UE after its held PDU was recovered and released.
    kill "$FIXTURE_PID" 2>/dev/null || true
    sleep 0.2
    kill -9 "$FIXTURE_PID" 2>/dev/null || true
    ;;

n06)
    start_ocs crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash \
        OCS_TEST_FAULT_MARKER="$W/fault.marker" || { fail "n06 initial OCS start"; EXIT_RC=1; exit 1; }
    start_fixture 1
    wait_file "$W/fault.marker" 'point=after-archive' 1000 || fail "n06 after-archive marker not reached"
    wait_pids_gone "ocsd -c $W/ocs.yaml" || fail "n06 crashed OCS still present"
    wait_jget 2 1 state 6 1200 || fail "n06 retry budget did not stop at OUTCOME_UNKNOWN"
    start_ocs clean || fail "n06 OCS restart failed"
    OCS_REQ_BEFORE=$(countlog 'multi-service request=' "$W/ocs.log")
    sleep 1.2
    eq "$(countlog 'multi-service request=' "$W/ocs.log")" "$OCS_REQ_BEFORE" "n06 no auto recovery before restart"
    OLD_UPF_PID=$UPF_PID
    OLD_UPF_REC=$(grep -aoE 'PFCP local recovery timestamp \[[0-9]+\]' "$W/upf.log" | tail -1)
    stop_smf_cold || fail "n06 SMF cold stop failed"
    stop_upf_cold || fail "n06 UPF cold stop failed"
    start_upf || fail "n06 fresh UPF failed"
    NEW_UPF_REC=$(grep -aoE 'PFCP local recovery timestamp \[[0-9]+\]' "$W/upf.log" | tail -1)
    echo "OLD_UPF_REC=$OLD_UPF_REC NEW_UPF_REC=$NEW_UPF_REC"
    if [ "$NEW_UPF_REC" = "$OLD_UPF_REC" ]; then
        fail "n06 UPF recovery generation did not change"
    else
        pass "n06 fresh UPF has distinct recovery generation"
    fi
    start_smf || fail "n06 fresh SMF did not associate"
    for i in $(seq 1 1500); do
        [ "$(jget 4 '*' state)" = "10" ] && break
        sleep 0.01
    done
    ocs_snap n06-final
    journal_summary n06-final
    echo "--- n06 journal states ---"
    python3 "$W/journal_helper.py" "$W/journal/charging.journal" states
    eq "$(jget 4 '*' state)" "10" "n06 recovery record named UNRESOLVED"
    eq "$(jget 4 '*' recovery_class)" "2" "n06 recovery class UPF_RESTARTED"
    eq "$(jget 2 1 state)" "6" "n06 original Update remains OUTCOME_UNKNOWN"
    eq "$(jcount 3)" "0" "n06 no blind Release after unprovable tail"
    eq "$(countlog 'multi-service request=' "$W/ocs.log")" "$OCS_REQ_BEFORE" "n06 no fabricated zero-tail Update/Release sent"
    eq "$(sval n06-final bal.used)" "924" "n06 ledger used stays 924"
    eq "$(sval n06-final bal.reserved)" "1000" "n06 target reserved stays 1000, not cleared as zero"
    eq "$(sval n06-final bal.available)" "98076" "n06 ledger available unchanged"
    eq "$(sval n06-final session.state)" "active" "n06 OCS session still active"
    eq "$(sval n06-final session.admission_count)" "1" "n06 exact admission still retained"
    eq "$(oval n06-final 2 1 state)" "0" "n06 OCS Update outcome still pending"
    eq "$(oval n06-final 3 2 state)" "MISSING" "n06 no OCS Release outcome fabricated"
    haslog 'UNRESOLVED.*UPF_RESTARTED\|upf_restarted_usage_lost\|upf_association_generation_changed' "$W/smf.log" "n06 named UPF generation mismatch reason logged"
    kill "$FIXTURE_PID" 2>/dev/null || true
    sleep 0.2
    kill -9 "$FIXTURE_PID" 2>/dev/null || true
    ;;

n09-core)
    # Candidate writes exhausted state; old baseline SMF reads it without
    # mutation; candidate then resumes and completes recovery on same journal.
    start_ocs crash OCS_TEST_FAULT_POINT=after-archive OCS_TEST_FAULT_ACTION=crash \
        OCS_TEST_FAULT_MARKER="$W/fault.marker" || { fail "n09 initial OCS start"; EXIT_RC=1; exit 1; }
    start_fixture 1
    wait_file "$W/fault.marker" 'point=after-archive' 1000 || fail "n09 after-archive marker not reached"
    wait_pids_gone "ocsd -c $W/ocs.yaml" || fail "n09 crashed OCS still present"
    wait_jget 2 1 state 6 1200 || fail "n09 retry budget did not stop at OUTCOME_UNKNOWN"
    start_ocs clean || fail "n09 OCS restart failed"
    OCS_REQ_BEFORE=$(countlog 'multi-service request=' "$W/ocs.log")
    sleep 1.2
    eq "$(countlog 'multi-service request=' "$W/ocs.log")" "$OCS_REQ_BEFORE" "n09 no auto recovery before explicit restart"
    cp "$W/journal/charging.journal" "$W/pre-rollback.journal"
    PRE_HASH=$(sha256sum "$W/pre-rollback.journal" | awk '{print $1}')
    PRE_BYTES=$(stat -c '%s' "$W/pre-rollback.journal")
    stop_smf_cold || fail "n09 candidate SMF stop failed"
    SMF_LOG_MARK_OLD=$(wc -l < "$W/smf.log")
    start_smf "$OLD_SMF_BIN" || fail "n09 old baseline SMF did not associate"
    OLD_PID=$SMF_PID
    sleep 1.2
    kill -0 "$OLD_PID" 2>/dev/null && pass "n09 old baseline SMF remains alive on candidate journal" \
        || fail "n09 old baseline SMF exited on candidate journal"
    POST_HASH=$(sha256sum "$W/journal/charging.journal" | awk '{print $1}')
    eq "$POST_HASH" "$PRE_HASH" "n09 old baseline SMF preserves candidate journal byte-for-byte"
    eq "$(countlog 'multi-service request=' "$W/ocs.log")" "$OCS_REQ_BEFORE" "n09 old baseline SMF sends no CHF request for candidate unresolved state"
    ocs_snap n09-old-read
    eq "$(sval n09-old-read bal.used)" "924" "n09 old baseline read keeps ledger used 924"
    eq "$(sval n09-old-read bal.reserved)" "1000" "n09 old baseline read keeps target reserved 1000"
    eq "$(sval n09-old-read session.admission_count)" "1" "n09 old baseline read keeps exact admission"
    stop_smf_cold || fail "n09 old SMF stop failed"
    start_smf "$SMF_BIN" || fail "n09 candidate SMF replacement did not associate"
    for i in $(seq 1 2500); do
        [ "$(jget 4 '*' state)" = "5" ] && [ "$(jget 3 '*' http_status)" = "204" ] && break
        sleep 0.01
    done
    ocs_snap n09-final
    journal_summary n09-final
    eq "$(jget 2 1 state)" "5" "n09 candidate completes replayed original Update"
    eq "$(jget 2 1 http_status)" "200" "n09 original Update replay HTTP 200"
    eq "$(jget 2 2 used)" "56" "n09 candidate settles real UPF tail 56"
    eq "$(jget 3 '*' http_status)" "204" "n09 candidate real Release HTTP 204"
    eq "$(sval n09-final bal.used)" "980" "n09 final ledger used 980"
    eq "$(sval n09-final bal.reserved)" "0" "n09 final ledger reserved 0"
    eq "$(sval n09-final bal.available)" "99020" "n09 final ledger available"
    eq "$(sval n09-final resv_settled)" "3" "n09 all three reservations settled"
    eq "$(sval n09-final session.state)" "closed" "n09 session closed"
    eq "$(jget 4 '*' recovery_class)" "8" "n09 recovery class recovered"
    kill "$FIXTURE_PID" 2>/dev/null || true
    sleep 0.2
    kill -9 "$FIXTURE_PID" 2>/dev/null || true
    ;;

n07)
    start_ocs clean || { fail "n07 OCS start"; EXIT_RC=1; exit 1; }
    nchf_body "$W/n07-create.json" 0 0 1000
    nchf_post "/nchf-convergedcharging/v3/chargingdata" "$W/n07-create.json"
    eq "$NCHF_CODE" "201" "n07 Create HTTP 201"
    REF=$(awk 'tolower($1)=="location:" {print $2}' "$W/nchf.hdr" | tr -d '\r' | awk -F/ '{print $NF}')
    eq "${#REF}" "32" "n07 durable ChargingDataRef length"
    ocs_snap n07-create
    eq "$(sval n07-create bal.used)" "0" "n07 Create no debit"
    eq "$(sval n07-create bal.reserved)" "1000" "n07 Create reserves 1000"
    nchf_body "$W/n07-update.json" 1 400 1000
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF" "$W/n07-update.json"
    eq "$NCHF_CODE" "200" "n07 Update HTTP 200"
    ocs_snap n07-update
    eq "$(sval n07-update bal.used)" "400" "n07 Update debits 400 once"
    eq "$(sval n07-update bal.reserved)" "1000" "n07 Update target reservation 1000"
    eq "$(sval n07-update usage_count)" "1" "n07 one Update usage row"
    UP_ID=$(oval n07-update 2 1 id)
    UP_FP=$(oval n07-update 2 1 fp)
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF" "$W/n07-update.json"
    eq "$NCHF_CODE" "200" "n07 exact Update replay HTTP 200"
    ocs_snap n07-update-replay
    cmp -s "$W/snap-n07-update.json" "$W/snap-n07-update-replay.json" \
        && pass "n07 exact Update replay changes no ledger/outcome/usage/token" \
        || fail "n07 exact Update replay mutated durable state"
    nchf_body "$W/n07-update-conflict.json" 1 401 1000
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF" "$W/n07-update-conflict.json"
    eq "$NCHF_CODE" "400" "n07 Update identity conflict refused"
    eq "$(nchf_cause)" "REQUEST_IDENTITY_CONFLICT" "n07 Update conflict explicit cause"
    ocs_snap n07-update-conflict
    cmp -s "$W/snap-n07-update.json" "$W/snap-n07-update-conflict.json" \
        && pass "n07 Update conflict leaves ledger/outcome/usage/token unchanged" \
        || fail "n07 Update conflict mutated durable state"
    eq "$(oval n07-update-conflict 2 1 id)" "$UP_ID" "n07 Update conflict preserves original outcome id"
    eq "$(oval n07-update-conflict 2 1 fp)" "$UP_FP" "n07 Update conflict preserves original fingerprint"
    nchf_body "$W/n07-update-stale.json" 0 400 1000
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF" "$W/n07-update-stale.json"
    eq "$NCHF_CODE" "400" "n07 stale Update sequence refused"
    eq "$(nchf_cause)" "STALE_INVOCATION_SEQUENCE_NUMBER" "n07 stale Update explicit cause"
    ocs_snap n07-update-stale
    cmp -s "$W/snap-n07-update.json" "$W/snap-n07-update-stale.json" \
        && pass "n07 stale Update has no financial or outcome effect" \
        || fail "n07 stale Update mutated durable state"
    nchf_body "$W/n07-release.json" 2 0 0
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF/release" "$W/n07-release.json"
    eq "$NCHF_CODE" "204" "n07 Release HTTP 204"
    ocs_snap n07-release
    eq "$(sval n07-release bal.used)" "400" "n07 Release final used 400"
    eq "$(sval n07-release bal.reserved)" "0" "n07 Release returns reservation"
    eq "$(sval n07-release bal.available)" "99600" "n07 Release final available 99600"
    eq "$(sval n07-release usage_count)" "2" "n07 Update and Release usage rows"
    eq "$(sval n07-release usage_sum)" "400" "n07 usage sum 400"
    eq "$(sval n07-release resv_settled)" "2" "n07 two settled reservations"
    eq "$(sval n07-release session.state)" "closed" "n07 charging session closed"
    RE_ID=$(oval n07-release 3 2 id)
    RE_FP=$(oval n07-release 3 2 fp)
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF/release" "$W/n07-release.json"
    eq "$NCHF_CODE" "204" "n07 exact Release replay HTTP 204"
    ocs_snap n07-release-replay
    cmp -s "$W/snap-n07-release.json" "$W/snap-n07-release-replay.json" \
        && pass "n07 repeated Release does not change balance or state" \
        || fail "n07 repeated Release changed balance or state"
    nchf_body "$W/n07-release-conflict.json" 2 10 0
    nchf_post "/nchf-convergedcharging/v3/chargingdata/$REF/release" "$W/n07-release-conflict.json"
    eq "$NCHF_CODE" "400" "n07 Release identity conflict refused"
    eq "$(nchf_cause)" "REQUEST_IDENTITY_CONFLICT" "n07 Release conflict explicit cause"
    ocs_snap n07-release-conflict
    cmp -s "$W/snap-n07-release.json" "$W/snap-n07-release-conflict.json" \
        && pass "n07 Release conflict leaves settled state unchanged" \
        || fail "n07 Release conflict mutated durable state"
    eq "$(oval n07-release-conflict 3 2 id)" "$RE_ID" "n07 Release conflict preserves outcome id"
    eq "$(oval n07-release-conflict 3 2 fp)" "$RE_FP" "n07 Release conflict preserves fingerprint"
    eq "$(jcount 1)" "0" "n07 no SMF Create operation generated by direct CHF probes"
    if grep -aqE '\[nchf\] (Create|Update|Release) queued' "$W/smf.log"; then
        fail "n07 direct CHF conflict changed SMF/PFCP path"
    else
        pass "n07 no SMF/PFCP update from synthetic conflict probes"
    fi
    ;;

*)
    fail "unknown case $CASE"
    EXIT_RC=1
    ;;
esac

echo
echo "nchf-update-recovery: case=$CASE passed=$PASS failed=$FAIL"
[ "$FAIL" = "0" ] || EXIT_RC=1
exit "$EXIT_RC"
