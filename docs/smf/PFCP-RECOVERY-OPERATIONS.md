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

## 18. SMF journal write-failure gate for Release handoff (2026-12-21)

### 18.1 Append result and cache reconciliation

- Journal schema stays version 2; no production database migration or new journal record format is added.
  `smf_charging_journal_append_ex()` returns one of:
  - `SMF_JOURNAL_APPEND_OK`: complete record written and fsynced, in-memory index updated;
  - `SMF_JOURNAL_APPEND_BEFORE_WRITE`: no record bytes were written (definite pre-write failure);
  - `SMF_JOURNAL_APPEND_UNCERTAIN_WRITE`: record write or fsync was not confirmed (including partial write);
  - `SMF_JOURNAL_APPEND_INDEX_FAILED`: record is durable (fsync completed), but the in-memory index update failed.
- `smf_charging_journal_reload()` re-reads the durable journal file and replaces the in-memory index.
  Any append after an uncertain/partial or index-failed attempt refuses to proceed on a stale cache until reload
  succeeds. A non-OK append is never interpreted as "nothing is on disk".
- The existing bool `smf_charging_journal_append()` is retained as a wrapper (`result == OK`); unrelated
  callers are not changed. `close_ur_summary` is idempotent for an already completed summary and returns
  false on append failure so callers can queue local finalize retry.
- `SMF_JOURNAL_APPEND_STALE_VIEW` and `SMF_JOURNAL_APPEND_CONFLICT` distinguish a refused stale view
  (`smf_charging_journal_get`/`get_all` fail while reload is required) and a checked base mismatch.
  `smf_charging_journal_append_checked(expected, next)` reloads first when stale and writes only if the
  current durable snapshot exactly matches the expected base identity/state/usage/budget/handoff fields;
  transitions in `nchf.c` use it so selection and claim are one decision.
- Journal reads retry `EINTR` and legitimate short reads to completion (`pread_full_retry`). A read I/O
  error or uncompletable short read records `last_error`, fails closed without `ftruncate`, and preserves
  all bytes and the previous in-memory index. Only a size-confirmed incomplete trailing frame is truncated.
  `smf_charging_journal_last_error()` exposes the underlying error; startup logs it.

### 18.2 Durable claim before HTTP and bounded deferral

- Before a durable Release handoff attempt may send HTTP, the Nchf worker writes IN_FLIGHT with the incremented
  durable attempt counter through a checked transition from the current durable snapshot (reload-on-stale,
  exact base compare). If reload fails or the base conflicts, the stale claim is not written and no HTTP is sent.
- Claim failures are tracked per operation in memory with bounded exponential write backoff (500 ms, 1 s, 2 s,
  then capped at 4 s), rate-limited error logs, and an explicit `degraded=1` state after 3 failures.
  Other Nchf queue work and ordinary Create/Update/Release sessions continue to be served by the same worker;
  no busy-loop rescans the blocked operation.
- On `INDEX_FAILED` the worker reloads and verifies the exact durable snapshot before any later eligibility;
  on `UNCERTAIN_WRITE` it reloads readable state for reconciliation but does not treat fsync as confirmed.
  Restart always reads the durable attempt/next_at/state; the consumed budget is never reset or re-derived from
  the old memory view. An already durable IN_FLIGHT record therefore consumes the next attempt after restart.

### 18.3 Terminal persistence gates and local finalization

- Every handoff transition (reschedule 503, rejected/review, unresolved 410, exhausted, committed 204) and normal
  trusted 204 Release terminal/receipt is persisted through the checked append before side effects.
- Trusted 204: only after the completed terminal record is durable (or a durable record was confirmed by exact
  reload) does SMF run `nchf_finalize_after_release()` and close the UR summary. If the terminal append fails,
  the local write is queued for bounded retry without re-sending HTTP, the UR summary remains open, and no
  completed signal is published.
- Trusted durable 410: the UNRESOLVED terminal and recovery exposure are written only after the terminal append
  succeeds; the exact tail and balance/reservation invariants are preserved. A failed 410 terminal append never
  creates a false settled/unresolved durable result.
