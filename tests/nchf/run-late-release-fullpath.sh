#!/bin/bash
set -u
ROOT=/usr/local/src/xcloud-5gs
W=${LATE_WORKDIR:-/tmp/nchf-late-fullpath}
PLAN_QUOTA=${PLAN_QUOTA:-1800}
INITIAL_GRANT=${INITIAL_GRANT:-$PLAN_QUOTA}
UPF_BIN=${QFX_UPF_BIN:-/usr/local/src/xcloud-5gs/build/src/upf/upfd}
SMF_BIN=${QFX_SMF_BIN:-/usr/local/src/xcloud-5gs/build/src/smf/smfd}
rm -rf "$W"; mkdir -p "$W/journal"
ip link set lo up
ip -6 addr add 2001:db8::4/128 dev lo 2>/dev/null || true
ip -6 addr add 2001:db8::7/128 dev lo 2>/dev/null || true
ip tuntap add name ogstun mode tun 2>/dev/null || true
ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null || true
ip addr add 2001:db8:cafe::1/48 dev ogstun 2>/dev/null || true
ip link set ogstun up
iptables -A INPUT -i ogstun -p udp --dport 9999 -j DROP 2>/dev/null || true
D=$W/mongo; mkdir -p "$D"
mongod --dbpath "$D" --bind_ip 127.0.0.1 --port 27017 --nounixsocket --logpath "$W/mongo.log" --fork >/dev/null 2>&1 || { echo mongo_fail; exit 1; }

python3 - "$W" "$PLAN_QUOTA" "$INITIAL_GRANT" <<'PY'
import sys, os
w, plan, initg = sys.argv[1], sys.argv[2], sys.argv[3]
adv = os.environ.get('QFX_UPF_ADVERTISE', '')
ipv6 = os.environ.get('QFX_IPV6', '') == '1'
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
    extra=[]
    if ipv6 and section=='smf' and sub=='pfcp' and subsub=='server' and ln.strip()=='- address: 127.0.0.4':
        extra.append('      - address: 2001:db8::4')
    if ipv6 and section=='smf' and sub=='pfcp' and subsub=='client' and ln.strip()=='- address: 127.0.0.7':
        extra.append('        - address: 2001:db8::7')
    if ipv6 and section=='upf' and sub=='pfcp' and subsub=='server' and ln.strip()=='- address: 127.0.0.7':
        extra.append('      - address: 2001:db8::7')
    out.append(line)
    if section=='upf' and sub=='pfcp' and ln.strip()=='- address: 127.0.0.7' and adv:
        out.append('        advertise: %s' % adv)
    if section=='upf' and sub=='pfcp' and ln.strip()=='- address: 2001:db8::7' and adv:
        out.append('        advertise: %s' % adv)
    out.extend(extra)
    if ln == 'smf:':
        out.append('  charging:')
        out.append('    path: gy')
        out.append('    journal_dir: %s/journal' % w)
        out.append('    dnn_paths:')
        out.append('      - internet')
        out.append('    nchf:')
        out.append('      scp_uri: http://127.0.0.200:7777')
        out.append('      timeout_ms: 3000')
        out.append('      retries: 2')
        out.append('      initial_grant_bytes: %s' % initg)
        out.append('      rating_group: 1001')
    if ln == 'nrf:':
        out.append('  serving:')
        out.append('    - plmn_id:')
        out.append('        mcc: 999')
        out.append('        mnc: 70')
open(w + '/vonr.yaml','w').write('\n'.join(out)+'\n')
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
db_uri: mongodb://127.0.0.1:27017/ocs_nchf_e2e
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

export LD_LIBRARY_PATH=$(python3 -c "import json;d=json.load(open('/usr/local/src/xcloud-5gs/build/meson-info/intro-tests.json'));print(d[4]['env']['LD_LIBRARY_PATH'])")
cd /usr/local/src/xcloud-5gs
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
  sleep 0.4
  for p in $PIDS; do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/ocs.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  mongod --dbpath "$D" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT

start_nf nrf
sleep 1
start_nf scp
sleep 1
start_bin upf "$UPF_BIN"
export SMF_TEST_FAILPOINT=before-dispatch-release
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

