#!/bin/bash
set -u
BOUNDARY=${BOUNDARY:?set BOUNDARY}; W=${CRASH_WORKDIR:-/tmp/crash-$BOUNDARY}; export W
PLAN_QUOTA=${PLAN_QUOTA:-100000}
INITIAL_GRANT=${INITIAL_GRANT:-$PLAN_QUOTA}
UPF_BIN=${QFX_UPF_BIN:-/usr/local/src/xcloud-5gs/build/src/upf/upfd}
SMF_BIN=${QFX_SMF_BIN:-/usr/local/src/xcloud-5gs/build/src/smf/smfd}
rm -rf "$W"; mkdir -p "$W/journal"
ip link set lo up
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
src='/usr/local/src/xcloud-5gs/build/configs/vonr.yaml'
s=open(src).read()
out=[]
section=''
in_pfcp=False
for ln in s.splitlines():
    out.append(ln)
    if ln and not ln.startswith(' ') and ln.endswith(':'):
        section=ln.strip()[:-1]
        in_pfcp=False
    if section=='upf' and ln.strip()=='pfcp:':
        in_pfcp=True
    if section=='upf' and in_pfcp and ln.strip()=='- address: 127.0.0.7' and adv:
        out.append('        advertise: %s' % adv)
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
export SMF_TEST_FAILPOINT="$BOUNDARY"
start_bin upf "$UPF_BIN"
start_bin smf "$SMF_BIN"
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
db.ocs_balances.insertOne({imsi:'999700000021309', data_total:NumberLong('1000000'), data_used:NumberLong('0'), data_reserved:NumberLong('0'), data_available:NumberLong('1000000'), version:NumberInt(1)});
db.ocs_tariff_plans.insertOne({plan_id:'nchf_plan', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), rules:[{rule_id:'r1', apn:'internet', rating_group:NumberInt(1001), unit:'octets', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), charging_type:'data_volume'}]});
" >/dev/null 2>&1

export NCHF_EXTERNAL_NFS=1
SMF_PID1=$(ps -eo pid,args | grep -F -- "-c $W/vonr.yaml" | awk '/src\/smf\/smfd/ && !/awk/ {print $1; exit}')
echo "SMF_BEFORE=$SMF_PID1"
timeout 30 /usr/local/src/xcloud-5gs/build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$W/fixture.log" 2>&1 &
FPID=$!
HIT=0
for i in $(seq 1 300); do
  if grep -aq "\[smf-journal-failpoint\] $BOUNDARY" "$W/smf.log" 2>/dev/null; then HIT=1; break; fi
  kill -0 "$SMF_PID1" 2>/dev/null || { HIT=1; break; }
  sleep 0.05
done
sleep 0.2
kill -9 "$FPID" 2>/dev/null || true
kill -9 "$SMF_PID1" 2>/dev/null || true
wait "$FPID" 2>/dev/null || true
echo "FAILPOINT_HIT=$HIT boundary=$BOUNDARY"
echo "=== journal before restart ==="
python3 - "$W/journal/charging.journal" <<'PY'
import struct,json,sys,os
p=sys.argv[1]
if not os.path.exists(p): print('no journal'); raise SystemExit
d=open(p,'rb').read(); off=0
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln])
    if o.get('op_type') in (1,2,3):
        print((o.get('op_type'),o.get('state'),o.get('outcome_note'),o.get('used'),o.get('ul_octets'),o.get('dl_octets'),o.get('granted'),o.get('ref','')[:8]))
    off+=32+ln
PY
echo "=== db before restart ==="
mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval 'var b=db.ocs_balances.findOne({imsi:"999700000021309"}); print("PRE_BAL total="+b.data_total+" used="+b.data_used+" reserved="+b.data_reserved+" avail="+b.data_available); print("PRE_RES="+db.ocs_reservations.countDocuments({imsi:"999700000021309"})+" states="+JSON.stringify(db.ocs_reservations.aggregate([{$group:{_id:"$state",n:{$sum:1}}}]).toArray()));' 2>&1
if [ -n "${CRASH_EDIT_CMD:-}" ]; then eval "$CRASH_EDIT_CMD"; fi
unset SMF_TEST_FAILPOINT
setsid ./build/src/smf/smfd -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf-restart.log" 2>&1 &
RPID=$!
for i in $(seq 1 200); do
  grep -aqE '\[recovery\] (COMPLETED|UNRESOLVED)|\[journal\] recovery finished|\[recovery\] no pending' "$W/smf-restart.log" 2>/dev/null && break
  sleep 0.1
done
sleep 1
echo "=== smf restart log ==="
grep -aE '\[recovery\]|\[journal\]|recovery|UNRESOLVED|COMPLETED|ERROR' "$W/smf-restart.log" | tail -60
echo "=== upf tail ==="
grep -aE 'RETAIN|DELETION|Session Report|Deletion|Query URR|quota' "$W/upf.log" | tail -30
echo "=== ocs financial ==="
grep -aE 'reserve_quota|settle_reservation|operation retired' "$W/ocs.log" | tail -40
echo "=== db after restart ==="
mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval 'var b=db.ocs_balances.findOne({imsi:"999700000021309"}); print("BAL total="+b.data_total+" used="+b.data_used+" reserved="+b.data_reserved+" avail="+b.data_available); print("RES="+db.ocs_reservations.countDocuments({imsi:"999700000021309"})+" states="+JSON.stringify(db.ocs_reservations.aggregate([{$group:{_id:"$state",n:{$sum:1}}}]).toArray())); print("USE="+db.ocs_usage_records.countDocuments({imsi:"999700000021309"}));' 2>&1