- REVIEW/EXHAUSTED and reschedule append failures retain the previous durable snapshot, queue the exact intended
  snapshot for local retry, do not send additional HTTP, and do not consume or reset budget. Any durable handoff
  marker (pending, review, exhausted or unresolved) keeps session ownership in generic/PFCP recovery, preventing
  a new cleanup Release from bypassing the handoff budget.
- A trusted 204 receipt is `op_type=RELEASE && state=RESPONSE_RECEIVED && result_code=2001 && http_status in {200,204}`.
  Every recovery entry point (startup resume, generic replay/cleanup, PFCP recovery `STARTED` and `RELEASE_PENDING`,
  and Nchf recovery callback) uses the same rule. With a readable but unconfirmed terminal write, only local
  persistence may proceed; no CHF request is re-sent, no settlement/teardown marker or UR summary close occurs
  until the completed record is confirmed. A receipt-only Release is completed locally and finalized once.
- A durable UNRESOLVED Release (including exact 410) makes its recovery exposure a local obligation. If the
  separate exposure append fails, the failure is logged, the durable Release remains untouched, and an idempotent
  local retry queue completes the exact identity/used/UL/DL/class/status/unsettled exposure, including after
  restart, with no additional CHF request. Any failed local required finalization write is similarly queued.
- On startup, a completed Release or durable receipt is finalized locally without a new CHF request; idempotent
  local finalize also completes a non-terminal recovery record without appending duplicate journal records.
- Normal, non-handoff accounting behavior and OCS/CHF protocol contracts are unchanged.

### 18.4 Isolated test-only fault injection (default off)

The journal layer supports build-tree-only fault injection, never enabled by configuration files and refused
when `/proc/self/exe` is not under `/build/` or `/build-isolated/`:

- `SMF_TEST_JOURNAL_FAULT_STAGE`: `before-write`, `after-write` (complete bytes written, fsync not confirmed),
  or `after-fsync` (durable record, simulated in-memory index failure).
- Optional matching filters: `SMF_TEST_JOURNAL_FAULT_MATCH_OP`, `..._MATCH_STATE`,
  `..._MATCH_HANDOFF`, `..._MATCH_ATTEMPTS`, `..._MATCH_NOTE`, `..._MATCH_OP_TYPE`.
- `SMF_TEST_JOURNAL_FAULT_TIMES`: default 1; 0 repeats for the isolated process lifetime.
- `SMF_TEST_JOURNAL_FAULT_RELOAD_FAIL_TIMES`: temporary reload failure injection.
- `SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES` / `..._CONFIRM_SKIP`: fail explicit
  `confirm_unconfirmed()` fsync attempts for an uncertain tail.
- `SMF_TEST_JOURNAL_FAULT_READ` (`error` or `short`), `..._READ_SKIP`, `..._READ_TIMES`:
  inject read failures/short reads inside the startup loader.
- Never set these variables in production configuration or a real-network shell. Fault-injection runs use
  private netns, disposable MongoDB/journal, and loopback-only OCS/SMF test pairs.

### 18.5 Candidate staging, operator switch and rollback

- Development build: `ninja -C build` produces `build/src/smf/smfd`.
- Candidate staged to an independent release path without modifying the live prefix:
  `DESTDIR=/usr/local/src/xcloud-5gs/build/stage-final-20261222 ninja -C build install`.
  Staged binary: `build/stage-final-20261222/usr/local/src/xcloud-5gs/install/bin/smfd`
  (sha256 `4a0f9b9b6d7a74fd76dde77c5a6a33a999bf81dfe0c86593284cd56e765605d8`; install-runpath copy).
  Build-tree binary sha256 `06d7e14cec2a4d54b701f84fc70874815df427b930bdb8db51ecbbf97577b44a`.
  Earlier candidate `40b941ee3278423bff092f4f76434ab146a4fddd1e651f4196e918f02a35605a` is superseded.
