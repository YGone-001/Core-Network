#!/bin/bash
# =============================================================================
# UE Monitor - Real-time 5G/IMS Registration, Call & Cause Value Monitor
# =============================================================================
# Monitors:
#   1. AMF log (NGAP events: Registration, Context Release, Paging, etc.)
#   2. SMF log (PDU Session events, QoS updates)
#   3. PCF log (Rx/PCC events)
#   4. OCS log (Diameter Gy/Ro charging events)
#   5. tshark NGAP capture (decoded cause values)
#
# Usage: ./ue-monitor.sh [IMSI_PATTERN]
#   IMSI_PATTERN: grep pattern for IMSI (default: "00101000000000[12]")
#
# Features:
#   - PENDING_SUCI_UE mechanism: links SUCI to subsequent NGAP events
#   - Buffered release events: waits for SUCI before printing full release info
#   - tshark background capture: real-time NGAP cause value decoding
#   - Periodic statistics: registration/release/paging counters
#   - ANR detection: automatic neighbor relation events
#   - SD/NSSAI parsing: network slice information
# =============================================================================

set -uo pipefail

# --- Configuration ---
IMSI_PATTERN="${1:-00101000000000[12]}"
AMF_LOG="/usr/local/src/xcloud-5gs/install/var/log/xcloud/amf.log"
SMF_LOG="/usr/local/src/xcloud-5gs/install/var/log/xcloud/smf.log"
PCF_LOG="/usr/local/src/xcloud-5gs/install/var/log/xcloud/pcf.log"
OCS_LOG="/usr/local/src/xcloud-5gs/install/var/log/xcloud/ocs.log"
NGAP_PCAP_IFACE="eno1"
NGAP_PCAP_PORT="38412"
STATS_INTERVAL=300  # 5 minutes

# --- UE Definitions ---
declare -A UE_SUPI UE_MSISDN
UE_SUPI[001]="417010000000001"; UE_MSISDN[001]="963932000001"
UE_SUPI[004]="417010000000004"; UE_MSISDN[004]="963932000004"

# --- State tracking ---
declare -A UE_STATE        # IMSI -> ONLINE/OFFLINE
declare -A UE_LAST_REG     # IMSI -> last registration timestamp
declare -A UE_LAST_REL     # IMSI -> last release timestamp
declare -A UE_RAN_ID       # IMSI -> RAN_UE_NGAP_ID
declare -A UE_AMF_ID       # IMSI -> AMF_UE_NGAP_ID
declare -A UE_GMM          # UE -> 5GMM state
declare -A UE_CM           # UE -> CM state (IDLE/CONNECTED)
declare -A UE_PDU          # UE -> PDU session state
declare -A UE_IP           # UE -> IP address
declare -A UE_CONN_TS      # UE -> connection start epoch ms
declare -A UE_LAST_REL_CAUSE  # UE -> last release cause (group:value)

STATS_REG_COUNT=0
STATS_REL_COUNT=0
STATS_GNB_REL_COUNT=0
STATS_PAGING_COUNT=0
STATS_PAGING_SUCCESS=0
STATS_SERVICE_REQ=0
STATS_START=$(date +%s)

# --- PENDING_SUCI_UE mechanism ---
# Links SUCI parsed from InitialUEMessage to subsequent NGAP events
# that don't contain SUCI (e.g. RAN/AMF IDs, Service Request)
_LAST_SUCI_UE=""
PENDING_SUCI_UE=""
PENDING_INITIAL=0

# --- Buffered release event ---
# Printed when SUCI arrives, so we know which UE the release belongs to
_REL_BUF_ACTION=""
_REL_BUF_TS=""
_REL_BUF_RAN=""
_REL_BUF_AMF=""
_REL_BUF_PENDING=0

# --- Colors ---
R='\033[0;31m'; G='\033[0;32m'; Y='\033[0;33m'; C='\033[0;36m'; M='\033[0;35m'; B='\033[1m'; N='\033[0m'

# --- Helper functions ---
ts() { date "+%m/%d %H:%M:%S.%3N"; }

