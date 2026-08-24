# OCS Reconciliation Repair Safety Model

## Purpose

This document defines the safety model for repairing anomalies detected by the reconciliation engine. It establishes authority hierarchy, repairability classification, and confidence levels for each anomaly type.

**Scope:** Analysis and design only. No production writes are performed.

---

## 1. Repair Principles

Any repair operation MUST satisfy ALL of the following:

| Principle | Description |
|-----------|-------------|
| A. Authoritative source | Clear which collection/field is the source of truth |
| B. Deterministic transformation | Same input → same output, no randomness |
| C. Idempotent | Repeated execution produces same result |
| D. Safe repetition | Second execution is NO_OP, not double-debit/credit |
| E. No fake events | Cannot create historical charging events that never occurred |
| F. Before/after evidence | Complete snapshot of state before and after repair |
| G. Auditable | All repairs logged to ocs_events |
| H. Dry-run default | Production repairs default to dry-run mode |

**Prohibition:** A repair MUST NOT be performed solely to make a balance invariant hold or to clear a reconciliation anomaly. The repair must be independently justified by authoritative evidence.

---

## 2. Authority Hierarchy

### 2.1 ocs_balances Fields

| Field | Classification | Authority Source | Notes |
|-------|---------------|------------------|-------|
| `data_total` | **Authoritative** | Operator/tariff plan | Set at provisioning time |
| `data_used` | **Derived** | SUM(usage.total_octets) WHERE charged=true | Should match SUM of committed usage |
| `data_reserved` | **Operational state** | SUM(active reservations.reserved_octets) | Real-time operational value |
| `data_available` | **Derived** | data_total - data_used - data_reserved | Calculated from above |
| `voice_total` | **Authoritative** | Operator/tariff plan | Set at provisioning time |
| `voice_used` | **Derived** | SUM(voice usage.used_seconds) WHERE cc_request_type=UPDATE/TERM | Should match committed voice usage |
| `voice_reserved` | **Operational state** | SUM(active voice reservations.current_reservation) | Real-time operational value |
| `voice_available` | **Derived** | voice_total - voice_used - voice_reserved | Calculated from above |
| `sms_total` | **Authoritative** | Operator/tariff plan | Set at provisioning time |
| `sms_used` | **Derived** | SUM(sms usage.used_events) WHERE cc_request_type=EVENT | Should match committed SMS usage |
| `sms_available` | **Derived** | sms_total - sms_used | Calculated from above |
| `version` | **Operational state** | Incremented on each balance update | Optimistic lock |

**Key insight:** Balance fields (data_used, voice_used, sms_used) are DERIVED from usage records, not authoritative themselves. The runtime writes to balance FIRST, then to usage. If the process crashes between these writes, the balance is AHEAD of usage.

### 2.2 ocs_usage_records Fields

| Field | Classification | Notes |
|-------|---------------|-------|
| `session_id` | **Authoritative** | From Diameter Session-Id |
| `imsi` | **Authoritative** | From Diameter Subscription-Id |
| `cc_request_type` | **Authoritative** | From Diameter CC-Request-Type |
| `cc_request_number` | **Authoritative** | From Diameter CC-Request-Number |
| `used_seconds` | **Authoritative** | From Diameter Used-Service-Unit |
| `used_events` | **Authoritative** | From Diameter Used-Service-Unit |
| `total_octets` | **Authoritative** | From Diameter Used-Service-Unit |
| `charging_type` | **Authoritative** | Determined by tariff rule |
| `created_at` | **Historical evidence** | Timestamp of creation |

**Key insight:** Usage records are the AUTHORITATIVE source for charging history. They represent what the PGW-C/SMF actually reported.

### 2.3 ocs_sessions Fields

| Field | Classification | Notes |
|-------|---------------|-------|
| `session_id` | **Authoritative** | From Diameter Session-Id |
| `imsi` | **Authoritative** | From Diameter Subscription-Id |
| `state` | **Operational state** | Lifecycle state (active/closing/closed) |
| `used_seconds` | **Derived** | Accumulated from CCR-U/T Used-Service-Unit |
| `used_total` | **Derived** | Accumulated from CCR-U/T Used-Service-Unit |
| `granted_total` | **Derived** | Accumulated from CCA grants |
| `closed_at` | **Historical evidence** | Timestamp of closure |

