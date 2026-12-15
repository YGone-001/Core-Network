#!/usr/bin/env python3
"""Read-only operator inspection and bounded retry tool for SMF charging exposure.

Reads the durable SMF charging journal (never modifies balances, reservations or
journal records).  Optional OCS correlation uses the existing read-only HTTP
inspection endpoints (/reservation-info, /usage-info).  Retry requests only
create a permission-restricted operator request file consumed by the SMF on a
controlled startup; financial mutation authority remains in OCS.
"""
import argparse
import binascii
import json
import os
import struct
import sys
import time
import urllib.parse
import urllib.request

RECOVERY = 4
UR_SEQN_SUMMARY = 5
CREATE = 1
UPDATE = 2
RELEASE = 3

CLASS_NAMES = {
    0: "NONE",
    1: "UPF_ALIVE",
    2: "UPF_RESTARTED",
    3: "ASSOC_UNAVAILABLE",
    4: "SESSION_ABSENT",
    5: "URR_QUERY_FAILED",
    6: "UNKNOWN_ESTABLISHMENT",
    7: "UNRESOLVED_USAGE",
    8: "RECOVERED",
    9: "UPF_IDENTITY_MISMATCH",
    10: "RECOVERY_OWNER_MISMATCH",
    11: "MISSING_FINAL_USAGE",
    12: "RETRY_EXHAUSTED",
    13: "USAGE_RANGE_UNSUPPORTED",
    14: "COUNTER_REGRESSION",
}
STAGE_NAMES = {
    0: "NONE", 1: "STARTED", 2: "REPLAY_NCHF", 3: "QUERY_PENDING",
    4: "USAGE_PERSISTED", 5: "UPDATE_PENDING", 6: "FINANCIAL_SETTLED",
    7: "DELETE_PENDING", 8: "PFCP_DELETED", 9: "RELEASE_PENDING",
    10: "COMPLETED", 11: "UNRESOLVED",
}
STATE_NAMES = {
    1: "PREPARED", 2: "DISPATCHED", 3: "RESPONSE_RECEIVED",
    4: "PFCP_APPLIED", 5: "COMPLETED", 6: "OUTCOME_UNKNOWN",
    7: "RECOVERY_REQUIRED", 8: "TERMINAL_FAILURE",
    9: "RECOVERY_CLEANED", 10: "UNRESOLVED",
}
PERMANENT_CLASSES = {
    2, 4, 6, 7, 9, 10, 11, 13, 14,
}
UNKNOWN_USAGE_CLASSES = {2, 4, 5, 6, 7, 9, 10, 11}
RETRYABLE_CLASSES = {0, 3, 5, 12}


def u64(v):
    if v is None:
        return None
    try:
        return int(v)
    except (ValueError, TypeError):
        return None


def read_journal(journal_dir):
    path = os.path.join(journal_dir, "charging.journal")
    if not os.path.exists(path):
        raise SystemExit(f"journal not found: {path}")
    with open(path, "rb") as f:
        data = f.read()
    off = 0
    records = []
    latest = {}
    order = []
    while off + 32 <= len(data):
        if data[off:off + 4] != b"SMFJ":
            raise SystemExit(f"journal corrupt magic at offset {off}")
        ver = data[off + 4]
        if ver not in (1, 2):
            raise SystemExit(f"unsupported journal schema {ver}")
        ln = struct.unpack(">I", data[off + 8:off + 12])[0]
        crc = struct.unpack(">I", data[off + 12:off + 16])[0]
        seq = struct.unpack(">Q", data[off + 16:off + 24])[0]
        ts = struct.unpack(">Q", data[off + 24:off + 32])[0]
        end = off + 32 + ln
        if end > len(data):
            break  # incomplete trailing record, same as SMF startup truncation
        payload = data[off + 32:end]
        if (binascii.crc32(payload) & 0xffffffff) != crc:
            raise SystemExit(f"journal checksum mismatch at offset {off}")
        try:
            op = json.loads(payload.decode("utf-8"))
        except Exception as exc:
            raise SystemExit(f"journal invalid JSON at offset {off}: {exc}")
        if op.get("schema_version") not in (1, 2):
            raise SystemExit(f"unsupported record schema at offset {off}")
        op["_seq"] = seq
        op["_frame_ts"] = ts
        records.append(op)
        oid = op.get("op_id")
        if oid:
            if oid not in latest:
                order.append(oid)
            latest[oid] = op
        off = end
    return latest, order


def parse_ops(latest, order):
    by_session = {}
    for oid in order:
        op = latest[oid]
        if op.get("op_type") == RECOVERY or op.get("op_type") == UR_SEQN_SUMMARY:
            continue
        sid = op.get("charging_session_id")
        if not sid:
            continue
        by_session.setdefault(sid, []).append(op)
    return by_session


