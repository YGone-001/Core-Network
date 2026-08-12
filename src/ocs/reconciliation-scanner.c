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
#include "metrics.h"

#include "sbi/openapi/external/cJSON.h"

#include <mongoc/mongoc.h>
#include <microhttpd.h>

/* Restore OCS log domain after ogs-metrics.h redefined it */
#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __ocs_log_domain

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
    time_t now;
    struct tm tm;
    time(&now);
    gmtime_r(&now, &tm);
    snprintf(buf, len, "scan-%04d%02d%02d%02d%02d%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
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
        ogs_info("[scanner] %s No subscribers found", result->scan_id);
        clock_gettime(CLOCK_MONOTONIC, &ts_end);
        result->duration_ms = (ts_end.tv_sec - ts_start.tv_sec) * 1000 +
                              (ts_end.tv_nsec - ts_start.tv_nsec) / 1000000;
        scanner_iso_now(result->completed_at, sizeof(result->completed_at));
        return OGS_OK;
    }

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
        }
    }

    /* Step 4: Finalize */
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

    ocs_recon_scan_result_t result;
    int rv = ocs_reconcile_global_scan(&result, test_db);

    if (rv != OGS_OK) {
        const char *err = "{\"error\":\"global scan failed\"}";
        size_t len = strlen(err);
        if (len >= buflen) len = buflen - 1;
        memcpy(buf, err, len);
        buf[len] = '\0';
        return len;
    }

    return build_scan_json(&result, buf, buflen);
}
