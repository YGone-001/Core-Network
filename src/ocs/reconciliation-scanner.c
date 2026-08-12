/*
 * Copyright (C) 2026 by YGone
 *
 * This file is part of Open5GS.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * Global Reconciliation Scanner — batch orchestration.
 *
 * 1. Enumerate all subscribers (IMSI ASC)
 * 2. Batch-read balances/sessions/reservations/usage/events per batch
 * 3. Group by IMSI in memory
 * 4. Delegate to per-subscriber reconciliation engine
 * 5. Aggregate results
 *
 * READ-ONLY on business data.
 */

#include <string.h>
#include <stdlib.h>
#include <time.h>

#include "ogs-core.h"
#include "ocs-context.h"
#include "ocs-db.h"
#include "ogs-dbi.h"
#include "reconciliation.h"
#include "reconciliation-scanner.h"
#include "reconciliation-history.h"
#include "metrics.h"

#include "sbi/openapi/external/cJSON.h"

#include <mongoc/mongoc.h>
#include <microhttpd.h>

/* Restore OCS log domain after ogs-metrics.h redefined it */
#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __ocs_log_domain

/* Forward declaration */
static void run_deferred_checks(ocs_recon_scan_result_t *result,
                                 const char *test_db);

/* ────────────────────────────────────────────────────────────────────
 * ISO time helper
 * ──────────────────────────────────────────────────────────────────── */

static void scanner_iso_now(char *buf, size_t len)
{
    time_t now;
    struct tm tm;
    time(&now);
    gmtime_r(&now, &tm);
    snprintf(buf, len, "%04d-%02d-%02dT%02d:%02d:%02dZ",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
}

/* ────────────────────────────────────────────────────────────────────
 * Scan ID generator
 * ──────────────────────────────────────────────────────────────────── */

static void generate_scan_id(char *buf, size_t len)
{
    struct timespec ts;
    struct tm tm;
    clock_gettime(CLOCK_REALTIME, &ts);
    gmtime_r(&ts.tv_sec, &tm);
    snprintf(buf, len, "scan-%04d%02d%02d%02d%02d%02d%03ld",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec,
             ts.tv_nsec / 1000000);
}

/* ────────────────────────────────────────────────────────────────────
 * Batch subscriber enumeration (IMSI ASC)
 * ──────────────────────────────────────────────────────────────────── */

/*
 * Read all subscriber IMSIs in sorted order.
 * Returns count, or negative on error.
 * Caller must free *out with ogs_free().
 */
static int read_all_subscribers(const char *test_db, char (**out)[64])
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bool use_test_db = (test_db && test_db[0]);
    mongoc_collection_t *test_coll = NULL;

    /* Allocate max capacity */
    char (*imsi_list)[64] = ogs_calloc(OCS_RECON_MAX_SUBSCRIBERS, 64);
    if (!imsi_list) return -1;
    int count = 0;

    if (use_test_db) {
        mongoc_client_t *client = (mongoc_client_t *)ogs_mongoc()->client;
        test_coll = mongoc_client_get_collection(client, test_db,
                                                  "ocs_subscribers");
    }

    query = bson_new();
    /* Sort by IMSI ASC */
    opts = BCON_NEW("sort", "{", "imsi", BCON_INT32(1), "}");

    ogs_thread_mutex_lock(&ctx->db_lock);

    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)(use_test_db ?
                (const void *)test_coll :
                ocs_db_get_subscriber_coll()),
            query, opts, NULL);

    while (mongoc_cursor_next(cursor, &doc) &&
           count < OCS_RECON_MAX_SUBSCRIBERS) {
        bson_iter_t iter;
        if (bson_iter_init_find(&iter, doc, "imsi") &&
            BSON_ITER_HOLDS_UTF8(&iter)) {
            const char *imsi = bson_iter_utf8(&iter, NULL);
            if (imsi && imsi[0]) {
                ogs_cpystrn(imsi_list[count], imsi, 64);
                count++;
            }
        }
    }

    mongoc_cursor_destroy(cursor);
    bson_destroy(query);
    bson_destroy(opts);

    ogs_thread_mutex_unlock(&ctx->db_lock);

    if (test_coll) mongoc_collection_destroy(test_coll);

    if (count == 0) {
        ogs_free(imsi_list);
        *out = NULL;
        return 0;
    }

    *out = imsi_list;
    return count;
}