def latest_normal_ops(ops, op_type=None):
    arr = [o for o in ops if op_type is None or o.get("op_type") == op_type]
    arr.sort(key=lambda o: (u64(o.get("seq")) or 0, u64(o.get("updated_at")) or 0))
    return arr


def recovery_records(latest):
    return [o for o in latest.values() if o.get("op_type") == RECOVERY]


def classify(rec):
    state = u64(rec.get("state")) or 0
    cls = u64(rec.get("recovery_class")) or 0
    stage = u64(rec.get("recovery_stage")) or 0
    if state == 5 and stage == 10:
        return {
            "status": "COMPLETED",
            "retry_eligible": False,
            "requires_review": False,
            "unknown_usage": False,
            "next_action": "none",
        }
    if cls in PERMANENT_CLASSES:
        return {
            "status": "REVIEW_REQUIRED",
            "retry_eligible": False,
            "requires_review": True,
            "unknown_usage": cls in UNKNOWN_USAGE_CLASSES,
            "next_action": "operator review and financial policy decision required; no automatic adjustment",
        }
    retry = cls in RETRYABLE_CLASSES and state in (7, 10)
    return {
        "status": "RETRY_PENDING" if retry else "REVIEW_REQUIRED",
        "retry_eligible": retry,
        "requires_review": not retry,
        "unknown_usage": cls in UNKNOWN_USAGE_CLASSES,
        "next_action": ("automatic retry on association/SMF restart or operator retry request"
                        if retry else "operator review required"),
    }


def ocs_get(ocs_url, path, timeout=2.0):
    if not ocs_url:
        return None, "not_configured"
    url = ocs_url.rstrip("/") + path
    try:
        with urllib.request.urlopen(url, timeout=timeout) as resp:
            body = resp.read().decode("utf-8", errors="replace")
        return json.loads(body), "ok"
    except Exception as exc:
        return None, f"unavailable: {exc}"


def ocs_correlation(ocs_url, rec):
    ref = rec.get("ref") or ""
    if not ref:
        return {
            "observed_source": "unavailable",
            "reservation_identity": None,
            "observed_active_reservations": [],
            "observed_reserved_octets": None,
            "usage_records": [],
            "note": "charging data ref absent in journal",
        }, None
    sid = "chf-" + ref
    res, st_res = ocs_get(ocs_url, "/reservation-info?session_id=" +
                          urllib.parse.quote(sid))
    use, st_use = ocs_get(ocs_url, "/usage-info?session_id=" +
                          urllib.parse.quote(sid))
    active = []
    reserved = None
    if isinstance(res, dict):
        items = res.get("reservation_info", [])
        if isinstance(items, list):
            active = [x for x in items if x.get("state") == "active"]
            if items:
                reserved = sum(u64(x.get("reserved_octets")) or 0 for x in active)
    usage = []
    if isinstance(use, dict):
        u = use.get("usage_info", [])
        if isinstance(u, list):
            usage = u[:20]
    return {
        "observed_source": "ocs_http_read_only" if st_res == "ok" else st_res,
        "reservation_identity": sid,
        "observed_active_reservations": active,
        "observed_reserved_octets": reserved,
        "usage_records": usage,
        "note": ("observed value is authoritative OCS HTTP reservation data"
                 if st_res == "ok" else
                 "OCS authority unavailable; local grant is not authoritative reserved balance"),
    }, sid


