# SMF PFCP Recovery and Charging Exposure Operations

This document describes the supported recovery and operator inspection contract for SMF 5GC Nchf charging after interruption. Full active PDU Session restoration is not implemented.

## 1. Charging-path restoration compatibility

On an SMF restart detected by the UPF (new CP Recovery Time Stamp), the UPF retains existing PFCP sessions, stops URR accounting timers, sets all FARs to DROP (fail-closed forwarding gate), and arms a bounded 300-second retention timer. The SMF recovery owner determines disposition:

- 5GC Nchf/charged sessions with S-NSSAI and a quota-bearing URR (vol_quota.tovol): the SMF durable charging recovery coordinator replays pending durable Nchf operations, combines Query URR with FAR DROP, settles unreported usage via an Update on the original ChargingDataRef, deletes the PFCP session and completes Nchf Release. Stale grants are never restored after a UPF restart.
- EPC Gy (no S-NSSAI) and non-charged 5GC sessions (no quota-bearing URR): the UPF removes them immediately on SMF restart, preserving legacy deletion behavior. On a live UPF-restart restoration, a legacy Restoration-Indication establishment request also deletes any retained gated session with the same CP F-SEID before recreating it, preventing duplicate PFCP rules.
- Unrelated sessions/different SMF nodes: restoration matches only sessions owned by the re-associating PFCP node; recovery journals bind CP/UP F-SEIDs, endpoint, PFCP Node ID and association generation and refuse mismatch.
- Retention expiry: if no recovery owner cleans a gated session within the bounded retention period, the UPF removes the retained session (forwarding was inactive while gated).

## 2. PFCP identity and generation binding

Journal schema v2 persists CP/UP F-SEIDs, textual PFCP peer endpoint, UPF PFCP Node ID type/value (IPv4/IPv6/lower-case FQDN), local SMF CP Node ID type/value, association generation (UPF Recovery Time Stamp at establishment), URR ID, UL/DL FAR IDs, UR-SEQN and validity. Schema v1 records remain readable. Older v2 records missing Node-ID fields use a logged legacy endpoint fallback and are not treated as modern Node-ID identity proof.

Recovery requires identity verification before gating, deletion or settlement: UPF Node ID mismatch -> UPF_IDENTITY_MISMATCH; CP owner mismatch -> RECOVERY_OWNER_MISMATCH; generation mismatch -> UPF_RESTARTED. Mismatches fail closed and preserve the active reservation.

## 3. Unknown PFCP establishment outcome

Standard PFCP has no generic remote session enumeration or lookup by CP F-SEID. If PFCP Session Establishment was dispatched but the UP F-SEID was not durably recorded, the SMF cannot safely query or delete the unknown UPF session. It persists UNRESOLVED class=UNKNOWN_ESTABLISHMENT and leaves the CHF reservation active as visible exposure. It does not invent a session-list procedure or force a global UPF reset. If establishment was never dispatched, legacy cleanup Release remains the safe path. Completed sessions with release_completed or a recorded UP F-SEID are never reclassified as UNKNOWN_ESTABLISHMENT during startup recovery.

## 4. Final Usage and PFCP deletion durability

The UPF keeps a bounded identity-scoped deletion-response tombstone (fixed capacity 1024 entries, 300-second TTL, keyed by peer PFCP node, UP-SEID, CP-SEID and local UPF recovery/generation). When a PFCP Session Deletion Request is processed, final usage is snapshotted before the UPF session is removed and stored in the tombstone. Duplicate deletion requests or deletion-response replay return the cached final usage response; a deletion request for an absent session without a tombstone returns Cause 65.

SMF recovery semantics:

- A durable Query URR snapshot (recovery_final_usage_frozen=true) is persisted before recovery Update/Release; deletion Cause 65 after that frozen snapshot is accepted as confirmed absence with durable final usage.
- Cause 65 without durable final usage is not treated as financial closure. Recovery probes with a Session Deletion Request; a tombstone response with a usage report is settled by another Update on the original resource.
- Cause 65 without tombstone/usage and without a durable frozen snapshot is classified UNRESOLVED class=MISSING_FINAL_USAGE and is not released.
- A deletion response accepted with no usage report and no frozen snapshot is also classified MISSING_FINAL_USAGE.
- Additional deletion/tombstone usage is UR-SEQN deduplicated and settled by a recovery Update before final Release.

## 5. Durable deduplication and journal compaction

