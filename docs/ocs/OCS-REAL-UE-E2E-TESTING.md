# OCS Real UE End-to-End Testing

## Phase 34.9 — Real UE E2E Charging & Reconciliation Validation

**Date:** 2026-08-31
**Start Time:** 2026-08-31T08:26:20Z

---

## Environment

| Component | Status |
|-----------|--------|
| ocsd | PID 2734952, Diameter port 3892 |
| smfd | PID 2676220 |
| mmed | PID 1671716 |
| pcscfd | Running (kamailio) |
| MongoDB | OK |
| Metrics | 9090 ready |

---

## UE Identities

| UE | IMSI | MSISDN | Plan |
|----|------|--------|------|
| UE-A | 417010000000002 | 963932000002 | plan_default_10gb |
| UE-B | 417010000000003 | 963932000003 | plan_default_10gb |

---

## Pre-Test Baseline (2026-08-31T08:26:20Z)

### Balance 002

| Field | Value |
|-------|-------|
| data_total | 11811160064 |
| data_used | 2651788860 |
| data_reserved | 62914560 |
| data_available | 9096456644 |
| voice_total | 3600 |
| voice_used | 153 |
| voice_reserved | 0 |
| voice_available | 3447 |
| sms_total | 100 |
| sms_used | 3 |
| sms_available | 97 |

### Balance 003

| Field | Value |
|-------|-------|
| data_total | 137438953472 |
| data_used | 3042406002 |
| data_reserved | 115343360 |
| data_available | 134281204110 |
| voice_total | 3600 |
| voice_used | 404 |
| voice_reserved | 0 |
| voice_available | 3196 |
| sms_total | 100 |
| sms_used | 33 |
| sms_available | 67 |

### Active Sessions (pre-test)

| IMSI | Gy Active | Ro Voice Active |
|------|-----------|-----------------|
| 002 | 12 | 0 |
| 003 | 22 | 0 |

### Active Reservations (pre-test)

| IMSI | Count | Total Reserved |
|------|-------|----------------|
| 002 | 5 | 52428800 |
| 003 | 11 | 115343360 |

---

## Pre-Existing Anomalies (PRE_EXISTING_ANOMALY_SET)

### 002 Anomalies: 29 total

| Type | Count | Status |
|------|-------|--------|
| BALANCE_RESERVED_MISMATCH (1) | 1 | OPEN |
| ACTIVE_SESSION_WITH_TERMINAL_RESERVATION (7) | 3 | OPEN |
| ORPHAN_USAGE_RECORD (18) | 2 | OPEN |
| GY_ACTIVE_SESSION_WITHOUT_RESERVATION (20) | 17 | mixed |
| GY_CCRI_MISSING_INITIAL_RESERVATION (23) | 2 | OPEN |
| GY_CCRU_MISSING_GRANT_RESERVATION (28) | 3 | OPEN |
| RO_SMS_BALANCE_USAGE_MISMATCH (48) | 1 | OPEN (SR1) |

### 003 Anomalies: 85 total

| Type | Count | Status |
|------|-------|--------|
| ACTIVE_SESSION_WITH_TERMINAL_RESERVATION (7) | 6 | OPEN |
| ORPHAN_USAGE_RECORD (18) | 22 | OPEN |
| GY_ACTIVE_SESSION_WITHOUT_RESERVATION (20) | 38 | mixed |
| GY_CCRI_MISSING_INITIAL_RESERVATION (23) | 14 | OPEN |
| GY_CCRU_MISSING_GRANT_RESERVATION (28) | 3 | OPEN |
| RO_VOICE_BALANCE_USAGE_MISMATCH (39) | 1 | OPEN (RV2) |
| RO_SMS_BALANCE_USAGE_MISMATCH (48) | 1 | OPEN (SR1) |

---

## Historical Gap Baselines

### SMS Gap (SR1 semantics)

| IMSI | sms_used | SUM(used_events) | Gap |
|------|----------|-------------------|-----|
| 002 | 3 | 0 | 3 |
| 003 | 33 | 16 | 17 |

### Voice Gap (RV2 semantics)

| IMSI | voice_used | SUM(used_seconds) | Gap |
|------|------------|-------------------|-----|
| 003 | 404 | 100 | 304 |

---

## Test Group A — Gy Data Normal Lifecycle

### Gy002: Complete CCR-I/U/T Lifecycle

**Session:** `smf.epc.mnc001.mcc417.3gppnetwork.org;1788146597;90;app_gy`