**Key insight:** Session.used_seconds is accumulated during CCR-U/T processing. It represents what the runtime processed, but the authoritative record is in ocs_usage_records.

### 2.4 ocs_reservations Fields

| Field | Classification | Notes |
|-------|---------------|-------|
| `session_id` | **Authoritative** | From Diameter Session-Id |
| `imsi` | **Authoritative** | From Diameter Subscription-Id |
| `state` | **Operational state** | active/settled/released/closed/orphaned |
| `reserved_octets` | **Operational state** | Current reservation amount |
| `current_reservation` | **Operational state** | Current voice reservation |
| `used_octets` | **Derived** | Settled usage amount |
| `used_seconds` | **Derived** | Settled voice usage |
| `created_at` | **Historical evidence** | Timestamp of creation |
| `settled_at` | **Historical evidence** | Timestamp of settlement |

---

## 3. SMS Authority Analysis

### 3.1 Runtime Write Sequence

```
CCR-U/T received
  ↓
1. ocs_db_debit_sms(imsi, count)
   - $inc: sms_used += count, sms_available -= count
   ↓
2. ocs_db_insert_sms_usage(...)
   - Insert usage record with used_events=count
   ↓
3. If step 2 fails:
   - ocs_db_rollback_sms_debit(imsi, count)
   - $inc: sms_used -= count, sms_available += count
```

**Crash window:** If process crashes after step 1 but before step 2 (or before rollback), the balance is AHEAD of usage records.

### 3.2 Production SMS Anomalies

| IMSI | sms_used | SUM(used_events) | Delta | Diagnosis |
|------|----------|-------------------|-------|-----------|
| 002 | 3 | 0 | +3 | debit committed, usage missing |
| 003 | 27 | 10 | +17 | debit committed, usage missing |
| 012 | 2 | 0 | +2 | debit committed, usage missing |

**Root cause:** Process crash between debit and usage insert (or before rollback).

### 3.3 Can we prove the missing SMS events occurred?

**For SMS002 (+3):**
- sms_used=3 means `ocs_db_debit_sms(imsi, 3)` was called (or 3× `debit_sms(imsi, 1)`)
- No usage records exist
- We CANNOT prove which specific SMS events triggered the debits
- We CANNOT reconstruct session_id, cc_request_number, or event timestamps

**For SMS003 (+17):**
- sms_used=27, SUM(used_events)=10
- 10 usage records exist with used_events=1 each
- 17 debits are unaccounted for
- We CANNOT prove which specific SMS events triggered the 17 missing debits

**For SMS012 (+2):**
- sms_used=2 means `ocs_db_debit_sms(imsi, 2)` was called
- No usage records exist
- We CANNOT prove which specific SMS events triggered the debits

### 3.4 SMS Repairability Decision

| IMSI | Delta | Can reduce sms_used? | Can create usage? | Decision |
|------|-------|---------------------|-------------------|----------|
| 002 | +3 | NO — cannot prove sms_used is wrong | NO — cannot create fake events | **NOT_REPAIRABLE_WITH_CURRENT_EVIDENCE** |
| 003 | +17 | NO — cannot prove sms_used is wrong | NO — cannot create fake events | **NOT_REPAIRABLE_WITH_CURRENT_EVIDENCE** |
| 012 | +2 | NO — cannot prove sms_used is wrong | NO — cannot create fake events | **NOT_REPAIRABLE_WITH_CURRENT_EVIDENCE** |

**Rationale:**
1. We cannot prove that sms_used is wrong — the debits were committed by the runtime
2. We cannot create fake usage records — this would violate principle E (no fake events)
3. The delta represents real charging that occurred but has incomplete metadata
4. The "correct" state is ambiguous — either sms_used is too high OR usage records are missing

---

## 4. Voice003 Authority Analysis

### 4.1 Current State