/*
 * Run global scan.
 *
 * Architecture:
 *   1. Read all subscriber IMSIs (sorted ASC)
 *   2. Process in batches of OCS_RECON_BATCH_SIZE
 *   3. For each IMSI, call ocs_reconcile_subscriber() (existing engine)
 *   4. Aggregate results
 *
 * This avoids duplicating invariant logic.  The per-IMSI DB reads
 * inside ocs_reconcile_subscriber() are acceptable for the current
 * scale (hundreds to low thousands of subscribers).
 */
int ocs_reconcile_global_scan(ocs_recon_scan_result_t *result,
                               const char *test_db)
{
    struct timespec ts_start, ts_end;
    char (*imsi_list)[64] = NULL;
    int total_subscribers = 0;

    if (!result) return OGS_ERROR;
    memset(result, 0, sizeof(*result));

    clock_gettime(CLOCK_MONOTONIC, &ts_start);

    generate_scan_id(result->scan_id, sizeof(result->scan_id));
    scanner_iso_now(result->started_at, sizeof(result->started_at));

    /* Step 1: Read all subscriber IMSIs (sorted ASC) */
    total_subscribers = read_all_subscribers(test_db, &imsi_list);
    if (total_subscribers < 0) {
        ogs_error("[scanner] Failed to read subscriber list");
        result->duration_ms = 0;
        scanner_iso_now(result->completed_at, sizeof(result->completed_at));
        return OGS_ERROR;
    }

    result->subscribers_total = total_subscribers;

    if (total_subscribers == 0) {
        ogs_info("[scanner] %s No subscribers found — running deferred checks only",
                 result->scan_id);
    } else {
        ogs_info("[scanner] %s Starting global scan: %d subscribers, batch_size=%d",
             result->scan_id, total_subscribers, OCS_RECON_BATCH_SIZE);

    /* Step 2: Process in batches */
    for (int batch_start = 0;
         batch_start < total_subscribers;
         batch_start += OCS_RECON_BATCH_SIZE) {

        int batch_end = batch_start + OCS_RECON_BATCH_SIZE;
        if (batch_end > total_subscribers)
            batch_end = total_subscribers;
        int batch_count = batch_end - batch_start;

        ogs_debug("[scanner] %s Batch [%d..%d] of %d",
                  result->scan_id, batch_start, batch_end - 1,
                  total_subscribers);

        /* Step 3: For each IMSI in batch, run per-subscriber engine */
        for (int i = 0; i < batch_count; i++) {
            const char *imsi = imsi_list[batch_start + i];
            ocs_recon_subscriber_result_t sub_result;

            if (ocs_reconcile_subscriber(imsi, &sub_result, test_db) != OGS_OK) {
                ogs_warn("[scanner] %s Reconciliation failed for IMSI=%s",
                         result->scan_id, imsi);
                continue;
            }

            result->subscribers_checked++;

            switch (sub_result.status) {
            case OCS_RECON_SUB_OK:
                result->ok_count++;
                break;
            case OCS_RECON_SUB_WARNING:
                result->warning_count++;
                break;
            case OCS_RECON_SUB_ERROR:
                result->error_count++;
                break;
            case OCS_RECON_SUB_CRITICAL:
                result->critical_count++;
                break;
            }

            result->anomaly_count += sub_result.total_anomalies_detected;
            result->warning_anomaly_count += sub_result.warning_count;
            result->error_anomaly_count += sub_result.error_count;
            result->critical_anomaly_count += sub_result.critical_count;

            /* Collect anomalies for history tracking */
            for (int j = 0; j < sub_result.anomaly_count &&
                     result->collected_anomaly_count < OCS_RECON_MAX_COLLECTED_ANOMALIES;
                 j++) {
                result->collected_anomalies[result->collected_anomaly_count++]
                    = sub_result.anomalies[j];
            }
        }
    }
    } /* end else (total_subscribers > 0) */

    /* Step 4: Run deferred global checks */
    run_deferred_checks(result, test_db);

    /* Scan completed successfully */
    result->success = true;

    /* Step 5: Update anomaly history */
    ocs_recon_history_update(result->scan_id, result->success,
            result->collected_anomalies, result->collected_anomaly_count,
            result->deferred_anomalies, result->deferred_anomaly_count,
            test_db);

    /* Step 6: Finalize */
    clock_gettime(CLOCK_MONOTONIC, &ts_end);
    result->duration_ms = (ts_end.tv_sec - ts_start.tv_sec) * 1000 +
                          (ts_end.tv_nsec - ts_start.tv_nsec) / 1000000;
    scanner_iso_now(result->completed_at, sizeof(result->completed_at));

    ogs_info("[scanner] %s Scan complete: checked=%d ok=%d warn=%d err=%d crit=%d anomalies=%d duration=%" PRId64 "ms",
             result->scan_id,
             result->subscribers_checked,
             result->ok_count, result->warning_count,
             result->error_count, result->critical_count,
             result->anomaly_count, result->duration_ms);

    /* Update metrics */
    ocs_metrics_inst_global_inc(OCS_METR_GLOB_CTR_RECONCILIATION_GLOBAL_SCANS);
    ocs_metrics_inst_global_add(
            OCS_METR_GLOB_CTR_RECONCILIATION_GLOBAL_SCAN_DURATION,
            (int)(result->duration_ms / 1000));
    ocs_metrics_inst_global_add(
            OCS_METR_GLOB_CTR_RECONCILIATION_SUBSCRIBERS_CHECKED,
            result->subscribers_checked);
    if (result->warning_anomaly_count > 0)
        ocs_metrics_inst_global_add(
                OCS_METR_GLOB_CTR_RECONCILIATION_WARNING,
                result->warning_anomaly_count);
    if (result->error_anomaly_count > 0)
        ocs_metrics_inst_global_add(
                OCS_METR_GLOB_CTR_RECONCILIATION_ERROR,
                result->error_anomaly_count);
    if (result->critical_anomaly_count > 0)
        ocs_metrics_inst_global_add(
                OCS_METR_GLOB_CTR_RECONCILIATION_CRITICAL,
                result->critical_anomaly_count);
    if (result->anomaly_count > 0)
        ocs_metrics_inst_global_add(
                OCS_METR_GLOB_CTR_RECONCILIATION_ANOMALIES,
                result->anomaly_count);

    ogs_free(imsi_list);
    return OGS_OK;
}