cd /usr/local/src/xcloud-gnc-ocs/install-isolated/bin || exit 1
setsid ./ocsd -c "$W/ocs.yaml" </dev/null >>"$W/ocsd.out" 2>&1 &
OCSPID=$!
echo $OCSPID > "$W/ocsd.pid"
cd /usr/local/src/xcloud-5gs
for i in $(seq 1 40); do
  curl -sf -m 1 http://127.0.0.1:9091/chf-info >/dev/null 2>&1 && break
  sleep 0.25
done
REG=0
for i in $(seq 1 40); do
  J=$(curl -s -m 1 http://127.0.0.1:9091/chf-info)
  echo "$J" | grep -q '"nrfRegistration":true' && { REG=1; break; }
  sleep 0.25
done
echo "CHF_REG=$REG"

mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "
db.ocs_subscribers.deleteMany({imsi:'999700000021309'});
db.ocs_balances.deleteMany({imsi:'999700000021309'});
db.ocs_sessions.deleteMany({imsi:'999700000021309'});
db.ocs_reservations.deleteMany({imsi:'999700000021309'});
db.ocs_usage_records.deleteMany({imsi:'999700000021309'});
db.ocs_gy_allocations.deleteMany({imsi:'999700000021309'});
db.ocs_gy_request_outcomes.deleteMany({imsi:'999700000021309'});
db.ocs_tariff_plans.deleteMany({plan_id:'nchf_plan'});
db.ocs_subscribers.insertOne({imsi:'999700000021309', msisdn:'999000000000', status:'active', plan_id:'nchf_plan'});
db.ocs_balances.insertOne({imsi:'999700000021309', data_total:NumberLong('${FULLPATH_BALANCE:-10000}'), data_used:NumberLong('0'), data_reserved:NumberLong('0'), data_available:NumberLong('${FULLPATH_BALANCE:-10000}'), version:NumberInt(1)});
db.ocs_tariff_plans.insertOne({plan_id:'nchf_plan', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), rules:[{rule_id:'r1', apn:'internet', rating_group:NumberInt(1001), unit:'octets', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), charging_type:'data_volume'}]});
" >/dev/null 2>&1

if [ "${FULLPATH_ZERO_ON_CREATE:-1}" = "1" ]; then
  (
    for i in $(seq 1 500); do
      ACT=$(mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "print(db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active',grant_cc_request_type:'INITIAL'}))" 2>/dev/null | tr -d '\r')
      if [ "$ACT" = "1" ]; then
        if [ "${FULLPATH_COMPETING:-0}" = "1" ]; then
          python3 - "$W/comp-create.json" <<'PY'
import json,sys
doc={"invocationTimeStamp":"2026-12-17T07:30:00Z","invocationSequenceNumber":0,
     "subscriberIdentifier":"imsi-999700000021309",
     "nfConsumerIdentification":{"nFName":"11111111-2222-4333-8444-555555555555","nodeFunctionality":"SMF"},
     "multipleUnitUsage":[{"ratingGroup":1001,"requestedUnit":{"totalVolume":1800}}],
     "pDUSessionChargingInformation":{"chargingId":712,
        "pduSessionInformation":{"pduSessionID":9,"dnnId":"internet"}}}
json.dump(doc,open(sys.argv[1],'w'))
PY
          curl -sS --http2-prior-knowledge -m 5 -o "$W/comp-create.out" -D "$W/comp-create.hdr"             -H 'Content-Type: application/json' -X POST --data-binary @"$W/comp-create.json"             "http://127.0.0.1:7777/nchf-convergedcharging/v3/chargingdata" >/dev/null 2>&1 || true
          grep -i '^location:' "$W/comp-create.hdr" | tr -d '\r' | awk '{print $2}' | awk -F/ '{print $NF}' > "$W/comp.ref"
          echo "COMPETING_CREATED ref=$(cat "$W/comp.ref" 2>/dev/null) body=$(cat "$W/comp-create.out" 2>/dev/null)" > "$W/competing.log"
        fi
        mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "db.ocs_tariff_plans.updateOne({plan_id:'nchf_plan'},{\$set:{quota_per_grant:NumberLong('0'),'rules.0.quota_per_grant':NumberLong('0')}})" >/dev/null 2>&1
        echo "POLICY_ZEROED" > "$W/policy.zeroed"
        break
      fi
      sleep 0.02
    done
  ) &