A per-session deterministic UR-SEQN summary record (SMF_JOP_UR_SEQN_SUMMARY) persists the maximum observed report sequence, epoch and identity scope (charging session, CP/UP F-SEIDs, Node ID, association generation, URR ID). It uses 32-bit serial-number arithmetic for wrap handling and stays non-terminal while the session is open, so compaction retains it even when old terminal operation snapshots are pruned. On Release completion the summary becomes terminal and is pruned under bounded 512-terminal retention. Missing historical summaries fall back to exact identity-scoped journal operation matches. UNRESOLVED recovery records are non-terminal and are never removed by compaction.

## 6. Supported usage counter range and invalid journal evidence

Journal 64-bit amounts are stored as unsigned decimal strings; invalid decimal strings or negative/out-of-range values fail journal loading closed. UPF counters and SMF deltas use overflow-checked/saturating uint64 arithmetic. The supported Nchf financial volume range is 0..2^53-1 (exact JSON integer limit). Nchf request volume/integer fields are emitted as exact decimal JSON tokens (not binary64-formatted numbers), so values up to 2^53-1 round-trip without scientific-notation or mantissa rounding. Recovery or normal Nchf propagation of usage exceeding that range is rejected/quarantined as UNRESOLVED class=USAGE_RANGE_UNSUPPORTED (same-session PFCP counter regression is UNRESOLVED class=COUNTER_REGRESSION); it is never rounded down or converted through floating-point financial arithmetic. PFCP Volume Measurement aggregation is saturating and preserves total-only reports; 32-bit PFCP unsigned fields and 64-bit journal decimal-string persistence boundaries are preserved without truncation.

## 7. Unresolved charging exposure lifecycle

Recovery records use two operational states:

- RECOVERY_REQUIRED: transient state eligible for automatic retry on association/SMF restart with a bounded attempt limit (8 attempts).
- UNRESOLVED: review-required state; permanent classes UPF_RESTARTED, SESSION_ABSENT, UNKNOWN_ESTABLISHMENT, UNRESOLVED_USAGE, UPF_IDENTITY_MISMATCH, RECOVERY_OWNER_MISMATCH, MISSING_FINAL_USAGE, USAGE_RANGE_UNSUPPORTED, COUNTER_REGRESSION are not automatically retried. Attempt-limit exhaustion uses RETRY_EXHAUSTED which can be re-armed only through an audited operator retry request after review.

The SMF never invents usage, never settles unknown usage as zero, never automatically debits the entire reservation or releases by age/timeout alone, and never treats safe unresolved classification as successful financial recovery.

## 8. Operator inspection and bounded retry

Tool (read-only except an audited request file):

  misc/tools/5gc/smf-charging-exposure.py --journal-dir <dir> [--ocs-url <url>] <command>
    list [--all]
    inspect <recovery_identity>
    dry-run <recovery_identity>
    retry <recovery_identity>
    review <recovery_identity> [--output <file>]

- list: lists unresolved and recovery-pending operations.
- inspect: shows protected subscriber ref, ChargingDataRef, producer, charging path, PFCP identity/generation, last known grant (not authoritative reserved balance), confirmed/recovered usage, unknown-usage indicator, OCS read-only reservation correlation, last result, reason class, retry eligibility, last attempt timestamp and next action.
- dry-run: read-only recovery assessment; never modifies financial state.
- retry: only for eligible transient/RETRY_EXHAUSTED classes; writes a mode-0600 request file under <journal_dir>/operator_retry/<op_id>.req. SMF consumes and renames it to .done (or .rejected) on next controlled startup, resets attempts and retains original operation identities. It never mutates balances/reservations or OCS MongoDB.
- review: produces an auditable unrecoverable-usage review package. It proposes no automatic financial adjustment; owner financial policy authorization is required and financial mutation authority remains in OCS.

OCS correlation uses existing read-only HTTP endpoints /reservation-info?session_id=chf-<ChargingDataRef> and /usage-info?session_id=chf-<ChargingDataRef>. If OCS is unreachable the tool reports observed_source=unavailable and does not present the local last grant as authoritative reserved balance.

## 9. Pending report / Query URR concurrency

UPF Session Report Response commits a pending snapshot only when the response transaction's original URR-ID and report UR-SEQN both match the pending report; a delayed old acknowledgement cannot commit a newer pending report, and a response for one URR cannot commit another URR's pending snapshot even when their per-URR UR-SEQNs are equal. Query URR response cache is per URR (keyed by URR ID + Query URR Reference), holds up to two usage report entries, is overwritten by a new reference and cleared when the URR/session is removed; a Query URR without a Query URR Reference is always evaluated fresh rather than served from the cache.