ue_from_suci() {
    case "$1" in
        *0000000001) echo "001" ;;
        *0000000004) echo "004" ;;
        *) echo "???" ;;
    esac
}

ue_imsi() {
    case "$1" in
        001) echo "417010000000001" ;;
        004) echo "417010000000004" ;;
        *) echo "unknown" ;;
    esac
}

log_event() {
    local category="$1"
    local color="$2"
    shift 2
    printf "${color}%s %-28s %s${N}\n" "$(ts)" "[$category]" "$*"
}

log_info()   { log_event "INFO"         "$C" "$@"; }
log_reg()    { log_event "REGISTRATION" "$G" "$@"; ((STATS_REG_COUNT++)) || true; }
log_release(){ log_event "CONTEXT-REL"  "$R" "$@"; ((STATS_REL_COUNT++)) || true; }
log_gnb_rel(){ log_event "GNB-RELEASE"  "$Y" "$@"; ((STATS_GNB_REL_COUNT++)) || true; }
log_paging() { log_event "PAGING"       "$M" "$@"; }
log_pdu()    { log_event "PDU-SESSION"  "$C" "$@"; }
log_pcf()    { log_event "PCF-RX"       "$C" "$@"; }
log_ocs()    { log_event "OCS"          "$C" "$@"; }
log_anr()    { log_event "ANR"          "$Y" "$@"; }

print_header() {
    local ue="$1" imsi
    imsi=$(ue_imsi "$ue")
    printf "\n${B}${C}==================================================${N}\n"
    printf "${B}${C}UE%s %s${N}\n" "$ue" "$imsi"
    printf "${B}${C}==================================================${N}\n"
}

print_state() {
    local ue="$1"
    printf "  5GMM-State      : %s\n" "${UE_GMM[$ue]:-UNKNOWN}"
    printf "  CM-State        : %s\n" "${UE_CM[$ue]:-IDLE}"
    printf "  PDU-Session     : %s\n" "${UE_PDU[$ue]:-UNKNOWN}"
    printf "  UE-IP           : %s\n" "${UE_IP[$ue]:-N/A}"
}

# --- NGAP Cause decoder ---
decode_ngap_cause_group() {
    case "$1" in
        1) echo "radioNetwork" ;; 2) echo "transport" ;; 3) echo "nas" ;;
        4) echo "protocol" ;; 5) echo "misc" ;; *) echo "unknown($1)" ;;
    esac
}

decode_ngap_cause_radionetwork() {
    case "$1" in
        0)  echo "unspecified" ;; 1)  echo "txnrelocoverall-expiry" ;;
        2)  echo "successful-handover" ;; 3)  echo "release-due-to-ngran-generated-reason" ;;
        4)  echo "release-due-to-5gc-generated-reason" ;; 5)  echo "handover-cancelled" ;;
        6)  echo "partial-handover" ;; 7)  echo "ho-failure-in-target-5GC" ;;
        11) echo "cell-not-available" ;; 13) echo "no-radio-resources-in-target-cell" ;;
        14) echo "unknown-local-UE-NGAP-ID" ;; 15) echo "inconsistent-remote-UE-NGAP-ID" ;;
        20) echo "user-inactivity" ;; 21) echo "radio-connection-with-ue-lost" ;;
        22) echo "radio-resources-not-available" ;; 23) echo "invalid-qos-combination" ;;
        24) echo "failure-in-radio-interface-procedure" ;; 25) echo "interaction-with-other-procedure" ;;
        26) echo "unknown-PDU-session-ID" ;; 34) echo "not-supported-5QI-value" ;;
        36) echo "ims-voice-eps-fallback" ;; 40) echo "ue-in-rrc-inactive-not-reachable" ;;
        41) echo "redirection" ;; 44) echo "release-due-to-cn-detected-mobility" ;;
        46) echo "release-due-to-pre-emption" ;; *)  echo "cause-$1" ;;
    esac
}

decode_ngap_cause_transport() {
    case "$1" in 0) echo "unspecified" ;; 1) echo "transport-resource-unavailable" ;; *) echo "cause-$1" ;; esac
}

