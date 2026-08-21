# Phase 34.4 Final Closure

## Scope
Ro Voice and SMS online charging via Diameter Gy, including:
- CCR-I/U/T happy path, replay, concurrency, crash handling
- SMS EVENT charging safety
- Reconciliation rules (RV1-RV9, SR1-SR2)

## Regression Census
- 40 unique test suites
- 31 CURRENT regression suites (303 assertions, 0 failures)
- 6 PRE_FIX/ANALYSIS suites (excluded from denominator)
- 3 MIXED suites (CURRENT portions counted, PRE_FIX portions excluded)

### Mixed Suites
| Suite | CURRENT assertions | PRE_FIX assertions |
|-------|-------------------|-------------------|
| test-ro-capacity-concurrency.sh | 4 (C2/C4/C5/C6) | 0 (C1/C3 simulation) |
| test-ro-multi-session.sh | 6 (M4-M9) | 0 (M1-M3 simulation) |
| test-ro-ccrt-settlement-v2.sh | 6 | 0 |

### Excluded PRE_FIX/ANALYSIS Suites
| Suite | Type | Reason |
|-------|------|--------|
| test-cross-path-concurrency.sh | ANALYSIS_TOOL | Fault demonstration tool |
| test-ro-ccri-idempotency.sh | PRE_FIX_REPRODUCER | Pre-fix double-reserve demo |
| test-ro-ccrt-prefix.sh | PRE_FIX_REPRODUCER | Pre-fix CCR-T replay demo |
| test-ro-fault-matrix.sh | ANALYSIS_TOOL | Fault injection documentation |
| test-ro-fault-matrix-r.sh | ANALYSIS_TOOL | Scanner-based fault matrix |

## Production Anomalies

### Ro Voice
| IMSI | Anomaly | Classification |
|------|---------|---------------|
| 001 | Gy: 4 active data_volume reservations (3 with active sessions, 1 with closed session) | PROVEN_HISTORICAL_GAP |
| 002 | voice_used=153, usage_sum=153, session_sum=153 | HEALTHY |
| 003 | RV2=1 (voice_used≠usage_sum), RV3=1 (voice_used≠session_sum), RV8=9 (closed sessions missing TERM usage) | PROVEN_HISTORICAL_GAP |
| 012 | voice_total=3600/0/0/3600, 0 active Ro Voice sessions/reservations | DATA_CHANGE_ORIGIN_UNKNOWN |

**Note**: 001/002/003 active reservations are Gy data_volume (interface_type=null, charging_type=data_volume), NOT Ro Voice (interface_type=ro, charging_type=voice_time). Ro Voice active reservations = 0 for all production IMSIs.

### SMS
| IMSI | sms_total | sms_used | sms_available | usage_sum | diff | SR1 | SR2 |
|------|-----------|----------|---------------|-----------|------|-----|-----|
| 001 | 100 | 0 | 100 | 0 | 0 | 0 | 0 |
| 002 | 100 | 3 | 97 | 0 | 3 | 1 | 0 |
| 003 | 100 | 27 | 73 | 10 | 17 | 1 | 0 |
| 012 | 100 | 2 | 98 | 0 | 2 | 1 | 0 |

### SMS Duplicate Business Keys
0 (verified clean)

### 003 SMS Historical Delta
History: 17 (19→2), 17 (27→10), 17 (current)
HISTORICAL_GAP_DELTA_STABLE = YES

## SMS Missing-Balance Rule
NOT_SAFE_TO_CLASSIFY — sms_total=sms_used=sms_available=0 cannot distinguish "no SMS service" from "zero balance"

## Known Limitations

### Ro Voice
- Global ccri_lock/db_lock: cross-subscriber partially serialized (PERFORMANCE LIMITATION)
- CCR-I I-CRASH1: unattributed reservation gap (FAIL_CLOSED + RECONCILIATION_REQUIRED)
- CCR-U/CCR-T pre-durable process crash: NON_ATOMIC DURABILITY WINDOW
- post-TERM/pre-session-close: SAFE_RESUME

### SMS
- debit_sms→process death→Usage missing: KNOWN NON_ATOMIC DURABILITY WINDOW
- SR1 detectable, automatic attribution/repair: NOT SUPPORTED

## Phase 34.4 New Anomaly Types

### Ro Voice (9 types)
1. OCS_ANOMALY_RO_VOICE_NEGATIVE_USAGE
2. OCS_ANOMALY_RO_VOICE_RESERVED_AGGREGATE_MISMATCH (RV1)
3. OCS_ANOMALY_RO_VOICE_BALANCE_USAGE_MISMATCH (RV2)
4. OCS_ANOMALY_RO_VOICE_SESSION_USAGE_MISMATCH (RV3)
5. OCS_ANOMALY_RO_VOICE_RESERVATION_WITHOUT_SESSION (RV4)
6. OCS_ANOMALY_RO_VOICE_SESSION_WITHOUT_INITIAL_RESERVATION (RV5)
7. OCS_ANOMALY_RO_VOICE_TERMINATION_USAGE_WITH_ACTIVE_SESSION (RV7)
8. OCS_ANOMALY_RO_VOICE_CLOSED_SESSION_MISSING_TERMINATION_USAGE (RV8)
9. OCS_ANOMALY_RO_VOICE_BALANCE_INVARIANT_VIOLATION (RV9)

### SMS (4 types)
1. OCS_ANOMALY_DUPLICATE_SMS_CHARGE_EVENT
2. OCS_ANOMALY_ORPHAN_SMS_USAGE
3. OCS_ANOMALY_RO_SMS_BALANCE_USAGE_MISMATCH (SR1)
4. OCS_ANOMALY_RO_SMS_BALANCE_INVARIANT_VIOLATION (SR2)

**Total Phase 34.4 new anomaly types: 13**

## Reconciliation Capability
- Periodic reconciliation capability: SUPPORTED
- Production periodic execution: DISABLED / OFF
- Manual read-only reconciliation: SUPPORTED

## Repair Candidates (Phase 34.5 input)
| Item | AUTO_REPAIR_SAFE |
|------|-----------------|
| SMS 002 delta+3 | NOT_YET_PROVEN |
| SMS 003 delta+17 | NOT_YET_PROVEN |
| SMS 012 delta+2 | NOT_YET_PROVEN |
| Voice 003 RV2/RV3/RV8 | NOT_YET_PROVEN |
| Voice 001 Gy closed-session-with-active-reservation | NOT_YET_PROVEN |

## Production Write Audit
- Business writes: 0
- Reconciliation metadata writes: allowed (ocs_reconciliation_anomalies)

## Git Checkpoint
HEAD: 7f46a7506

Phase 34.4 key commits:
- Ro Voice: dacec7c76..060f71e1f
- SMS: 104294205..7f46a7506