- Current running SMF (read-only inventory): screen `11007.smf`, PID `1158712`, cwd
  `/usr/local/src/xcloud-5gs/install/bin`, exe `/usr/local/src/xcloud-5gs/install/bin/smfd`,
  sha256 `141317cd80a66bf75fdba38f00e1f86605412944c076bd22c15bb1cf6ac5ef8e`, started as `./smfd`.
  Config file observed in the prefix: `install/etc/xcloud/smf.yaml`
  (sha256 `57a2159cf809fb7cb5caa58e589d60de631d16542085d9a4dc72011d05c50354`); log
  `install/var/log/xcloud/smf.log`. No SMF config change is needed for this fix.
- Rollback copy retained outside the live prefix: `build/stage-journal-gate/rollback/smfd-prev`
  (sha256 `141317cd80a66bf75fdba38f00e1f86605412944c076bd22c15bb1cf6ac5ef8e`).
- Owner switch (only after explicit maintenance authorization): confirm no unintended active sessions; in the
  existing `screen -x smf` (or the matching `11007.smf` session) gracefully stop the old `./smfd`, install
  the staged candidate with its original ownership/mode, start with the same `./smfd` command in that same
  screen, then verify PID, `/proc/<pid>/exe` SHA-256, listeners, PFCP association, SBI/CHF health and journal
  open. Roll back by stopping the candidate in the same screen and restoring `smfd-prev`; never clear/modify
  journal or subscription state during rollback.
- Do not restart OCS/CHF, AMF, UPF or other unchanged NFs for this change. Do not inject journal faults or any
  fault on the real network; real-handset checks remain normal registration/data/VoLTE/SMS only.
- Rollback compatibility gate (2026-12-22 isolated test against candidate journal snapshots): `smfd-prev`
  does not parse `release_handoff_version` or states 11/12/13. It leaves durable COMMITTED/UNRESOLVED
  records untouched, but silently replaces PENDING/IN_FLIGHT, EXHAUSTED, or REVIEW-without-recovery-exposure
  records with a generic unresolved exposure (used=0, cause65_without_durable_final_usage).
  There is no unconditional `smfd-prev` fallback. Before swapping back:
  1. Quiesce the single SMF writer so no process can append during the check.
  2. Run the read-only scanner over the whole journal file:
     `python3 misc/tools/smf-rollback-safe/journal-handoff-scan.py <charging.journal>`.
     It reads every complete record, never truncates or edits the journal, and exits:
     - `0` (`PROVEN_ABSENCE`): no version-1 Release handoff record in all complete records. Only this
       result permits the original `smfd-prev` (after provenance/binary hash verification).
     - `1` (`V1_HANDOFF_PRESENT`): at least one complete version-1 Release handoff record exists.
       `smfd-prev` is forbidden; use the verified compatible rollback artifact after confirming it fits
       the current journal. It parks affected sessions while serving new sessions; parked work requires a
       compatible forward binary.
     - `2` (`SCAN_UNCERTAIN`): read, framing, CRC, JSON, or incomplete-tail uncertainty. Exclude
       `smfd-prev`; preserve the state and stop for operator recovery (or use the compatible artifact only
       after verifying fitness for the current journal).
  3. Never edit the journal to qualify a fallback. Do not use `smfd-prev` for uncertainty or any v1 marker.
- Safe rollback artifact for candidate journals (isolated validation 2026-12-22): base production
  `e1b464d66` plus the local `misc/tools/smf-rollback-safe/rollback-safe.patch` builds
  `build/stage-journal-gate/rollback-safe/usr/local/src/xcloud-5gs/install/bin/smfd` with sha256
  `984018e3837a3bd9b62c7e3ca513042c36046ee303aa574a4649dd538ded7952`. It carries all
  `release_handoff_*` fields through journal parse/serialize and skips generic/PFCP recovery for any session
  having a `release_handoff_version=1` Release, leaving candidate journal records byte-for-byte intact while
  serving new sessions. When the incompatible-record gate fails, restore/start this artifact (not `smfd-prev`)
  using the same screen procedure and never edit or roll back the journal.

### 18.6 Deterministic isolation tests