decode_ngap_cause_nas() {
    case "$1" in 0) echo "unspecified" ;; 1) echo "normal-release" ;; 2) echo "authentication-failure" ;; 3) echo "deregister" ;; *) echo "cause-$1" ;; esac
}

decode_ngap_cause_protocol() {
    case "$1" in
        0) echo "unspecified" ;; 1) echo "transfer-syntax-error" ;;
        2) echo "abstract-syntax-error-reject" ;; 3) echo "abstract-syntax-error-ignore-and-notify" ;;
        4) echo "message-not-compatible-with-receiver-state" ;; 5) echo "semantic-error" ;;
        6) echo "abstract-syntax-error-falsely-constructed-message" ;; *) echo "cause-$1" ;;
    esac
}

decode_ngap_cause_misc() {
    case "$1" in
        0) echo "unspecified" ;; 1) echo "control-processing-overload" ;;
        2) echo "not-enough-user-plane-processing-resources" ;; 3) echo "hardware-failure" ;;
        4) echo "om-intervention" ;; 5) echo "unknown-PLMN-or-SNPN" ;; *) echo "cause-$1" ;;
    esac
}

decode_cause() {
    local group="$1" cause="$2" group_name cause_name
    group_name=$(decode_ngap_cause_group "$group")
    case "$group" in
        1) cause_name=$(decode_ngap_cause_radionetwork "$cause") ;;
        2) cause_name=$(decode_ngap_cause_transport "$cause") ;;
        3) cause_name=$(decode_ngap_cause_nas "$cause") ;;
        4) cause_name=$(decode_ngap_cause_protocol "$cause") ;;
        5) cause_name=$(decode_ngap_cause_misc "$cause") ;;
        *) cause_name="cause-$cause" ;;
    esac
    echo "${group_name}:${cause_name}"
}

# --- tshark NGAP capture (background) ---
start_ngap_capture() {
    tshark -i "$NGAP_PCAP_IFACE" -f "sctp port $NGAP_PCAP_PORT" \
        -Y "(ngap.procedureCode==41) || (ngap.procedureCode==42)" \
        -V -l 2>/dev/null | while IFS= read -r line; do
        parse_tshark_detail "$line"
    done &
    TSHARK_PID=$!
    echo "[monitor] tshark NGAP capture started (PID: $TSHARK_PID)" >&2
}

# State for parsing tshark verbose output
_TSHARK_MSG=""
_TSHARK_CAUSE_GROUP=""
_TSHARK_CAUSE_VAL=""
_TSHARK_AMF_ID=""
_TSHARK_RAN_ID=""

parse_tshark_detail() {
    local line="$1"

    if echo "$line" | grep -q "UE Context Release Request"; then
        _flush_tshark_msg
        _TSHARK_MSG="Request"
        _TSHARK_CAUSE_GROUP=""; _TSHARK_CAUSE_VAL=""
        _TSHARK_AMF_ID=""; _TSHARK_RAN_ID=""
        return
    elif echo "$line" | grep -q "UE Context Release Command"; then
        _flush_tshark_msg
        _TSHARK_MSG="Command"
        _TSHARK_CAUSE_GROUP=""; _TSHARK_CAUSE_VAL=""
        _TSHARK_AMF_ID=""; _TSHARK_RAN_ID=""
        return
    fi

    [[ -z "$_TSHARK_MSG" ]] && return

    if echo "$line" | grep -qP '^\s+Cause:\s+\w+\s+\((\d+)\)'; then
        _TSHARK_CAUSE_GROUP=$(echo "$line" | grep -oP 'Cause:\s+\K\w+')
        return
    fi

    if echo "$line" | grep -qP '^\s+(radioNetwork|transport|nas|protocol|misc):\s+'; then
        local cause_name cause_num
        cause_name=$(echo "$line" | grep -oP ':\s+\K[a-z\-]+(?=\s+\()')
        cause_num=$(echo "$line" | grep -oP '\((\d+)\)' | tr -d '()')
        _TSHARK_CAUSE_VAL="${cause_name:-cause-$cause_num}"
        return
    fi

    if echo "$line" | grep -qP 'AMF.UE.NGAP.ID.*\d+'; then
        _TSHARK_AMF_ID=$(echo "$line" | grep -oP ':\s+\K\d+' | head -1)
        return
    fi

    if echo "$line" | grep -qP 'RAN.UE.NGAP.ID.*\d+'; then
        _TSHARK_RAN_ID=$(echo "$line" | grep -oP ':\s+\K\d+' | head -1)
        return
    fi
}