```
Balance.voice_used = 304
Balance.voice_reserved = 0
Balance.voice_available = 3296
Balance.voice_total = 3600

Sessions: 9 closed, used_seconds_sum = 471
Closed sessions missing TERM usage: 9

SUM(voice usage.used_seconds) WHERE cc_request_type=UPDATE/TERM = 0
```

### 4.2 Why Balance ≠ Session sum?

**Balance.voice_used = 304:**
- This was accumulated by `ocs_db_debit_voice()` calls during CCR-U/T processing
- Each call does: `voice_used += add_used_seconds, voice_reserved -= add_used_seconds`

**Session.used_seconds_sum = 471:**
- This was accumulated in session documents during CCR-U/T processing
- Session.used_seconds is updated independently of the debit

**SUM(voice usage) = 0:**
- No UPDATE or TERMINATION usage records exist for voice_time
- This means usage records were never created (process crash before insert)

**The discrepancy (304 vs 471):**
- Balance.voice_used (304) reflects successful debit_voice calls
- Session.used_seconds (471) reflects what the runtime processed
- The difference (167) may represent:
  - CCR-U where debit succeeded but session update didn't complete
  - CCR-U where both succeeded but usage wasn't recorded
  - Different accumulation semantics between balance and session

### 4.3 Which is authoritative?

| Source | Value | Authority Level |
|--------|-------|-----------------|
| Balance.voice_used | 304 | **Derived** — accumulated from debit_voice calls |
| Session.used_seconds_sum | 471 | **Derived** — accumulated from CCR-U/T processing |
| SUM(voice usage) | 0 | **Authoritative** — but missing (no records) |

**Conclusion:** NONE of these can be proven authoritative:
- Balance (304) is a derived value from debit calls
- Sessions (471) is a derived value from session updates
- Usage (0) is authoritative but missing

**VOICE003_AUTHORITATIVE_SOURCE = NONE_PROVEN**

### 4.4 Can we reconstruct missing Voice Usage?

**Requirements for reconstruction:**
- session_id ✓ (available from session documents)
- cc_request_type ✓ (can infer UPDATE or TERMINATION)
- cc_request_number ✗ (not stored in session, only in usage records)
- used_seconds ✗ (ambiguous: 304 or 471?)
- event time ✗ (not available)
- rating/service context ✗ (partially available from session)

**Conclusion:** Cannot reconstruct with required precision. Missing cc_request_number and ambiguous used_seconds.

---

## 5. Reservation Repair Safety

### 5.1 Active Reservation without Valid Active Session

**Scenario:** Reservation exists with state=active, but no matching active session.

**Can we safely close/invalidate?**
- If session is closed: YES, can set state=released or state=closed
- If session never existed: Ambiguous — may be I-CRASH2 (safe to invalidate)

**Balance impact:**
- Closing reservation releases reserved back to available
- This is SAFE if the reservation is truly orphaned

**Decision:** MANUAL_REPAIR_SAFE (with verification)

### 5.2 Closed/Active State Mismatch

**Scenario:** Session is closed but reservation is active.

**Can we safely close reservation?**
- YES — this is a lifecycle cleanup issue
- The session closure should have closed the reservation

**Balance impact:**
- Closing reservation releases reserved back to available
- This is SAFE — the session is already closed

**Decision:** AUTO_REPAIR_SAFE (after verification delay)

### 5.3 Unattributed Balance Reservation

**Scenario:** balance.data_reserved > SUM(active reservations)

**Can we safely release the difference?**
- This represents a "phantom" reservation — reserved but not tracked
- Releasing it would make the invariant hold
- BUT: we cannot prove which reservation it belongs to

**Decision:** NOT_REPAIRABLE_WITH_CURRENT_EVIDENCE — cannot attribute to specific reservation

---

## 6. Repair Action Taxonomy

### 6.1 REPAIR_BALANCE_DELTA

**Description:** Adjust a balance field by a delta amount.

**Required evidence:**
- Authoritative source (usage records, tariff plan, or operator instruction)
- Exact delta value
- Reason for adjustment

**Precondition:** Balance field is provably wrong