- `tests/nchf/run-handoff-journal-gate.sh` (paired real SMF + isolated OCS, fault env selects case):
  claim before-write once/persistent, claim after-write (fsync unconfirmed), claim after-fsync (index failure),
  claim reload failure with exact attempt sequence/single HTTP, reschedule/review/exhausted append failures,
  410 unresolved before-write/after-write, 410 recovery exposure write failure and restart repair, and ordinary
  positive-usage session completion while a persistent claim fault blocks the old handoff op. Assertions check
  journal fields, HTTP operation identities/counts, outcome counts and before/after balances.
- `tests/nchf/run-journal-terminal-gate.sh` (paired real SMF + isolated OCS): trusted normal 204 terminal
  before-write / after-write / after-fsync, UR summary local-finalize write failure/retry, UR summary stays
  open until durable terminal, local restart completion without new CHF request, equal balance/reservation/
  outcome counts.
- `tests/nchf/run-journal-read-gate.sh` (disposable generated multi-record journal): read I/O error preserves
  every byte and blocks startup with the underlying error exposed; short read retries and loads all records
  byte-for-byte intact; genuine torn trailing frame truncates to the exact valid prefix.
- `tests/nchf/run-journal-recovery-gate.sh` (generated generic/PFCP/release-pending fixtures + real isolated
  OCS): baseline and temporary/persistent before-write and uncertain-fsync (confirm failure) on generic
  recovery, PFCP STARTED recovery, and PFCP RELEASE_PENDING receipt paths, while running and across clean
  restart. Asserts zero CHF requests, no early settlement/close marker, exact local completion, recovery
  record completion, preserved usage/receipt fields and idempotent restart.
- `tests/nchf/run-handoff-204-peer.sh`: deterministic protocol-valid direct peer for the handoff dispatcher
  receiving 204 (pinned OCS necessarily returns 410 for that scenario); labelled as SMF branch-only peer
  coverage, not real OCS accounting.
- Existing regressions retained: `run-late-release-handoff.sh` all five cases, `run-late-release-fullpath.sh`,
  `run-inflight-renewal-ocs.sh`, `run-fullpath-ocs.sh`, `run-nchf-regressions.sh`, unit
  `nchf-response-test`, and fixed-OCS `test-nchf-late-outcome-failure.sh` / `test-nchf-late-release.sh`.

### 18.7 Recovery callback / worker ownership (2026-12-22)

- `handoff_pending` and `handoff_defers` are owned exclusively by the Nchf worker thread. The SMF event-loop
  recovery callbacks (`smf_charging_recovery_on_nchf`, PFCP recovery `STARTED`/`RELEASE_PENDING`) never mutate
  those lists directly: `smf_nchf_recovery_complete_receipt()` and `smf_nchf_local_finalize_session()` enqueue
  a worker task (`nchf_local_task_t`, deduplicated by op_id/session_id under `nchf.lock`) and return false so
  the caller does not publish settlement/completion markers. The worker drains local tasks with its queue and
  shutdown drains queued local tasks before exit.
- Worker-side receipt completion re-reads the journal by op id; an already completed or deferred (non-receipt)
  operation keeps its identity and is never overwritten by a stale callback snapshot. Pending list refresh is
  deduplicated per operation and logs the refresh without replacing identity.
- `tests/nchf/run-recovery-thread-ownership.sh` runs disposable netns/MongoDB/journal plus a deterministic
  protocol-valid Nchf peer, overlaps two recovery operations (one blocked trusted-204 receipt retry and one
  local finalize) with an ordinary quota session, asserts event-loop queue and worker execution contexts,
  pending deduplication, zero extra CHF Release after receipt, no early settled/summary-close marker, preserved
  budget/tail/accounting, clean shutdown with pending retry and single local completion after restart. The peer
  covers the SMF callback/worker branch; real pinned OCS accounting remains covered by the real-OCS suites.


---

## 19. Nchf positive Update durable renewal recovery and cold-start resume (2026-12-23)

### 19.1 Scope and wire contract

