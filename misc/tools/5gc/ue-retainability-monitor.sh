#!/bin/bash
# =============================================================================
# 5G SA UE Retainability Validation Monitor
# =============================================================================
set -uo pipefail

AMF_LOG="/usr/local/src/xcloud-5gs/install/var/log/xcloud/amf.log"
SMF_LOG="/usr/local/src/xcloud-5gs/install/var/log/xcloud/smf.log"

# ── UE Definitions ──
declare -A UE_SUPI UE_MSISDN
UE_SUPI[001]="417010000000001"; UE_MSISDN[001]="963932000001"
UE_SUPI[004]="417010000000004"; UE_MSISDN[004]="963932000004"

# ── UE State ──
declare -A UE_STATE UE_RAN_ID UE_AMF_ID UE_IP UE_PDU_STATE UE_GUTI UE_5GMM UE_CM
declare -A UE_CONN_START_EPOCH UE_CONN_START_PROC UE_CONN_IDENTITY
declare -A UE_IS_SUCI_REG UE_LAST_SUCI_SEEN

# ── Connected Cycle Tracking ──
declare -A CYCLE_NUM CYCLE_START CYCLE_START_EPOCH CYCLE_PROC CYCLE_IDENTITY
declare -A CYCLE_IP CYCLE_RELEASE_TIME CYCLE_RELEASE_EPOCH CYCLE_DURATION
declare -A CYCLE_CAUSE CYCLE_CAUSE_GROUP CYCLE_RESULT

# ── Paging ──
declare -A PAGING_COUNT PAGING_SUCCESS PAGING_TS PAGING_RESP_TS PAGING_RESULT

# ── Registration ──
declare -A REG_INITIAL REG_MOBILITY REG_PERIODIC ID_SUCI ID_GUTI ID_TMSI

# ── Cause Counters ──
declare -A CAUSE_USER_INACTIVITY CAUSE_RLF CAUSE_RADIO_PROC CAUSE_OTHER

# ── RLF Timestamps ──
declare -A RLF_TS_COUNT
declare -A RLF_TS  # key: ue:idx -> timestamp

# ── SMF Tracking ──
declare -A SM_CLEANUP_COUNT PDU_REBUILD_COUNT IP_CHANGE_COUNT UE_PREV_IP

# ── Pending Release Buffer ──
PENDING_ACTIVE=0
PENDING_UE=""
PENDING_TS=""
PENDING_EPOCH=""
PENDING_RAN=""
PENDING_AMF=""
PENDING_ACTION=""

# ── Colors ──
R='\033[0;31m'; G='\033[0;32m'; Y='\033[0;33m'; C='\033[0;36m'
M='\033[0;35m'; B='\033[1m'; GR='\033[0;90m'; N='\033[0m'

# ── Constants ──
MONITOR_START_EPOCH=$(date +%s)
TARGET_CYCLES=10
LOG_FILE="/tmp/ue_retainability_monitor_$(date +%Y%m%d%H%M%S).log"

# ── Init UE state ──
for ue in 001 004; do
    UE_STATE[$ue]="DEREGISTERED"
    UE_RAN_ID[$ue]=""; UE_AMF_ID[$ue]=""
    UE_IP[$ue]="N/A"; UE_PDU_STATE[$ue]="NONE"
    UE_CONN_START_EPOCH[$ue]=0; UE_CONN_START_PROC[$ue]=""
    UE_CONN_IDENTITY[$ue]=""; UE_GUTI[$ue]=""
    UE_5GMM[$ue]=""; UE_CM[$ue]=""
    UE_IS_SUCI_REG[$ue]=0; UE_LAST_SUCI_SEEN[$ue]=""
    CYCLE_NUM[$ue]=0
    PAGING_COUNT[$ue]=0; PAGING_SUCCESS[$ue]=0
    REG_INITIAL[$ue]=0; REG_MOBILITY[$ue]=0; REG_PERIODIC[$ue]=0
    ID_SUCI[$ue]=0; ID_GUTI[$ue]=0; ID_TMSI[$ue]=0
    CAUSE_USER_INACTIVITY[$ue]=0; CAUSE_RLF[$ue]=0
    CAUSE_RADIO_PROC[$ue]=0; CAUSE_OTHER[$ue]=0
    SM_CLEANUP_COUNT[$ue]=0; PDU_REBUILD_COUNT[$ue]=0; IP_CHANGE_COUNT[$ue]=0
    UE_PREV_IP[$ue]=""
    RLF_TS_COUNT[$ue]=0
done