**Postcondition:** Balance invariant holds

**Idempotency key:** SHA-256(imsi + field + delta + reason)

**Rollback:** Possible (reverse delta)

**Audit:** Must log to ocs_events with before/after values

### 6.2 REPAIR_SESSION_STATE

**Description:** Change session state (e.g., active → closed).

**Required evidence:**
- Session exists
- State transition is valid
- No active reservations (for close)

**Precondition:** Session is in inconsistent state

**Postcondition:** Session state is valid

**Idempotency key:** SHA-256(session_id + target_state)

**Rollback:** Not possible (state transitions are one-way)

**Audit:** Must log to ocs_events with before/after state

### 6.3 REPAIR_RESERVATION_STATE

**Description:** Change reservation state (e.g., active → released).

**Required evidence:**
- Reservation exists
- State transition is valid
- Balance impact is known

**Precondition:** Reservation is in inconsistent state

**Postcondition:** Reservation state is valid, balance updated

**Idempotency key:** SHA-256(reservation_id + target_state)

**Rollback:** Not possible (state transitions are one-way)

**Audit:** Must log to ocs_events with before/after state and balance impact

### 6.4 REPAIR_USAGE_RECONSTRUCTION

**Description:** Create missing usage records from authoritative sources.

**Required evidence:**
- Session exists
- cc_request_type is known
- cc_request_number is known
- used_seconds/events is known
- Event time is known

**Precondition:** Usage records are provably missing

**Postcondition:** Usage records exist and match authoritative source

**Idempotency key:** SHA-256(session_id + cc_request_type + cc_request_number)

**Rollback:** Possible (delete created record)

**Audit:** Must log to ocs_events with created record details

### 6.5 REPAIR_METADATA_ONLY

**Description:** Update non-authoritative metadata fields.

**Required evidence:**
- Field is classified as metadata (not authoritative)
- Update does not affect charging logic

**Precondition:** Metadata is incorrect

**Postcondition:** Metadata is correct

**Idempotency key:** SHA-256(document_id + field + new_value)

**Rollback:** Possible (restore old value)

**Audit:** Must log to ocs_events with before/after values

### 6.6 NO_SAFE_REPAIR

**Description:** No repair action is safe with current evidence.

**When to use:**
- Authoritative source is ambiguous
- Required fields are missing
- Multiple interpretations are possible
- Repair could create fake history

---

## 7. Confidence Model

| Level | Definition | Repair Permission |
|-------|-----------|-------------------|
| **PROVEN** | Authoritative source exists, transformation is deterministic | Automatic repair allowed |
| **HIGH_CONFIDENCE** | Strong evidence but some ambiguity | Manual-approved repair only |
| **AMBIGUOUS** | Multiple interpretations possible | No repair — investigate further |
| **UNSAFE** | Repair would violate principles | No repair — document only |

### 7.1 Automatic Repair Eligibility

A repair is eligible for automatic execution ONLY if:
1. Confidence = PROVEN
2. All required evidence is available
3. Idempotency key does not exist in ocs_events
4. Dry-run mode is not enforced

---

## 8. Dry-Run Repair Plan Format

```json
{
  "anomaly_id": "sha256-hex",
  "imsi": "417010000000003",
  "anomaly_type": "RO_SMS_BALANCE_USAGE_MISMATCH",
  
  "evidence": {
    "balance.sms_used": 27,
    "SUM(used_events)": 10,
    "delta": 17,
    "usage_record_count": 10
  },
  
  "proposed_action": "NO_SAFE_REPAIR",
  "target_collection": null,
  "target_document": null,
  "expected_before": null,
  "proposed_after": null,
  "delta": null,
  
  "authority_source": "NONE_PROVEN",
  "confidence": "AMBIGUOUS",
  
  "idempotency_key": null,
  "automatic_allowed": false,
  
  "notes": "Cannot prove sms_used is wrong or create fake usage records"
}
```

---

## 9. Repair Idempotency Design

### 9.1 Operation Identity

Each repair operation has a unique idempotency key:

```
SHA-256(imsi + action_type + target_collection + target_field + delta + reason)
```

