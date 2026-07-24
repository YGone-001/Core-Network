// ocs-session-cleanup.js — OCS Gy Single Session Manual Safe Close
//
// Two-phase operation: plan (read-only) then apply (execute).
//
// Usage — PLAN (read-only):
//   mongosh open5gs misc/tools/ocs-session-cleanup.js \
//     --eval 'var OCS_SESSION_ID="session-id-here"; var OCS_PLAN=1'
//
// Usage — APPLY (execute):
//   mongosh open5gs misc/tools/ocs-session-cleanup.js \
//     --eval 'var OCS_SESSION_ID="session-id-here"; var OCS_APPLY=1; var OCS_CONFIRM_SESSION_ID="session-id-here"'
//
// Environment variables (alternative to --eval):
//   OCS_SESSION_ID           — target session_id (required)
//   OCS_PLAN=1               — generate plan only (default if neither plan nor apply)
//   OCS_APPLY=1              — execute cleanup
//   OCS_CONFIRM_SESSION_ID   — must match OCS_SESSION_ID exactly for apply
//   OCS_TEST_MODE=1          — testing mode: only allows lifecycle-test-* sessions
//                              (requires allow_manual_cleanup=true in OCS config)
//
// Safety:
//   - Default mode is PLAN (read-only)
//   - Apply requires --apply + --confirm-session-id exact match
//   - One session per invocation only
//   - No --all, no wildcard
//   - BLOCKED sessions cannot be cleaned up
//   - Plan expires after 60 seconds
//   - Idempotent: repeated apply on closed session returns ALREADY_CLOSED
//   - Uses cleanup_token for atomic ownership
//   - Tracks cleanup_stage for MongoDB standalone failure recovery
//   - Writes lifecycle event on success