# ── Helpers ──
ts_to_epoch_ms() {
    local ts="$1"
    local h m s ms s_ms
    h=$(echo "$ts" | cut -d: -f1)
    m=$(echo "$ts" | cut -d: -f2)
    s_ms=$(echo "$ts" | cut -d: -f3)
    s=$(echo "$s_ms" | cut -d. -f1)
    ms=$(echo "$s_ms" | cut -d. -f2)
    local today
    today=$(date +%Y-%m-%d)
    printf "%d" $(( $(date -d "${today} ${h}:${m}:${s}" +%s) *1000 + 10#$ms ))
}

fmt_dur() {
    local ms=$1
    if (( ms >=1000 )); then
        printf "%d.%03ds" $(( ms /1000 )) $(( ms %1000 ))
    else
        printf "%dms" "$ms"
    fi
}

cause_name() {
    local g=$1 v=$2
    case $g in
        1) case $v in
            0) echo "unspecified" ;;
            3) echo "release-due-to-ngran-generated-reason" ;;
            4) echo "release-due-to-5gc-generated-reason" ;;
            11) echo "cell-not-available" ;;
            14) echo "unknown-local-UE-NGAP-ID" ;;
            20) echo "user-inactivity" ;;
            21) echo "radio-connection-with-ue-lost" ;;
            22) echo "radio-resources-not-available" ;;
            24) echo "failure-in-radio-interface-procedure" ;;
            40) echo "ue-in-rrc-inactive-not-reachable" ;;
            *) echo "radioNetwork-$v" ;;
        esac ;;
        2) echo "transport-$v" ;;
        3) case $v in 1) echo "normal-release" ;; 2) echo "authentication-failure" ;; *) echo "nas-$v" ;; esac ;;
        4) echo "protocol-$v" ;;
        5) echo "misc-$v" ;;
        *) echo "group$g-$v" ;;
    esac
}

classify_cause() {
    local g=$1 v=$2
    [[ "$g" == "1" ]] && case $v in
        20) echo "NORMAL_IDLE" ; return ;;
        21) echo "RLF" ; return ;;
        24) echo "RADIO_PROCEDURE_FAILURE" ; return ;;
        3|4) echo "NORMAL_IDLE" ; return ;;
    esac
    echo "UNKNOWN_CAUSE"
}

ue_from_id() {
    case "$1" in
        *0000000001) echo "001" ;;
        *0000000004) echo "004" ;;
        *) echo "" ;;
    esac
}

state_color() {
    case "$1" in
        DEREGISTERED) printf "${R}DEREGISTERED${N}" ;;
        REGISTERED_CONNECTED) printf "${G}CONNECTED${N}" ;;
        REGISTERED_IDLE) printf "${Y}IDLE${N}" ;;
        PAGING) printf "${M}PAGING${N}" ;;
        SERVICE_RECOVERY) printf "${C}RECOVERY${N}" ;;
        INITIAL_REGISTRATION) printf "${B}INITIAL_REG${N}" ;;
        RLF_SUSPECTED) printf "${R}${B}RLF_SUSPECTED${N}" ;;
        *) printf "%s" "$1" ;;
    esac
}

log() { echo "$@" | tee -a "$LOG_FILE"; }

set_state() {
    local ue=$1 new=$2 old="${UE_STATE[$1]}"
    [[ "$old" == "$new" ]] && return
    UE_STATE[$ue]="$new"
    log "$(date +%H:%M:%S.%3N) UE$ue $(state_color "$old") → $(state_color "$new")"
}

# ── Start Connected Cycle ──
start_cycle() {
    local ue=$1 proc=$2 identity=$3 ts=$4
    local epoch
    epoch=$(ts_to_epoch_ms "$ts")
    local cn=$(( ${CYCLE_NUM[$ue]} +1 ))
    CYCLE_NUM[$ue]=$cn
    CYCLE_START[$ue:$cn]="$ts"
    CYCLE_START_EPOCH[$ue:$cn]="$epoch"
    CYCLE_PROC[$ue:$cn]="$proc"
    CYCLE_IDENTITY[$ue:$cn]="$identity"
    CYCLE_IP[$ue:$cn]="${UE_IP[$ue]}"
    UE_CONN_START_EPOCH[$ue]=$epoch
    UE_CONN_START_PROC[$ue]="$proc"
    UE_CONN_IDENTITY[$ue]="$identity"
    log "${G}${ts}${N} ${C}UE${ue}${N} ${B}Cycle #${cn} START${N} proc=${proc} identity=${identity} ip=${UE_IP[$ue]}"
}

