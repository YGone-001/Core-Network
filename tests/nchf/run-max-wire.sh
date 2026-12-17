#!/bin/bash
set -u
W=${MW_WORKDIR:-/tmp/maxwire}
RULES=${MOCK_RULES_FILE:?set MOCK_RULES_FILE}
MOCK_PORT=${MOCK_PORT:-7777}
SPEC=${MEASURE_SPEC:?set MEASURE_SPEC}
UR_SEQ=${UR_SEQ:-1}
HQ=$(dirname "$0")
EV=/usr/local/src/xcloud-5gs/tests/nchf
UPF_BIN=${QFX_UPF_BIN:-/usr/local/src/xcloud-5gs/build/src/upf/upfd}
SMF_BIN=${QFX_SMF_BIN:-/usr/local/src/xcloud-5gs/build/src/smf/smfd}
rm -rf "$W"; mkdir -p "$W/journal"
cp "$RULES" "$W/mock.rules"
ip link set lo up
ip -6 addr add 2001:db8::4/128 dev lo 2>/dev/null || true
ip -6 addr add 2001:db8::7/128 dev lo 2>/dev/null || true
ip tuntap add name ogstun mode tun 2>/dev/null || true
ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null || true
ip link set ogstun up
D=$W/mongo; mkdir -p "$D"
mongod --dbpath "$D" --bind_ip 127.0.0.1 --port 27017 --nounixsocket --logpath "$W/mongo.log" --fork >/dev/null 2>&1 || { echo mongo_fail; exit 1; }
python3 - "$W" "$MOCK_PORT" <<'PY'
import sys
w,port=sys.argv[1],sys.argv[2]
src='/usr/local/src/xcloud-5gs/build/configs/vonr.yaml'
s=open(src).read(); out=[]
for ln in s.splitlines():
    out.append(ln)
    if ln=='smf:':
        out.append('  charging:')
        out.append('    path: gy')
        out.append('    journal_dir: %s/journal' % w)
        out.append('    dnn_paths:')
        out.append('      - internet')
        out.append('    nchf:')
        out.append('      uri: http://127.0.0.1:%s' % port)
        out.append('      timeout_ms: 1000')
        out.append('      retries: 1')
        out.append('      initial_grant_bytes: 1000000')
        out.append('      rating_group: 1001')
    if ln=='nrf:':
        out.append('  serving:')
        out.append('    - plmn_id:')
        out.append('        mcc: 999')
        out.append('        mnc: 70')
