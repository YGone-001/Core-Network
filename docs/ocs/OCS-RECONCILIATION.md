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
| R3 | Reservation state must be consistent with session state | ERROR |

### Session Invariants

| ID | Check | Severity |
|----|-------|----------|
| S1 | Session state must be one of: active, closing, closed | ERROR |
| S2 | Closing session must not be stuck beyond timeout | WARNING |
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
| Gy2 | Closed session should not have active reservation | ERROR |
| Ro1 | Voice usage seconds must be non-negative | ERROR |
| Ro2 | No duplicate SMS charge events | ERROR |

## Anomaly Types

| Type | Severity | Description |
|------|----------|-------------|
| BALANCE_ACCOUNTING_MISMATCH | CRITICAL | Balance equation violated |
| BALANCE_RESERVED_MISMATCH | CRITICAL | Reservation sum doesn't match balance |
| BALANCE_AVAILABLE_MISMATCH | CRITICAL | Available value incorrect |
| ACTIVE_RESERVATION_WITHOUT_SESSION | ERROR | Orphaned reservation |
| CLOSED_SESSION_WITH_ACTIVE_RESERVATION | ERROR | State inconsistency |
| UNKNOWN_SESSION_STATE | ERROR | Invalid session state |
| STUCK_CLOSING_SESSION | WARNING | Closing session too old |
| MISSING_LIFECYCLE_EVENT | ERROR | Expected event not found |
| DUPLICATE_LIFECYCLE_EVENT | ERROR | Multiple events for same token |
| SAFE_EVENT_ACCOUNTING_MISMATCH | CRITICAL | SAFE event fields wrong |
| SESSION_ONLY_UNEXPECTED_ACCOUNTING_WRITE | CRITICAL | SESSION_ONLY modified balance |
| DUPLICATE_USAGE_RECORD | ERROR | Duplicate business key |
| INVALID_USAGE_VALUE | ERROR | Negative usage values |
| GY_ACTIVE_SESSION_WITHOUT_RESERVATION | WARNING | Active session without reservation |

## Stable Anomaly ID

Each anomaly gets a deterministic SHA-256 based ID:
```
SHA256(anomaly_type + imsi + session_id + reservation_id + extra_key)
```

Same anomaly across multiple scans always produces the same ID.

## Metrics

| Metric | Type | Description |
|--------|------|-------------|
| `ocs_reconciliation_runs_total` | counter | Total reconciliation scans |
| `ocs_reconciliation_subscribers_checked_total` | counter | Total subscribers checked |
| `ocs_reconciliation_anomalies_total` | counter | Total anomalies detected |
| `ocs_reconciliation_warning_total` | counter | WARNING anomalies |
| `ocs_reconciliation_error_total` | counter | ERROR anomalies |
| `ocs_reconciliation_critical_total` | counter | CRITICAL anomalies |

## Testing

```bash
# Per-subscriber
curl -s "http://127.0.0.17:9090/reconciliation?imsi=417010000000003" | jq .

# Global summary
curl -s "http://127.0.0.17:9090/reconciliation" | jq .
```

## Known Limitations

- Session/reservation/usage record limits per subscriber scan (2048/4096/4096)
- No automatic periodic scan (manual invocation only)
- No repair/remediation API (read-only by design)
- Stuck closing session timeout uses hardcoded300s default

## Future Work

- Phase 34.2: Repair workflow
- Phase 34.3: Automatic periodic reconciliation
- Phase 34.4: Historical anomaly tracking
