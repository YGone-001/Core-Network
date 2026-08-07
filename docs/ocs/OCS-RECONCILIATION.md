# OCS Reconciliation Engine

## Purpose

The OCS Reconciliation Engine is a **read-only** auditing layer that performs deterministic, idempotent consistency checks across all OCS MongoDB collections. It detects data anomalies, classifies them by severity, and produces explainable reports.

**Guarantees:**
- **READ ONLY** — never writes to MongoDB
- **DETERMINISTIC** — same data snapshot → same results
- **IDEMPOTENT** — repeated scans produce identical anomaly IDs
- **EXPLAINABLE** — every anomaly includes human-readable explanation

## HTTP API

### Per-Subscriber Reconciliation

```
GET /reconciliation?imsi={imsi}
```

Returns detailed reconciliation result for a single subscriber including:
- Balance, session, reservation, usage, event counts
- Overall status (OK/WARNING/ERROR/CRITICAL)
- List of detected anomalies with stable IDs
- Truncation info if anomalies exceed256

### Global Summary

```
GET /reconciliation
```

Returns aggregate summary across all subscribers:
- Total subscribers checked
- Count by status (ok/warning/error/critical)
- Total anomalies by severity
- Duration

## Invariant Checks

### Balance Invariants

| ID | Check | Severity |
|----|-------|----------|
| B1 | `data_total == data_used + data_reserved + data_available` | CRITICAL |
| B2 | `SUM(active reservations) == balance.data_reserved` | CRITICAL |
| B3 | `data_available == data_total - data_used - data_reserved` | CRITICAL |

### Reservation Invariants

| ID | Check | Severity |
|----|-------|----------|
| R1 | Active reservation must have matching session | ERROR |
| R3 | Reservation state must be consistent with session state matrix | ERROR |

### Session Invariants

| ID | Check | Severity |
|----|-------|----------|
| S1 | Session state must be one of: active, closing, closed | ERROR |
| S2 | Closing session must not be stuck beyond timeout (300s default) | WARNING |
| S3 | Closed lifecycle session must have EVENT_WRITTEN stage | ERROR |

### Lifecycle Event Invariants

| ID | Check | Severity |
|----|-------|----------|
| E1 | Each cleanup_token must have exactly one lifecycle event | ERROR |
| E2 | Event IMSI/session/cleanup_token must match session | ERROR |
| E3 | SAFE event: reservation_updated=true, balance_update_performed=true, usage_created=false | CRITICAL |
| E4 | SESSION_ONLY event: reservation_updated=false, balance_update_performed=false | CRITICAL |
| E5 | ORPHAN event: released_bytes=0, balance_update_performed=false | ERROR |

### Usage Invariants

| ID | Check | Severity |
|----|-------|----------|
| U1 | No duplicate usage records (same session_id + cc_request_type + cc_request_number) | ERROR |
| U3 | Usage values must be non-negative | ERROR |

### Charging Interface Checks

| ID | Check | Severity |
|----|-------|----------|
| Gy1 | Active Gy session should have active reservation | WARNING |
| Gy2 | Closed Gy session should not have active reservation | ERROR |
| Gy3 | Active session should not have terminal reservation (released/settled/orphaned) | ERROR |
| Ro1 | Voice usage seconds must be non-negative | ERROR |
| Ro2 | No duplicate SMS charge events | ERROR |

## Session/Reservation State Matrix

The reconciliation engine checks the following state combinations:

### Gy Active Session

| Session State | Reservation State | Result |
|---------------|-------------------|--------|
| active | active | OK |
| active | missing | GY_ACTIVE_SESSION_WITHOUT_RESERVATION (WARNING) |
| active | released/settled/orphaned | ACTIVE_SESSION_WITH_TERMINAL_RESERVATION (ERROR) |
| closing | any | OK (transient) |

### Gy Closed Session

| Session State | Reservation State | Result |
|---------------|-------------------|--------|
| closed | active | CLOSED_SESSION_WITH_ACTIVE_RESERVATION (ERROR) |
| closed | active + mid-recovery | OK (legitimate lifecycle window) |
| closed | terminal | OK |

### Lifecycle Recovery Window

A closed session with an active reservation is **not** flagged if:
- `cleanup_token` is present AND
- `cleanup_stage` is NOT `EVENT_WRITTEN`

This allows legitimate lifecycle recovery where the reservation is being cleaned up.

## Anomaly Types

| Type | Severity | Description |
|------|----------|-------------|
| BALANCE_ACCOUNTING_MISMATCH | CRITICAL | Balance equation violated |
| BALANCE_RESERVED_MISMATCH | CRITICAL | Reservation sum doesn't match balance |
| BALANCE_AVAILABLE_MISMATCH | CRITICAL | Available value incorrect |
| ACTIVE_RESERVATION_WITHOUT_SESSION | ERROR | Orphaned reservation |
| ACTIVE_SESSION_WITH_TERMINAL_RESERVATION | ERROR | Active session has released/settled/orphaned reservation |
| CLOSED_SESSION_WITH_ACTIVE_RESERVATION | ERROR | State inconsistency |
| UNKNOWN_SESSION_STATE | ERROR | Invalid session state |
| STUCK_CLOSING_SESSION | WARNING | Closing session too old |
| CLOSED_SESSION_INCOMPLETE_LIFECYCLE | ERROR | Closed session missing EVENT_WRITTEN |
| MISSING_LIFECYCLE_EVENT | ERROR | Expected event not found |
| DUPLICATE_LIFECYCLE_EVENT | ERROR | Multiple events for same token |
| LIFECYCLE_EVENT_SESSION_MISMATCH | ERROR | Event cleanup_token doesn't match session |
| SAFE_EVENT_ACCOUNTING_MISMATCH | CRITICAL | SAFE event fields wrong |
| SESSION_ONLY_UNEXPECTED_ACCOUNTING_WRITE | CRITICAL | SESSION_ONLY modified balance |
| ORPHAN_RECONCILE_ACCOUNTING_MISMATCH | ERROR | ORPHAN event modified balance |
| DUPLICATE_USAGE_RECORD | ERROR | Duplicate business key |
| INVALID_USAGE_VALUE | ERROR | Negative usage values |
| GY_ACTIVE_SESSION_WITHOUT_RESERVATION | WARNING | Active Gy session without reservation |
| GY_CLOSED_SESSION_WITH_ACTIVE_RESERVATION | ERROR | Closed Gy session with active reservation |
| RO_VOICE_NEGATIVE_USAGE | ERROR | Negative voice usage seconds |
| DUPLICATE_SMS_CHARGE_EVENT | ERROR | Duplicate SMS charge event |
| ORPHAN_SMS_USAGE | WARNING | SMS usage without matching session |

