#!/bin/bash
set -u
W=${HQ_WORKDIR:-/tmp/hq}
RULES=${MOCK_RULES_FILE:?set MOCK_RULES_FILE}
MOCK_PORT=${MOCK_PORT:-7777}
INITIAL_GRANT=${INITIAL_GRANT:-1000}
SMF_TIMEOUT_MS=${SMF_TIMEOUT_MS:-1000}
SMF_RETRIES=${SMF_RETRIES:-1}
TESTS=/usr/local/src/xcloud-5gs/tests/nchf
EV=$TESTS
MOCK_BIN=${MOCK_BIN:-/usr/local/src/xcloud-5gs/build/tests/vonr/mock_chf}
if [ ! -x "$MOCK_BIN" ] || [ "$TESTS/mock_chf.c" -nt "$MOCK_BIN" ]; then
  gcc -O2 -o "$MOCK_BIN" "$TESTS/mock_chf.c" -lnghttp2 || { echo mock_build_fail; exit 1; }
fi
UPF_BIN=${QFX_UPF_BIN:-/usr/local/src/xcloud-5gs/build/src/upf/upfd}
SMF_BIN=${QFX_SMF_BIN:-/usr/local/src/xcloud-5gs/build/src/smf/smfd}
rm -rf "$W"; mkdir -p "$W/journal"
cp "$RULES" "$W/mock.rules"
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

python3 - "$W" "$INITIAL_GRANT" "$SMF_TIMEOUT_MS" "$SMF_RETRIES" "$MOCK_PORT" <<'PY'
import sys
w, initg, tmo, retries, port = sys.argv[1:6]
src='/usr/local/src/xcloud-5gs/build/configs/vonr.yaml'
s=open(src).read()
out=[]
for ln in s.splitlines():
    out.append(ln)
    if ln == 'smf:':
        out.append('  charging:')
        out.append('    path: gy')
        out.append('    journal_dir: %s/journal' % w)
        out.append('    dnn_paths:')
        out.append('      - internet')
        out.append('    nchf:')
        out.append('      uri: http://127.0.0.1:%s' % port)
        out.append('      timeout_ms: %s' % tmo)
        out.append('      retries: %s' % retries)
        out.append('      initial_grant_bytes: %s' % initg)
        out.append('      rating_group: 1001')
    if ln == 'nrf:':
        out.append('  serving:')
        out.append('    - plmn_id:')
        out.append('        mcc: 999')
        out.append('        mnc: 70')
open(w + '/vonr.yaml','w').write('\n'.join(out)+'\n')
PY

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
  for p in $(cat "$W/mock.pid" 2>/dev/null); do kill -TERM $p 2>/dev/null; done
  sleep 0.4
  for p in $PIDS; do kill -KILL $p 2>/dev/null; done
  for p in $(pgrep -f -- "-c $W/vonr.yaml" 2>/dev/null); do kill -KILL $p 2>/dev/null; done
  mongod --dbpath "$D" --shutdown >/dev/null 2>&1 || true
}
trap cleanup EXIT

: > "$W/mock_chf.log"
setsid "$MOCK_BIN" "$W/mock.rules" "$W/mock_chf.log" "$MOCK_PORT" </dev/null >>"$W/mock_chf.out" 2>&1 &
echo $! > "$W/mock.pid"
sleep 0.3

start_nf nrf
sleep 0.7
start_nf scp
sleep 0.7
start_bin upf "$UPF_BIN"
start_bin smf "$SMF_BIN"
start_nf amf
start_nf ausf
start_nf udm
start_nf pcf
start_nf nssf
start_nf bsf
start_nf udr

if command -v tcpdump >/dev/null 2>&1; then
  timeout 60 tcpdump -i any -nn -s 0 -U -w "$W/hq.pcap" 'port 8805 or port 7777 or port 2152' >/dev/null 2>&1 &
  TCPDUMP_BG=$!
  timeout 60 tcpdump -i ogstun -nn -s 0 -U -w "$W/ogstun.pcap" >/dev/null 2>&1 &
  TCPDUMP_OG=$!
fi
sleep ${QFX_NF_WAIT:-4}