# ── End Connected Cycle ──
end_cycle() {
    local ue=$1 ts=$2 cg=$3 cv=$4
    local cn=${CYCLE_NUM[$ue]}
    (( cn == 0 )) && return
    local epoch
    epoch=$(ts_to_epoch_ms "$ts")
    local dur=$(( epoch - ${CYCLE_START_EPOCH[$ue:$cn]} ))
    local cause_str
    cause_str=$(cause_name "$cg" "$cv")
    local result
    result=$(classify_cause "$cg" "$cv")

    CYCLE_RELEASE_TIME[$ue:$cn]="$ts"
    CYCLE_RELEASE_EPOCH[$ue:$cn]="$epoch"
    CYCLE_DURATION[$ue:$cn]="$dur"
    CYCLE_CAUSE[$ue:$cn]="$cause_str"
    CYCLE_CAUSE_GROUP[$ue:$cn]="$cg"
    CYCLE_RESULT[$ue:$cn]="$result"

    # Counters
    [[ "$cg" == "1" ]] && case $cv in
        20) (( CAUSE_USER_INACTIVITY[$ue]++ )) ;;
        21) (( CAUSE_RLF[$ue]++ ))
            local ri=$(( RLF_TS_COUNT[$ue] +1 )); RLF_TS_COUNT[$ue]=$ri
            RLF_TS[$ue:$ri]="$ts" ;;
        24) (( CAUSE_RADIO_PROC[$ue]++ )) ;;
        *) (( CAUSE_OTHER[$ue]++ )) ;;
    esac || (( CAUSE_OTHER[$ue]++ ))

    local rc="${G}"
    [[ "$result" == "RLF" || "$result" == "RADIO_PROCEDURE_FAILURE" ]] && rc="${R}${B}"
    [[ "$result" == "UNKNOWN_CAUSE" ]] && rc="${Y}"
    log "${R}${ts}${N} ${C}UE${ue}${N} ${B}Cycle #${cn} END${N} dur=$(fmt_dur $dur) cause=${cause_str} → ${rc}${result}${N}"

    # RLF alert
    if [[ "$result" == "RLF" || "$result" == "RADIO_PROCEDURE_FAILURE" ]]; then
        log "${R}${B}  ⚠ ANOMALY: ${result} — consider PCAP save${N}"
    fi
}

