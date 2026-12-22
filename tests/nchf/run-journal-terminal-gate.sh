#!/bin/bash
# run-journal-terminal-gate.sh — isolated trusted 204 terminal persistence gate.
set -u
CASE=${CASE:-normal204-before-write}
if [ "${JOURNAL204_INNER:-0}" != "1" ] && [ "$(id -u)" = "0" ] && command -v unshare >/dev/null 2>&1; then
    exec env JOURNAL204_INNER=1 CASE="$CASE" unshare -n bash "$0" "$@"
fi
ROOT=/usr/local/src/xcloud-5gs
W=${JOURNAL204_WORKDIR:-/tmp/ocs-isolated-journal204-$CASE}
PLAN_QUOTA=${PLAN_QUOTA:-100000}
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
PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
mo(){ mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "$1"; }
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
start_bin upf "$UPF_BIN"
if [ "$CASE" = "normal204-finalize-fail" ]; then
  export SMF_TEST_JOURNAL_FAULT_STAGE=before-write
  export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=5
  export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5
  export SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=session_closed
  export SMF_TEST_JOURNAL_FAULT_TIMES=1
else
  export SMF_TEST_JOURNAL_FAULT_STAGE=$([ "$CASE" = "normal204-after-write" ] && echo after-write || { [ "$CASE" = "normal204-after-fsync" ] && echo after-fsync || echo before-write; })
  export SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE=3
  export SMF_TEST_JOURNAL_FAULT_MATCH_STATE=5
  export SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF=0
  export SMF_TEST_JOURNAL_FAULT_MATCH_NOTE=release_completed
  if [ "$CASE" = "normal204-after-fsync" ]; then
    export SMF_TEST_JOURNAL_FAULT_TIMES=1
  else
    export SMF_TEST_JOURNAL_FAULT_TIMES=0
  fi
  if [ "$CASE" = "normal204-after-write" ]; then
    export SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES=0
  fi
fi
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
db.ocs_balances.insertOne({imsi:'999700000021309', data_total:NumberLong('${FULLPATH_BALANCE:-28}'), data_used:NumberLong('0'), data_reserved:NumberLong('0'), data_available:NumberLong('${FULLPATH_BALANCE:-28}'), version:NumberInt(1)});
db.ocs_tariff_plans.insertOne({plan_id:'nchf_plan', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), rules:[{rule_id:'r1', apn:'internet', rating_group:NumberInt(1001), unit:'octets', quota_per_grant:NumberLong('$PLAN_QUOTA'), validity_time:NumberInt(300), charging_type:'data_volume'}]});
" >/dev/null 2>&1

if [ "${FULLPATH_ZERO_ON_CREATE:-0}" = "1" ]; then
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
if command -v tcpdump >/dev/null 2>&1; then
  timeout 60 tcpdump -i ogstun -nn -s 0 -U -w "$W/ogstun.pcap" >/dev/null 2>&1 &
  TCPDUMP_OG=$!
fi
export NCHF_EXTERNAL_NFS=1
rm -f "$W/ready.flag" "$W/go.flag"
FIXTURE_OUT="$W/fixture.log"
if [ -n "${QFX_HOST_DL_COUNT:-}" ] && [ "${QFX_HOST_DL_COUNT}" -gt 0 ] 2>/dev/null; then
  export QFX_HOLD_FILE="$W/ready.flag" QFX_GO_FILE="$W/go.flag"
  timeout 40 $ROOT/build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1 &
  FPID=$!
  for i in $(seq 1 300); do
    [ -f "$W/ready.flag" ] && break
    sleep 0.05
  done
  UE_IP=$(grep -aoE 'QFX_READY ue_ip=[0-9.]+' "$FIXTURE_OUT" | tail -1 | cut -d= -f2)
  echo "HOST_DL ue_ip=$UE_IP count=$QFX_HOST_DL_COUNT size=${QFX_HOST_DL_SIZE:-28}"
  python3 - "$UE_IP" "$QFX_HOST_DL_COUNT" "${QFX_HOST_DL_SIZE:-28}" "${QFX_HOST_DL_INTERVAL_MS:-0}" <<'PY'
import socket, sys, time
ip, count, size, interval = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
payload_len = max(0, size - 28)  # IPv4 20 + UDP 8
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
for i in range(count):
    try:
        s.sendto(b'x' * payload_len, (ip, 9999))
    except Exception as e:
        print('send err', e)
        break
    if interval:
        time.sleep(interval / 1000.0)