## 10. Authorization boundaries

Isolated recovery qualification is authorized. Live SMF/UPF/SCP/NRF/PCF replacement, Nchf activation, subscriber charging-path changes, database index changes, direct balance adjustment, historical financial repair and forced reservation release require separate explicit authorization. OCS financial mutation authority remains in OCS/CHF.

## 11. PFCP volume quota admission and packet-granularity bound

The UPF enforces the PFCP Volume Quota as a strict forwarding budget per grant
cycle.  Each URR keeps a quota baseline (cumulative octets at the last quota
grant/renewal) and a blocked flag.  Before accounting and forwarding an inner IP
packet, the UPF checks every quota-bearing URR associated with the matching PDR:
if measured bytes since the quota baseline plus the candidate packet length
would exceed the granted Volume Quota, the packet is dropped and is not added to
the counters.  No fixed correction constant is subtracted or added.

When the quota is exhausted or a packet is rejected by this admission gate, the
UPF sends a Usage Report with the Volume Quota trigger (once per pending report
window) and keeps forwarding blocked for that URR until the SMF installs a new
positive grant through PFCP Update URR. A zero or absent grant never renews the
quota baseline and never clears the blocked state; quota baseline/blocking state
is updated only after the complete PFCP Session Modification request has been
validated and accepted. Once quota_blocked is set, every subsequent packet for
that URR is rejected until a positive PFCP Update URR renews the baseline, so
small packets cannot slip through after the block report while termination is
in flight.  Accepting a Session Report Response advances the
pending snapshot; a delayed acknowledgement is matched by its original UR-SEQN
and cannot commit a newer snapshot or overwrite Query URR state.  Query URR while
a report is pending returns the pending snapshot as its own entry followed by
the delta accumulated since that snapshot, preserving both parts for recovery.

The measurable quantity is the inner IP packet length (the IP packet carried in
GTP-U on N3 / delivered on the UPF TUN), not the outer GTP-U/UDP/IP transport
headers.  Because forwarding is decided per packet, a grant smaller than the
next packet or with a remainder smaller than the next packet cannot be used
partially: the packet is dropped, leaving at most grant-1 octets unused when
packets do not divide the grant.  Forwarded usage never exceeds the granted
quota; there is no fixed 24-octet overshoot constant.  The same admission gate
covers uplink, downlink and hairpin downlink forwarding.

## 12. Nchf DNN handling

DNN matching for SMF Nchf charging-path selection is case-insensitive (3GPP DNN
labels are case-insensitive), and the Nchf request body `dnnId` is canonicalized
to lowercase before sending to CHF so it matches canonical tariff rules. The
original DNN is preserved for PDU session handling.
## 13. Nchf quota response and failure handling

SMF Nchf Create/Update response handling:

- A valid positive grant installs PFCP Update URR with the granted volume and threshold; UPF renews its per-grant baseline only after accepting the complete modification.
- A 2001 response with no grantedUnit (or grantedUnit totalVolume 0) from CHF (including OCS balance exhaustion / Final-Unit TERMINATE) does not install or renew any PFCP quota. With finalUnitIndication the SMF sends PFCP Session Deletion first, collects the final usage from the deletion response, and then sends Nchf Release carrying that remaining usage; it does not send an early zero-usage Release.
- HTTP 4xx Update refusal is treated as a definite pre-execution refusal: the pre-Update report snapshot is restored so the termination Release settles the unreported usage, and no new quota is installed.
- HTTP timeout, malformed/invalid 200 Update responses and other non-4xx failure statuses are treated as unknown outcome: the journal keeps OUTCOME_UNKNOWN, the UPF old grant and quota-blocked state stay intact, no zero-usage Release is emitted, the charging exposure is marked UNRESOLVED (RETRY_EXHAUSTED), and recovery on restart replays the identical Update operation/sequence idempotently before cleanup Release.
- Update retries are bounded by the configured retry count; a delayed/retransmitted response cannot install a second grant because operation identity (ChargingDataRef + invocationSequenceNumber + payload fingerprint) is stable.
## 14. Nchf response validation, final usage and durable quarantine (2026-12-17)