_flush_tshark_msg() {
    case "$_TSHARK_MSG" in
        Request)
            printf "${R}%s %-28s NGAP UE Context Release Request (gNB→5GC)${N}\n" "$(ts)" "[NGAP-CAUSE]"
            printf "${R}%s %-28s Initiator: gNB${N}\n" "$(ts)" ""
            printf "${R}%s %-28s Cause Group: %s${N}\n" "$(ts)" "" "$_TSHARK_CAUSE_GROUP"
            printf "${R}%s %-28s Cause Value: ${B}%s${N}\n" "$(ts)" "" "$_TSHARK_CAUSE_VAL"
            [[ -n "$_TSHARK_AMF_ID" ]] && printf "${R}%s %-28s AMF_UE_NGAP_ID=%s${N}\n" "$(ts)" "" "$_TSHARK_AMF_ID"
            [[ -n "$_TSHARK_RAN_ID" ]] && printf "${R}%s %-28s RAN_UE_NGAP_ID=%s${N}\n" "$(ts)" "" "$_TSHARK_RAN_ID"
            ;;
        Command)
            printf "${Y}%s %-28s NGAP UE Context Release Command (5GC→gNB)${N}\n" "$(ts)" "[NGAP-CAUSE]"
            [[ -n "$_TSHARK_AMF_ID" ]] && printf "${Y}%s %-28s AMF_UE_NGAP_ID=%s${N}\n" "$(ts)" "" "$_TSHARK_AMF_ID"
            [[ -n "$_TSHARK_RAN_ID" ]] && printf "${Y}%s %-28s RAN_UE_NGAP_ID=%s${N}\n" "$(ts)" "" "$_TSHARK_RAN_ID"
            ;;
    esac
    _TSHARK_MSG=""
}

# --- Flush buffered release event ---
flush_release() {
    [[ "$_REL_BUF_PENDING" -eq 0 ]] && return
    _REL_BUF_PENDING=0

    local ue="$1"
    print_header "$ue"
    printf "\n${R}${B}%s  UE Context Release${N}\n" "$_REL_BUF_TS"
    if [[ "$_REL_BUF_ACTION" == "2" ]]; then
        printf "  Initiator       : gNB\n"
    else
        printf "  Initiator       : 5GC\n"
    fi
    printf "  Action          : %s\n" "$_REL_BUF_ACTION"
    [[ -n "$_REL_BUF_RAN" ]] && printf "  RAN_UE_NGAP_ID  : %s\n" "$_REL_BUF_RAN"
    [[ -n "$_REL_BUF_AMF" ]] && printf "  AMF_UE_NGAP_ID  : %s\n" "$_REL_BUF_AMF"

    # Connected duration
    if [[ -n "${UE_CONN_TS[$ue]:-}" ]]; then
        local now_ms dur_ms
        now_ms=$(date +%s%3N)
        dur_ms=$((now_ms - UE_CONN_TS[$ue]))
        printf "  Connected       : %d.%03ds\n" $((dur_ms/1000)) $((dur_ms%1000))
        unset UE_CONN_TS[$ue]
    fi

    # Cause (from debug log)
    if [[ -n "${UE_LAST_REL_CAUSE[$ue]:-}" ]]; then
        printf "  Cause-Group     : %s\n" "$(echo "${UE_LAST_REL_CAUSE[$ue]}" | cut -d: -f1)"
        printf "  Cause-Value     : ${B}%s${N}\n" "$(echo "${UE_LAST_REL_CAUSE[$ue]}" | cut -d: -f2)"
    fi

    UE_CM[$ue]="IDLE"
    UE_GMM[$ue]="REGISTERED"

    printf "\n${Y}%s  State${N}\n" "$_REL_BUF_TS"
    print_state "$ue"
}