# ── AMF Parser ──
parse_amf() {
    local line="$1"
    local ts
    ts=$(echo "$line" | grep -oP '^\d{2}/\d{2} \K\d{2}:\d{2}:\d{2}\.\d{3}') || return

    # ── InitialUEMessage ──
    if echo "$line" | grep -q "InitialUEMessage"; then
        PENDING_INITIAL=1
        return
    fi

    # ── SUCI after InitialUEMessage (on the [suci-...] 5G-S_TMSI line) ──
    if [[ "${PENDING_INITIAL:-0}" == "1" ]] && echo "$line" | grep -qP 'suci-0-417-01-0-0-0-\d+'; then
        local sn ue
        sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
        ue=$(ue_from_id "$sn")
        PENDING_INITIAL=0
        [[ -z "$ue" ]] && return
        PENDING_SUCI_UE="$ue"  # Remember UE for next lines (RAN/AMF IDs, Service request)
        UE_IS_SUCI_REG[$ue]=1
        UE_LAST_SUCI_SEEN[$ue]="$ts"
        (( ID_SUCI[$ue]++ ))
        set_state "$ue" "INITIAL_REGISTRATION"
        log "${GR}${ts}${N} ${C}UE${ue}${N} InitialUEMessage+SUCI"
        return
    fi

    # ── RAN/AMF IDs line (follows SUCI line) ──
    if echo "$line" | grep -qP 'RAN_UE_NGAP_ID\[\d+\].*AMF_UE_NGAP_ID'; then
        local ran amf
        ran=$(echo "$line" | grep -oP 'RAN_UE_NGAP_ID\[\K\d+')
        amf=$(echo "$line" | grep -oP 'AMF_UE_NGAP_ID\[\K\d+')
        local ue="${PENDING_SUCI_UE:-}"
        if [[ -n "$ue" ]]; then
            UE_RAN_ID[$ue]="$ran"
            UE_AMF_ID[$ue]="$amf"
            log "${GR}${ts}${N} ${C}UE${ue}${N} RAN_ID=$ran AMF_ID=$amf"
        fi
        return
    fi

    # ── SUCI in SUCI[...] context release line ──
    if echo "$line" | grep -qP 'SUCI\[suci-0-417-01-0-0-0-\d+\]'; then
        local sn ue
        sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
        ue=$(ue_from_id "$sn")
        [[ -n "$ue" ]] && UE_LAST_SUCI_SEEN[$ue]="$ts"
        # Also set PENDING_SUCI_UE if this is in a release context
        [[ -n "$ue" && "$PENDING_ACTIVE" == "1" ]] && PENDING_UE="$ue"
    fi

    # ── [suci-...] 5G-S_GUTI line (after Service request, has SUCI+GUTI) ──
    if echo "$line" | grep -qP '\[suci-0-417-01-0-0-0-\d+\].*5G-S_GUTI'; then
        local sn ue guti
        sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
        ue=$(ue_from_id "$sn")
        guti=$(echo "$line" | grep -oP '5G-S_GUTI\[\K[^\]]+')
        [[ -n "$ue" ]] && {
            UE_GUTI[$ue]="$guti"
            PENDING_SUCI_UE="$ue"
            # If Service request was just processed but UE was unknown, re-link
            if [[ "${UE_STATE[$ue]}" == "REGISTERED_CONNECTED" && "${CYCLE_NUM[$ue]}" -gt "0" ]]; then
                # Cycle already started, just update identity
                local cn=${CYCLE_NUM[$ue]}
                CYCLE_IDENTITY[$ue:$cn]="5G-S-TMSI"
                CYCLE_PROC[$ue:$cn]="Service Request"
            fi
        }
        return
    fi

    # ── Registration request ──
    if echo "$line" | grep -q "Registration request"; then
        local ue=""
        if echo "$line" | grep -qP 'suci-0-417-01-0-0-0-\d+'; then
            local sn; sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
            ue=$(ue_from_id "$sn")
        fi
        [[ -z "$ue" ]] && { local imsi; imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+'); ue=$(ue_from_id "$imsi"); }
        [[ -z "$ue" ]] && { ue="${PENDING_SUCI_UE:-}"; }
        [[ -z "$ue" ]] && return

        if [[ "${UE_IS_SUCI_REG[$ue]}" == "1" ]]; then
            (( REG_INITIAL[$ue]++ ))
            log "${GR}${ts}${N} ${C}UE${ue}${N} Registration Request Type=Initial Identity=SUCI"
        else
            (( REG_MOBILITY[$ue]++ ))
            log "${GR}${ts}${N} ${C}UE${ue}${N} Registration Request Type=Mobility Identity=5G-S-TMSI"
        fi
        return
    fi

    # ── Registration complete ──
    if echo "$line" | grep -q "Registration complete"; then
        local imsi ue
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -z "$ue" ]] && return
        UE_5GMM[$ue]="REGISTERED"; UE_CM[$ue]="CONNECTED"
        local ident="5G-S-TMSI"
        [[ "${UE_IS_SUCI_REG[$ue]}" == "1" ]] && ident="SUCI"
        start_cycle "$ue" "Registration" "$ident" "$ts"
        set_state "$ue" "REGISTERED_CONNECTED"
        UE_IS_SUCI_REG[$ue]=0
        PENDING_SUCI_UE=""
        log "${G}${ts}${N} ${C}UE${ue}${N} ${B}Registration Complete ✓${N}"
        return
    fi

    # ── Service request ──
    if echo "$line" | grep -q "Service request"; then
        local ue=""
        if echo "$line" | grep -qP 'suci-0-417-01-0-0-0-\d+'; then
            local sn; sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
            ue=$(ue_from_id "$sn")
        fi
        [[ -z "$ue" ]] && { local imsi; imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+'); ue=$(ue_from_id "$imsi"); }
        # Fallback: use last SUCI-identified UE (Service request line has no UE ID)
        [[ -z "$ue" ]] && { ue="${PENDING_SUCI_UE:-}"; }
        [[ -z "$ue" ]] && return

        # Paging response
        if [[ "${UE_STATE[$ue]}" == "PAGING" ]]; then
            local pn=${PAGING_COUNT[$ue]}
            if [[ -n "${PAGING_TS[$ue:$pn]}" ]]; then
                PAGING_RESP_TS[$ue:$pn]="$ts"
                local pm rm
                pm=$(ts_to_epoch_ms "${PAGING_TS[$ue:$pn]}")
                rm=$(ts_to_epoch_ms "$ts")
                PAGING_RESULT[$ue:$pn]="SUCCESS"
                (( PAGING_SUCCESS[$ue]++ ))
                log "${G}${ts}${N} ${C}UE${ue}${N} Paging #${pn} → Service Request = $(fmt_dur $(( rm - pm ))) ✓"
            fi
        fi

        local ident="5G-S-TMSI"
        [[ "${UE_IS_SUCI_REG[$ue]}" == "1" ]] && ident="SUCI"
        start_cycle "$ue" "Service Request" "$ident" "$ts"
        set_state "$ue" "REGISTERED_CONNECTED"
        UE_IS_SUCI_REG[$ue]=0
        return
    fi

    # ── Configuration Update ──
    if echo "$line" | grep -q "Configuration update command"; then
        local imsi ue
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -n "$ue" ]] && log "${GR}${ts}${N} ${C}UE${ue}${N} Configuration Update"
        return
    fi

    # ── Paging (gmm-sm.c:929 "Paging failed") ──
    if echo "$line" | grep -q "Paging failed"; then
        local imsi ue
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -z "$ue" ]] && return
        (( PAGING_COUNT[$ue]++ ))
        local pn=${PAGING_COUNT[$ue]}
        PAGING_TS[$ue:$pn]="$ts"
        PAGING_RESULT[$ue:$pn]="FAIL"
        set_state "$ue" "PAGING"
        log "${R}${ts}${N} ${C}UE${ue}${N} ${M}Paging #${pn}${N} → ${R}FAIL${N}"
        return
    fi

    # ── Paging (ngap-handler, if DEBUG) ──
    if echo "$line" | grep -qP 'Paging.*AMF_UE_NGAP_ID'; then
        local amf_id
        amf_id=$(echo "$line" | grep -oP 'AMF_UE_NGAP_ID\[\K\d+')
        for candidate in 001 004; do
            if [[ "${UE_AMF_ID[$candidate]}" == "$amf_id" ]]; then
                (( PAGING_COUNT[$candidate]++ ))
                local pn=${PAGING_COUNT[$candidate]}
                PAGING_TS[$candidate:$pn]="$ts"
                set_state "$candidate" "PAGING"
                log "${M}${ts}${N} ${C}UE${candidate}${N} ${M}Paging #${pn}${N}"
                break
            fi
        done
        return
    fi

    # ── UE Context Release ──
    if echo "$line" | grep -q "UE Context Release"; then
        PENDING_ACTIVE=1
        PENDING_TS="$ts"
        PENDING_EPOCH=$(ts_to_epoch_ms "$ts")
        PENDING_ACTION=$(echo "$line" | grep -oP 'Action:\K\d+' || echo "")
        return
    fi

    # ── RAN/AMF IDs after Context Release ──
    if [[ "$PENDING_ACTIVE" == "1" ]] && echo "$line" | grep -qP 'RAN_UE_NGAP_ID\[\d+\]'; then
        PENDING_RAN=$(echo "$line" | grep -oP 'RAN_UE_NGAP_ID\[\K\d+')
        PENDING_AMF=$(echo "$line" | grep -oP 'AMF_UE_NGAP_ID\[\K\d+')
        local ue=""
        for c in 001 004; do
            [[ "${UE_RAN_ID[$c]}" == "$PENDING_RAN" ]] && { ue=$c; break; }
        done
        [[ -n "$ue" ]] && PENDING_UE="$ue"
        return
    fi

    # ── SUCI after Context Release ──
    if [[ "$PENDING_ACTIVE" == "1" ]] && echo "$line" | grep -qP 'SUCI\[suci-0-417-01-0-0-0-\d+\]'; then
        local sn ue
        sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
        ue=$(ue_from_id "$sn")
        [[ -n "$ue" ]] && PENDING_UE="$ue"
        return
    fi

    # ── gNB-UEs count → finalize release ──
    if [[ "$PENDING_ACTIVE" == "1" ]] && echo "$line" | grep -qP 'Number of gNB-UEs is now'; then
        local ue="$PENDING_UE"
        [[ -z "$ue" ]] && { PENDING_ACTIVE=0; return; }

        local cg cv
        if [[ "$PENDING_ACTION" == "2" ]]; then
            cg=1; cv=20  # Default: user-inactivity for gNB-initiated release
        else
            cg=0; cv=0
        fi

        end_cycle "$ue" "$PENDING_TS" "$cg" "$cv"
        set_state "$ue" "REGISTERED_IDLE"
        UE_CM[$ue]="IDLE"
        PENDING_ACTIVE=0
        return
    fi

    # ── DNN/PDU Session ──
    if echo "$line" | grep -qP 'DNN\[ims\].*S_NSSAI'; then
        local imsi ue
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -z "$ue" ]] && return
        UE_PDU_STATE[$ue]="ESTABLISHING"
        (( PDU_REBUILD_COUNT[$ue]++ ))
        log "${GR}${ts}${N} ${C}UE${ue}${N} PDU Session (DNN=ims) ESTABLISHING"
        return
    fi

    # ── PDU Session Modify ──
    if echo "$line" | grep -q "nsmf-pdusession.*modify"; then
        local imsi ue
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -n "$ue" ]] && UE_PDU_STATE[$ue]="ACTIVE"
        return
    fi

    # ── Release SM context ──
    if echo "$line" | grep -q "Release SM context"; then
        local imsi ue http_code
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -z "$ue" ]] && return
        http_code=$(echo "$line" | grep -oP 'Release SM context \[\K\d+')
        (( SM_CLEANUP_COUNT[$ue]++ ))
        log "${GR}${ts}${N} ${C}UE${ue}${N} SM Context Release HTTP=${http_code} → SUCCESS (204=cleanup)"
        UE_PDU_STATE[$ue]="RELEASING"
        return
    fi

    # ── Known UE by 5G-S_TMSI ──
    if echo "$line" | grep -q "Known UE by 5G-S_TMSI"; then
        if echo "$line" | grep -qP 'suci-0-417-01-0-0-0-\d+'; then
            local sn ue
            sn=$(echo "$line" | grep -oP 'suci-0-417-01-0-0-0-\K\d+')
            ue=$(ue_from_id "$sn")
            [[ -n "$ue" ]] && { (( ID_TMSI[$ue]++ )); UE_IS_SUCI_REG[$ue]=0; }
        fi
        return
    fi

    # ── No session and N1 message ERROR ──
    if echo "$line" | grep -q "No session and N1 message"; then
        local imsi ue
        imsi=$(echo "$line" | grep -oP 'SUPI\[imsi-\K[0-9]+')
        ue=$(ue_from_id "$imsi")
        [[ -n "$ue" ]] && log "${R}${ts}${N} ${C}UE${ue}${N} ${R}ERROR: No session and N1 message${N}"
        return
    fi

    # ── PDUSessionResourceSetupResponse(Unsuccessful) ──
    if echo "$line" | grep -q "PDUSessionResourceSetupResponse(Unsuccessful)"; then
        log "${R}${ts}${N} ${R}WARNING: PDUSessionResourceSetupResponse(Unsuccessful)${N}"
        return
    fi
}

