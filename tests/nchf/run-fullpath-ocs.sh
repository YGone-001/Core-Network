#!/bin/bash
set -u
ROOT=/usr/local/src/xcloud-5gs
W=${QFX_WORKDIR:-/tmp/nchf-fullpath}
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
# Wait briefly for the terminal Release journal state before teardown.
for i in $(seq 1 100); do
  python3 - "$W/journal/charging.journal" <<'PY' && break
import struct, json, sys, os
p=sys.argv[1]
if not os.path.exists(p): raise SystemExit(1)
d=open(p,'rb').read(); off=0; latest={}
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln; latest[o['op_id']]=o
rel=[o for o in latest.values() if o.get('op_type')==3]
sys.exit(0 if rel and sorted(rel,key=lambda x:x.get('created_at',0))[-1].get('state') in (5,8,10,11,12,13) else 1)
PY
  sleep 0.05
done
echo "=== journal summary ==="
python3 - "$W/journal/charging.journal" <<'PY'
import struct,json,sys,os
p=sys.argv[1]
if not os.path.exists(p):
    print('no journal'); raise SystemExit
d=open(p,'rb').read(); off=0
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln])
    if o.get('op_type') in (1,2,3):
        print((o.get('op_type'),o.get('state'),o.get('outcome_note'),o.get('used'),o.get('ul_octets'),o.get('dl_octets'),o.get('granted'),o.get('pfcp_ur_seqn'),o.get('pfcp_ur_seqn_valid')))
    off+=32+ln
PY
echo "=== db balance ==="
mongosh "mongodb://127.0.0.1:27017/ocs_nchf_e2e" --quiet --eval 'var b=db.ocs_balances.findOne({imsi:"999700000021309"}); print("BAL total="+b.data_total+" used="+b.data_used+" reserved="+b.data_reserved+" avail="+b.data_available); print("RES="+db.ocs_reservations.countDocuments({imsi:"999700000021309"})+" states="+JSON.stringify(db.ocs_reservations.aggregate([{$group:{_id:"$state",n:{$sum:1}}}]).toArray())); print("USAGE="+db.ocs_usage_records.countDocuments({imsi:"999700000021309"})); print("USED_SUM="+JSON.stringify(db.ocs_usage_records.aggregate([{$match:{imsi:"999700000021309"}},{$group:{_id:null,sum:{$sum:"$used_octets"}}}]).toArray()));' 2>&1
