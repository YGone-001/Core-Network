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



CASE=${CASE:-read-error}
FIXTURE=${READ_FIXTURE:-}
if [ -z "$FIXTURE" ]; then
  FIXTURE="$W/fixture.journal"
  python3 - "$FIXTURE" <<'PY'
import hashlib, json, struct, sys, zlib
out_path = sys.argv[1]
with open(out_path, "wb") as f:
    for i in range(12):
        oid = hashlib.sha256(("fixture-op-%d" % i).encode()).hexdigest()
        o = {
            "schema_version": 2, "op_id": oid, "op_type": 4, "state": 7,
            "outcome_note": "fixture_record_%d" % i, "used": str(i + 1),
            "charging_session_id": "",
            "created_at": str(1797911842 + i), "updated_at": str(1797911842 + i),
        }
        js = json.dumps(o, separators=(",", ":")).encode()
        hdr = b"SMFJ" + bytes([2, 1, 0, 0]) + struct.pack(">I", len(js)) + \
              struct.pack(">I", zlib.crc32(js) & 0xffffffff) + \
              struct.pack(">Q", i + 1) + struct.pack(">Q", 1797911842 + i)
        f.write(hdr + js)
PY
fi
cp "$FIXTURE" "$W/journal/charging.journal"
VALID_BYTES=$(stat -c '%s' "$W/journal/charging.journal")
VALID_HASH=$(sha256sum "$W/journal/charging.journal" | awk '{print $1}')
if [ "$CASE" = "torn-tail" ]; then
    printf 'SMFJ\002\001' >> "$W/journal/charging.journal"
fi
BEFORE_BYTES=$(stat -c '%s' "$W/journal/charging.journal")
BEFORE_HASH=$(sha256sum "$W/journal/charging.journal" | awk '{print $1}')
echo "CASE=$CASE FIXTURE=$FIXTURE VALID_BYTES=$VALID_BYTES VALID_HASH=$VALID_HASH BEFORE_BYTES=$BEFORE_BYTES BEFORE_HASH=$BEFORE_HASH"

start_nf nrf
sleep 1
start_nf scp
sleep 1
start_ocs_clean || { echo "OCS_START_FAILED"; exit 1; }
start_bin upf "$UPF_BIN"
if [ "$CASE" = "read-error" ]; then
    SMF_TEST_JOURNAL_FAULT_READ=error SMF_TEST_JOURNAL_FAULT_READ_SKIP=2 SMF_TEST_JOURNAL_FAULT_READ_TIMES=1 \
    start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
elif [ "$CASE" = "short-read" ]; then
    SMF_TEST_JOURNAL_FAULT_READ=short SMF_TEST_JOURNAL_FAULT_READ_SKIP=2 SMF_TEST_JOURNAL_FAULT_READ_TIMES=1 \
    start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
elif [ "$CASE" = "torn-tail" ]; then
    start_bin smf "$SMF_BIN"
    SMF_PID=$LAST_PID
else
    echo "unknown CASE $CASE"; exit 2
fi
sleep 3
PASS=0; FAIL=0
pass(){ echo "PASS  $1"; PASS=$((PASS + 1)); }
fail(){ echo "FAIL  $1"; FAIL=$((FAIL + 1)); }
eq(){ if [ "$1" = "$2" ]; then pass "$3"; else fail "$3 (expected $2, got $1)"; fi; }
has(){ grep -aqE -- "$1" "$W/smf.log" && pass "$2" || fail "$2 (pattern $1)"; }
ALIVE=0
kill -0 "$SMF_PID" 2>/dev/null && ALIVE=1
AFTER_BYTES=$(stat -c '%s' "$W/journal/charging.journal")
AFTER_HASH=$(sha256sum "$W/journal/charging.journal" | awk '{print $1}')
echo "SMF_ALIVE=$ALIVE AFTER_BYTES=$AFTER_BYTES AFTER_HASH=$AFTER_HASH"
echo "SMF_LOG:"
grep -aE '\[journal\]|smf-journal-fault|\[nchf\]|Configuration|FAILED|ERROR' "$W/smf.log" | tail -40
case "$CASE" in
  read-error)
    eq "$ALIVE" "0" "read I/O error blocks SMF startup"
    eq "$BEFORE_BYTES" "$AFTER_BYTES" "read error preserves journal byte length"
    eq "$BEFORE_HASH" "$AFTER_HASH" "read error preserves journal bytes including valid suffix"
    has 'failed to load' "loader reports load failure"
    has 'read error reading header' "loader exposes underlying read error" ;;
  short-read)
    eq "$ALIVE" "1" "short read retried and SMF starts"
    eq "$BEFORE_BYTES" "$AFTER_BYTES" "short read preserves journal byte length"
    eq "$BEFORE_HASH" "$AFTER_HASH" "short read preserves journal bytes including valid suffix"
    has 'opened .*records=12' "all 12 records loaded after short-read retry" ;;
  torn-tail)
    eq "$ALIVE" "1" "torn trailing frame does not block SMF startup"
    eq "$AFTER_BYTES" "$VALID_BYTES" "genuine torn tail truncated to valid file length"
    eq "$AFTER_HASH" "$VALID_HASH" "genuine torn tail truncation preserves valid prefix bytes"
    has 'opened .*records=12' "valid multi-record journal remains loaded after torn tail"
    has 'truncat' "loader reports truncated tail recovery" ;;
esac
echo "journal-read-gate-$CASE: $PASS passed, $FAIL failed"
[ "$FAIL" = "0" ]