/* ────────────────────────────────────────────────────────────────────
 * Deferred global anomaly checks (Phase 34.2.2)
 *
 * These are cross-subscriber reverse checks that cannot be done
 * per-IMSI.  They scan entire collections looking for orphaned data.
 *
 * READ-ONLY on all business collections.
 * ──────────────────────────────────────────────────────────────────── */

/*
 * Add a deferred anomaly to the scan result.
 */
static void add_deferred_anomaly(ocs_recon_scan_result_t *result,
        ocs_recon_anomaly_type_t type,
        const char *imsi, const char *session_id,
        const char *reservation_id, const char *usage_id,
        const char *event_id,
        const char *expected, const char *actual,
        const char *explanation)
{
    if (result->deferred_anomaly_count >= OCS_RECON_MAX_DEFERRED_ANOMALIES) {
        result->deferred_truncated = true;
        return;
    }

    ocs_recon_deferred_anomaly_t *a =
        &result->deferred_anomalies[result->deferred_anomaly_count];

    ocs_recon_compute_anomaly_id(type, imsi, session_id,
                                 reservation_id, usage_id,
                                 a->anomaly_id);
    a->type = type;
    a->severity = ocs_recon_anomaly_type_severity(type);

    if (imsi) ogs_cpystrn(a->imsi, imsi, sizeof(a->imsi));
    if (session_id) ogs_cpystrn(a->session_id, session_id, sizeof(a->session_id));
    if (reservation_id) ogs_cpystrn(a->reservation_id, reservation_id, sizeof(a->reservation_id));
    if (usage_id) ogs_cpystrn(a->usage_id, usage_id, sizeof(a->usage_id));
    if (event_id) ogs_cpystrn(a->event_id, event_id, sizeof(a->event_id));
    if (expected) ogs_cpystrn(a->expected, expected, sizeof(a->expected));
    if (actual) ogs_cpystrn(a->actual, actual, sizeof(a->actual));
    if (explanation) ogs_cpystrn(a->explanation, explanation, sizeof(a->explanation));

    result->deferred_anomaly_count++;
    switch (a->severity) {
    case OCS_RECON_WARNING:
        result->deferred_warning_count++;
        break;
    case OCS_RECON_ERROR:
        result->deferred_error_count++;
        break;
    case OCS_RECON_CRITICAL:
        result->deferred_critical_count++;
        break;
    case OCS_RECON_OK:
    case OCS_RECON_INFO:
    default:
        break;
    }
}