- One authoritative response evaluator (`smf_nchf_evaluate_response`, unit-tested in
  `tests/unit/nchf-response-test.c`) decides every Create/Update/Release response.
  A rejected HTTP status (4xx) is a known pre-execution refusal and never supplies a
  usable grant, even if its body carries resultCode 2001 and grantedUnit. A malformed or
  ambiguous 200/201 response is an unknown outcome (fail-closed, unresolved exposure).
- Grant validation requires exactly one unit for the configured rating group, an integral
  resultCode/ratingGroup/validityTime, an integral totalVolume within 0..2^53-1, and a valid
  finalUnitAction (TERMINATE). Zero/absent grant is accepted only together with TERMINATE;
  zero/absent grant without FUI is rejected as ambiguous. Fractional or out-of-range volumes
  are rejected and never truncated; non-2001 result codes never carry a usable grant.
- Release outcomes are explicit: HTTP 200/204/410 succeed; other 4xx are known refusals
  (TERMINAL_FAILURE `release_rejected`); transport loss, 5xx, malformed responses and other
  ambiguous outcomes keep `OUTCOME_UNKNOWN` (`release_outcome_unknown` or
  `release_transport_unknown`), are replayed by bounded recovery and are retained as
  UNRESOLVED exposure (MISSING_FINAL_USAGE) whether or not the session still exists.
- A PFCP Session Report Request or 5G deletion Response with an already durable UR-SEQN
  (per session/URR/node/generation identity) is acknowledged without adding its volume again.
  A blocked URR reports once even when measured usage is zero (for example the first packet
  is larger than the whole grant), so the SMF can obtain a renewal or termination decision.
- Out-of-range usage (above 2^53-1 or uint64 overflow) is quarantined before the PFCP report
  is acknowledged: the recovery record stores exact decimal `raw_ul`/`raw_dl` and cumulative
  values, the offending UR-SEQN, class USAGE_RANGE_UNSUPPORTED (13), and state UNRESOLVED.
  Restart preserves the exact values and does not replay the measurement.
- Release delivery during `wait_5gc_n1_n2_release` is adopted before FSM dispatch and handled
  explicitly; if both N1 and N2 legs are already released the cleanup transition is completed
  instead of logging an unmatched event.

## 15. Grant/Release disposition, late Release exposure and renewal quota coverage (2026-12-18)

- `smf_nchf_evaluate_response` separates Release 200/204 committed settlement, HTTP 410
  resource closure (never success), and unresolved financial exposure. Cause
  `FINAL_USAGE_UNRESOLVED_AFTER_RELEASE` or nonzero reported usage on a 410 is persisted as
  UNRESOLVED exposure (class MISSING_FINAL_USAGE) with exact `used/ul/dl` preserved; a bare or
  zero 410 remains distinct resource closure (`release_resource_closed`). Normal, detached and
  recovery paths classify and preserve this metadata consistently; recovery treats UNRESOLVED
  Release as terminal unresolved exposure rather than redispatching indefinitely.
- Renewal PFCP quota is the OCS grant minus usage already reported to SMF after the OCS
  baseline window: `effective = max(0, G - (cur_cumulative - last_ocs_baseline))`
  (`smf_nchf_effective_grant`, unit-tested in the response test). `gy-handler.c` installs this
  effective quota for both Nchf and Gy updates; UPF sets `quota_base_total` from its last
  acknowledged usage report so in-flight old-grant bytes consume the new grant instead of a
  reset baseline. Together they prevent double-granting in-flight bytes during positive or
  partial renewal.
- Unit tests now run 70 checks (`nchf-response`). Reproducible real-component scripts:
  `tests/nchf/run-nchf-regressions.sh` (45 assertions), `run-late-release-fullpath.sh`
  (real OCS+SMF: prepared nonzero Release, OCS HOLD cleanup, late 410, UNRESOLVED journal and
  preserved usage), `run-inflight-renewal-ocs.sh` (real OCS+SMF/UPF hold at settlement,
  in-flight bytes counted against renewal, exact debit/forwarding).

## 16. Dual-repo release gate closure: late outcome persistence and Core CI first-error diagnostics (2026-12-18)

- OCS late-invocation handling now returns 410/404 only after the unresolved/closure outcome is
  fully durable (state=1). If outcome begin/group/finish persistence fails, OCS returns HTTP 503
  `LATE_USAGE_OUTCOME_PERSIST_FAILED`; an incomplete state=0 record is resumed only by the same
  request identity/fingerprint. SMF's evaluator treats 5xx as ambiguous/outcome-unknown (not a
  known 4xx refusal and never committed settlement), so the journal keeps the operation pending
  with original used/UL/DL and retry semantics; a late 410 with cause
  `FINAL_USAGE_UNRESOLVED_AFTER_RELEASE` remains UNRESOLVED exposure; committed Release replay
  remains 200/204 only. Retry/conflict/replay preserve the original usage and identity.