fi

export NCHF_EXTERNAL_NFS=1
FIXTURE_OUT="$W/fixture.log"
export QFX_UL_COUNT="${QFX_UL_COUNT:-64}"
export QFX_UL_SIZE="${QFX_UL_SIZE:-28}"
export QFX_UL_INTERVAL_MS="${QFX_UL_INTERVAL_MS:-15}"
timeout 40 "$ROOT/build/tests/vonr/quota-fixture" -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1 &
FPID=$!

PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
mo(){ mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "$1"; }

DEAD=0
for i in $(seq 1 300); do
    if grep -aq 'before-dispatch-release' "$W/smf.log" 2>/dev/null; then
        if ! kill -0 "$SMF_PID" 2>/dev/null; then DEAD=1; break; fi
    fi
    sleep 0.05
done
eq "$DEAD" "1" "SMF died at Release before-dispatch failpoint"
kill "$FPID" 2>/dev/null || true
wait "$FPID" 2>/dev/null || true
grep -aq 'before-dispatch-release' "$W/smf.log" && pass "failpoint marker present" || fail "failpoint marker missing"

python3 - "$W/journal/charging.journal" > "$W/pre-crash-journal.txt" <<'PY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
rel=[o for o in latest.values() if o.get('op_type')==3]
upd=[o for o in latest.values() if o.get('op_type')==2]
print('update_count=%d release_count=%d'%(len(upd),len(rel)))
if rel:
    r=sorted(rel,key=lambda x:x.get('created_at',0))[-1]
    print('release_state=%s release_used=%s release_seq=%s note=%s'%(r.get('state'),r.get('used'),r.get('seq'),r.get('outcome_note')))
    open(p+'.tail','w').write(str(r.get('used')))