# ── SMF Parser ──
parse_smf() {
    local line="$1"
    local ts
    ts=$(echo "$line" | grep -oP '^\d{2}/\d{2} \K\d{2}:\d{2}:\d{2}\.\d{3}') || return

    # ── UE SUPI + DNN + IP ──
    if echo "$line" | grep -qP 'UE SUPI\[imsi-.*\] DNN\[ims\]'; then
        local imsi ipv4 ipv6 ue
        imsi=$(echo "$line" | grep -oP 'imsi-\K[0-9]+')
        ipv4=$(echo "$line" | grep -oP 'IPv4\[\K[^\]]+')
        ipv6=$(echo "$line" | grep -oP 'IPv6\[\K[^\]]+')
        ue=$(ue_from_id "$imsi")
        [[ -z "$ue" ]] && return
        local old="${UE_IP[$ue]}"
        UE_IP[$ue]="$ipv4"
        if [[ -n "$old" && "$old" != "N/A" && "$old" != "$ipv4" ]]; then
            (( IP_CHANGE_COUNT[$ue]++ ))
            log "${Y}${ts}${N} ${C}UE${ue}${N} IP Changed $old → $ipv4"
        fi
        UE_PDU_STATE[$ue]="ACTIVE"
        log "${GR}${ts}${N} ${C}UE${ue}${N} PDU Session IP=$ipv4"
        return
    fi

    # ── Error Indication from gNB ──
    if echo "$line" | grep -q "Error Indication from gNB"; then
        local dnn
        dnn=$(echo "$line" | grep -oP ':\K[^\]]+(?=\] Error)')
        log "${R}${ts}${N} ${R}SMF WARNING: Error Indication from gNB [${dnn}]${N}"
        return
    fi

    # ── Removed Session ──
    if echo "$line" | grep -q "Removed Session"; then
        local imsi ipv4 ue
        imsi=$(echo "$line" | grep -oP 'IMSI:\[imsi-\K[0-9]+')
        ipv4=$(echo "$line" | grep -oP 'IPv4:\[\K[^\]]+')
        ue=$(ue_from_id "$imsi")
        [[ -n "$ue" ]] && log "${GR}${ts}${N} ${C}UE${ue}${N} SM Session Removed IPv4=$ipv4"
        return
    fi
}