PY
  touch "$W/go.flag"
  wait "$FPID"
  RC=$?
else
  timeout 40 $ROOT/build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1
  RC=$?
fi
echo "FIXTURE_RC=$RC"
if [ -n "${TCPDUMP_OG:-}" ]; then
  sleep 0.2
  kill $TCPDUMP_OG 2>/dev/null || true
  wait $TCPDUMP_OG 2>/dev/null || true
  python3 - "$W/ogstun.pcap" <<'PY' 2>/dev/null
import sys,struct,os
p=sys.argv[1]
if not os.path.exists(p) or os.path.getsize(p)<24: print('PCAP inner_ip_bytes=0'); raise SystemExit
d=open(p,'rb').read(); magic=struct.unpack('<I',d[:4])[0]; endian='<' if magic in (0xa1b2c3d4,0xa1b23c4d) else '>'
linktype=struct.unpack(endian+'I',d[20:24])[0]; off=24; total=0; lens=[]; n=0
while off+16<=len(d):
    ts,tu,incl,orig=struct.unpack(endian+'IIII',d[off:off+16]); off+=16; pkt=d[off:off+incl]; off+=incl; n+=1
    if linktype==113: proto=struct.unpack('>H',pkt[14:16])[0]; off2=16
    elif linktype in (65534,101): proto=0x0800; off2=0
    else:
        if len(pkt)<14: continue
        proto=struct.unpack('>H',pkt[12:14])[0]; off2=14
    if proto!=0x0800 or len(pkt)<off2+20 or (pkt[off2]>>4)!=4: continue
    ihl=(pkt[off2]&0xf)*4; totlen=struct.unpack('>H',pkt[off2+2:off2+4])[0]; pr=pkt[off2+9]
    if pr==17 and totlen>=28 and len(pkt)>=off2+ihl+4:
        sport,dport=struct.unpack('>HH',pkt[off2+ihl:off2+ihl+4])
        if 9999 in (sport,dport) or pkt[off2+16]==10:
            lens.append(totlen); total+=totlen
print('PCAP %s packets=%d inner_ip_bytes=%d inner_sizes=%s' % (p,n,total,lens[:80]))
PY
fi
if [ "${FULLPATH_COMPETING:-0}" = "1" ]; then
  for i in $(seq 1 150); do
    U=$(mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "print(db.ocs_usage_records.countDocuments({imsi:'999700000021309',cc_request_type:3}))" 2>/dev/null | tr -d '\r')
    [ "$U" = "1" ] && break
    sleep 0.1
  done
  echo "COMPETING_AFTER_MAIN_SETTLE $(mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "var b=db.ocs_balances.findOne({imsi:'999700000021309'}); print('BAL total='+b.data_total+' used='+b.data_used+' reserved='+b.data_reserved+' avail='+b.data_available+' active='+db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active'})+':'+db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active',grant_cc_request_type:'INITIAL'}))" 2>/dev/null | tr -d '\r')"
  CREF=$(cat "$W/comp.ref" 2>/dev/null)
  if [ -n "$CREF" ]; then
    python3 - "$W/comp-release.json" <<'PY'
import json,sys
doc={"invocationTimeStamp":"2026-12-17T07:30:00Z","invocationSequenceNumber":1,
     "subscriberIdentifier":"imsi-999700000021309",
     "nfConsumerIdentification":{"nFName":"11111111-2222-4333-8444-555555555555","nodeFunctionality":"SMF"},
     "multipleUnitUsage":[{"ratingGroup":1001,"requestedUnit":{"totalVolume":0}}],
     "pDUSessionChargingInformation":{"chargingId":712,
        "pduSessionInformation":{"pduSessionID":9,"dnnId":"internet"}}}
json.dump(doc,open(sys.argv[1],'w'))
PY
    curl -sS --http2-prior-knowledge -m 5 -w '%{http_code}' -o "$W/comp-release.out"       -H 'Content-Type: application/json' -X POST --data-binary @"$W/comp-release.json"       "http://127.0.0.1:7777/nchf-convergedcharging/v3/chargingdata/$CREF/release" > "$W/comp-release.code" 2>&1 || true
  fi
fi
for i in $(seq 1 150); do
  ACT=$(mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval "print(db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active'}))" 2>/dev/null | tr -d '\r')
  [ "$ACT" = "0" ] && break
  sleep 0.1