/*
 * Helper: get a test collection or production collection.
 */
static mongoc_collection_t *get_collection(const char *test_db,
                                           const char *coll_name,
                                           void *(*prod_getter)(void))
{
    if (test_db && test_db[0]) {
        mongoc_client_t *client = (mongoc_client_t *)ogs_mongoc()->client;
        return mongoc_client_get_collection(client, test_db, coll_name);
    }
    return (mongoc_collection_t *)prod_getter();
}

/*
 * Check 1: ACTIVE_RESERVATION_WITHOUT_SUBSCRIBER
 *
 * Scan all ocs_reservations where state=active.
 * For each, check if the subscriber exists in ocs_subscribers.
 * If not → ACTIVE_RESERVATION_WITHOUT_SUBSCRIBER (ERROR).
 *
 * Definition: A reservation is "orphaned" if its IMSI has no
 * corresponding document in ocs_subscribers.  This indicates
 * either a subscriber deletion without reservation cleanup,
 * or a data corruption event.
 */
static void check_orphan_reservations(ocs_recon_scan_result_t *result,
                                       const char *test_db)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;

    mongoc_collection_t *res_coll = get_collection(test_db,
            "ocs_reservations", ocs_db_get_reservation_coll);
    mongoc_collection_t *sub_coll = get_collection(test_db,
            "ocs_subscribers", ocs_db_get_subscriber_coll);

    if (!res_coll || !sub_coll) {
        ogs_error("[scanner] Failed to open collections for orphan reservation check");
        return;
    }

    query = BCON_NEW("state", BCON_UTF8("active"));
    opts = BCON_NEW("sort", "{", "imsi", BCON_INT32(1), "}");

    ogs_thread_mutex_lock(&ctx->db_lock);

    cursor = mongoc_collection_find_with_opts(res_coll, query, opts, NULL);

    while (mongoc_cursor_next(cursor, &doc)) {
        bson_iter_t iter;
        const char *imsi = NULL;
        const char *session_id = NULL;

        if (bson_iter_init_find(&iter, doc, "imsi") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            imsi = bson_iter_utf8(&iter, NULL);

        if (bson_iter_init_find(&iter, doc, "session_id") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            session_id = bson_iter_utf8(&iter, NULL);

        if (!imsi || !imsi[0]) continue;

        /* Check if subscriber exists */
        bson_t *sub_query = BCON_NEW("imsi", BCON_UTF8(imsi));
        mongoc_cursor_t *sub_cursor = mongoc_collection_find_with_opts(
                sub_coll, sub_query, NULL, NULL);
        const bson_t *sub_doc = NULL;
        bool found = mongoc_cursor_next(sub_cursor, &sub_doc);
        mongoc_cursor_destroy(sub_cursor);
        bson_destroy(sub_query);

        if (!found) {
            char explanation[256];
            snprintf(explanation, sizeof(explanation),
                     "Active reservation for IMSI=%s session=%s but subscriber not found in ocs_subscribers",
                     imsi, session_id ? session_id : "(null)");

            add_deferred_anomaly(result,
                    OCS_ANOMALY_ACTIVE_RESERVATION_WITHOUT_SUBSCRIBER,
                    imsi, session_id, NULL, NULL, NULL,
                    "subscriber exists",
                    "subscriber missing",
                    explanation);

            result->orphan_reservations++;
        }
    }

    mongoc_cursor_destroy(cursor);
    bson_destroy(query);
    bson_destroy(opts);

    ogs_thread_mutex_unlock(&ctx->db_lock);

    if (test_db && res_coll) mongoc_collection_destroy(res_coll);
    if (test_db && sub_coll) mongoc_collection_destroy(sub_coll);
}

/*
 * Check 2: ORPHAN_USAGE_RECORD
 *
 * Scan all ocs_usage_records.
 * For each, verify:
 *   (a) IMSI exists in ocs_subscribers, AND
 *   (b) session_id exists in ocs_sessions
 * If either check fails → ORPHAN_USAGE_RECORD (WARNING).
 *
 * Definition: A usage record is "orphaned" if:
 *   - Its IMSI has no corresponding subscriber, OR
 *   - Its session_id has no corresponding session document
 *
 * This covers both "subscriber deleted but usage remained" and
 * "session cleaned up but usage record lingered" scenarios.
 */
static void check_orphan_usage_records(ocs_recon_scan_result_t *result,
                                        const char *test_db)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;

    mongoc_collection_t *usage_coll = get_collection(test_db,
            "ocs_usage_records", ocs_db_get_usage_coll);
    mongoc_collection_t *sub_coll = get_collection(test_db,
            "ocs_subscribers", ocs_db_get_subscriber_coll);
    mongoc_collection_t *sess_coll = get_collection(test_db,
            "ocs_sessions", ocs_db_get_session_coll);

    if (!usage_coll || !sub_coll || !sess_coll) {
        ogs_error("[scanner] Failed to open collections for orphan usage check");
        return;
    }

    query = bson_new();
    opts = BCON_NEW("sort", "{", "imsi", BCON_INT32(1), "}");

    ogs_thread_mutex_lock(&ctx->db_lock);

    cursor = mongoc_collection_find_with_opts(usage_coll, query, opts, NULL);

    while (mongoc_cursor_next(cursor, &doc)) {
        bson_iter_t iter;
        const char *imsi = NULL;
        const char *session_id = NULL;

        if (bson_iter_init_find(&iter, doc, "imsi") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            imsi = bson_iter_utf8(&iter, NULL);

        if (bson_iter_init_find(&iter, doc, "session_id") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            session_id = bson_iter_utf8(&iter, NULL);

        if (!imsi || !imsi[0]) continue;

        bool sub_missing = false;
        bool sess_missing = false;

        /* Check (a): subscriber exists */
        bson_t *sub_query = BCON_NEW("imsi", BCON_UTF8(imsi));
        mongoc_cursor_t *sub_cursor = mongoc_collection_find_with_opts(
                sub_coll, sub_query, NULL, NULL);
        const bson_t *sub_doc = NULL;
        if (!mongoc_cursor_next(sub_cursor, &sub_doc))
            sub_missing = true;
        mongoc_cursor_destroy(sub_cursor);
        bson_destroy(sub_query);

        /* Check (b): session exists */
        if (session_id && session_id[0]) {
            bson_t *sess_query = BCON_NEW("session_id", BCON_UTF8(session_id));
            mongoc_cursor_t *sess_cursor = mongoc_collection_find_with_opts(
                    sess_coll, sess_query, NULL, NULL);
            const bson_t *sess_doc = NULL;
            if (!mongoc_cursor_next(sess_cursor, &sess_doc))
                sess_missing = true;
            mongoc_cursor_destroy(sess_cursor);
            bson_destroy(sess_query);
        }

        if (sub_missing || sess_missing) {
            char explanation[256];
            snprintf(explanation, sizeof(explanation),
                     "Usage record IMSI=%s session=%s: subscriber_%s session_%s",
                     imsi, session_id ? session_id : "(null)",
                     sub_missing ? "missing" : "ok",
                     sess_missing ? "missing" : "ok");

            add_deferred_anomaly(result,
                    OCS_ANOMALY_ORPHAN_USAGE_RECORD,
                    imsi, session_id, NULL, NULL, NULL,
                    "subscriber and session exist",
                    sub_missing ? "subscriber missing" : "session missing",
                    explanation);

            result->orphan_usage_records++;
        }
    }

    mongoc_cursor_destroy(cursor);
    bson_destroy(query);
    bson_destroy(opts);

    ogs_thread_mutex_unlock(&ctx->db_lock);

    if (test_db && usage_coll) mongoc_collection_destroy(usage_coll);
    if (test_db && sub_coll) mongoc_collection_destroy(sub_coll);
    if (test_db && sess_coll) mongoc_collection_destroy(sess_coll);
}

/*
 * Check 3: ORPHAN_SMS_USAGE
 *
 * Scan all ocs_events where event_type relates to SMS.
 * For each, verify the IMSI exists in ocs_subscribers.
 * If not → ORPHAN_SMS_USAGE (WARNING).
 *
 * Definition: An SMS event is "orphaned" if its IMSI has no
 * corresponding document in ocs_subscribers.
 *
 * SMS events are identified by event_type containing "sms" or "SMS",
 * or by the presence of sms-related fields (sms_total, sms_used).
 * We use field presence detection, NOT string matching on event_type.
 */
static void check_orphan_sms_usage(ocs_recon_scan_result_t *result,
                                    const char *test_db)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;

    mongoc_collection_t *event_coll = get_collection(test_db,
            "ocs_events", ocs_db_get_event_coll);
    mongoc_collection_t *sub_coll = get_collection(test_db,
            "ocs_subscribers", ocs_db_get_subscriber_coll);

    if (!event_coll || !sub_coll) {
        ogs_error("[scanner] Failed to open collections for orphan SMS check");
        return;
    }

    /*
     * Select events that have SMS-related fields.
     * This avoids string guessing on event_type.
     * An event is SMS-related if it has "sms_total" or "sms_used" fields.
     */
    query = BCON_NEW("$or", "[",
        "{", "sms_total", "{", "$exists", BCON_BOOL(true), "}", "}",
        "{", "sms_used", "{", "$exists", BCON_BOOL(true), "}", "}",
    "]");
    opts = BCON_NEW("sort", "{", "imsi", BCON_INT32(1), "}");

    ogs_thread_mutex_lock(&ctx->db_lock);

    cursor = mongoc_collection_find_with_opts(event_coll, query, opts, NULL);

    while (mongoc_cursor_next(cursor, &doc)) {
        bson_iter_t iter;
        const char *imsi = NULL;

        if (bson_iter_init_find(&iter, doc, "imsi") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            imsi = bson_iter_utf8(&iter, NULL);

        if (!imsi || !imsi[0]) continue;

        /* Check if subscriber exists */
        bson_t *sub_query = BCON_NEW("imsi", BCON_UTF8(imsi));
        mongoc_cursor_t *sub_cursor = mongoc_collection_find_with_opts(
                sub_coll, sub_query, NULL, NULL);
        const bson_t *sub_doc = NULL;
        bool found = mongoc_cursor_next(sub_cursor, &sub_doc);
        mongoc_cursor_destroy(sub_cursor);
        bson_destroy(sub_query);

        if (!found) {
            /* Get event_id for anomaly key */
            const char *event_id = NULL;
            if (bson_iter_init_find(&iter, doc, "_id") &&
                BSON_ITER_HOLDS_OID(&iter)) {
                const bson_oid_t *oid = bson_iter_oid(&iter);
                char oid_str[25];
                bson_oid_to_string(oid, oid_str);
                event_id = oid_str;
            }

            char explanation[256];
            snprintf(explanation, sizeof(explanation),
                     "SMS event for IMSI=%s but subscriber not found in ocs_subscribers",
                     imsi);

            add_deferred_anomaly(result,
                    OCS_ANOMALY_ORPHAN_SMS_USAGE,
                    imsi, NULL, NULL, NULL, event_id,
                    "subscriber exists",
                    "subscriber missing",
                    explanation);

            result->orphan_sms_usage++;
        }
    }

    mongoc_cursor_destroy(cursor);
    bson_destroy(query);
    bson_destroy(opts);

    ogs_thread_mutex_unlock(&ctx->db_lock);

    if (test_db && event_coll) mongoc_collection_destroy(event_coll);
    if (test_db && sub_coll) mongoc_collection_destroy(sub_coll);
}

/*
 * Run all deferred global checks.
 * Called after per-subscriber scan completes.
 */
static void run_deferred_checks(ocs_recon_scan_result_t *result,
                                 const char *test_db)
{
    ogs_info("[scanner] %s Running deferred global checks", result->scan_id);

    check_orphan_reservations(result, test_db);
    check_orphan_usage_records(result, test_db);
    check_orphan_sms_usage(result, test_db);

    /*
     * SESSION_REFERENCES_MISSING_RESERVATION: NOT_CHECKABLE
     *
     * This check would require scanning sessions and verifying each
     * has a matching reservation.  However, the current schema does
     * not store a reservation reference on the session document.
     * A session may have zero or multiple reservations (multi-rating-group),
     * so there is no 1:1 mapping to validate without schema changes.
     *
     * Marking as not checkable rather than guessing.
     */
    result->session_ref_not_checkable = 1;

    ogs_info("[scanner] %s Deferred checks complete: orphan_res=%d orphan_usage=%d orphan_sms=%d",
             result->scan_id,
             result->orphan_reservations,
             result->orphan_usage_records,
             result->orphan_sms_usage);
}

/* ────────────────────────────────────────────────────────────────────
 * HTTP endpoint: GET /reconciliation/scan
 * ──────────────────────────────────────────────────────────────────── */

static size_t build_scan_json(const ocs_recon_scan_result_t *result,
                               char *buf, size_t buflen)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) { buf[0] = '\0'; return 0; }

    cJSON *scan = cJSON_CreateObject();
    cJSON_AddStringToObject(scan, "scan_id", result->scan_id);
    cJSON_AddStringToObject(scan, "started_at", result->started_at);
    cJSON_AddStringToObject(scan, "completed_at", result->completed_at);
    cJSON_AddNumberToObject(scan, "duration_ms", (double)result->duration_ms);

    cJSON_AddNumberToObject(scan, "subscribers_total",
                            result->subscribers_total);
    cJSON_AddNumberToObject(scan, "subscribers_checked",
                            result->subscribers_checked);
    cJSON_AddNumberToObject(scan, "ok_subscribers", result->ok_count);
    cJSON_AddNumberToObject(scan, "warning_subscribers", result->warning_count);
    cJSON_AddNumberToObject(scan, "error_subscribers", result->error_count);
    cJSON_AddNumberToObject(scan, "critical_subscribers",
                            result->critical_count);

    cJSON_AddNumberToObject(scan, "anomaly_count", result->anomaly_count);
    cJSON_AddNumberToObject(scan, "warning_anomalies",
                            result->warning_anomaly_count);
    cJSON_AddNumberToObject(scan, "error_anomalies",
                            result->error_anomaly_count);
    cJSON_AddNumberToObject(scan, "critical_anomalies",
                            result->critical_anomaly_count);

    /* Deferred global check results */
    cJSON_AddNumberToObject(scan, "deferred_anomaly_count",
                            result->deferred_anomaly_count);
    cJSON_AddNumberToObject(scan, "deferred_warning_count",
                            result->deferred_warning_count);
    cJSON_AddNumberToObject(scan, "deferred_error_count",
                            result->deferred_error_count);
    cJSON_AddNumberToObject(scan, "deferred_critical_count",
                            result->deferred_critical_count);
    cJSON_AddBoolToObject(scan, "deferred_truncated",
                          result->deferred_truncated);

    cJSON_AddNumberToObject(scan, "orphan_reservations",
                            result->orphan_reservations);
    cJSON_AddNumberToObject(scan, "orphan_usage_records",
                            result->orphan_usage_records);
    cJSON_AddNumberToObject(scan, "orphan_sms_usage",
                            result->orphan_sms_usage);
    cJSON_AddNumberToObject(scan, "session_ref_not_checkable",
                            result->session_ref_not_checkable);

    /* Deferred anomalies detail array */
    if (result->deferred_anomaly_count > 0) {
        cJSON *arr = cJSON_CreateArray();
        for (int i = 0; i < result->deferred_anomaly_count; i++) {
            const ocs_recon_deferred_anomaly_t *a =
                &result->deferred_anomalies[i];
            cJSON *item = cJSON_CreateObject();
            cJSON_AddStringToObject(item, "anomaly_id", a->anomaly_id);
            cJSON_AddStringToObject(item, "type",
                    ocs_recon_anomaly_type_name(a->type));
            cJSON_AddStringToObject(item, "severity",
                    ocs_recon_severity_name(a->severity));
            if (a->imsi[0])
                cJSON_AddStringToObject(item, "imsi", a->imsi);
            if (a->session_id[0])
                cJSON_AddStringToObject(item, "session_id", a->session_id);
            if (a->reservation_id[0])
                cJSON_AddStringToObject(item, "reservation_id", a->reservation_id);
            if (a->usage_id[0])
                cJSON_AddStringToObject(item, "usage_id", a->usage_id);
            if (a->event_id[0])
                cJSON_AddStringToObject(item, "event_id", a->event_id);
            if (a->expected[0])
                cJSON_AddStringToObject(item, "expected", a->expected);
            if (a->actual[0])
                cJSON_AddStringToObject(item, "actual", a->actual);
            if (a->explanation[0])
                cJSON_AddStringToObject(item, "explanation", a->explanation);
            cJSON_AddItemToArray(arr, item);
        }
        cJSON_AddItemToObjectCS(scan, "deferred_anomalies", arr);
    }

    cJSON_AddItemToObjectCS(root, "global_scan", scan);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json_str) { buf[0] = '\0'; return 0; }

    size_t len = strlen(json_str);
    if (len >= buflen) {
        len = buflen - 1;
        memcpy(buf, json_str, len);
        buf[len] = '\0';
    } else {
        memcpy(buf, json_str, len + 1);
    }
    ogs_free(json_str);
    return len;
}