# --- AMF log parser ---
parse_amf() {
    local line="$1"
    local ts_full
    ts_full=$(echo "$line" | grep -oP '^\d{2}/\d{2} \d{2}:\d{2}:\d{2}\.\d{3}')

    # ── UE Context Release [Action:X] ──
    if echo "$line" | grep -q "UE Context Release \[Action:"; then
        flush_release "${_LAST_SUCI_UE:-}"
        _REL_BUF_ACTION=$(echo "$line" | grep -oP 'Action:\K\d+')
        _REL_BUF_TS="$ts_full"
        _REL_BUF_RAN=""
        _REL_BUF_AMF=""
        _REL_BUF_PENDING=1

        local action
        action=$(echo "$line" | grep -oP 'Action:\K[0-9]+')
        if [[ "$action" == "2" ]]; then
            log_release "UE Context Release [Action:$action] (gNB-initiated)"
        else
            log_release "UE Context Release [Action:$action] (5GC-initiated)"
        fi
        return
    fi

    # ── RAN_UE_NGAP_ID / AMF_UE_NGAP_ID (after Release or after SUCI) ──
    if echo "$line" | grep -qP 'RAN_UE_NGAP_ID\[\d+\].*AMF_UE_NGAP_ID'; then
        local ran amf
        ran=$(echo "$line" | grep -oP 'RAN_UE_NGAP_ID\[\K\d+')
        amf=$(echo "$line" | grep -oP 'AMF_UE_NGAP_ID\[\K\d+')
        local ue="${PENDING_SUCI_UE:-}"
        if [[ -n "$ue" ]]; then
            UE_RAN_ID[$ue]="$ran"
            UE_AMF_ID[$ue]="$amf"
        fi
        if [[ "$_REL_BUF_PENDING" -eq 1 ]]; then
            _REL_BUF_RAN="$ran"
            _REL_BUF_AMF="$amf"
        fi
        log_info "RAN_UE_NGAP_ID=$ran AMF_UE_NGAP_ID=$amf"
        return
    fi

    # ── NGAP Cause (debug level) ──
    if echo "$line" | grep -qP 'Cause\[Group:\d+ Cause:\d+\]'; then
        local gc cc gname cname
        gc=$(echo "$line" | grep -oP 'Group:\K\d+')
        cc=$(echo "$line" | grep -oP 'Cause:\K\d+')
        gname=$(decode_ngap_cause_group "$gc")
        cname=$(decode_cause "$gc" "$cc")
        local ue="${PENDING_SUCI_UE:-}"
        [[ -n "$ue" ]] && UE_LAST_REL_CAUSE[$ue]="${gname}:${cname}"
        log_gnb_rel "NGAP Cause: ${B}${cname}${N} (Group=$gc, Cause=$cc)"
        return
    fi

    # ── SUCI (identifies UE, triggers flush) ──
    if echo "$line" | grep -qP '\[suci-0-417-01-0-0-0-\d+\].*5G-S_GUTI'; then
        local sn ue guti
        sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
        ue=$(ue_from_suci "$sn")
        guti=$(echo "$line" | grep -oP '5G-S_GUTI\[\K[^\]]+')
        [[ -n "$ue" ]] && {
            PENDING_SUCI_UE="$ue"
            _LAST_SUCI_UE="$ue"
            [[ -n "$guti" ]] && log_info "UE$ue 5G-S_GUTI=$guti"
        }
        if [[ "$_REL_BUF_PENDING" -eq 1 ]]; then
            flush_release "$ue"
        fi
        return
    fi

    if echo "$line" | grep -qP 'suci-0-417-01-0-0-0-\d+'; then
        local suci_num ue
        suci_num=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
        ue=$(ue_from_suci "$suci_num")
        PENDING_SUCI_UE="$ue"
        _LAST_SUCI_UE="$ue"
        if [[ "$_REL_BUF_PENDING" -eq 1 ]]; then
            flush_release "$ue"
        fi
        return
    fi

    # ── InitialUEMessage ──
    if echo "$line" | grep -q "InitialUEMessage"; then
        PENDING_INITIAL=1
        log_reg "InitialUEMessage (UE attached)"
        return
    fi

    # ── Registration request ──
    if echo "$line" | grep -q "Registration request"; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -z "$ue" ]] && {
            local imsi
            imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
            [[ -z "$imsi" ]] && imsi=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K[0-9]+')
            ue=$(ue_from_suci "$imsi")
        }
        [[ "$ue" == "???" ]] && return
        print_header "$ue"
        printf "\n${G}%s  NAS Registration Request${N}\n" "$ts_full"
        UE_GMM[$ue]="REGISTERING"
        UE_CM[$ue]="CONNECTED"
        UE_CONN_TS[$ue]=$(date +%s%3N)
        log_reg "Registration Request (UE$ue)"
        return
    fi

    # ── Registration Accept ──
    if echo "$line" | grep -q "Registration Accept"; then
        log_reg "Registration Accept"
        return
    fi

    # ── Registration complete ──
    if echo "$line" | grep -q "Registration complete"; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -z "$ue" ]] && {
            local imsi
            imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
            ue=$(ue_from_suci "$imsi")
        }
        [[ "$ue" == "???" ]] && return
        printf "\n${G}${B}%s  Registration Complete ✓${N}\n" "$ts_full"
        UE_GMM[$ue]="REGISTERED"
        UE_CM[$ue]="CONNECTED"
        print_state "$ue"
        log_reg "Registration Complete (UE$ue)"
        return
    fi

    # ── Service request ──
    if echo "$line" | grep -q "Service request"; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -z "$ue" ]] && {
            local imsi
            imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
            ue=$(ue_from_suci "$imsi")
        }
        [[ "$ue" == "???" ]] && return
        print_header "$ue"
        printf "\n${C}%s  Service Request${N}\n" "$ts_full"
        printf "  gNB -> AMF      : YES\n"
        UE_CM[$ue]="CONNECTED"
        UE_CONN_TS[$ue]=$(date +%s%3N)
        log_reg "Service Request (UE$ue)"
        ((STATS_SERVICE_REQ++)) || true
        return
    fi

    # ── 5GMM cause / reject ──
    if echo "$line" | grep -qP '5GMM cause'; then
        local cause_val
        cause_val=$(echo "$line" | grep -oP '5GMM cause\[\K\d+')
        log_info "5GMM cause=$cause_val"
        return
    fi

    # ── Configuration update ──
    if echo "$line" | grep -q "Configuration update command"; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -n "$ue" ]] && UE_GMM[$ue]="REGISTERED"
        log_info "Configuration Update Command"
        return
    fi

    # ── DNN/PDU Session ──
    if echo "$line" | grep -qP 'DNN\[ims\].*S_NSSAI'; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -n "$ue" ]] && UE_PDU[$ue]="ESTABLISHING"
        local sd nssai
        sd=$(echo "$line" | grep -oP 'SD\[\K[^\]]+')
        nssai=$(echo "$line" | grep -oP 'S_NSSAI\[\K[^\]]+')
        log_pdu "DNN=ims S_NSSAI=${nssai:-?} SD=${sd:-?}"
        return
    fi

    if echo "$line" | grep -qP 'DNN\[internet\].*S_NSSAI'; then
        local sd nssai
        sd=$(echo "$line" | grep -oP 'SD\[\K[^\]]+')
        nssai=$(echo "$line" | grep -oP 'S_NSSAI\[\K[^\]]+')
        log_pdu "DNN=internet S_NSSAI=${nssai:-?} SD=${sd:-?}"
        return
    fi

    # ── PDU Session Modify ──
    if echo "$line" | grep -q "nsmf-pdusession.*modify"; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -n "$ue" ]] && UE_PDU[$ue]="ACTIVE"
        log_pdu "PDU Session Modify"
        return
    fi

    # ── PDU Session Release ──
    if echo "$line" | grep -q "Release SM [Cc]ontext"; then
        local ue="${PENDING_SUCI_UE:-}"
        [[ -n "$ue" ]] && UE_PDU[$ue]="RELEASING"
        log_pdu "PDU Session Release"
        return
    fi

    # ── Paging ──
    if echo "$line" | grep -qi "paging"; then
        if echo "$line" | grep -q "Paging\["; then
            local paging_count
            paging_count=$(echo "$line" | grep -oP 'Paging\[\K[0-9]+')
            log_paging "Paging sent (attempt #$paging_count)"
            ((STATS_PAGING_COUNT++)) || true
        elif echo "$line" | grep -q "Paging success"; then
            log_paging "Paging success"
            ((STATS_PAGING_SUCCESS++)) || true
        else
            printf "\n${M}%s  NGAP Paging${N}\n" "$ts_full"
            printf "  AMF -> gNB      : YES\n"
            ((STATS_PAGING_COUNT++)) || true
        fi
        return
    fi

    # ── ANR (Automatic Neighbor Relation) ──
    if echo "$line" | grep -qi "anr\|neighbor\|xnap"; then
        log_anr "$line"
        return
    fi

    # ── NG Setup ──
    if echo "$line" | grep -q "NG-Setup"; then
        log_info "NG-Setup: $(echo "$line" | grep -oP 'NG-Setup.*')"
        return
    fi
}