## Stable Anomaly ID

Each anomaly gets a deterministic SHA-256 based ID:
```
SHA256(anomaly_type + imsi + session_id + reservation_id + extra_key)
```

Same anomaly across multiple scans always produces the same ID. Verified with10 consecutive scans producing identical IDs.

## Anomaly Truncation

When a subscriber has more than256 anomalies (OCS_RECON_MAX_ANOMALIES):

- `anomaly_count`: number of anomalies stored in the response (capped at256)
- `total_anomalies_detected`: actual total detected (may exceed256)
- `anomalies_truncated`: `true` if total >256
- Metrics use `total_anomalies_detected` for accurate counting

## Metrics

| Metric | Type | Description |
|--------|------|-------------|
| `ocs_reconciliation_runs_total` | counter | Total reconciliation scans |
| `ocs_reconciliation_subscribers_checked_total` | counter | Total subscribers checked |
| `ocs_reconciliation_anomalies_total` | counter | Total anomalies detected (uncapped) |
| `ocs_reconciliation_warning_total` | counter | WARNING anomalies |
| `ocs_reconciliation_error_total` | counter | ERROR anomalies |
| `ocs_reconciliation_critical_total` | counter | CRITICAL anomalies |

## Runtime-Tested Anomaly Coverage

| Anomaly Type | Test | Status |
|--------------|------|--------|
| BALANCE_ACCOUNTING_MISMATCH | T2 | RUNTIME_TESTED |
| BALANCE_RESERVED_MISMATCH | T3 | RUNTIME_TESTED |
| BALANCE_AVAILABLE_MISMATCH | T4 | RUNTIME_TESTED |
| ACTIVE_RESERVATION_WITHOUT_SUBSCRIBER | T5 | NOT_CHECKABLE (per-subscriber scan) |
| ACTIVE_RESERVATION_WITHOUT_SESSION | T6 | RUNTIME_TESTED |
| SESSION_REFERENCES_MISSING_RESERVATION | T7 | NOT_CHECKABLE (no explicit reservation_id in schema) |
| ACTIVE_SESSION_WITH_TERMINAL_RESERVATION | T9a/b/c | RUNTIME_TESTED |
| CLOSED_SESSION_WITH_ACTIVE_RESERVATION | T8 | RUNTIME_TESTED |
| UNKNOWN_SESSION_STATE | T10 | RUNTIME_TESTED |
| STUCK_CLOSING_SESSION | T11 | RUNTIME_TESTED |
| CLOSED_SESSION_INCOMPLETE_LIFECYCLE | T12 | RUNTIME_TESTED |
| MISSING_LIFECYCLE_EVENT | T13 | RUNTIME_TESTED |
| DUPLICATE_LIFECYCLE_EVENT | T14 | RUNTIME_TESTED |
| LIFECYCLE_EVENT_SESSION_MISMATCH | T15 | RUNTIME_TESTED |
| SAFE_EVENT_ACCOUNTING_MISMATCH | T16 | RUNTIME_TESTED |
| SESSION_ONLY_UNEXPECTED_ACCOUNTING_WRITE | T17 | RUNTIME_TESTED |
| ORPHAN_RECONCILE_ACCOUNTING_MISMATCH | T19 | RUNTIME_TESTED |
| DUPLICATE_USAGE_RECORD | T20 | RUNTIME_TESTED |
| ORPHAN_USAGE_RECORD | T21 | DEFERRED |
| INVALID_USAGE_VALUE | T22 | RUNTIME_TESTED |
| GY_ACTIVE_SESSION_WITHOUT_RESERVATION | T23 | RUNTIME_TESTED |
| GY_CLOSED_SESSION_WITH_ACTIVE_RESERVATION | T24 | RUNTIME_TESTED |
| RO_VOICE_NEGATIVE_USAGE | — | NOT_TESTED (no voice fixture) |
| DUPLICATE_SMS_CHARGE_EVENT | T25 | RUNTIME_TESTED |
| ORPHAN_SMS_USAGE | T26 | DEFERRED |

## Testing

```bash
# Run full test suite
bash misc/tools/test-reconciliation.sh

# Per-subscriber
curl -s "http://127.0.0.17:9090/reconciliation?imsi=001" | jq .

# Global summary
curl -s "http://127.0.0.17:9090/reconciliation" | jq .
```

## Known Limitations

- Session/reservation/usage record limits per subscriber scan (2048/4096/4096)
- No automatic periodic scan (manual invocation only)
- No repair/remediation API (read-only by design)
- Stuck closing session timeout uses hardcoded300s default
- BSON double values are handled (mongosh stores numbers as doubles by default)

## Future Work

- Phase 34.2: Repair workflow
- Phase 34.3: Automatic periodic reconciliation
- Phase 34.4: Historical anomaly tracking