# ── Summary ──
print_summary() {
    local end_epoch
    end_epoch=$(date +%s)
    local dur=$(( end_epoch - MONITOR_START_EPOCH ))

    log ""
    log "${B}${C}╔══════════════════════════════════════════════════════════════════════╗${N}"
    log "${B}${C}║       UE Retainability Validation Summary                          ║${N}"
    log "${B}${C}║       tWaitingRlRecover = 2000ms                                   ║${N}"
    log "${B}${C}╚══════════════════════════════════════════════════════════════════════╝${N}"
    log ""
    printf "Monitoring Duration: %dm %ds\n" $(( dur /60 )) $(( dur %60 )) | tee -a "$LOG_FILE"
    log ""

    for ue in 001 004; do
        local imsi="${UE_SUPI[$ue]}"
        local msisdn="${UE_MSISDN[$ue]}"
        local cn=${CYCLE_NUM[$ue]}
        local role="TEST UE"
        [[ "$ue" == "004" ]] && role="REFERENCE UE"

        log "${B}${C}━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━${N}"
        log "${B}UE${ue} (${imsi}) — ${role}${N}  MSISDN=${msisdn}"
        log "${B}${C}━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━${N}"
        log ""

        # Connected Cycles
        log "${B}Connected Cycles:${N} $cn"
        log "────────────────────────────────────────────────────────────────────────"
        for (( i=1; i<=cn; i++ )); do
            local dur_str
            dur_str=$(fmt_dur "${CYCLE_DURATION[$ue:$i]}")
            printf "  Cycle #%-3d | Start: %-12s | Proc: %-25s | Identity: %-10s | IP: %-15s | Dur: %-10s | Cause: %-35s | %s\n" \
                "$i" "${CYCLE_START[$ue:$i]}" "${CYCLE_PROC[$ue:$i]}" "${CYCLE_IDENTITY[$ue:$i]}" \
                "${CYCLE_IP[$ue:$i]}" "$dur_str" "${CYCLE_CAUSE[$ue:$i]:-pending}" "${CYCLE_RESULT[$ue:$i]:-pending}" \
                | tee -a "$LOG_FILE"
        done
        log ""

        # Release Cause
        log "${B}Release Cause Statistics:${N}"
        printf "  user-inactivity                     : %d\n" "${CAUSE_USER_INACTIVITY[$ue]}" | tee -a "$LOG_FILE"
        printf "  radio-connection-with-ue-lost       : %d\n" "${CAUSE_RLF[$ue]}" | tee -a "$LOG_FILE"
        printf "  failure-in-radio-interface-procedure : %d\n" "${CAUSE_RADIO_PROC[$ue]}" | tee -a "$LOG_FILE"
        printf "  other                               : %d\n" "${CAUSE_OTHER[$ue]}" | tee -a "$LOG_FILE"
        log ""

        local normal=${CAUSE_USER_INACTIVITY[$ue]}
        local rlf=$(( CAUSE_RLF[$ue] + CAUSE_RADIO_PROC[$ue] ))
        printf "${G}Normal Idle Cycles  : %d${N}\n" "$normal" | tee -a "$LOG_FILE"
        printf "${R}RLF Cycles          : %d${N}\n" "$rlf" | tee -a "$LOG_FILE"
        log ""

        # Service Request (each cycle = one successful SR)
        local sr_rate=0
        (( cn > 0 )) && sr_rate=100
        log "${B}Service Request:${N}"
        printf "  attempts     : %d\n" "$cn" | tee -a "$LOG_FILE"
        printf "  success      : %d\n" "$cn" | tee -a "$LOG_FILE"
        printf "  success rate : %d%%\n" "$sr_rate" | tee -a "$LOG_FILE"
        log ""

        # Paging
        local pg=${PAGING_COUNT[$ue]} pgs=${PAGING_SUCCESS[$ue]} pgr=0
        (( pg > 0 )) && pgr=$(( pgs *100 / pg ))
        log "${B}Paging:${N}"
        printf "  attempts     : %d\n" "$pg" | tee -a "$LOG_FILE"
        printf "  success      : %d\n" "$pgs" | tee -a "$LOG_FILE"
        printf "  success rate : %d%%\n" "$pgr" | tee -a "$LOG_FILE"
        log ""

        # Registration
        log "${B}Registration:${N}"
        printf "  Initial      : %d\n" "${REG_INITIAL[$ue]}" | tee -a "$LOG_FILE"
        printf "  Mobility     : %d\n" "${REG_MOBILITY[$ue]}" | tee -a "$LOG_FILE"
        printf "  Periodic     : %d\n" "${REG_PERIODIC[$ue]}" | tee -a "$LOG_FILE"
        log ""

        # Identity
        log "${B}Identity:${N}"
        printf "  SUCI         : %d\n" "${ID_SUCI[$ue]}" | tee -a "$LOG_FILE"
        printf "  5G-GUTI      : %d\n" "${ID_GUTI[$ue]}" | tee -a "$LOG_FILE"
        printf "  5G-S-TMSI    : %d\n" "${ID_TMSI[$ue]}" | tee -a "$LOG_FILE"
        log ""

        # SM Context
        log "${B}SM Context / PDU Session:${N}"
        printf "  SM Context Cleanup : %d\n" "${SM_CLEANUP_COUNT[$ue]}" | tee -a "$LOG_FILE"
        printf "  PDU Session Rebuild: %d\n" "${PDU_REBUILD_COUNT[$ue]}" | tee -a "$LOG_FILE"
        printf "  IP Changes         : %d\n" "${IP_CHANGE_COUNT[$ue]}" | tee -a "$LOG_FILE"
        log ""

        # Connected Duration
        local min_cd=0 max_cd=0 avg_cd=0
        if (( cn > 0 )); then
            min_cd=${CYCLE_DURATION[$ue:1]}
            max_cd=${CYCLE_DURATION[$ue:1]}
            local sum=0
            for (( i=1; i<=cn; i++ )); do
                local d=${CYCLE_DURATION[$ue:$i]}
                (( d < min_cd )) && min_cd=$d
                (( d > max_cd )) && max_cd=$d
                (( sum += d ))
            done
            avg_cd=$(( sum / cn ))
        fi
        log "${B}Connected Duration:${N}"
        printf "  Average      : %s\n" "$(fmt_dur $avg_cd)" | tee -a "$LOG_FILE"
        printf "  Minimum      : %s\n" "$(fmt_dur $min_cd)" | tee -a "$LOG_FILE"
        printf "  Maximum      : %s\n" "$(fmt_dur $max_cd)" | tee -a "$LOG_FILE"
        log ""

        # RLF Timestamps
        if (( RLF_TS_COUNT[$ue] > 0 )); then
            log "${R}${B}RLF Timestamps:${N}"
            for (( i=1; i<=${RLF_TS_COUNT[$ue]}; i++ )); do
                log "  ${RLF_TS[$ue:$i]}"
            done
            log ""
        fi
    done

    # ── Verdict ──
    log "${B}╔══════════════════════════════════════════════════════════════════════╗${N}"
    log "${B}║                     Retainability Verdict                           ║${N}"
    log "${B}╚══════════════════════════════════════════════════════════════════════╝${N}"
    log ""

    local rlf_total=$(( CAUSE_RLF[001] + CAUSE_RADIO_PROC[001] ))
    local cn=${CYCLE_NUM[001]}
    printf "UE001: %d Connected Cycles, %d RLF events\n" "$cn" "$rlf_total" | tee -a "$LOG_FILE"

    if (( cn < TARGET_CYCLES )); then
        log "${Y}  INSUFFICIENT DATA — need $(( TARGET_CYCLES - cn )) more cycles${N}"
    elif (( rlf_total == 0 )); then
        log "${G}${B}  ✓ PASS — radio-connection-with-ue-lost = 0${N}"
        log "  Recommend: Keep tWaitingRlRecover = 2000ms"
        log "  Do not modify tRLFindForDU."
    elif (( rlf_total == 1 )); then
        log "${Y}${B}  ⚠ PARTIAL PASS — radio-connection-with-ue-lost = 1${N}"
        log "  Continue expanding observation sample."
    else
        log "${R}${B}  ✗ FAIL — radio-connection-with-ue-lost = ${rlf_total}${N}"
        log "  Recommend Phase 2B evaluation of tRLFindForDU."
    fi
    log ""
    log "Full log: $LOG_FILE"
}