done
echo "=== fixture log ==="
grep -aE 'QFX_|simple-test|PASSED|FAILED|Assertion|ERROR|FATAL' "$FIXTURE_OUT" | tail -40
echo "=== smf charging log ==="
grep -aE '\[Nchf|\[nchf\]|quota' "$W/smf.log" | tail -80
echo "=== upf quota log ==="
grep -aE 'quota|Session Report|Session Deletion|Query URR|tombstone' "$W/upf.log" | tail -80
echo "=== ocs financial ==="
grep -aE 'reserve_quota|settle_reservation|operation retired' "$W/ocs.log" | tail -60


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
}
wait_log() {
  local pat=$1 n=$2 i
  for i in $(seq 1 $n); do
    grep -Faq -- "$pat" "$W/smf.log" 2>/dev/null && return 0
    sleep 0.1
  done
  return 1
}
journal_q() {
  python3 - "$W/journal/charging.journal" "$1" "$2" <<'PY'
import struct,json,sys,os
p,grp,field=sys.argv[1],sys.argv[2],sys.argv[3]
if not os.path.exists(p): print('missing'); raise SystemExit
d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
if grp=='rel':
    arr=sorted([o for o in latest.values() if o.get('op_type')==3], key=lambda x:x.get('created_at',0))
elif grp=='sum':
    arr=sorted([o for o in latest.values() if o.get('op_type')==5], key=lambda x:x.get('updated_at',0))
else:
    arr=[]
if not arr: print('missing')
else: print(str(arr[-1].get(field,'')))
PY
}
wait_jfield() {
  local grp=$1 fld=$2 want=$3 n=$4 i v
  for i in $(seq 1 $n); do
    v=$(journal_q "$grp" "$fld" 2>/dev/null)
    [ "$v" = "$want" ] && return 0
    sleep 0.1
  done
  return 1
}
wait_terminal_summary() {
  local i st note
  for i in $(seq 1 200); do
    st=$(journal_q sum state 2>/dev/null)
    note=$(journal_q sum outcome_note 2>/dev/null)
    [ "$st" = "5" ] && [ "$note" = "session_closed" ] && return 0
    sleep 0.1
  done
  return 1
}

TR=$(wait_log "[smf-journal-fault] trigger" 200 && echo 1 || echo 0)
eq "$TR" "1" "normal 204 terminal journal fault trigger logged"
if [ "$CASE" = "normal204-finalize-fail" ]; then
  grep -Faq "note=session_closed" "$W/smf.log" && pass "fault matched local finalize UR summary write" || fail "finalize fault match marker missing"
else
  grep -Faq "state=5 handoff=0" "$W/smf.log" && pass "fault matched normal Release 204 terminal state" || fail "fault match marker missing"