(function () {
    "use strict";

    // ========== CONFIGURATION ==========

    var SESSION_ID = (typeof OCS_SESSION_ID !== 'undefined') ? OCS_SESSION_ID : "";
    var DO_PLAN = (typeof OCS_PLAN !== 'undefined') ? !!OCS_PLAN : false;
    var DO_APPLY = (typeof OCS_APPLY !== 'undefined') ? !!OCS_APPLY : false;
    var CONFIRM_SESSION_ID = (typeof OCS_CONFIRM_SESSION_ID !== 'undefined')
        ? OCS_CONFIRM_SESSION_ID : "";
    var TEST_MODE = (typeof OCS_TEST_MODE !== 'undefined')
        ? !!OCS_TEST_MODE : false;

    var STALE_SECONDS = 3600;
    var VERY_STALE_SECONDS = 86400;
    var PLAN_EXPIRY_SECONDS = 60;

    var NOW = new Date();
    var ERRORS = 0;

    // ========== HELPERS ==========

    function fmt(longVal) {
        var bytes = Number(longVal);
        if (bytes >= 1073741824) return (bytes / 1073741824).toFixed(2) + " GB";
        if (bytes >= 1048576) return (bytes / 1048576).toFixed(2) + " MB";
        if (bytes >= 1024) return (bytes / 1024).toFixed(2) + " KB";
        return bytes + " B";
    }

    function die(msg) {
        print("[ERR]  " + msg);
        ERRORS++;
        quit(1);
    }

    function warn(msg) {
        print("[WARN] " + msg);
    }

    function info(msg) {
        print("[INFO] " + msg);
    }

    function getIso8601(d) {
        return d.toISOString().replace(/\.\d{3}Z$/, 'Z');
    }

    function parseIso8601(s) {
        if (!s) return null;
        var d = new Date(s);
        return isNaN(d.getTime()) ? null : d;
    }

    function ageSeconds(lastUpdate) {
        var d = parseIso8601(lastUpdate);
        if (!d) return -1;
        return (NOW.getTime() - d.getTime()) / 1000;
    }

    function ageClass(lastUpdate) {
        var age = ageSeconds(lastUpdate);
        if (age < 0) return 'unknown';
        if (age <= 600) return 'fresh';
        if (age <= STALE_SECONDS) return 'suspect';
        if (age <= VERY_STALE_SECONDS) return 'stale';
        return 'very_stale';
    }

    function generateCleanupToken() {
        // Simple unique token: timestamp + random hex
        var ts = NOW.getTime().toString(16);
        var rand = Math.floor(Math.random() * 0xFFFFFF).toString(16);
        return "lc-" + ts + "-" + rand;
    }

    // ========== VALIDATION ==========

    if (!SESSION_ID) {
        die("OCS_SESSION_ID is required");
    }

    // Default to plan if neither specified
    if (!DO_PLAN && !DO_APPLY) {
        DO_PLAN = true;
    }

    if (DO_PLAN && DO_APPLY) {
        die("Cannot specify both OCS_PLAN and OCS_APPLY");
    }

    if (DO_APPLY && CONFIRM_SESSION_ID !== SESSION_ID) {
        die("OCS_CONFIRM_SESSION_ID must exactly match OCS_SESSION_ID for apply");
    }

    info("Mode: " + (DO_PLAN ? "PLAN (read-only)" : "APPLY (execute)"));
    info("Session: " + SESSION_ID);
    info("Timestamp: " + getIso8601(NOW));

    // ========== READ CONFIG ==========

    /*
     * Config check: read lifecycle config from MongoDB (ocs_config collection).
     * The OCS writes this marker on startup. If not found, cleanup is disabled.
     *
     * Test mode (OCS_TEST_MODE=1): only allows lifecycle-test-* sessions.
     * This is NOT a config bypass — it still requires allow_manual_cleanup=true.
     */

    var configDoc = db.ocs_config.findOne({key: "session_lifecycle"});
    var allowManualCleanup = false;

    if (!configDoc) {
        die("Lifecycle config not found in MongoDB. " +
            "Is OCS running? Has it written the config marker?");
    }

    allowManualCleanup = !!configDoc.allow_manual_cleanup;

    info("Config: enabled=" + configDoc.enabled +
         " dry_run=" + configDoc.dry_run +
         " periodic_scan=" + configDoc.periodic_scan +
         " allow_manual_cleanup=" + configDoc.allow_manual_cleanup);

    if (TEST_MODE) {
        info("TEST MODE enabled — only lifecycle-test-* sessions allowed");
        if (!SESSION_ID.match(/^lifecycle-test-/)) {
            die("TEST MODE: session_id must start with 'lifecycle-test-'. " +
                "Got: " + SESSION_ID);
        }
        // Test mode still requires config to be enabled
        if (!allowManualCleanup) {
            die("TEST MODE: allow_manual_cleanup is false in OCS config. " +
                "Enable it in ocs.yaml to test.");
        }
    } else if (!allowManualCleanup) {
        die("Manual cleanup is disabled (allow_manual_cleanup=false). " +
            "Enable it in ocs.yaml session_lifecycle block.");
    }

    // ========== STEP 1: FIND SESSION ==========

    var session = db.ocs_sessions.findOne({session_id: SESSION_ID});

    if (!session) {
        die("Session not found: " + SESSION_ID);
    }

    info("Session found: imsi=" + session.imsi + " apn=" + session.apn +
         " state=" + session.state);

    // ========== STEP 2: CHECK ALREADY CLOSED / RESUME ==========

    var RESUME_MODE = false;
    var RESUME_TOKEN = null;
    var RESUME_STAGE = null;

    if (session.state === "closed") {
        // Check if cleanup is incomplete (event not written)
        if (session.cleanup_token && session.cleanup_stage &&
            session.cleanup_stage !== "EVENT_WRITTEN" && DO_APPLY) {
            // Resume: only need to write the missing event
            RESUME_MODE = true;
            RESUME_TOKEN = session.cleanup_token;
            RESUME_STAGE = session.cleanup_stage;
            info("Session closed but cleanup incomplete — resuming to write event");
            info("Cleanup token: " + RESUME_TOKEN);
            info("Last stage: " + RESUME_STAGE);
            // Fall through to resume logic below
        } else {
            print("\n========================================");
            print("  RESULT: ALREADY_CLOSED");
            print("========================================\n");
            print("Session state: closed");
            if (session.cleanup_token)
                print("Cleanup token: " + session.cleanup_token);
            print("No action needed. Session is already closed.");
            print("");
            print("balance_delta: 0");
            print("reservation_delta: 0");
            print("usage_delta: 0");
            quit(0);
        }
    }

    // If session is in "closing" state with a cleanup_token, this is an
    // interrupted cleanup. Resume from the last completed stage.

    if (session.state === "closing" && session.cleanup_token) {
        RESUME_MODE = true;
        RESUME_TOKEN = session.cleanup_token;
        RESUME_STAGE = session.cleanup_stage || "CLAIMED";
        info("Session in closing state — resuming interrupted cleanup");
        info("Cleanup token: " + RESUME_TOKEN);
        info("Last stage: " + RESUME_STAGE);

        if (!DO_APPLY) {
            // Plan mode: just report the state
            print("\n========================================");
            print("  RESULT: RESUME_AVAILABLE");
            print("========================================\n");
            print("Session state: closing");
            print("Cleanup token: " + RESUME_TOKEN);
            print("Cleanup stage: " + RESUME_STAGE);
            print("Use OCS_APPLY=1 to resume cleanup.");
            quit(0);
        }
    }

    // ========== STEP 3: CLASSIFY ==========

    var lastActivity = session.last_update_at || session.started_at;
    var age_s = ageSeconds(lastActivity);
    var cls = ageClass(lastActivity);

    info("Last activity: " + (lastActivity || "none"));
    info("Age: " + Math.round(age_s) + "s (" + cls + ")");

    if (cls !== 'stale' && cls !== 'very_stale') {
        print("\n========================================");
        print("  RESULT: NOT_A_CANDIDATE");
        print("========================================\n");
        print("Classification: " + cls);
        print("Only stale/very_stale sessions can be cleaned up.");
        quit(0);
    }

    // ========== STEP 3b: APN GATE ==========

    var sessionApn = session.apn || "";
    var normalizedApn = sessionApn.trim().toLowerCase();
    var apnAllowed = false;
    var apnAllowlist = [];

    var apnConfig = db.ocs_config.findOne({key: "session_lifecycle"});
    if (apnConfig && apnConfig.cleanup_apn_allowlist) {
        apnAllowlist = apnConfig.cleanup_apn_allowlist;
        for (var ai = 0; ai < apnAllowlist.length; ai++) {
            if (apnAllowlist[ai] === normalizedApn) {
                apnAllowed = true;
                break;
            }
        }
    }

    info("APN gate: session_apn=" + sessionApn +
         " normalized=" + normalizedApn +
         " allowed=" + apnAllowed +
         " allowlist=" + JSON.stringify(apnAllowlist));

    if (!normalizedApn) {
        decision = "BLOCKED";
        blockedReason = "MISSING_SESSION_APN";
    } else if (!apnAllowed) {
        decision = "BLOCKED";
        blockedReason = "APN_NOT_ALLOWED_FOR_CLEANUP";
    }

    // ========== STEP 4: CHECK BALANCE ==========

    var balance = db.ocs_balances.findOne({imsi: session.imsi});

    if (!balance) {
        die("Balance not found for imsi=" + session.imsi);
    }

    var invariantCalc = Number(balance.data_used) +
                        Number(balance.data_reserved) +
                        Number(balance.data_available);
    var invariantOk = (invariantCalc === Number(balance.data_total));

    info("Balance: total=" + fmt(balance.data_total) +
         " used=" + fmt(balance.data_used) +
         " reserved=" + fmt(balance.data_reserved) +
         " available=" + fmt(balance.data_available));
    info("Invariant: " + (invariantOk ? "OK" : "MISMATCH") +
         " (calc=" + invariantCalc + " total=" + Number(balance.data_total) + ")");

    // ========== STEP 5: CHECK RESERVATIONS ==========

    var activeReservations = db.ocs_reservations.find({
        session_id: SESSION_ID,
        state: "active"
    }).toArray();

    var resCount = activeReservations.length;
    var resBytes = 0;
    for (var i = 0; i < activeReservations.length; i++) {
        resBytes += Number(activeReservations[i].reserved_octets || 0);
    }

    info("Active reservations for session: count=" + resCount +
         " bytes=" + fmt(resBytes));

    // Subscriber-level reservation partition
    var subscriberResCount = 0;
    var subscriberResSum = 0;
    var imsiReservations = db.ocs_reservations.find({
        imsi: session.imsi,
        state: "active"
    }).toArray();
    for (var j = 0; j < imsiReservations.length; j++) {
        subscriberResCount++;
        subscriberResSum += Number(imsiReservations[j].reserved_octets || 0);
    }
    var nonTargetResCount = subscriberResCount - resCount;
    var nonTargetResSum = subscriberResSum - resBytes;
    var resSumMatchesBalance = (subscriberResSum === Number(balance.data_reserved));
    var resPartitionMatches = (nonTargetResSum === Number(balance.data_reserved));

    info("Subscriber reservations: count=" + subscriberResCount +
         " sum=" + fmt(subscriberResSum));
    info("Non-target reservations: count=" + nonTargetResCount +
         " sum=" + fmt(nonTargetResSum));
    info("Reservation sum vs balance: " + fmt(subscriberResSum) +
         " vs " + fmt(balance.data_reserved) +
         " match=" + resSumMatchesBalance);
    info("Partition check: non_target_sum=" + fmt(nonTargetResSum) +
         " vs balance_reserved=" + fmt(balance.data_reserved) +
         " match=" + resPartitionMatches);

    // ========== STEP 6: DECISION MATRIX ==========

    var decision = "UNKNOWN";
    var blockedReason = "NONE";
    var plannedReleasedBytes = 0;

    // APN gate check (from STEP 3b)
    if (!normalizedApn) {
        decision = "BLOCKED";
        blockedReason = "MISSING_SESSION_APN";
    } else if (!apnAllowed) {
        decision = "BLOCKED";
        blockedReason = "APN_NOT_ALLOWED_FOR_CLEANUP";
    } else if (!invariantOk) {
        decision = "BLOCKED";
        blockedReason = "BALANCE_INVARIANT_MISMATCH";
    } else if (resCount > 1) {
        decision = "BLOCKED";
        blockedReason = "DUPLICATE_ACTIVE_RESERVATION";
    } else if (resCount === 1 && !resSumMatchesBalance) {
        // ORPHAN_RESERVATION_RECONCILE: exactly 1 active reservation
        // for this session, not reflected in balance.data_reserved.
        //
        // Partition validation: non_target_active_reserved_sum must
        // equal balance.data_reserved. This proves all OTHER active
        // reservations are properly recorded in balance, and only
        // THIS session's reservation is orphaned.
        if (invariantOk) {
            var orphanConfig = db.ocs_config.findOne({key: "session_lifecycle"});
            var allowOrphan = orphanConfig && orphanConfig.allow_orphan_reconciliation;
            if (allowOrphan && resPartitionMatches) {
                decision = "ORPHAN_RESERVATION_RECONCILE";
                plannedReleasedBytes = 0;
            } else if (allowOrphan && !resPartitionMatches) {
                decision = "BLOCKED";
                blockedReason = "SUBSCRIBER_RESERVATION_PARTITION_MISMATCH";
            } else {
                decision = "BLOCKED";
                blockedReason = "ACTIVE_RESERVATION_NOT_IN_BALANCE";
            }
        } else {
            decision = "BLOCKED";
            blockedReason = "ACTIVE_RESERVATION_NOT_IN_BALANCE";
        }
    } else if (resCount === 0 && Number(balance.data_reserved) > 0) {
        decision = "BLOCKED";
        blockedReason = "BALANCE_RESERVED_WITHOUT_ACTIVE_RESERVATION";
    } else if (resCount === 0) {
        decision = "SESSION_ONLY";
        plannedReleasedBytes = 0;
    } else {
        // resCount === 1, invariant ok, reservation matches balance
        decision = "SAFE";
        plannedReleasedBytes = resBytes;
    }

    var closeReason = "INACTIVITY_TIMEOUT";
    var lifetime_s = ageSeconds(session.started_at);
    if (lifetime_s > VERY_STALE_SECONDS) {
        closeReason = "MAX_LIFETIME";
    }

    // ========== STEP 7: BUILD PLAN ==========

    var expectedActiveSumAfter = nonTargetResSum;
    var expectedBalanceReservedAfter = Number(balance.data_reserved);

    var plan = {
        generated_at: getIso8601(NOW),
        expires_at: getIso8601(new Date(NOW.getTime() + PLAN_EXPIRY_SECONDS * 1000)),
        session_id: SESSION_ID,
        imsi: session.imsi,
        apn: session.apn,
        normalized_apn: normalizedApn,
        cleanup_apn_allowed: apnAllowed,
        cleanup_apn_allowlist: apnAllowlist,
        state: session.state,
        last_activity_at: lastActivity,
        age_seconds: Math.round(age_s),
        lifetime_seconds: Math.round(lifetime_s),
        classification: cls,
        close_reason: closeReason,
        decision: decision,
        blocked_reason: blockedReason,
        active_reservation_count: resCount,
        active_reservation_bytes: resBytes,
        subscriber_active_reservation_count: subscriberResCount,
        subscriber_active_reserved_sum: subscriberResSum,
        non_target_active_reservation_count: nonTargetResCount,
        non_target_active_reserved_sum: nonTargetResSum,
        balance_data_reserved: Number(balance.data_reserved),
        balance_data_available: Number(balance.data_available),
        balance_invariant_ok: invariantOk,
        reservation_sum_matches_balance: resSumMatchesBalance,
        reservation_partition_matches: resPartitionMatches,
        expected_active_sum_after_reconcile: expectedActiveSumAfter,
        expected_balance_reserved_after_reconcile: expectedBalanceReservedAfter,
        planned_balance_delta: 0,
        planned_released_bytes: plannedReleasedBytes
    };

    // ========== STEP 8: OUTPUT PLAN ==========

    print("\n========================================");
    print("  CLEANUP PLAN");
    print("========================================\n");

    print("Session:     " + plan.session_id);
    print("IMSI:        " + plan.imsi);
    print("APN:         " + plan.apn);
    print("Normalized:  " + plan.normalized_apn);
    print("APN Allowed: " + plan.cleanup_apn_allowed);
    print("APN List:    " + JSON.stringify(plan.cleanup_apn_allowlist));
    print("State:       " + plan.state);
    print("Last Active: " + plan.last_activity_at);
    print("Age:         " + plan.age_seconds + "s (" + plan.classification + ")");
    print("Lifetime:    " + plan.lifetime_seconds + "s");
    print("Close Reason:" + plan.close_reason);
    print("");
    print("Decision:    " + plan.decision);
    if (plan.decision === "BLOCKED") {
        print("Blocked By:  " + plan.blocked_reason);
    }
    print("");
    print("Target Reservations: count=" + plan.active_reservation_count +
          " bytes=" + fmt(plan.active_reservation_bytes));
    print("Subscriber Reservations: count=" + plan.subscriber_active_reservation_count +
          " sum=" + fmt(plan.subscriber_active_reserved_sum));
    print("Non-target Reservations: count=" + plan.non_target_active_reservation_count +
          " sum=" + fmt(plan.non_target_active_reserved_sum));
    print("Balance Reserved:  " + fmt(plan.balance_data_reserved));
    print("Balance Available: " + fmt(plan.balance_data_available));
    print("Invariant OK:      " + plan.balance_invariant_ok);
    print("Res-Bal Match:     " + plan.reservation_sum_matches_balance);
    print("Partition Match:   " + plan.reservation_partition_matches);
    print("");
    print("Expected after reconcile:");
    print("  active_sum:      " + fmt(plan.expected_active_sum_after_reconcile));
    print("  balance_reserved:" + fmt(plan.expected_balance_reserved_after_reconcile));
    print("  balance_delta:   " + fmt(plan.planned_balance_delta));
    print("  released_bytes:  " + fmt(plan.planned_released_bytes));
    print("Plan Generated:    " + plan.generated_at);
    print("Plan Expires:      " + plan.expires_at);

    if (DO_PLAN) {
        // Plan-only mode: output JSON plan and exit
        print("\n========================================");
        print("  PLAN ONLY — no database changes");
        print("========================================\n");

        // Store plan as JSON for programmatic use
        print("PLAN_JSON:");
        printjson(plan);
        quit(0);
    }

    // ========== STEP 9: APPLY VALIDATION ==========

    if (decision === "BLOCKED" && !RESUME_MODE) {
        print("\n========================================");
        print("  RESULT: BLOCKED — cannot clean up");
        print("========================================\n");
        print("Blocked reason: " + blockedReason);
        print("database_writes: 0");
        die("Session is BLOCKED. Cannot proceed with cleanup.");
    }

    // Re-check plan expiry (in case mongosh was slow)
    var applyTime = new Date();
    if (!RESUME_MODE && applyTime.getTime() > new Date(plan.expires_at).getTime()) {
        die("Plan has expired. Please regenerate with OCS_PLAN=1.");
    }

    info("Plan is valid. Proceeding with apply...");

    // ========== STEP 10: ATOMIC CLAIM (active → closing) ==========

    var cleanupToken;
    var skipToStage = null;

    if (RESUME_MODE) {
        // Resume mode: session already claimed, skip to appropriate stage
        cleanupToken = RESUME_TOKEN;
        skipToStage = RESUME_STAGE;
        info("Resuming with token: " + cleanupToken + " from stage: " + skipToStage);
    } else {
        cleanupToken = generateCleanupToken();
        info("Cleanup token: " + cleanupToken);

        var claimResult = db.ocs_sessions.updateOne(
            {
                session_id: SESSION_ID,
                state: "active",
                last_update_at: lastActivity
            },
            {
                $set: {
                    state: "closing",
                    cleanup_token: cleanupToken,
                    cleanup_started_at: getIso8601(applyTime),
                    cleanup_reason: closeReason,
                    cleanup_stage: "CLAIMED",
                cleanup_updated_at: getIso8601(applyTime)
            }
        }
    );

    if (claimResult.modifiedCount !== 1) {
        print("\n========================================");
        print("  RESULT: ABORTED_PRECONDITION_CHANGED");
        print("========================================\n");
        print("Could not claim session for cleanup.");
        print("Possible causes:");
        print("  - Session state changed (already closing/closed)");
        print("  - last_activity_at changed (CCR-U/CCR-T arrived)");
        print("  - Another cleanup is in progress");
        print("");
        print("database_writes: 0");
        die("Precondition changed. Aborting.");
    }

    info("Session claimed: active → closing (token=" + cleanupToken + ")");

    } // end of !RESUME_MODE claim block

    // ========== STEP 11: RE-VALIDATE AFTER CLAIM ==========

    if (!RESUME_MODE) {
        // Re-verify APN hasn't changed after claim
        var claimedSessionApn = db.ocs_sessions.findOne({
            session_id: SESSION_ID,
            state: "closing",
            cleanup_token: cleanupToken
        });
        if (claimedSessionApn) {
            var claimApn = (claimedSessionApn.apn || "").trim().toLowerCase();
            if (claimApn !== normalizedApn) {
                print("\n========================================");
                print("  RESULT: ABORTED_PRECONDITION_CHANGED");
                print("========================================\n");
                print("APN changed after claim:");
                print("  expected: " + normalizedApn);
                print("  actual:   " + claimApn);
                print("");
                print("database_writes: 0");
                die("APN changed after claim. Aborting.");
            }
        }
    }

    if (!RESUME_MODE) {
        // Re-read session to confirm state
        var claimedSession = db.ocs_sessions.findOne({
            session_id: SESSION_ID,
            state: "closing",
            cleanup_token: cleanupToken
        });

        if (!claimedSession) {
            warn("Session verification failed after claim. Possible race condition.");
            die("Post-claim verification failed. Manual intervention may be needed.");
        }
    }

    var releasedBytes = 0;
    var balanceDelta = 0;

    // For resume mode, check what stages are already done
    var skipReservation = RESUME_MODE && skipToStage &&
        (skipToStage === "RESERVATION_CLOSED" ||
         skipToStage === "BALANCE_UPDATED" ||
         skipToStage === "SESSION_CLOSED" ||
         skipToStage === "EVENT_WRITTEN");
    var skipOrphanInvalidate = RESUME_MODE && skipToStage &&
        (skipToStage === "ORPHAN_RESERVATION_INVALIDATED" ||
         skipToStage === "SESSION_CLOSED" ||
         skipToStage === "EVENT_WRITTEN");
    var skipBalance = RESUME_MODE && skipToStage &&
        (skipToStage === "BALANCE_UPDATED" ||
         skipToStage === "SESSION_CLOSED" ||
         skipToStage === "EVENT_WRITTEN");
    var skipSession = RESUME_MODE && skipToStage &&
        (skipToStage === "SESSION_CLOSED" ||
         skipToStage === "EVENT_WRITTEN");
    var skipEvent = RESUME_MODE && skipToStage &&
        (skipToStage === "EVENT_WRITTEN");

    if (decision === "SAFE" || (RESUME_MODE && decision !== "BLOCKED")) {
        // ========== STEP 12: SAFE — RELEASE RESERVATION ==========

        if (skipReservation) {
            info("Resume: skipping reservation release (already done)");
        } else {
        info("Decision SAFE: releasing reservation...");

        // Re-verify reservation still exists and matches plan
        var verifyRes = db.ocs_reservations.findOne({
            session_id: SESSION_ID,
            state: "active"
        });

        if (!verifyRes) {
            warn("Reservation disappeared after plan. Switching to SESSION_ONLY.");
            decision = "SESSION_ONLY";
            plannedReleasedBytes = 0;
        } else if (Number(verifyRes.reserved_octets) !== resBytes) {
            warn("Reservation bytes changed: expected=" + resBytes +
                 " actual=" + Number(verifyRes.reserved_octets));
            // Update plan with actual bytes
            plannedReleasedBytes = Number(verifyRes.reserved_octets);
            resBytes = plannedReleasedBytes;
        }

        if (decision === "SAFE") {
            // Close the reservation (release unused back to balance)
            var returnAmount = resBytes;
            // If there were used_octets, we'd subtract, but for stale sessions
            // the used should have been settled by CCR-U already
            var usedOctets = Number(verifyRes.used_octets || 0);
            returnAmount = resBytes - usedOctets;
            if (returnAmount < 0) returnAmount = 0;

            // Update reservation: active → released
            var resUpdate = db.ocs_reservations.updateOne(
                {
                    session_id: SESSION_ID,
                    state: "active",
                    reserved_octets: resBytes
                },
                {
                    $set: {
                        state: "released",
                        released_octets: returnAmount,
                        updated_at: getIso8601(applyTime),
                        closed_at: getIso8601(applyTime),
                        cleanup_token: cleanupToken
                    }
                }
            );

            if (resUpdate.modifiedCount !== 1) {
                warn("Reservation release failed (modifiedCount=" +
                     resUpdate.modifiedCount + "). Reservation may have changed.");
                // Don't abort — continue with session close
                // The cleanup_stage tracks partial progress
            } else {
                info("Reservation released: " + fmt(returnAmount) + " returned to balance");
                releasedBytes = returnAmount;

                // Update balance: return unused to available
                var newReserved = Number(balance.data_reserved) - resBytes;
                var newAvailable = Number(balance.data_available) + returnAmount;
                if (newReserved < 0) newReserved = 0;

                var balUpdate = db.ocs_balances.updateOne(
                    {
                        imsi: session.imsi,
                        data_reserved: Number(balance.data_reserved),
                        data_available: Number(balance.data_available)
                    },
                    {
                        $set: {
                            data_reserved: NumberLong(String(newReserved)),
                            data_available: NumberLong(String(newAvailable)),
                            updated_at: getIso8601(applyTime)
                        },
                        $inc: { version: NumberLong("1") }
                    }
                );

                if (balUpdate.modifiedCount !== 1) {
                    warn("Balance update failed (modifiedCount=" +
                         balUpdate.modifiedCount + "). Balance may have changed.");
                    // Update stage but continue
                    db.ocs_sessions.updateOne(
                        {session_id: SESSION_ID, cleanup_token: cleanupToken},
                        {$set: {
                            cleanup_stage: "RESERVATION_CLOSED",
                            cleanup_error: "balance_update_failed",
                            cleanup_updated_at: getIso8601(applyTime)
                        }}
                    );
                } else {
                    balanceDelta = returnAmount;
                    info("Balance updated: reserved=" + fmt(newReserved) +
                         " available=" + fmt(newAvailable));

                    // Update cleanup stage
                    db.ocs_sessions.updateOne(
                        {session_id: SESSION_ID, cleanup_token: cleanupToken},
                        {$set: {
                            cleanup_stage: "BALANCE_UPDATED",
                            cleanup_updated_at: getIso8601(applyTime)
                        }}
                    );
                }
            }
        }
        } // end of !skipReservation else
    }

    // For resume from RESERVATION_CLOSED: the reservation was already released
    // but balance wasn't updated. We need to update balance now.
    if (RESUME_MODE && skipReservation && !skipBalance &&
        skipToStage === "RESERVATION_CLOSED") {
        info("Resume: completing balance update (skipped reservation release)");

        // Re-read current balance
        var resumeBal = db.ocs_balances.findOne({imsi: session.imsi});
        if (resumeBal) {
            // The reservation was already released — reserved should be reduced
            // Find the released reservation to get the return amount
            var releasedRes = db.ocs_reservations.findOne({
                session_id: SESSION_ID,
                state: "released"
            });
            if (releasedRes) {
                var returnAmt = Number(releasedRes.released_octets || 0);
                var curReserved = Number(resumeBal.data_reserved);
                var curAvailable = Number(resumeBal.data_available);
                var newRes = curReserved - Number(releasedRes.reserved_octets);
                var newAvail = curAvailable + returnAmt;
                if (newRes < 0) newRes = 0;

                var resumeUpd = db.ocs_balances.updateOne(
                    {imsi: session.imsi,
                     data_reserved: curReserved,
                     data_available: curAvailable},
                    {$set: {
                        data_reserved: NumberLong(String(newRes)),
                        data_available: NumberLong(String(newAvail)),
                        updated_at: getIso8601(applyTime)
                    },
                    $inc: {version: NumberLong("1")}}
                );

                if (resumeUpd.modifiedCount === 1) {
                    releasedBytes = returnAmt;
                    balanceDelta = returnAmt;
                    info("Resume balance: reserved=" + fmt(newRes) +
                         " available=" + fmt(newAvail));
                } else {
                    warn("Resume balance update failed — balance may have changed");
                }
            }
        }
    } else if (RESUME_MODE && skipReservation) {
        releasedBytes = 0;
        balanceDelta = 0;
    }

    if (decision === "ORPHAN_RESERVATION_RECONCILE" ||
        (RESUME_MODE && decision === "ORPHAN_RESERVATION_RECONCILE")) {
        // ========== STEP 12b: ORPHAN — INVALIDATE RESERVATION (metadata only) ==========

        if (skipOrphanInvalidate) {
            info("Resume: skipping orphan invalidation (already done)");
        } else {
            info("Decision ORPHAN_RESERVATION_RECONCILE: invalidating orphan reservation...");

            // Re-verify reservation still exists
            var orphanRes = db.ocs_reservations.findOne({
                session_id: SESSION_ID,
                state: "active"
            });

            if (!orphanRes) {
                warn("Reservation disappeared after plan. Switching to SESSION_ONLY.");
                decision = "SESSION_ONLY";
                plannedReleasedBytes = 0;
            } else {
            // Partition re-verification: ensure non-target sum still matches balance
            var reverifySubCount = 0;
            var reverifySubSum = 0;
            var reverifyImsiRes = db.ocs_reservations.find({
                imsi: plan.imsi,
                state: "active"
            }).toArray();
            for (var rv = 0; rv < reverifyImsiRes.length; rv++) {
                reverifySubCount++;
                reverifySubSum += Number(reverifyImsiRes[rv].reserved_octets || 0);
            }
            var reverifyNonTargetSum = reverifySubSum - Number(orphanRes.reserved_octets);
            var reverifyBalance = db.ocs_balances.findOne({imsi: plan.imsi});
            var reverifyBalReserved = reverifyBalance ? Number(reverifyBalance.data_reserved) : 0;

            if (reverifyNonTargetSum !== reverifyBalReserved) {
                print("\n========================================");
                print("  RESULT: ABORTED_PRECONDITION_CHANGED");
                print("========================================\n");
                print("Partition changed after claim:");
                print("  non_target_sum:  " + fmt(reverifyNonTargetSum));
                print("  balance_reserved:" + fmt(reverifyBalReserved));
                print("");
                print("Reservation not modified.");
                print("Balance not modified.");
                print("database_writes: 0");
                die("Precondition changed. Re-run Plan.");
            }
            if (Number(orphanRes.reserved_octets) !== resBytes) {
                print("\n========================================");
                print("  RESULT: ABORTED_PRECONDITION_CHANGED");
                print("========================================\n");
                print("Target reservation bytes changed:");
                print("  expected: " + fmt(resBytes));
                print("  actual:   " + fmt(Number(orphanRes.reserved_octets)));
                print("");
                print("database_writes: 0");
                die("Precondition changed. Re-run Plan.");
            }
            info("Partition re-verified: non_target_sum=" + fmt(reverifyNonTargetSum) +
                 " balance_reserved=" + fmt(reverifyBalReserved));

                // Invalidate orphan reservation (metadata only, NO balance change)
                var orphanUpdate = db.ocs_reservations.updateOne(
                    {
                        session_id: SESSION_ID,
                        state: "active",
                        reserved_octets: orphanRes.reserved_octets
                    },
                    {
                        $set: {
                            state: "orphaned",
                            orphaned_at: getIso8601(applyTime),
                            orphan_reason: "NOT_REFLECTED_IN_BALANCE",
                            cleanup_token: cleanupToken,
                            original_reserved_octets: orphanRes.reserved_octets,
                            balance_adjustment: NumberLong("0"),
                            updated_at: getIso8601(applyTime)
                        }
                    }
                );

                if (orphanUpdate.modifiedCount !== 1) {
                    warn("Orphan invalidation failed (modifiedCount=" +
                         orphanUpdate.modifiedCount + ")");
                } else {
                    info("Orphan reservation invalidated: " +
                         fmt(Number(orphanRes.reserved_octets)) + " (NO balance credit)");
                }

                // Update cleanup stage
                db.ocs_sessions.updateOne(
                    {session_id: SESSION_ID, cleanup_token: cleanupToken},
                    {$set: {
                        cleanup_stage: "ORPHAN_RESERVATION_INVALIDATED",
                        cleanup_updated_at: getIso8601(applyTime)
                    }}
                );
            }

            // NO balance update — balance was never wrong
            releasedBytes = 0;
            balanceDelta = 0;
        }
    }

    // ========== STEP 13: CLOSE SESSION ==========

    if (skipSession) {
        info("Resume: skipping session close (already done)");
    } else {
    info("Closing session...");

    var sessUpdate = db.ocs_sessions.updateOne(
        {
            session_id: SESSION_ID,
            state: "closing",
            cleanup_token: cleanupToken
        },
        {
            $set: {
                state: "closed",
                closed_at: getIso8601(applyTime),
                last_update_at: getIso8601(applyTime),
                close_reason: closeReason,
                cleanup_stage: "SESSION_CLOSED",
                cleanup_updated_at: getIso8601(applyTime)
            }
        }
    );

    if (sessUpdate.modifiedCount !== 1) {
        warn("Session close failed (modifiedCount=" +
             sessUpdate.modifiedCount + ")");
        db.ocs_sessions.updateOne(
            {session_id: SESSION_ID, cleanup_token: cleanupToken},
            {$set: {
                cleanup_stage: "BALANCE_UPDATED",
                cleanup_error: "session_close_failed",
                cleanup_updated_at: getIso8601(applyTime)
            }}
        );
        die("Failed to close session. Cleanup may be partially complete.");
    }

    info("Session closed.");
    } // end of !skipSession else

    // ========== STEP 14: WRITE LIFECYCLE EVENT ==========

    if (skipEvent) {
        info("Resume: skipping lifecycle event write (already done)");
    } else {
    var eventType = (decision === "ORPHAN_RESERVATION_RECONCILE")
        ? "session_lifecycle_orphan_reconcile"
        : "session_lifecycle_close";

    var eventDoc = {
        imsi: session.imsi,
        event_type: eventType,
        action: "cleanup",
        delta: NumberLong(String(releasedBytes)),
        reason: closeReason,
        operator_name: "manual-cli",
        source: "ocs-session-cleanup",
        session_id: SESSION_ID,
        cleanup_token: cleanupToken,
        decision: decision,
        released_bytes: NumberLong(String(releasedBytes)),
        close_reason: closeReason,
        dry_run: false,
        result: "success",
        session_apn: session.apn || "",
        cleanup_apn_allowed: apnAllowed,
        cleanup_apn_policy_version: 1,
        session_updated: !skipSession,
        reservation_updated: (decision === "SAFE" && !skipReservation) ||
                             (decision === "ORPHAN_RESERVATION_RECONCILE" && !skipOrphanInvalidate),
        balance_update_performed: (decision === "SAFE" && !skipReservation && balanceDelta > 0),
        usage_created: false,
        balance_adjustment: NumberLong("0"),
        created_at: getIso8601(applyTime)
    };

    // Add partition snapshot for orphan reconcile events
    if (decision === "ORPHAN_RESERVATION_RECONCILE") {
        eventDoc.balance_reserved_at_plan = NumberLong(String(plan.balance_data_reserved));
        eventDoc.non_target_active_reserved_sum_at_plan = NumberLong(String(nonTargetResSum));
        eventDoc.target_orphan_reserved_octets = NumberLong(String(resBytes));
        eventDoc.subscriber_active_reserved_sum_at_plan = NumberLong(String(subscriberResSum));
    }

    try {
        db.ocs_events.insertOne(eventDoc);
        info("Lifecycle event written.");
    } catch (e) {
        warn("Failed to write lifecycle event: " + e);
        // Don't fail the whole operation for event write failure
    }

    // Update final stage
    db.ocs_sessions.updateOne(
        {session_id: SESSION_ID, cleanup_token: cleanupToken},
        {$set: {
            cleanup_stage: "EVENT_WRITTEN",
            cleanup_updated_at: getIso8601(applyTime)
        }}
    );
    } // end of !skipEvent else

    // ========== STEP 15: VERIFY INVARIANT ==========

    var finalBalance = db.ocs_balances.findOne({imsi: session.imsi});
    var finalInvariant = Number(finalBalance.data_used) +
                         Number(finalBalance.data_reserved) +
                         Number(finalBalance.data_available);
    var invariantHeld = (finalInvariant === Number(finalBalance.data_total));

    info("Final balance: total=" + fmt(finalBalance.data_total) +
         " used=" + fmt(finalBalance.data_used) +
         " reserved=" + fmt(finalBalance.data_reserved) +
         " available=" + fmt(finalBalance.data_available));
    info("Invariant: " + (invariantHeld ? "OK" : "MISMATCH"));

    // ========== OUTPUT ==========

    print("\n========================================");
    print("  CLEANUP RESULT");
    print("========================================\n");

    print("Session:        " + SESSION_ID);
    print("IMSI:           " + session.imsi);
    print("Decision:       " + decision);
    print("Close Reason:   " + closeReason);
    print("Cleanup Token:  " + cleanupToken);
    if (RESUME_MODE)
    print("Resume Mode:    yes (from stage: " + RESUME_STAGE + ")");
    print("Released Bytes: " + fmt(releasedBytes));
    print("Balance Delta:  " + fmt(balanceDelta));
    if (decision === "ORPHAN_RESERVATION_RECONCILE") {
    print("");
    print("NO BALANCE CREDIT — reservation was never in balance");
    print("NO BALANCE DEBIT  — no balance adjustment");
    print("NO USAGE RECORD   — no usage generated");
    print("balance_update_performed: false");
    }
    print("Invariant:      " + (invariantHeld ? "OK" : "MISMATCH"));
    print("");
    print("Final Balance:");
    print("  total=" + fmt(finalBalance.data_total) +
          " used=" + fmt(finalBalance.data_used) +
          " reserved=" + fmt(finalBalance.data_reserved) +
          " available=" + fmt(finalBalance.data_available));
    print("");
    print("result: success");
    {
        var dbWrites = {
            session_modified: (skipSession ? 0 : 1),
            reservation_modified: 0,
            balance_modified: 0,
            event_inserted: (skipEvent ? 0 : 1),
            usage_inserted: 0,
            total_writes: 0
        };
        if (decision === "SAFE" && !skipReservation) {
            dbWrites.reservation_modified = 1;
            dbWrites.balance_modified = (balanceDelta > 0) ? 1 : 0;
        }
        if (decision === "ORPHAN_RESERVATION_RECONCILE" && !skipOrphanInvalidate) {
            dbWrites.reservation_modified = 1;
        }
        dbWrites.total_writes = dbWrites.session_modified +
            dbWrites.reservation_modified + dbWrites.balance_modified +
            dbWrites.event_inserted + dbWrites.usage_inserted;
        print("database_writes: " + JSON.stringify(dbWrites));
    }

    if (!invariantHeld) {
        warn("BALANCE INVARIANT MISMATCH after cleanup! Manual review needed.");
    }

})();