The paired qualification covers an active 5G PDU session whose usage triggers the
factual 90% threshold report (plan grant 1000 -> Update at 924 bytes; two more
28-byte packets leave a real 56-byte tail). It preserves the existing wire paths:
Create POST /nchf-convergedcharging/v3/chargingdata, Update POST .../{ref}, Release
POST .../{ref}/release. TS 32.291 V18.10.0 section 6.1.3.3.4.2/.3 uses different
Update/release URI shapes; this repository intentionally keeps the existing paired
Core/CHF wire and records that interoperability debt instead of silently migrating.
Create 201, positive Update 200 with matching resultCode 2001/rating group/granted
volume, and Release 204 are the only successful dispositions. Generic HTTP 500 (or
SCP 500 on an unavailable upstream) and transport loss are outcome-unknown for an
Update, never a usable grant or a committed success. The existing late-Release
503 LATE_USAGE_OUTCOME_PERSIST_FAILED and 410 FINAL_USAGE_UNRESOLVED_AFTER_RELEASE
rules are unchanged and separate from Update recovery.

### 19.2 Bounded transport/5xx retry spacing

src/smf/nchf.c nchf_perform_request_attempts keeps the configured attempt count
(nchf_retries, default 2 = 3 total attempts) and per-attempt timeout_ms (default
3000 ms), and reuses the exact persisted nchf_job body/ref/seq/operation identity.
A fixed 750 ms pause before retry attempt 2 and 3 gives a restarted CHF/SCP or a
temporary 5xx a bounded window to accept that same request. There is no new
background retry budget, no attempt/timestep increase, no new durable operation
type and no new request identity. Repeat attempts against an unavailable peer stop
at the existing limit and leave the Update in journal OUTCOME_UNKNOWN; the live
session remains quota-blocked and Release remains suppressed while unresolved.

### 19.3 Cold-start resume for retry-exhausted Update outcome unknown

src/smf/charging-recovery.c rec_load_or_create previously treated every existing
recovery record with state UNRESOLVED as terminal, so a fresh SMF could not resume
a pending Update that had stopped at OUTCOME_UNKNOWN after the existing retry limit
(and an old binary can leave the same class-12 unresolved marker). The new rule is
narrow and fail-closed: on a cold start only, resume an existing recovery record
when ALL of the following hold:

- state = UNRESOLVED, recovery_class = RETRY_EXHAUSTED, recovery_stage = UNRESOLVED;
- no recovery_update_op_id or recovery_release_op_id and recovered UL/DL = 0;
- a pending journal UPDATE exists with state OUTCOME_UNKNOWN.

The loader resets that one record to RECOVERY_REQUIRED/stage STARTED/attempts 0
with note cold_start_recovery_resume, then enters the existing bounded PFCP recovery
coordinator. All other UNRESOLVED records stay terminal, including UPF_RESTARTED
(class 2), MISSING_FINAL_USAGE (class 11) and review/mismatch classifications;
operator retry semantics are unchanged. In-process recovery still has its existing
single-instance attempt cap (SMF_RECOVERY_MAX_ATTEMPTS = 8); a cold process start
is an explicit recovery trigger, not an unbounded retry loop.

### 19.4 Verified state/ledger outcomes (real SMF + CHF + UPF)