# --- SMF log parser ---
parse_smf() {
    local line="$1"
    local ts_full
    ts_full=$(echo "$line" | grep -oP '^\d{2}/\d{2} \d{2}:\d{2}:\d{2}\.\d{3}')

    if echo "$line" | grep -q "PDU Session"; then
        if echo "$line" | grep -q "Establishment\|Create"; then
            log_pdu "PDU Session Establishment"
        elif echo "$line" | grep -q "Release\|Delete"; then
            log_pdu "PDU Session Release"
        fi
        return
    fi

    if echo "$line" | grep -q "Received QosData from PCF"; then
        local qos_info
        qos_info=$(echo "$line" | grep -oP 'qos_id=\S+.*')
        log_pdu "QoS from PCF: $qos_info"
        return
    fi

    if echo "$line" | grep -q "PCC Rule after QoS update"; then
        local pcc_info
        pcc_info=$(echo "$line" | grep -oP 'id=\S+.*')
        log_pdu "PCC Rule: $pcc_info"
        return
    fi

    if echo "$line" | grep -q "Build.*Resource Setup Request\|ngap.*setup"; then
        log_pdu "PDU Session Resource Setup"
        return
    fi
}

# --- PCF log parser ---
parse_pcf() {
    local line="$1"

    if echo "$line" | grep -q "Inherited QoS from MongoDB"; then
        local qos_info
        qos_info=$(echo "$line" | grep -oP '5QI=\d+.*')
        log_pcf "QoS inherited: $qos_info"
        return
    fi

    if echo "$line" | grep -q "PCC Rule.*5QI\|pcc_rule.*qos"; then
        log_pcf "$(echo "$line" | grep -oP '\[Rx\].*|\[PCF\].*')"
        return
    fi
}