### 9.2 Idempotency Check

Before executing any repair:
1. Compute idempotency key
2. Search ocs_events for matching key
3. If found: return NO_OP (already executed)
4. If not found: execute repair and log event

### 9.3 Safe Repetition

- Balance delta: Second execution adds delta again → WRONG
- Must use $inc with exact delta, not $set
- If idempotency key exists, skip execution

---

## 10. History Lifecycle Interaction

### 10.1 Post-Repair Anomaly Resolution

After a repair is executed:
1. Anomaly is NOT immediately marked RESOLVED
2. Subsequent reconciliation scans must verify the anomaly is absent
3. Only after `OCS_RECON_RESOLUTION_MISSING_SCANS` (2) consecutive absent detections → RESOLVED

### 10.2 Prohibition

Repair engine MUST NOT:
- Directly set anomaly status to RESOLVED
- Bypass the normal history lifecycle
- Assume repair fixed the issue without verification

---

## 11. Production Candidate Classification

### 11.1 SMS Candidates

| Candidate | IMSI | Delta | Evidence | Authority | Repairability | Confidence | Auto-allowed |
|-----------|------|-------|----------|-----------|---------------|------------|--------------|
| SMS002 | 417010000000002 | +3 | sms_used=3, SUM=0 | NONE_PROVEN | NOT_REPAIRABLE | AMBIGUOUS | NO |
| SMS003 | 417010000000003 | +17 | sms_used=27, SUM=10 | NONE_PROVEN | NOT_REPAIRABLE | AMBIGUOUS | NO |
| SMS012 | 417010000000012 | +2 | sms_used=2, SUM=0 | NONE_PROVEN | NOT_REPAIRABLE | AMBIGUOUS | NO |

### 11.2 Voice003 Candidates

| Candidate | Type | Evidence | Authority | Repairability | Confidence | Auto-allowed |
|-----------|------|----------|-----------|---------------|------------|--------------|
| Voice003 RV2 | BALANCE_USAGE_MISMATCH | voice_used=304, usage_sum=0 | NONE_PROVEN | NOT_REPAIRABLE | AMBIGUOUS | NO |
| Voice003 RV3 | SESSION_USAGE_MISMATCH | session_sum=471, usage_sum=0 | NONE_PROVEN | NOT_REPAIRABLE | AMBIGUOUS | NO |
| Voice003 RV8 | CLOSED_SESSION_NO_TERM | 9 closed sessions, 0 TERM usage | NONE_PROVEN | NOT_REPAIRABLE | AMBIGUOUS | NO |

---

## 12. Summary Statistics

| Category | Count |
|----------|-------|
| Automatically repairable candidates | 0 |
| Manual-only candidates | 0 |
| Unsafe/no-repair candidates | 6 |

---

## 13. Known Unsafe Cases

### 13.1 SMS Balance > Usage Sum

**Why unsafe:**
- Cannot prove sms_used is wrong (debit was committed)
- Cannot create fake usage records (violates principle E)
- The delta represents real charging with incomplete metadata

**Correct approach:** Document as historical artifact, do not repair.

### 13.2 Voice Balance > Usage Sum

**Why unsafe:**
- Cannot determine authoritative value (304 vs 471)
- Cannot reconstruct missing usage records (missing cc_request_number)
- Multiple possible interpretations

**Correct approach:** Document as historical artifact, do not repair.

### 13.3 Session Missing TERM Usage

**Why unsafe:**
- Cannot prove TERM usage should exist (session may have been closed differently)
- Cannot reconstruct TERM usage (missing required fields)
- May be intentional (session closed by lifecycle, not CCR-T)

**Correct approach:** Document as historical artifact, do not repair.

---

## 14. Future Work

When authoritative evidence becomes available:
1. Implement PROVEN repairs with idempotency
2. Add dry-run mode for all repair operations
3. Integrate with reconciliation history lifecycle
4. Add repair audit trail to ocs_events

---

*Document created: 2026-08-21*
*Analysis based on: source code runtime semantics, production data snapshot*
*No production writes performed*