- OCS protocol-5 renewal shares the durable session admission barrier with cleanup/termination:
  renewal first blocks cleanup; cleanup/termination first refuses renewal with no new target
  reservation or grant. SMF grants remain bounded by effective renewal quota and UPF last-report
  baseline as documented in section 15.
- Core CI diagnostics: `tests/common/application.c` child worker failures now log the first
  failing NF name/index, spawn/exit/join result and a redacted output tail before the generic
  assertion; the Ubuntu CI workflow verifies the MongoDB service port is reachable before
  `Test xCloud` and dumps the Meson test log tail on failure. No test retry, timeout increase
  or assertion weakening is used.
- Paired isolated qualification re-runs the OCS late-release/outcome suites and Core real
  OCS+SMF/UPF late-release/in-flight renewal fullpath scripts against the same candidate pair;
  results and acceptance ledger are recorded in local ignored reports only.

## 17. Durable Release receipt handoff for exact OCS 503 (2026-12-21)

### 17.1 Trusted classification (Release-only)

- Only a configured Nchf Release response with `response_received=true`, HTTP status 503,
  content type `application/problem+json`, a complete ProblemDetails JSON document (no
  trailing data) containing non-empty `type`/`title`, numeric `status` exactly 503 and
  exact `cause=LATE_USAGE_OUTCOME_PERSIST_FAILED` is eligible for durable handoff. If a
  producer header is present it must match the bound SMF producer; an unbound or mismatched
  response producer is rejected.
- Generic 500/503, JSON content type, missing/wrong/substring cause, truncated or malformed
  body, transport-unknown responses, non-Release operations, and old journal records without
  a handoff marker stay on the existing conservative path (OUTCOME_UNKNOWN/terminal/unresolved
  as before). They do not gain the new redelivery eligibility.
- `smf_nchf_evaluate_response_ex()` carries the new `late_outcome_retryable` flag while
  the original `smf_nchf_evaluate_response()` wrapper remains compatible. Exactly one
  response classification sets `settlement_committed`, `resource_closed`,
  `unresolved_financial`, `known_refusal` or the new retryable flag; the retryable flag
  never supplies a grant or marks settlement.

### 17.2 Durable identity, persistence and bounds

- Before any retry is scheduled, the original Release operation persists handoff metadata in
  the existing v2 charging journal (new fields default to 0 for old records and are ignored
  by old readers; schema version stays 2):
  `release_handoff_version=1`, state, attempts/max (3), millisecond `next_at`, last attempt
  time, initial HTTP 503 status, initial cause `LATE_USAGE_OUTCOME_PERSIST_FAILED`, initial
  last status/cause, SHA-256 of the immutable `request_body`, and rating group. The original
  `op_id`, session, ChargedDataRef, producer/target binding, sequence, used/UL/DL and
  complete request body are retained unmodified; no new sequence or request body is built.
- Persistence requires a complete journal append (fsync). If append fails, no retry claim or
  schedule is created and the caller keeps the existing conservative unresolved path. The
  original write-ahead PREPARED body remains the source of truth, so a crash at `after-finish`
  or before the response is recorded means the original outcome may already exist in OCS;
  retries always use the same operation/invocation identity and body, never assume the write
  did not happen.
- Before each redelivery the stored body is re-parsed and validated against the journaled
  identity: Release op type, session/resource, subscriber hash, invocation sequence,
  timestamp, consumer identity, single supported rating group, exact used total, cumulative
  UL/DL consistency, charging id, PSI and DNN. Missing fields, version mismatch, body hash
  mismatch or inconsistent usage isolate the record as HANDOFF_REVIEW with no HTTP request.
- The single Nchf worker thread owns delivery. A durable attempt increments attempts and
  writes IN_FLIGHT before the HTTP call; live, detached, restart and operator triggers cannot
  claim the same original operation concurrently (operator retry only accepts RECOVERY records
  and still rejects MISSING_FINAL_USAGE). Attempts/backoff/cap survive restart; crash while
  IN_FLIGHT remains pending and consumes the already-counted attempt. Backoff is exponential
  from 1 s; maximum 3 durable attempts after the immediate `nchf.retries` budget. Each
  durable attempt performs one HTTP exchange with the original body (no fresh Create/Update,
  no new seq, no re-measurement, no unbounded polling).