# --- OCS log parser ---
parse_ocs() {
    local line="$1"

    if echo "$line" | grep -q "CCR-I\|CCA-I"; then
        log_ocs "$(echo "$line" | grep -oP '\[ocs\].*')"
        return
    fi

    if echo "$line" | grep -q "CCR-U\|CCA-U"; then
        log_ocs "$(echo "$line" | grep -oP '\[ocs\].*')"
        return
    fi

    if echo "$line" | grep -q "CCR-T\|CCA-T"; then
        log_ocs "$(echo "$line" | grep -oP '\[ocs\].*')"
        return
    fi
}

# --- Periodic statistics ---
print_stats() {
    local now elapsed elapsed_min
    now=$(date +%s)
    elapsed=$((now - STATS_START))
    elapsed_min=$((elapsed / 60))

    printf "\n${B}${C}============================================================================${N}\n"
    printf "${B}${C} STATISTICS (last ${elapsed_min} minutes)${N}\n"
    printf "${B}${C}============================================================================${N}\n"
    printf "  Registration events:     %d\n" "$STATS_REG_COUNT"
    printf "  Context Release events:  %d\n" "$STATS_REL_COUNT"
    printf "  gNB-initiated releases:  %d\n" "$STATS_GNB_REL_COUNT"
    printf "  Paging attempts:         %d\n" "$STATS_PAGING_COUNT"
    printf "  Paging success:          %d\n" "$STATS_PAGING_SUCCESS"
    printf "  Service Requests:        %d\n" "$STATS_SERVICE_REQ"
    printf "${B}${C}============================================================================${N}\n\n"
}