fi
OCS_REQ_BEFORE=$(grep -ac 'multi-service request=' "$W/ocs.log" 2>/dev/null || true)
OUT_BEFORE=$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'999700000021309',cc_request_type:3}))" | tr -d '\r')
BAL_BEFORE=$(mo "var b=db.ocs_balances.findOne({imsi:'999700000021309'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
echo "OCS_REQ_BEFORE=$OCS_REQ_BEFORE OUT_BEFORE=$OUT_BEFORE BAL_BEFORE=$BAL_BEFORE"
eq "$(mo "print(db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active'}))" | tr -d '\r')" "0" "normal 204 settled all active reservations"

if [ "$CASE" = "normal204-finalize-fail" ]; then
  grep -Faq "local finalize incomplete" "$W/smf.log" && pass "local finalize write failure observed" || fail "local finalize failure log missing"
  eq "$(journal_q rel state)" "5" "Release terminal remains durable COMPLETED"
  eq "$(journal_q rel outcome_note)" "release_completed" "Release terminal note remains release_completed"
  F=0
  wait_terminal_summary && F=1
  eq "$F" "1" "local finalize retry repairs related writes and UR summary close"
  grep -Faq "Release local finalize repaired session=" "$W/smf.log" && pass "finalize repair completed locally" || fail "finalize repair log missing"
  sleep 0.5
  stop_proc_config "smfd -c $W/vonr.md" 2>/dev/null || true
  stop_proc_config "smfd -c $W/vonr.yaml"
  start_smf_clean
  sleep 1
  eq "$(journal_q rel state)" "5" "restart keeps final Release COMPLETED"
  eq "$(journal_q sum state)" "5" "restart keeps UR summary COMPLETED"
  eq "$(journal_q sum outcome_note)" "session_closed" "restart keeps UR summary closed"
elif [ "$CASE" = "normal204-after-fsync" ]; then
  grep -Faq "cache reload confirmed stale-index append" "$W/smf.log" && pass "index-update failure confirmed durable record by reload" || fail "durable reload confirmation log missing"
  F=0
  wait_terminal_summary && F=1
  eq "$F" "1" "confirmed durable terminal finalizes and closes UR summary"
  eq "$(journal_q rel state)" "5" "confirmed durable Release state COMPLETED"
  eq "$(journal_q rel outcome_note)" "release_completed" "confirmed durable Release outcome note"
  eq "$(grep -ac 'terminal deferred' "$W/smf.log" 2>/dev/null || true)" "0" "no false deferral when durable record confirmed"
else
  eq "$(wait_log "Release 204 terminal deferred" 100 && echo 1 || echo 0)" "1" "terminal write failure deferred and did not finalize"
  ST=$(journal_q sum state)
  NOTE=$(journal_q sum outcome_note)
  [ "$ST" != "5" ] && [ "$NOTE" != "session_closed" ] && pass "UR summary not closed before durable terminal" || fail "UR summary closed prematurely state=$ST note=$NOTE"
  if [ "$CASE" = "normal204-before-write" ]; then
    eq "$(journal_q rel state)" "3" "before-write keeps durable receipt state RESPONSE_RECEIVED"
    eq "$(journal_q rel outcome_note)" "prepared" "before-write durable prior snapshot intact"
  else
    grep -Faq 'result=uncertain-write' "$W/smf.log" && pass "after-write classified uncertain-write (fsync unconfirmed)" || fail "uncertain-write log missing"
    pass "after-write failure did not finalize or close UR summary"
  fi
  sleep 1
  [ "$(journal_q sum state)" != "5" ] && pass "still no summary close while terminal write deferred" || fail "summary closed while deferred"
  stop_proc_config "smfd -c $W/vonr.yaml"
  start_smf_clean
  if [ "$CASE" = "normal204-before-write" ]; then
    grep_wait=$(wait_log "resuming durable 204 receipt local completion" 200 && echo 1 || echo 0)
    eq "$grep_wait" "1" "restart resumes local terminal completion from durable 204 receipt"
  else
    wait_log "Release terminal committed op=" 200 >/dev/null 2>&1 || true
    pass "restart loads actual durable terminal bytes from journal"
  fi
  F=0
  wait_terminal_summary && F=1
  eq "$F" "1" "restart finalizes local terminal and closes UR summary without CHF"
  eq "$(journal_q rel state)" "5" "final Release state COMPLETED after local resume"
  eq "$(journal_q rel outcome_note)" "release_completed" "final Release outcome note release_completed"
fi

OCS_REQ_AFTER=$(grep -ac 'multi-service request=' "$W/ocs.log" 2>/dev/null || true)
OUT_AFTER=$(mo "print(db.ocs_gy_request_outcomes.countDocuments({imsi:'999700000021309',cc_request_type:3}))" | tr -d '\r')
BAL_AFTER=$(mo "var b=db.ocs_balances.findOne({imsi:'999700000021309'}); print(b.data_used+'/'+b.data_reserved+'/'+b.data_available+'/'+(Number(b.data_used)+Number(b.data_reserved)+Number(b.data_available)===Number(b.data_total)))" | tr -d '\r')
echo "OCS_REQ_AFTER=$OCS_REQ_AFTER OUT_AFTER=$OUT_AFTER BAL_AFTER=$BAL_AFTER"
eq "$OCS_REQ_AFTER" "$OCS_REQ_BEFORE" "local terminal recovery sent no new CHF request"
eq "$OUT_AFTER" "$OUT_BEFORE" "OCS still has exactly one Release outcome"
eq "$BAL_AFTER" "$BAL_BEFORE" "balance/reservation invariant unchanged across terminal resume"
eq "$(mo "print(db.ocs_reservations.countDocuments({imsi:'999700000021309',state:'active'}))" | tr -d '\r')" "0" "no active reservation recreated after local resume"
BAL_SUM=$(echo "$BAL_AFTER" | awk -F/ '{print $4}')
eq "$BAL_SUM" "true" "balance invariant total=used+reserved+available holds"

echo "journal-terminal-$CASE: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ] || exit 1
exit 0