size_t ocs_dump_reconciliation_scan(struct MHD_Connection *connection,
                                     char *buf, size_t buflen,
                                     size_t page, size_t page_size)
{
    if (!buf || buflen == 0) return 0;

    /* Check for ?test_db= query param (test isolation) */
    const char *test_db = NULL;
    if (connection)
        test_db = MHD_lookup_connection_value(connection,
                                              MHD_GET_ARGUMENT_KIND,
                                              "test_db");
    if (test_db && !*test_db) test_db = NULL;

    /* Heap-allocate: struct is ~9MB due to anomaly arrays */
    ocs_recon_scan_result_t *result = ogs_calloc(1, sizeof(*result));
    if (!result) {
        const char *err = "{\"error\":\"out of memory\"}";
        size_t len = strlen(err);
        if (len >= buflen) len = buflen - 1;
        memcpy(buf, err, len);
        buf[len] = '\0';
        return len;
    }

    int rv = ocs_reconcile_global_scan(result, test_db);

    if (rv != OGS_OK) {
        ogs_free(result);
        const char *err = "{\"error\":\"global scan failed\"}";
        size_t len = strlen(err);
        if (len >= buflen) len = buflen - 1;
        memcpy(buf, err, len);
        buf[len] = '\0';
        return len;
    }

    size_t ret = build_scan_json(result, buf, buflen);
    ogs_free(result);
    return ret;
}