# --- Cleanup ---
cleanup() {
    echo "[monitor] Shutting down..." >&2
    [[ -n "${TSHARK_PID:-}" ]] && kill "$TSHARK_PID" 2>/dev/null || true
    [[ -n "${STATS_PID:-}" ]] && kill "$STATS_PID" 2>/dev/null || true
    # Kill all child processes
    jobs -p 2>/dev/null | xargs -r kill 2>/dev/null || true
    exit 0
}

trap cleanup SIGINT SIGTERM EXIT

# --- Main ---
echo ""
printf "${B}${C}============================================================================${N}\n"
printf "${B}${C} UE Monitor - Real-time 5G/IMS Registration & Call Monitor${N}\n"
printf "${B}${C}============================================================================${N}\n"
printf "  IMSI Pattern:    %s\n" "$IMSI_PATTERN"
printf "  AMF Log:         %s\n" "$AMF_LOG"
printf "  SMF Log:         %s\n" "$SMF_LOG"
printf "  PCF Log:         %s\n" "$PCF_LOG"
printf "  OCS Log:         %s\n" "$OCS_LOG"
printf "  NGAP Capture:    %s:%s\n" "$NGAP_PCAP_IFACE" "$NGAP_PCAP_PORT"
printf "  Stats Interval:  %ds\n" "$STATS_INTERVAL"
printf "${B}${C}============================================================================${N}\n"
echo ""

# Initial state snapshot
printf "${B}${C}==================================================${N}\n"
printf "${B}${C} Current State Snapshot${N}\n"
printf "${B}${C}==================================================${N}\n"
for ue in 001 004; do
    local_imsi=$(ue_imsi "$ue")
    gnb=$(grep "gNB-UEs" "$AMF_LOG" 2>/dev/null | tail -1 | grep -oP 'now \K\d+')
    printf "\n${B}UE%s %s${N}\n" "$ue" "$local_imsi"
    printf "  gNB-UEs         : %s\n" "${gnb:-?}"
done
printf "\n${B}${C}==================================================${N}\n"
printf "${B}${C} Live Monitoring (waiting for events...)${N}\n"
printf "${B}${C}==================================================${N}\n\n"

# Start tshark NGAP capture
start_ngap_capture

# Start periodic stats
(
    while true; do
        sleep "$STATS_INTERVAL"
        print_stats
    done
) &
STATS_PID=$!

echo "[monitor] Monitor started. Press Ctrl+C to stop."
echo "[monitor] Waiting for events..."
echo ""

# Tail all logs in a single stream
_CURRENT_LOG="amf"

tail -F "$AMF_LOG" "$SMF_LOG" "$PCF_LOG" "$OCS_LOG" 2>/dev/null | while read -r line; do
    if echo "$line" | grep -q "^==>.*amf.log"; then _CURRENT_LOG="amf"; continue; fi
    if echo "$line" | grep -q "^==>.*smf.log"; then _CURRENT_LOG="smf"; continue; fi
    if echo "$line" | grep -q "^==>.*pcf.log"; then _CURRENT_LOG="pcf"; continue; fi
    if echo "$line" | grep -q "^==>.*ocs.log"; then _CURRENT_LOG="ocs"; continue; fi

    case "$_CURRENT_LOG" in
        amf) parse_amf "$line" ;;
        smf) parse_smf "$line" ;;
        pcf) parse_pcf "$line" ;;
        ocs) parse_ocs "$line" ;;
    esac
done