def build_view(latest, rec, ocs_url=None, include_ocs=True):
    sid = rec.get("charging_session_id")
    ops = parse_ops(latest, list(latest.keys())).get(sid, [])
    updates = latest_normal_ops(ops, UPDATE)
    creates = latest_normal_ops(ops, CREATE)
    releases = latest_normal_ops(ops, RELEASE)
    last = updates[-1] if updates else (releases[-1] if releases else
                                        (creates[-1] if creates else {}))
    corr = None
    if include_ocs:
        corr, _ = ocs_correlation(ocs_url, rec)
    else:
        corr, _ = ocs_correlation(None, rec)
    cls = u64(rec.get("recovery_class")) or 0
    assessment = classify(rec)
    return {
        "recovery_identity": rec.get("op_id"),
        "session_id": sid,
        "subscriber_ref": rec.get("subscriber_ref"),
        "charging_data_ref": rec.get("ref"),
        "producer_id": rec.get("producer_id"),
        "target_apiroot": rec.get("target_apiroot"),
        "charging_path": rec.get("charging_path"),
        "api_version": rec.get("api_version"),
        "pfcp_session": {
            "cp_seid": u64(rec.get("pfcp_cp_seid")),
            "up_seid": u64(rec.get("pfcp_up_seid")),
            "peer_endpoint": rec.get("pfcp_node_addr"),
            "upf_node_id_type": u64(rec.get("pfcp_node_id_type")),
            "upf_node_id_value": rec.get("pfcp_node_id_value"),
            "smf_node_id_type": rec.get("pfcp_cp_node_id_type"),
            "smf_node_id_value": rec.get("pfcp_cp_node_id_value"),
            "association_generation": u64(rec.get("pfcp_assoc_generation")),
            "upf_recovery_timestamp": u64(rec.get("pfcp_upf_recovery")),
            "urr_id": u64(rec.get("urr_id")),
            "ul_far_id": u64(rec.get("pfcp_ul_far_id")),
            "dl_far_id": u64(rec.get("pfcp_dl_far_id")),
        },
        "last_known_grant": u64(last.get("granted")),
        "last_confirmed_usage": {
            "used_delta": u64(last.get("used")),
            "cumulative_ul_octets": u64(last.get("ul_octets")),
            "cumulative_dl_octets": u64(last.get("dl_octets")),
        },
        "outstanding_measured_usage": {
            "recovered_ul_octets": u64(rec.get("recovered_ul_octets")),
            "recovered_dl_octets": u64(rec.get("recovered_dl_octets")),
            "final_usage_frozen": bool(rec.get("recovery_final_usage_frozen")),
        },
        "unknown_usage": assessment["unknown_usage"],
        "reservation_correlation": corr,
        "observed_financial_exposure_octets": corr.get("observed_reserved_octets"),
        "estimated_local_exposure_octets": u64(last.get("granted")),
        "exposure_note": ("observed_reserved_octets is authoritative only when "
                          "reservation_correlation.observed_source == ocs_http_read_only; "
                          "estimated_local_exposure_octets is not authoritative"),
        "last_recovery_result": rec.get("outcome_note"),
        "last_pfcp_cause": u64(rec.get("pfcp_last_cause")),
        "recovery_attempts": u64(rec.get("recovery_attempts")),
        "state": STATE_NAMES.get(u64(rec.get("state")) or 0, "UNKNOWN"),
        "recovery_stage": STAGE_NAMES.get(u64(rec.get("recovery_stage")) or 0, "UNKNOWN"),
        "reason_class": CLASS_NAMES.get(cls, f"CLASS_{cls}"),
        "reason_class_code": cls,
        "retry_eligible": assessment["retry_eligible"],
        "requires_review": assessment["requires_review"],
        "status": assessment["status"],
        "next_action": assessment["next_action"],
        "last_attempt_timestamp": u64(rec.get("updated_at")),
        "created_timestamp": u64(rec.get("created_at")),
        "journal_evidence_ops": len(ops),
        "latest_release_state": releases[-1].get("state") if releases else None,
    }


def print_json(obj):
    print(json.dumps(obj, indent=2, sort_keys=True))


def cmd_list(args):
    latest, _ = read_journal(args.journal_dir)
    recs = recovery_records(latest)
    out = []
    for rec in sorted(recs, key=lambda r: u64(r.get("updated_at")) or 0):
        cls = u64(rec.get("recovery_class")) or 0
        state = u64(rec.get("state")) or 0
        if not args.all and state == 5 and cls == 8:
            continue
        view = build_view(latest, rec, None, include_ocs=False) if args.no_ocs else \
            build_view(latest, rec, args.ocs_url, include_ocs=True)
        out.append({
            "recovery_identity": view["recovery_identity"],
            "session_id": view["session_id"],
            "status": view["status"],
            "state": view["state"],
            "reason_class": view["reason_class"],
            "retry_eligible": view["retry_eligible"],
            "unknown_usage": view["unknown_usage"],
            "last_attempt_timestamp": view["last_attempt_timestamp"],
            "next_action": view["next_action"],
        })
    print_json({"operator_exposure_operations": out, "count": len(out)})


def get_rec(latest, rid):
    rec = latest.get(rid)
    if not rec or rec.get("op_type") != RECOVERY:
        raise SystemExit(f"recovery identity not found: {rid}")
    return rec


def cmd_inspect(args):
    latest, _ = read_journal(args.journal_dir)
    rec = get_rec(latest, args.id)
    view = build_view(latest, rec, args.ocs_url,
                      include_ocs=not args.no_ocs)
    print_json(view)


def cmd_dry_run(args):
    latest, _ = read_journal(args.journal_dir)
    rec = get_rec(latest, args.id)
    view = build_view(latest, rec, args.ocs_url,
                      include_ocs=not args.no_ocs)
    assessment = classify(rec)
    print_json({
        "dry_run": True,
        "financial_state_modified": False,
        "recovery_identity": args.id,
        "classification": assessment,
        "proposed_action": (
            "operator may arm retry request file; SMF will replay original "
            "ChargingDataRef/sequence on controlled restart"
            if assessment["retry_eligible"] else
            "no automatic retry; produce review package and obtain owner "
            "financial policy authorization"),
        "original_resource_replay_required": True,
        "authoritative_correlation": view["reservation_correlation"],
        "exposure": {
            "observed_reserved_octets": view["observed_financial_exposure_octets"],
            "estimated_local_exposure_octets":
                view["estimated_local_exposure_octets"],
            "unknown_usage": view["unknown_usage"],
        },
    })