PY
cat "$W/pre-crash-journal.txt"
TAIL="$(cat "$W/journal/charging.journal.tail" 2>/dev/null || echo 0)"
eq "$(python3 -c 'print(1 if int("'"$TAIL"'" or 0)>0 else 0)')" "1" "prepared Release carries nonzero final usage tail"
BAL_BEFORE="$(mo "var b=db.ocs_balances.findOne({imsi:'999700000021309'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available)")"
echo "pre-cleanup balance=$BAL_BEFORE tail=$TAIL"
grep -aq 'hold reservation created' "$W/ocs.log" && pass "real OCS created HOLD before cleanup" || fail "OCS HOLD creation missing"

kill -TERM "$OCSPID" 2>/dev/null || true
for i in $(seq 1 50); do kill -0 "$OCSPID" 2>/dev/null || break; sleep 0.1; done
kill -KILL "$OCSPID" 2>/dev/null || true
OLD="$(date -u -d '3 hours ago' +%FT%TZ)"
mo "db.ocs_sessions.updateMany({imsi:'999700000021309'},{\$set:{started_at:'$OLD',last_update_at:'$OLD'}})" >/dev/null
cd /usr/local/src/xcloud-gnc-ocs/install-isolated/bin
setsid ./ocsd -c "$W/ocs.yaml" </dev/null >>"$W/ocsd.out" 2>&1 &
OCSPID=$!
cd "$ROOT"
CLOSED=0
for i in $(seq 1 200); do
    st="$(mo "print(db.ocs_sessions.findOne({imsi:'999700000021309'}).state)")"
    [ "$st" = "closed" ] && { CLOSED=1; break; }
    sleep 0.1
done
eq "$CLOSED" "1" "OCS stale cleanup closed session"
BAL_CLEAN="$(mo "var b=db.ocs_balances.findOne({imsi:'999700000021309'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available)")"
eq "$(mo "var h=db.ocs_reservations.findOne({imsi:'999700000021309',grant_cc_request_type:'HOLD'}); print(h.state+'/'+h.hold_state+'/'+h.final_usage_missing)")" \
   "settled/released_without_final_usage/true" "HOLD released as missing-final-usage"
eq "$(echo "$BAL_CLEAN" | awk -F/ '{print $2}')" "0" "cleanup returned unspent reserved credit"
U="$(echo "$BAL_CLEAN" | awk -F/ '{print $1}')"

unset SMF_TEST_FAILPOINT
cd "$ROOT"
export LD_LIBRARY_PATH="$(python3 -c "import json;d=json.load(open('/usr/local/src/xcloud-5gs/build/meson-info/intro-tests.json'));print(d[4]['env']['LD_LIBRARY_PATH'])")"
start_bin smf "$SMF_BIN"
SMF2_PID=$LAST_PID
REC=0
for i in $(seq 1 300); do
    if python3 - "$W/journal/charging.journal" <<'PY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
recs=[o for o in latest.values() if o.get('op_type')==4 and o.get('state')==10 and o.get('recovery_class')==11]
sys.exit(0 if recs else 1)
PY
    then REC=1; break; fi
    sleep 0.1
done
eq "$REC" "1" "SMF recovery recorded UNRESOLVED exposure for late Release"

python3 - "$W/journal/charging.journal" "$TAIL" > "$W/post-recovery-journal.txt" <<'PY'
import struct,json,sys
p=sys.argv[1]; tail=sys.argv[2]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
rel=[o for o in latest.values() if o.get('op_type')==3]
recent=sorted(rel,key=lambda x:x.get('updated_at',0))[-1] if rel else None
recs=[o for o in latest.values() if o.get('op_type')==4 and o.get('state')==10]
print('release', {k:recent.get(k) for k in ['state','outcome_note','http_status','used','ul_octets','dl_octets','result_code']} if recent else None)
print('recovery', [{k:o.get(k) for k in ['recovery_class','outcome_note','used','ul_octets','dl_octets','http_status']} for o in recs[-3:]])
ok = recent is not None and recent.get('state')==10 and recent.get('outcome_note')=='release_final_usage_unresolved' and int(recent.get('used') or 0)==int(tail or 0) and any(int(o.get('used') or 0)==int(tail or 0) and o.get('outcome_note')=='release_final_usage_unresolved' for o in recs)
sys.exit(0 if ok else 1)
PY
cat "$W/post-recovery-journal.txt"
python3 - "$W/journal/charging.journal" "$TAIL" <<'PY' && pass "SMF journal state/note/usage preserve tail" || fail "SMF journal state/note/usage mismatch"
import struct,json,sys
p=sys.argv[1]; tail=sys.argv[2]; d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
rel=[o for o in latest.values() if o.get('op_type')==3]
recent=sorted(rel,key=lambda x:x.get('updated_at',0))[-1] if rel else None
recs=[o for o in latest.values() if o.get('op_type')==4 and o.get('state')==10]
ok = recent is not None and recent.get('state')==10 and recent.get('outcome_note')=='release_final_usage_unresolved' and int(recent.get('used') or 0)==int(tail or 0) and any(int(o.get('used') or 0)==int(tail or 0) and o.get('outcome_note')=='release_final_usage_unresolved' for o in recs)
sys.exit(0 if ok else 1)
PY
grep -aq 'FINAL_USAGE_UNRESOLVED_AFTER_RELEASE' "$W/ocs.log" && pass "OCS refused late Release with explicit unresolved cause" || fail "OCS unresolved cause missing"
grep -aq 'UNRESOLVED .*note=release_final_usage_unresolved' "$W/smf.log" && pass "SMF log reports UNRESOLVED final usage" || fail "SMF UNRESOLVED log missing"
eq "$(mo "var o=db.ocs_gy_request_outcomes.findOne({imsi:'999700000021309',cc_request_type:3}); print(o.groups[0].used_octets+'/'+o.groups[0].outcome_note+'/'+o.cca_result)")" \
   "$TAIL/final_usage_unresolved_after_release/5012" "OCS durable outcome preserves reported tail"
BAL_TOTAL="${FULLPATH_BALANCE:-10000}"
BAL_AFTER="$(mo "var b=db.ocs_balances.findOne({imsi:'999700000021309'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))")"
eq "$BAL_AFTER" "$U/0/$((BAL_TOTAL - U))/true" "late Release never debits balance after cleanup"
eq "$(mo "print(db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active'}))")" "0" "no active reservation left"

echo "late-release-fullpath: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ] || exit 1
exit 0