export NCHF_EXTERNAL_NFS=1
rm -f "$W/ready.flag" "$W/go.flag"
FIXTURE_OUT="$W/fixture.log"
if [ -n "${QFX_HOST_DL_COUNT:-}" ] && [ "${QFX_HOST_DL_COUNT}" -gt 0 ] 2>/dev/null; then
  export QFX_HOLD_FILE="$W/ready.flag" QFX_GO_FILE="$W/go.flag"
  timeout 40 /usr/local/src/xcloud-5gs/build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1 &
  FPID=$!
  for i in $(seq 1 300); do
    [ -f "$W/ready.flag" ] && break
    sleep 0.05
  done
  UE_IP=$(grep -aoE 'QFX_READY ue_ip=[0-9.]+' "$FIXTURE_OUT" | tail -1 | cut -d= -f2)
  echo "HOST_DL ue_ip=$UE_IP count=$QFX_HOST_DL_COUNT size=${QFX_HOST_DL_SIZE:-28}"
  python3 - "$UE_IP" "$QFX_HOST_DL_COUNT" "${QFX_HOST_DL_SIZE:-28}" "${QFX_HOST_DL_INTERVAL_MS:-0}" "${QFX_HOST_DL_START_DELAY_MS:-0}" <<'PY'
import socket, sys, time
ip, count, size, interval, start_delay = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
payload_len = max(0, size - 28)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
if start_delay:
    time.sleep(start_delay / 1000.0)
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
  timeout 40 /usr/local/src/xcloud-5gs/build/tests/vonr/quota-fixture -c "$W/vonr.yaml" > "$FIXTURE_OUT" 2>&1
  RC=$?
fi
sleep ${HQ_AFTER_WAIT:-1.5}
echo "FIXTURE_RC=$RC"
echo "=== mock requests/responses ==="
cat "$W/mock_chf.log"
echo "=== smf nchf/quota/pfcp log ==="
grep -aE '\[Nchf|\[nchf\]|pfcp|PFCP|quota|Final|FUI|recovery|UNRESOLVED|ERROR' "$W/smf.log" | tail -120
echo "=== upf quota log ==="
grep -aE 'quota|Query URR|Session Report|Session Deletion|RETAIN|DELETION|Added|Removed|ERROR' "$W/upf.log" | tail -100
echo "=== fixture log ==="
grep -aE 'QFX_|simple-test|PASSED|FAILED|Assertion|ERROR|FATAL' "$FIXTURE_OUT" | tail -40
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
    if o.get('op_type') in (1,2,3,4,5):
        print((o.get('op_type'),o.get('state'),o.get('outcome_note'),o.get('used'),o.get('ul_octets'),o.get('dl_octets'),o.get('granted'),o.get('final_unit'),o.get('result_code'),o.get('http_status'),o.get('pfcp_ur_seqn'),o.get('pfcp_ur_seqn_valid')))
    off+=32+ln
PY
if [ -n "${TCPDUMP_BG:-}" ]; then
  sleep 0.2
  kill $TCPDUMP_BG $TCPDUMP_OG 2>/dev/null || true
  wait $TCPDUMP_BG $TCPDUMP_OG 2>/dev/null || true
  python3 - "$W/ogstun.pcap" "$W/hq.pcap" <<'PY' 2>/dev/null
import sys, struct, os
def summarize(pcap):
    if not os.path.exists(pcap) or os.path.getsize(pcap) < 24:
        return (0, 0, [])
    d = open(pcap,'rb').read()
    magic = struct.unpack('<I', d[:4])[0]
    endian = '<' if magic in (0xa1b2c3d4, 0xa1b23c4d) else '>'
    linktype = struct.unpack(endian+'I', d[20:24])[0]
    off = 24
    lens = []
    total = 0
    n = 0
    while off + 16 <= len(d):
        ts_sec, ts_usec, incl, orig = struct.unpack(endian+'IIII', d[off:off+16])
        off += 16
        pkt = d[off:off+incl]
        off += incl
        n += 1
        off2 = 0
        if linktype == 113:
            proto = struct.unpack('>H', pkt[14:16])[0]
            off2 = 16
            if proto != 0x0800: continue
        elif linktype in (65534, 101):
            off2 = 0
        else:
            if len(pkt) < 14: continue
            etype = struct.unpack('>H', pkt[12:14])[0]
            if etype != 0x0800: continue
            off2 = 14
        if len(pkt) < off2 + 20: continue
        if (pkt[off2] >> 4) != 4: continue
        ihl = (pkt[off2] & 0xf) * 4
        totlen = struct.unpack('>H', pkt[off2+2:off2+4])[0]
        proto = pkt[off2+9]
        if proto == 17 and totlen >= 28:
            sport, dport = struct.unpack('>HH', pkt[off2+ihl:off2+ihl+4])
            if 9999 in (sport, dport) or pkt[off2+16] == 10:
                lens.append(totlen); total += totlen
    return (n, total, lens)
for p in sys.argv[1:]:
    n, total, lens = summarize(p)
    print('PCAP %s packets=%d inner_ip_bytes=%d inner_sizes=%s' % (p, n, total, lens[:80]))
PY
fi