| Step | Time (UTC) | Result |
|------|------------|--------|
| CCR-T (prior session;90) | 16:32:47 | settled: used=1491287, released=8994473, state=closed |
| CCR-I (new session;98) | 16:32:50 | granted=10485760, data_available=9097977720 |
| CCR-U (session;98, req#1) | 16:37:50 | used=75314, granted=10485760 |

**Evidence:** OCS log lines at 16:32:47–16:37:50

### Gy003: Active CCR-U Observed

**Session:** `smf.epc.mnc001.mcc417.3gppnetwork.org;1788146597;88;app_gy`

| Step | Time (UTC) | Result |
|------|------------|--------|
| CCR-U (session;88, req#4) | 16:32:09 | used=8268934, settled, new reservation |
| CCR-U (session;96, req#1) | 16:33:06 | used=10486096, overuse=336 |

### Cross-Subscriber Isolation

002 and 003 charging is independent. Session IDs and timestamps show no cross-contamination.

---

## Test Group B — Ro Voice

### Voice 002→003 (15:00:42 UTC)

| Step | Time | Result |
|------|------|--------|
| CCR-I | 15:00:42 | granted_seconds=60, voice_available=3447 |
| CCR-T | 15:00:43 | used_seconds=0, released=60 (immediate hangup) |

**Result:** Caller hangup. Session closed, reservation released.

### Voice 003→002 (16:33:12 UTC) — Normal Call

| Step | Time | Result |
|------|------|--------|
| CCR-I | 16:33:12 | granted_seconds=60, reserved=60, voice_available=3136 |
| CCR-U | 16:34:09 | used_seconds=55, swap_session, new_grant=60 |
| CCR-T | 16:34:24 | used_seconds=16 (final), released=44, debited, state=closed |

**Total call duration:** ~72 seconds (55s first leg + 16s final)
**Result:** Callee hangup. Session closed, reservation released.

### Voice Invariants (post-test)

| IMSI | voice_reserved | Active Voice Reservations | Match |
|------|---------------|--------------------------|-------|
| 002 | 0 | 0 | YES |
| 003 | 0 | 0 | YES |

---

## Test Group C — Ro SMS

### SMS 002→003 (16:33:02 UTC)

| Field | Value |
|-------|-------|
| Session | scscf.ims.mnc001.mcc417.3gppnetwork.org;2000495391;20 |
| CCR-E | cc_request_type=EVENT, rating_group=4001 |
| Debit | sms_available: 67→66 |
| Result | 2001 |

### SMS 002 Sent (16:33:04 UTC)

| Field | Value |
|-------|-------|
| Session | scscf.ims.mnc001.mcc417.3gppnetwork.org;2000495391;21 |
| CCR-E | cc_request_type=EVENT, rating_group=4001 |
| Debit | sms_available: 97→96 |
| Result | 2001 |

---

## Post-Test Balance (2026-08-31T08:38:06Z)

### Balance 002

| Field | Pre | Post | Delta |
|-------|-----|------|-------|
| data_used | 2651788860 | 2660859676 | +9070816 |
| data_reserved | 62914560 | 62914560 | 0 |
| data_available | 9096456644 | 9087385828 | -9070816 |
| voice_used | 153 | 153 | 0 |
| voice_reserved | 0 | 0 | 0 |
| voice_available | 3447 | 3447 | 0 |
| sms_used | 3 | 4 | +1 |
| sms_available | 97 | 96 | -1 |

### Balance 003

| Field | Pre | Post | Delta |
|-------|-----|------|-------|
| data_used | 3042406002 | 3131347072 | +88941070 |
| data_reserved | 115343360 | 115343360 | 0 |
| data_available | 134281204110 | 134192263040 | -88941070 |
| voice_used | 404 | 475 | +71 |
| voice_reserved | 0 | 0 | 0 |
| voice_available | 3196 | 3125 | -71 |
| sms_used | 33 | 34 | +1 |
| sms_available | 67 | 66 | -1 |

### Balance Invariants (post-test)

| IMSI | Invariant | Sum | Total | Match |
|------|-----------|-----|-------|-------|
| 002 | data_used+rsv+avail | 11811160064 | 11811160064 | YES |
| 002 | voice_used+rsv+avail | 3600 | 3600 | YES |
| 002 | sms_used+avail | 100 | 100 | YES |
| 003 | data_used+rsv+avail | 137438953472 | 137438953472 | YES |
| 003 | voice_used+rsv+avail | 3600 | 3600 | YES |
| 003 | sms_used+avail | 100 | 100 | YES |

---

## Historical Gap Analysis

### SMS Gap Delta

| IMSI | Gap Before | Gap After | Delta |
|------|------------|-----------|-------|
| 002 | 3 | 3 | 0 (unchanged) |
| 003 | 17 | 17 | 0 (unchanged) |

### Voice Gap Delta (003)

| Metric | Before | After | Delta |
|--------|--------|-------|-------|
| voice_used | 404 | 475 | +71 |
| SUM(used_seconds) | 100 | 171 | +71 |
| Gap | 304 | 304 | 0 (unchanged) |

**Historical gaps did not worsen.**

---

## Post-Test Anomaly Analysis

### 002: 29→29 (UNCHANGED)

No new anomalies introduced.

### 003: 85→85 (UNCHANGED)

No new anomalies introduced.

### Classification

All anomalies: PRE_EXISTING_UNCHANGED

---

## Abnormal Release

Not tested in this phase. Both phones maintained stable connections throughout.
Future phases may include controlled airplane-mode tests.

---

## Production Safety

| Check | Value |
|-------|-------|
| Production Repair applies | 0 |
| Production automatic repair | OFF |
| Production manual repair | OFF |
| Repair operations in DB | 0 |

---

## Regression

| Suite | Result |
|-------|--------|
| Repair engine (24 assertions) | 24 PASS / 0 FAIL |
| Review (14 assertions) | 14 PASS / 0 FAIL |

---

## Known Limitations

1. Abnormal release (airplane mode) not tested — requires physical intervention
2.002→003 voice call observed only as immediate hangup (used=0);003→002 provided full CCR-I/U/T lifecycle
3. Gy data sessions are long-lived; only CCR-U observed during test window (CCR-I/CCR-T happen at session boundaries)
4. Historical SR1/RV2 anomalies remain OPEN — these are pre-existing gaps, not caused by Phase34.9

---

## Evidence Files

- OCS log: `/usr/local/src/open5gs/install/var/log/open5gs/ocs.log`
- Diameter pcap: `/tmp/phase34.9_evidence/diameter_002_003.pcap`