open(w+'/vonr.yaml','w').write('\n'.join(out)+'\n')
PY
export LD_LIBRARY_PATH=$(python3 -c "import json;d=json.load(open('/usr/local/src/xcloud-5gs/build/meson-info/intro-tests.json'));print(d[4]['env']['LD_LIBRARY_PATH'])")
cd /usr/local/src/xcloud-5gs
PIDS=""
start_nf(){ local n=$1; shift; setsid "./build/src/$n/${n}d" -c "$W/vonr.yaml" -e info </dev/null >>"$W/$n.log" 2>&1 & PIDS="$PIDS $!"; }
start_bin(){ local n=$1; local b=$2; shift 2; setsid "$b" -c "$W/vonr.yaml" -e info </dev/null >>"$W/$n.log" 2>&1 & PIDS="$PIDS $!"; }
cleanup(){
  for p in $PIDS; do kill -TERM $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  for p in $(cat "$W/mock.pid" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  sleep 0.3
  for p in $PIDS; do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  mongod --dbpath "$D" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT
: > "$W/mock_chf.log"
MOCK_BIN=${MOCK_BIN:-/usr/local/src/xcloud-5gs/build/tests/vonr/mock_chf}
if [ ! -x "$MOCK_BIN" ] || [ "$EV/mock_chf.c" -nt "$MOCK_BIN" ]; then
  gcc -O2 -o "$MOCK_BIN" "$EV/mock_chf.c" -lnghttp2 || { echo mock_build_fail; exit 1; }
fi
setsid "$MOCK_BIN" "$W/mock.rules" "$W/mock_chf.log" "$MOCK_PORT" </dev/null >>"$W/mock_chf.out" 2>&1 &
echo $! > "$W/mock.pid"
sleep 0.3
start_nf nrf; sleep 0.7; start_nf scp; sleep 0.7
start_bin upf "$UPF_BIN"; start_bin smf "$SMF_BIN"
start_nf amf; start_nf ausf; start_nf udm; start_nf pcf; start_nf nssf; start_nf bsf; start_nf udr
sleep 3.5
export NCHF_EXTERNAL_NFS=1
FIXTURE_OUT="$W/fixture.log"
QFX_UL_COUNT=0 QFX_HOLD_MS=8000 timeout 30 /usr/local/src/xcloud-5gs/build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1 &
FPID=$!
# wait for completed CREATE in journal
for i in $(seq 1 200); do
  if [ -f "$W/journal/charging.journal" ] && python3 - "$W/journal/charging.journal" <<'PY'
import struct,json,sys,os
p=sys.argv[1]; d=open(p,'rb').read(); off=0; ok=False
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln
    if o.get('op_type')==1 and o.get('state')==5 and o.get('pfcp_cp_seid'):
        ok=True
sys.exit(0 if ok else 1)
PY
  then break; fi
  sleep 0.05
done
INFO=$(python3 - "$W/journal/charging.journal" <<'PY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0; last=None
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln
    if o.get('op_type')==1 and o.get('state')==5 and o.get('pfcp_cp_seid'):
        last=o
if not last: print('NONE'); raise SystemExit(1)
print('%d %d %d' % (int(last.get('pfcp_cp_seid') or 0), int(last.get('pfcp_up_seid') or 0), int(last.get('urr_id') or 1)))
PY
)
CPSEID=$(echo $INFO | awk '{print $1}')
UPSEID=$(echo $INFO | awk '{print $2}')
URRID=$(echo $INFO | awk '{print $3}')
echo "INFO cp_seid=$CPSEID up_seid=$UPSEID urr_id=$URRID"
# kill real UPF to free 127.0.0.7:8805; SMF keeps session context
UPFPID=$(ps -eo pid,args | grep -F -- "-c $W/vonr.yaml" | awk '/src\/upf\/upfd/ && !/awk/ {print $1; exit}')
echo "KILL_UPF pid=$UPFPID"
[ -n "$UPFPID" ] && kill -9 $UPFPID 2>/dev/null || true
sleep 0.3
python3 "$EV/pfcp_send_report.py" 127.0.0.4 127.0.0.7 "$CPSEID" "$URRID" "$UR_SEQ" "$SPEC"
echo "INJECT_RC=$?"
sleep 1.2
echo "=== mock log ==="
cat "$W/mock_chf.log"
echo "=== smf log ==="
grep -aE '\[Nchf|\[nchf\]|unsupported volume|UNRESOLVED|usage_range|recovery|Session Report|ERROR' "$W/smf.log" | tail -120
echo "=== journal ops ==="
python3 - "$W/journal/charging.journal" <<'PY'
import struct,json,sys
p=sys.argv[1]; d=open(p,'rb').read(); off=0
while off+32<=len(d):
    if d[off:off+4]!=b'SMFJ': break
    ln=struct.unpack('>I',d[off+8:off+12])[0]
    if off+32+ln>len(d): break
    o=json.loads(d[off+32:off+32+ln]); off+=32+ln
    if o.get('op_type') in (1,2,3,4,5,6):
        print(json.dumps({k:o.get(k) for k in ('op_type','state','outcome_note','used','ul_octets','dl_octets','granted','result_code','http_status','pfcp_ur_seqn','recovery_class','recovery_stage','pfcp_cp_seid','pfcp_up_seid','urr_id')},sort_keys=True))
PY
if [ "${MW_RELOAD:-0}" = "1" ]; then
  SMFPID=$(ps -eo pid,args | grep -F -- "-c $W/vonr.yaml" | awk '/src\/smf\/smfd/ && !/awk/ {print $1; exit}')
  echo "RELOAD_TEST kill_smf=${SMFPID:-none}"
  [ -n "${SMFPID:-}" ] && kill -9 "$SMFPID" 2>/dev/null || true
  sleep 0.3
  setsid "$SMF_BIN" -c "$W/vonr.yaml" -e info </dev/null >>"$W/smf-reload.log" 2>&1 &
  RLPID=$!
  sleep 1.5
  echo "=== smf reload log ==="
  grep -aE 'journal|recovery|parse|ERROR|Invalid' "$W/smf-reload.log" | tail -40
  for p in $(ps -eo pid,args | grep -F -- "-c $W/vonr.yaml" | awk '/src\/smf\/smfd/ && !/awk/ {print $1}'); do kill -9 $p 2>/dev/null || true; done
  kill -9 $RLPID 2>/dev/null || true
fi
kill -9 $FPID 2>/dev/null || true
wait $FPID 2>/dev/null || true