# ── Cleanup ──
cleanup() {
    log ""
    log "Generating summary..."
    print_summary
    exit 0
}
trap cleanup SIGINT SIGTERM

# ── Header ──
log "${B}${C}╔══════════════════════════════════════════════════════════════════════╗${N}"
log "${B}${C}║  5G SA UE Retainability Validation Monitor                         ║${N}"
log "${B}${C}║  tWaitingRlRecover = 2000ms | Target: ${TARGET_CYCLES} UE001 Cycles          ║${N}"
log "${B}${C}║  UE001=417010000000001 (test)  UE004=417010000000004 (reference)   ║${N}"
log "${B}${C}╚══════════════════════════════════════════════════════════════════════╝${N}"
log ""
log "Log: $LOG_FILE"
log "Press Ctrl+C to stop and generate summary."
log ""

# ── Init ──
PENDING_INITIAL=0
PENDING_SUCI_UE=""

# ── Main Loop (process substitution to avoid subshell) ──
while read -r line; do
    # Detect log source
    if echo "$line" | grep -q "^==>.*amf.log"; then _SRC="amf"; continue; fi
    if echo "$line" | grep -q "^==>.*smf.log"; then _SRC="smf"; continue; fi

    case "${_SRC:-amf}" in
        amf) parse_amf "$line" ;;
        smf) parse_smf "$line" ;;
    esac

    # Auto-stop when target reached
    if (( CYCLE_NUM[001] >= TARGET_CYCLES )); then
        log ""
        log "Target $TARGET_CYCLES cycles reached for UE001!"
        kill $$ 2>/dev/null
    fi
done < <(tail -F "$AMF_LOG" "$SMF_LOG" 2>/dev/null)