def cmd_retry(args):
    latest, _ = read_journal(args.journal_dir)
    rec = get_rec(latest, args.id)
    assessment = classify(rec)
    if not assessment["retry_eligible"]:
        print_json({
            "retry_requested": False,
            "recovery_identity": args.id,
            "reason": "operation is not retryable without operator review",
            "classification": assessment,
        })
        sys.exit(2)
    req_dir = os.path.join(args.journal_dir, "operator_retry")
    os.makedirs(req_dir, mode=0o700, exist_ok=True)
    safe_id = "".join(c for c in args.id if c in "0123456789abcdef")
    if len(safe_id) != 64:
        raise SystemExit("invalid recovery identity")
    path = os.path.join(req_dir, safe_id + ".req")
    try:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as f:
            f.write(f"op_id={args.id}\nrequested_at={int(time.time())}\n")
    except FileExistsError:
        print_json({"retry_requested": False, "recovery_identity": args.id,
                    "reason": "retry request already pending"})
        return
    print_json({
        "retry_requested": True,
        "recovery_identity": args.id,
        "request_file": path,
        "note": "SMF consumes this audited request on next controlled startup; "
                "no journal balance or OCS state was modified by this tool",
    })


def cmd_review(args):
    latest, _ = read_journal(args.journal_dir)
    rec = get_rec(latest, args.id)
    view = build_view(latest, rec, args.ocs_url,
                      include_ocs=not args.no_ocs)
    cls = view["reason_class"]
    package = {
        "review_package_version": 1,
        "recovery_identity": args.id,
        "affected_charging_resource": {
            "charging_data_ref": view["charging_data_ref"],
            "session_id": view["session_id"],
            "producer_id": view["producer_id"],
            "target_apiroot": view["target_apiroot"],
        },
        "evidence": {
            "subscriber_ref": view["subscriber_ref"],
            "pfcp_session": view["pfcp_session"],
            "last_known_grant": view["last_known_grant"],
            "last_confirmed_usage": view["last_confirmed_usage"],
            "outstanding_measured_usage": view["outstanding_measured_usage"],
            "reason_class": cls,
            "last_recovery_result": view["last_recovery_result"],
            "journal_evidence_ops": view["journal_evidence_ops"],
        },
        "known_and_unknown_usage": {
            "unknown_usage": view["unknown_usage"],
            "known_recovered_usage": view["outstanding_measured_usage"],
        },
        "reservation_state": view["reservation_correlation"],
        "exposure": {
            "observed_reserved_octets": view["observed_financial_exposure_octets"],
            "estimated_local_exposure_octets":
                view["estimated_local_exposure_octets"],
        },
        "proposed_operation": None,
        "financial_impact": {
            "policy": "no automatic debit or zero release; owner authorization required",
            "observed_exposure_octets":
                view["observed_financial_exposure_octets"],
            "estimated_exposure_octets":
                view["estimated_local_exposure_octets"],
        },
        "required_owner_authorization": True,
        "idempotency_identity": args.id,
        "rollback_or_forward_constraints": [
            "financial mutation must execute in OCS/CHF with original identity",
            "do not reuse a recovered grant after UPF restart",
            "preserve active reservation evidence until policy decision is recorded",
        ],
        "next_action": view["next_action"],
    }
    text = json.dumps(package, indent=2, sort_keys=True)
    if args.output:
        with open(args.output, "w") as f:
            f.write(text + "\n")
    print(text)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--journal-dir", default="/var/lib/xcloud/smf-charging")
    p.add_argument("--ocs-url", default=None,
                   help="read-only OCS metrics HTTP base, e.g. http://127.0.0.17:9090")
    p.add_argument("--no-ocs", action="store_true",
                   help="do not query OCS; distinguish local estimate from authoritative")
    sub = p.add_subparsers(dest="cmd", required=True)
    pl = sub.add_parser("list")
    pl.add_argument("--all", action="store_true")
    pl.set_defaults(func=cmd_list)
    for name, fn in (("inspect", cmd_inspect), ("dry-run", cmd_dry_run),
                     ("retry", cmd_retry), ("review", cmd_review)):
        ps = sub.add_parser(name)
        ps.add_argument("id")
        if name == "review":
            ps.add_argument("--output")
        ps.set_defaults(func=fn)
    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