### 17.3 Disposition layers and lifecycle

- Exact durable 410 `FINAL_USAGE_UNRESOLVED_AFTER_RELEASE` (or a 410 carrying nonzero
  reported usage): stop automatic delivery, persist Release op state UNRESOLVED with note
  `release_final_usage_unresolved`, preserve exact used/UL/DL and final 410 status/cause,
  and write the separate recovery UNRESOLVED exposure (class MISSING_FINAL_USAGE). It is not
  marked settled/collected; no tail is debited and no reservation is recreated.
- Exact committed Release replay (200/204 from the same original identity/body): mark
  completed/committed, run the normal post-release finalization, and never show committed
  without that verified response.
- Bare 410, 400 identity conflict and other 4xx records stop conservatively (existing
  TERMINAL_FAILURE/release_rejected behavior; 400 conflict never overwrites an outcome).
  Persistent exact 503 after the durable cap, repeated transport loss, malformed/non-contract
  follow-up responses or an untrusted producer stop at HANDOFF_EXHAUSTED/HANDOFF_REVIEW with
  auditable unresolved exposure preserving exact tail/status/cause; no blind retry.
- Live session callback, detached cleanup and recovery coordinator all recognize the durable
  handoff marker: detached cleanup and recovery do not downgrade it to generic
  `release_outcome_unknown` or create a new cleanup Release, and generic PFCP recovery is
  paused/skipped for the owning session. Old-release records without the marker retain the
  previous classification and recovery behavior unchanged.

### 17.4 Isolation and test evidence

- OCS production/protocol code is unchanged; only the isolated test-only failpoint engine
  gained `OCS_TEST_FAULT_REPEAT` (default 1 preserves legacy one-shot; 0 repeats until the
  isolated daemon is stopped). It remains refused unless the executable is install-isolated,
  configuration is in disposable `/tmp/ocs-isolated-*` and MongoDB is loopback non-27017.
- Unit tests: `tests/unit/nchf-response-test.c` now runs 83 checks (strict 503 contract:
  exact, charset, content type, wrong status, missing/substring cause, truncated/trailing
  JSON, unknown/unbound producer, transport loss, non-Release gate).
- Core regressions: `tests/nchf/run-nchf-regressions.sh` now runs 49 assertions including
  `release503generic` (body contains cause but JSON content type is rejected as before);
  `run-late-release-fullpath.sh` (14 assertions, prepared late Release to real 410),
  `run-fullpath-ocs.sh` (normal committed 204 control), `run-inflight-renewal-ocs.sh`
  (6 assertions, renewal coverage) remain green.
- New real isolated pairing `tests/nchf/run-late-release-handoff.sh` (real SMF, real
  OCS/CHF, disposable MongoDB/journal, private workdir under `/tmp/ocs-isolated-*`):
  - `CASE=restart-unresolved` (25/0): 3 immediate real 503s exhaust the current budget;
    handoff persists attempts=0; SMF restart + first durable 503 keeps attempts counter
    (not reset); clean OCS returns durable 410 unresolved; one OCS outcome with exact tail;
    balance/reservation unchanged.
  - `CASE=after-finish` (22/0): OCS persists outcome state=1 then returns 503; SMF
    records handoff without assuming DB unwritten; restart replays same identity/body and
    gets 410; one outcome/one tail, no duplicate effect.
  - `CASE=exhausted` (24/0): persistent 503 stops at exactly 3 durable attempts (6 total
    with immediate budget), records HANDOFF_EXHAUSTED + recovery UNRESOLVED exposure; no
    further requests after restart.
  - `CASE=detached` (24/0): worker held before HTTP dispatch until SMF session removal,
    while OCS stale cleanup closes the resource; detached callback keeps handoff; restart resolves to 410
    with single-flight one durable attempt.
  - `CASE=review-body` (20/0): tampered immutable body hash isolates for review with no
    HTTP request and preserved exposure.
- Remaining release debt is unchanged and separate: Core TUN CI readiness (#74) and OCS
  exact-SHA Full 51 are not repaired/run by this feature; REAL_CORE remains NOT_RUN /
  BLOCKED_AUTHORIZATION. Standalone MongoDB cross-document recovery limits, UPF crash
  in-memory usage, no production SBA security and no cross-RAT/handover claims remain.