| Scenario | Update outcome | Recovery/Release | Ledger result |
|---|---|---|---|
| N01 no fault | Create 201, Update seq1 200 used 924 PFCP applied once | Release seq2 204 used 56 | used 980, reserved 0, available 99020; 2 settled reservations; 2 usage rows |
| N02 CHF crash after-archive, SMF alive | restart within 1-2 failed attempts; replay same op/ref/seq/body 200, grant 1000 | real Release 204 tail 56 | same 980/0/99020; exact admission retired once |
| N03-before / N03-after admission fault | first 500 CHARGING_EXECUTION_FAILED, retry same request 200; token observed present/absent per seam, then retired once | real Release 204 tail 56 | same final ledger; one retire log; no double grant |
| N04 retry budget exhausted | 3 HTTP 500 attempts -> Update state 6 OUTCOME_UNKNOWN; recovery marker state 10 class 12 | no auto resend; blind zero-tail Release suppressed 503-side effect none | 924 used / 1000 reserved / 98076 available retained |
| N05 cold SMF restart, UPF alive | exact Update seq1 replay 200; Query URR tail 56 -> Update seq2 200; PFCP delete | real Release seq3 204 | 980/0/99020; 3 settled reservations; 3 usage rows; recovery completed class 8 |
| N06 UPF generation mismatch negative | recovery stops UNRESOLVED class 2 UPF_RESTARTED before replay | no Query/Update/Release fabrication | 924/1000/98076 and admission token retained; no fake zero |
| N07 boundary reentry/conflict | exact Update/release replay stable; payload conflict 400 REQUEST_IDENTITY_CONFLICT; stale 400 STALE_INVOCATION_SEQUENCE_NUMBER | repeated Release 204 no second change | ledger/outcome fingerprint untouched by conflict |
| N09 Core journal compatibility | candidate->old: old binary preserves journal byte-for-byte and sends no CHF; old->candidate: candidate resumes and closes | final 980/0/99020 | old baseline and candidate read same schema v2 |

### 19.5 Operation and rollback boundaries

- Keep the existing state boundary: OUTCOME_UNKNOWN/RECOVERY_REQUIRED/UNRESOLVED
  are explicit pending states; never synthesize zero tail (especially from a missing
  report, a changed UPF recovery generation or missing session evidence), never
  treat HTTP 500 as committed, and never send a blind zero-usage Release.
- The new Nchf UPDATE recovery test runner is tests/nchf/run-nchf-update-recovery.sh
  with cases n01, n02, n03-before, n03-after, n04, n05, n06, n07, n09-core; it uses a
  private netns, disposable MongoDB/journal, real smfd/upfd/ocsd and the real
  quota-fixture UE/gNB/TUN path. QFX_POST_READY_FILE/QFX_POST_RELEASE_FILE hold the
  live PDU at an event barrier so recovery/rollback tests do not race release.
- OCS rollback compatibility is probed by
  tests/nchf/run-nchf-ocs-rollback-compat.sh (old-new, new-old, old-crash, new-crash).
  The deployed old OCS binary predates the admission token feature; old->candidate
  normal and old-crash states recover correctly and old normal/new states preserve
  archive and sibling rows. However, if candidate crashes after-archive leaving a
  settled source/target and exact admission token, the old OCS replay returns a stored
  200 but leaves the token installed; subsequent Release returns 503
  SESSION_HAS_OUTSTANDING_GRANT, and restoring candidate cannot auto-retire a token
  whose Update outcome was already marked complete by the old binary. Therefore
  rolling back to the old OCS binary while a pending settled-source renewal admission
  token exists is forbidden; complete candidate replay/recovery first, or keep the
  candidate. This is a state-specific rollback restriction, not a licence to edit the
  ledger/token by hand or to drop rows.
- Core journal schema is unchanged. The old baseline SMF preserves a candidate
  exhausted journal byte-for-byte and sends no CHF for it; the candidate can resume
  the same old-created state and settle with the real UPF tail. Existing release
  handoff v1/trusted receipt tests remain green with the candidate.

- New paired cases use the same topology/request policy/usage/quota boundary as
  their baseline comparison (plan 1000, initial grant 1000, real 980 forwarded bytes,
  Update at 924, tail 56) and an explicit post-traffic hold/release barrier; no
  random sleep, retry-count increase, manual HTTP re-send or synthetic quota is used
  to obtain a pass. Fault injection is only armed in the isolated install tree and
  disposable loopback database/config; production daemons refuse it.
- The fixture drives real 5GC NAS registration/PDU establishment and real GTP-U/UDP
  bytes through UPF over the TUN/ogstun path, with real smfd, upfd and isolated ocsd.
  It does not cover a physical handset/radio, 4G EPC Gy, or arbitrary future UPF/PFCP
  peer behavior; those remain separate qualification layers.
- These tests are separate from the OCS Fast 24-suite group, the 17-point Gy daemon
  crash matrix, and the OCS Full 51-suite release gate. They do not change those
  denominators and cannot substitute for a requested Full run.
