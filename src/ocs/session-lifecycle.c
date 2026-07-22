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
 * Session Lifecycle Manager
 *
 * Scans active Gy sessions and classifies them by inactivity age.
 * For stale sessions, generates a safe cleanup plan that respects
 * balance invariants and reservation consistency.
 *
 * Default mode: dry_run=true, periodic_scan=false.
 * Only performs read-only scanning and logging.
 */

#include "session-lifecycle.h"
#include "ocs-context.h"
#include "ocs-db.h"
#include "metrics.h"

#include "ogs-dbi.h"

#include <mongoc/mongoc.h>
#include <bson/bson.h>

#include "sbi/openapi/external/cJSON.h"

/* Restore OCS log domain */
#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __ocs_log_domain

/* Default thresholds (seconds) */
#define DEFAULT_INACTIVITY_TIMEOUT  3600
#define DEFAULT_VERY_STALE_TIMEOUT  86400
#define DEFAULT_MAX_LIFETIME        86400
#define DEFAULT_FUI_GRACE_TIMEOUT   300
#define DEFAULT_SCAN_INTERVAL       600

/* Max sessions to scan in one pass */
#define MAX_SCAN_SESSIONS 1024

static ocs_lifecycle_config_t lc_config = {
    .enabled = true,
    .dry_run = true,
    .startup_scan = true,
    .periodic_scan = false,
    .allow_manual_cleanup = false,
    .inactivity_timeout = DEFAULT_INACTIVITY_TIMEOUT,
    .very_stale_timeout = DEFAULT_VERY_STALE_TIMEOUT,
    .max_lifetime = DEFAULT_MAX_LIFETIME,
    .fui_grace_timeout = DEFAULT_FUI_GRACE_TIMEOUT,
    .scan_interval = DEFAULT_SCAN_INTERVAL,
};

static ocs_lifecycle_summary_t lc_summary = {
    .enabled = true,
    .dry_run = true,
    .periodic_scan = false,
};

/*
 * Parse ISO-8601 timestamp to time_t.
 * Returns 0 on failure.
 */
static time_t parse_iso8601(const char *ts)
{
    struct tm tm;
    if (!ts || !ts[0]) return 0;
    memset(&tm, 0, sizeof(tm));
    if (strptime(ts, "%Y-%m-%dT%H:%M:%SZ", &tm) == NULL)
        return 0;
    return timegm(&tm);
}

/*
 * Get current time as ISO-8601 string.
 */
static void get_iso8601(char *buf, size_t len)
{
    time_t now;
    struct tm tm;
    time(&now);
    gmtime_r(&now, &tm);
    strftime(buf, len, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

/*
 * Classify a session by its inactivity duration.
 */
static ocs_lifecycle_class_t classify_session(int64_t inactivity_seconds)
{
    if (inactivity_seconds <= 600)
        return OCS_LIFECYCLE_FRESH;
    if (inactivity_seconds <= lc_config.inactivity_timeout)
        return OCS_LIFECYCLE_SUSPECT;
    if (inactivity_seconds <= lc_config.very_stale_timeout)
        return OCS_LIFECYCLE_STALE;
    return OCS_LIFECYCLE_VERY_STALE;
}

static const char *classification_str(ocs_lifecycle_class_t cls)
{
    switch (cls) {
    case OCS_LIFECYCLE_FRESH:       return "FRESH";
    case OCS_LIFECYCLE_SUSPECT:     return "SUSPECT";
    case OCS_LIFECYCLE_STALE:       return "STALE";
    case OCS_LIFECYCLE_VERY_STALE:  return "VERY_STALE";
    default:                        return "UNKNOWN";
    }
}

static const char *decision_str(ocs_cleanup_decision_t d)
{
    switch (d) {
    case OCS_CLEANUP_SAFE:            return "SAFE";
    case OCS_CLEANUP_SESSION_ONLY:    return "SESSION_ONLY";
    case OCS_CLEANUP_BLOCKED:         return "BLOCKED";
    case OCS_CLEANUP_ALREADY_CLOSED:  return "ALREADY_CLOSED";
    default:                          return "UNKNOWN";
    }
}

static const char *blocked_reason_str(ocs_blocked_reason_t r)
{
    switch (r) {
    case OCS_BLOCKED_ACTIVE_RESERVATION_NOT_IN_BALANCE:
        return "ACTIVE_RESERVATION_NOT_IN_BALANCE";
    case OCS_BLOCKED_BALANCE_RESERVED_WITHOUT_ACTIVE_RESERVATION:
        return "BALANCE_RESERVED_WITHOUT_ACTIVE_RESERVATION";
    case OCS_BLOCKED_BALANCE_INVARIANT_MISMATCH:
        return "BALANCE_INVARIANT_MISMATCH";
    case OCS_BLOCKED_DUPLICATE_ACTIVE_RESERVATION:
        return "DUPLICATE_ACTIVE_RESERVATION";
    case OCS_BLOCKED_MISSING_ACTIVITY_TIMESTAMP:
        return "MISSING_ACTIVITY_TIMESTAMP";
    default:
        return "NONE";
    }
}

static const char *close_reason_str(ocs_close_reason_t r)
{
    switch (r) {
    case OCS_CLOSE_INACTIVITY_TIMEOUT:  return "INACTIVITY_TIMEOUT";
    case OCS_CLOSE_MAX_LIFETIME:        return "MAX_LIFETIME";
    default:                            return "UNKNOWN";
    }
}

/*
 * Read int64 field from bson document. Returns 0 if not found.
 */
static int64_t lc_bson_get_int64(const bson_t *doc, const char *field)
{
    bson_iter_t iter;
    if (bson_iter_init_find(&iter, doc, field) &&
        BSON_ITER_HOLDS_INT64(&iter))
        return bson_iter_int64(&iter);
    return 0;
}

/*
 * Count active reservations for a session.
 * Also sums reserved_octets and checks for duplicates.
 * Returns count via *count, sum via *sum_bytes.
 */
static int count_active_reservations_for_session(
        const char *session_id, int *count, int64_t *sum_bytes)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query;
    mongoc_cursor_t *cursor;
    const bson_t *doc;
    int n = 0;
    int64_t sum = 0;

    if (!session_id || !count || !sum_bytes) return OGS_ERROR;

    query = BCON_NEW(
            "session_id", BCON_UTF8(session_id),
            "state", BCON_UTF8("active"));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)ocs_db_get_reservation_coll(),
            query, NULL, NULL);

    while (mongoc_cursor_next(cursor, &doc)) {
        n++;
        sum += lc_bson_get_int64(doc, "reserved_octets");
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);

    *count = n;
    *sum_bytes = sum;
    return OGS_OK;
}

/*
 * Sum all active reservation reserved_octets for an IMSI.
 */
static int64_t sum_active_reservations_for_imsi(const char *imsi)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query;
    mongoc_cursor_t *cursor;
    const bson_t *doc;
    int64_t sum = 0;

    if (!imsi) return 0;

    query = BCON_NEW(
            "imsi", BCON_UTF8(imsi),
            "state", BCON_UTF8("active"));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)ocs_db_get_reservation_coll(),
            query, NULL, NULL);

    while (mongoc_cursor_next(cursor, &doc)) {
        sum += lc_bson_get_int64(doc, "reserved_octets");
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    return sum;
}

/*
 * Build a cleanup plan for a single active session.
 * Does NOT write to the database.
 */
static void build_cleanup_plan(
        const ocs_db_session_t *session,
        ocs_cleanup_plan_t *plan)
{
    time_t now, last_activity, created;
    int64_t inactivity_s, lifetime_s;
    int res_count = 0;
    int64_t res_bytes = 0;
    ocs_db_balance_t bal;

    memset(plan, 0, sizeof(*plan));

    ogs_cpystrn(plan->session_id, session->session_id, sizeof(plan->session_id));
    ogs_cpystrn(plan->imsi, session->imsi, sizeof(plan->imsi));
    ogs_cpystrn(plan->apn, session->apn, sizeof(plan->apn));
    ogs_cpystrn(plan->state, session->state, sizeof(plan->state));
    ogs_cpystrn(plan->created_at, session->started_at, sizeof(plan->created_at));

    /* Determine last activity time: prefer last_update_at, then started_at */
    if (session->last_update_at[0]) {
        ogs_cpystrn(plan->last_activity_at, session->last_update_at,
                sizeof(plan->last_activity_at));
    } else {
        ogs_cpystrn(plan->last_activity_at, session->started_at,
                sizeof(plan->last_activity_at));
    }

    /* Calculate ages */
    time(&now);
    last_activity = parse_iso8601(plan->last_activity_at);
    created = parse_iso8601(plan->created_at);

    if (last_activity == 0 || created == 0) {
        plan->decision = OCS_CLEANUP_BLOCKED;
        plan->blocked_reason = OCS_BLOCKED_MISSING_ACTIVITY_TIMESTAMP;
        plan->classification = OCS_LIFECYCLE_STALE;
        plan->close_reason = OCS_CLOSE_INACTIVITY_TIMEOUT;
        return;
    }

    inactivity_s = (int64_t)difftime(now, last_activity);
    lifetime_s = (int64_t)difftime(now, created);
    plan->age_seconds = inactivity_s;
    plan->lifetime_seconds = lifetime_s;

    /* Classify */
    plan->classification = classify_session(inactivity_s);

    /* Determine close reason */
    if (lifetime_s > lc_config.max_lifetime)
        plan->close_reason = OCS_CLOSE_MAX_LIFETIME;
    else
        plan->close_reason = OCS_CLOSE_INACTIVITY_TIMEOUT;

    /* Already closed? */
    if (strcmp(session->state, "active") != 0) {
        plan->decision = OCS_CLEANUP_ALREADY_CLOSED;
        return;
    }

    /* Only stale/very_stale sessions are candidates */
    if (plan->classification != OCS_LIFECYCLE_STALE &&
        plan->classification != OCS_LIFECYCLE_VERY_STALE) {
        plan->decision = OCS_CLEANUP_SAFE; /* won't be acted on since not a candidate */
        return;
    }

    /* Count active reservations for this session */
    count_active_reservations_for_session(
            session->session_id, &res_count, &res_bytes);
    plan->active_reservation_count = res_count;
    plan->active_reservation_bytes = res_bytes;

    /* Read balance */
    if (ocs_db_find_balance_by_imsi(session->imsi, &bal) != OGS_OK) {
        plan->decision = OCS_CLEANUP_BLOCKED;
        plan->blocked_reason = OCS_BLOCKED_BALANCE_INVARIANT_MISMATCH;
        return;
    }

    plan->balance_data_reserved = bal.data_reserved;
    plan->balance_data_available = bal.data_available;

    /* Check balance invariant: data_total == data_used + data_reserved + data_available */
    {
        int64_t calc = bal.data_used + bal.data_reserved + bal.data_available;
        plan->balance_invariant_ok = (calc == bal.data_total);
    }

    /* Check reservation sum matches balance.data_reserved */
    {
        int64_t imsi_res_sum = sum_active_reservations_for_imsi(session->imsi);
        plan->reservation_sum_matches_balance =
                (imsi_res_sum == bal.data_reserved);
    }

    /* Decision matrix */
    if (!plan->balance_invariant_ok) {
        plan->decision = OCS_CLEANUP_BLOCKED;
        plan->blocked_reason = OCS_BLOCKED_BALANCE_INVARIANT_MISMATCH;
        return;
    }

    if (res_count > 1) {
        plan->decision = OCS_CLEANUP_BLOCKED;
        plan->blocked_reason = OCS_BLOCKED_DUPLICATE_ACTIVE_RESERVATION;
        return;
    }

    if (res_count == 1 && !plan->reservation_sum_matches_balance) {
        plan->decision = OCS_CLEANUP_BLOCKED;
        plan->blocked_reason = OCS_BLOCKED_ACTIVE_RESERVATION_NOT_IN_BALANCE;
        return;
    }

    if (res_count == 0 && bal.data_reserved > 0) {
        /* Balance shows reserved but no active reservation for any session
         * could mean another session's reservation is orphaned.
         * We can't safely release what we can't attribute. */
        plan->decision = OCS_CLEANUP_BLOCKED;
        plan->blocked_reason = OCS_BLOCKED_BALANCE_RESERVED_WITHOUT_ACTIVE_RESERVATION;
        return;
    }

    if (res_count == 0) {
        plan->decision = OCS_CLEANUP_SESSION_ONLY;
        plan->planned_released_bytes = 0;
        return;
    }

    /* res_count == 1, invariant ok, reservation matches balance */
    plan->decision = OCS_CLEANUP_SAFE;
    plan->planned_released_bytes = res_bytes;
}

/*
 * Execute a cleanup plan (close session + release reservation).
 * If dry_run is true, only logs the plan without writing.
 * Returns true on success.
 */
static bool execute_cleanup_plan(const ocs_cleanup_plan_t *plan, bool dry_run)
{
    if (!plan) return false;

    if (plan->decision == OCS_CLEANUP_ALREADY_CLOSED)
        return true;

    if (plan->decision == OCS_CLEANUP_BLOCKED) {
        ogs_warn("[ocs] lifecycle BLOCKED: session=%s imsi=%s reason=%s",
                plan->session_id, plan->imsi,
                blocked_reason_str(plan->blocked_reason));
        return true;
    }

    if (dry_run) {
        ogs_info("[ocs] lifecycle DRY-RUN: session=%s imsi=%s "
                 "decision=%s released_bytes=%ld reason=%s",
                plan->session_id, plan->imsi,
                decision_str(plan->decision),
                (long)plan->planned_released_bytes,
                close_reason_str(plan->close_reason));
        return true;
    }

    /* Actual execution (future use) */
    if (plan->decision == OCS_CLEANUP_SAFE) {
        /* Release the active reservation (returns unused to balance) */
        ocs_db_release_active_reservation(
                plan->imsi, plan->session_id, plan->apn);
        /* Close remaining reservations (should be none, but safety) */
        ocs_db_close_reservations_by_session(plan->session_id);
    }

    /* Close the session (both SAFE and SESSION_ONLY) */
    ocs_db_close_session(plan->session_id, 0);

    ogs_info("[ocs] lifecycle CLOSED: session=%s imsi=%s "
             "decision=%s released_bytes=%ld reason=%s",
            plan->session_id, plan->imsi,
            decision_str(plan->decision),
            (long)plan->planned_released_bytes,
            close_reason_str(plan->close_reason));

    return true;
}

/*
 * Main scan function: iterate all active Gy sessions, build plans,
 * log results, and optionally execute.
 */
bool ocs_session_lifecycle_scan(bool dry_run)
{
    ocs_db_session_t sessions[MAX_SCAN_SESSIONS];
    size_t total_count = 0;
    size_t i;
    int safe_count = 0, session_only_count = 0;
    int blocked_count = 0, already_closed_count = 0;
    int fresh_count = 0, suspect_count = 0;
    int stale_count = 0, very_stale_count = 0;
    int64_t planned_release = 0;

    get_iso8601(lc_summary.last_scan_at, sizeof(lc_summary.last_scan_at));

    ogs_info("[ocs] lifecycle scan started: dry_run=%s",
            dry_run ? "true" : "false");

    /* List all active sessions (Gy: no interface_type or "gy") */
    if (ocs_db_list_sessions(NULL, "active", NULL, NULL,
            sessions, MAX_SCAN_SESSIONS, &total_count) != OGS_OK) {
        ogs_error("[ocs] lifecycle scan: failed to list active sessions");
        return false;
    }

    ogs_info("[ocs] lifecycle scan: found %zu active sessions", total_count);

    for (i = 0; i < total_count; i++) {
        ocs_cleanup_plan_t plan;
        build_cleanup_plan(&sessions[i], &plan);

        switch (plan.classification) {
        case OCS_LIFECYCLE_FRESH:       fresh_count++; break;
        case OCS_LIFECYCLE_SUSPECT:     suspect_count++; break;
        case OCS_LIFECYCLE_STALE:       stale_count++; break;
        case OCS_LIFECYCLE_VERY_STALE:  very_stale_count++; break;
        }

        /* Log each candidate */
        ogs_info("[ocs] lifecycle candidate: session=%s imsi=%s apn=%s "
                 "class=%s age=%lds lifetime=%lds",
                plan.session_id, plan.imsi, plan.apn,
                classification_str(plan.classification),
                (long)plan.age_seconds, (long)plan.lifetime_seconds);

        /* Log the plan decision */
        if (plan.decision == OCS_CLEANUP_BLOCKED) {
            ogs_warn("[ocs] lifecycle plan: session=%s decision=BLOCKED "
                     "reason=%s",
                    plan.session_id, blocked_reason_str(plan.blocked_reason));
            blocked_count++;
            ocs_metrics_inst_global_inc(
                    OCS_METR_GLOB_CTR_LIFECYCLE_BLOCKED);
        } else if (plan.decision == OCS_CLEANUP_ALREADY_CLOSED) {
            already_closed_count++;
        } else if (plan.classification == OCS_LIFECYCLE_STALE ||
                   plan.classification == OCS_LIFECYCLE_VERY_STALE) {
            ogs_info("[ocs] lifecycle plan: session=%s decision=%s "
                     "released_bytes=%ld reservation_count=%d",
                    plan.session_id, decision_str(plan.decision),
                    (long)plan.planned_released_bytes,
                    plan.active_reservation_count);

            if (plan.decision == OCS_CLEANUP_SAFE) {
                safe_count++;
                planned_release += plan.planned_released_bytes;
                ocs_metrics_inst_global_inc(
                        OCS_METR_GLOB_CTR_LIFECYCLE_SAFE);
            } else if (plan.decision == OCS_CLEANUP_SESSION_ONLY) {
                session_only_count++;
                ocs_metrics_inst_global_inc(
                        OCS_METR_GLOB_CTR_LIFECYCLE_SESSION_ONLY);
            }

            /* Execute the plan (dry_run or real) */
            execute_cleanup_plan(&plan, dry_run);
        }
    }

    /* Update summary */
    lc_summary.scanned = (int)total_count;
    lc_summary.fresh = fresh_count;
    lc_summary.suspect = suspect_count;
    lc_summary.stale = stale_count;
    lc_summary.very_stale = very_stale_count;
    lc_summary.safe = safe_count;
    lc_summary.session_only = session_only_count;
    lc_summary.blocked = blocked_count;
    lc_summary.already_closed = already_closed_count;
    lc_summary.planned_release_bytes = planned_release;
    lc_summary.dry_run = dry_run;

    /* Update gauges */
    ocs_metrics_inst_global_set(OCS_METR_GLOB_GAUGE_LIFECYCLE_CANDIDATES,
            stale_count + very_stale_count);

    ogs_info("[ocs] lifecycle scan complete: scanned=%d "
             "fresh=%d suspect=%d stale=%d very_stale=%d "
             "safe=%d session_only=%d blocked=%d already_closed=%d "
             "planned_release_bytes=%ld",
            (int)total_count,
            fresh_count, suspect_count, stale_count, very_stale_count,
            safe_count, session_only_count, blocked_count, already_closed_count,
            (long)planned_release);

    return true;
}

const ocs_lifecycle_summary_t *ocs_session_lifecycle_get_summary(void)
{
    return &lc_summary;
}

const ocs_lifecycle_config_t *ocs_session_lifecycle_get_config(void)
{
    return &lc_config;
}

void ocs_session_lifecycle_init(void)
{
    /* Config is parsed separately in ocs_context_parse_config */
    memset(&lc_summary, 0, sizeof(lc_summary));
    lc_summary.enabled = lc_config.enabled;
    lc_summary.dry_run = lc_config.dry_run;
    lc_summary.periodic_scan = lc_config.periodic_scan;

    /* Write config marker to MongoDB so CLI tools can read it */
    ocs_db_write_lifecycle_config(lc_config.enabled,
            lc_config.dry_run, lc_config.periodic_scan,
            lc_config.allow_manual_cleanup);
}

void ocs_session_lifecycle_startup_scan(void)
{
    if (!lc_config.enabled) {
        ogs_info("[ocs] lifecycle: disabled, skipping startup scan");
        return;
    }

    if (!lc_config.startup_scan) {
        ogs_info("[ocs] lifecycle: startup_scan=false, skipping");
        return;
    }

    /* Force dry_run on startup regardless of config */
    ocs_session_lifecycle_scan(true);
}

/*
 * Parse session_lifecycle config block from YAML.
 * Called from ocs_context_parse_config.
 */
void ocs_session_lifecycle_parse_config(void *iter)
{
    ogs_yaml_iter_t *lc_iter = (ogs_yaml_iter_t *)iter;

    while (ogs_yaml_iter_next(lc_iter)) {
        const char *key = ogs_yaml_iter_key(lc_iter);
        ogs_assert(key);
        const char *value = ogs_yaml_iter_value(lc_iter);

        if (!strcmp(key, "enabled")) {
            lc_config.enabled = ogs_yaml_iter_bool(lc_iter);
        } else if (!strcmp(key, "dry_run")) {
            lc_config.dry_run = ogs_yaml_iter_bool(lc_iter);
        } else if (!strcmp(key, "startup_scan")) {
            lc_config.startup_scan = ogs_yaml_iter_bool(lc_iter);
        } else if (!strcmp(key, "periodic_scan")) {
            lc_config.periodic_scan = ogs_yaml_iter_bool(lc_iter);
        } else if (!strcmp(key, "allow_manual_cleanup")) {
            lc_config.allow_manual_cleanup = ogs_yaml_iter_bool(lc_iter);
        } else if (!strcmp(key, "inactivity_timeout")) {
            if (value) lc_config.inactivity_timeout = atoi(value);
        } else if (!strcmp(key, "very_stale_timeout")) {
            if (value) lc_config.very_stale_timeout = atoi(value);
        } else if (!strcmp(key, "max_lifetime")) {
            if (value) lc_config.max_lifetime = atoi(value);
        } else if (!strcmp(key, "fui_grace_timeout")) {
            if (value) lc_config.fui_grace_timeout = atoi(value);
        } else if (!strcmp(key, "scan_interval")) {
            if (value) lc_config.scan_interval = atoi(value);
        } else {
            ogs_warn("unknown session_lifecycle key `%s`", key);
        }
    }

    /* Safety: force dry_run=true and periodic_scan=false for Phase 33.1 */
    if (!lc_config.dry_run) {
        ogs_warn("[ocs] lifecycle: dry_run forced to true (Phase 33.1 safety)");
        lc_config.dry_run = true;
    }
    if (lc_config.periodic_scan) {
        ogs_warn("[ocs] lifecycle: periodic_scan forced to false "
                 "(Phase 33.1 safety)");
        lc_config.periodic_scan = false;
    }

    lc_summary.enabled = lc_config.enabled;
    lc_summary.dry_run = lc_config.dry_run;
    lc_summary.periodic_scan = lc_config.periodic_scan;
}

/*
 * JSON endpoint: /session-lifecycle-info
 */
size_t ocs_dump_session_lifecycle_info(struct MHD_Connection *connection,
        char *buf, size_t buflen, size_t page, size_t page_size)
{
    cJSON *root = NULL;
    char *json = NULL;
    size_t len = 0;
    const ocs_lifecycle_summary_t *s = &lc_summary;

    (void)connection;
    (void)page;
    (void)page_size;

    root = cJSON_CreateObject();
    if (!root) goto end;

    cJSON_AddBoolToObject(root, "enabled", s->enabled);
    cJSON_AddBoolToObject(root, "dry_run", s->dry_run);
    cJSON_AddBoolToObject(root, "periodic_scan", s->periodic_scan);
    cJSON_AddBoolToObject(root, "allow_manual_cleanup",
            lc_config.allow_manual_cleanup);

    if (s->last_scan_at[0])
        cJSON_AddStringToObject(root, "last_scan_at", s->last_scan_at);
    else
        cJSON_AddNullToObject(root, "last_scan_at");

    cJSON_AddNumberToObject(root, "scanned", s->scanned);
    cJSON_AddNumberToObject(root, "fresh", s->fresh);
    cJSON_AddNumberToObject(root, "suspect", s->suspect);
    cJSON_AddNumberToObject(root, "stale", s->stale);
    cJSON_AddNumberToObject(root, "very_stale", s->very_stale);
    cJSON_AddNumberToObject(root, "safe", s->safe);
    cJSON_AddNumberToObject(root, "session_only", s->session_only);
    cJSON_AddNumberToObject(root, "blocked", s->blocked);
    cJSON_AddNumberToObject(root, "already_closed", s->already_closed);
    cJSON_AddNumberToObject(root, "planned_release_bytes",
            (double)s->planned_release_bytes);

    /* Config details */
    {
        cJSON *conf = cJSON_CreateObject();
        if (conf) {
            cJSON_AddNumberToObject(conf, "inactivity_timeout",
                    lc_config.inactivity_timeout);
            cJSON_AddNumberToObject(conf, "very_stale_timeout",
                    lc_config.very_stale_timeout);
            cJSON_AddNumberToObject(conf, "max_lifetime",
                    lc_config.max_lifetime);
            cJSON_AddNumberToObject(conf, "fui_grace_timeout",
                    lc_config.fui_grace_timeout);
            cJSON_AddNumberToObject(conf, "scan_interval",
                    lc_config.scan_interval);
            cJSON_AddItemToObject(root, "config", conf);
        }
    }

    json = cJSON_PrintUnformatted(root);
    if (!json) goto end;

    len = strlen(json);
    if (len >= buflen) len = buflen - 1;
    memcpy(buf, json, len);
    buf[len] = '\0';

end:
    if (json) cJSON_free(json);
    if (root) cJSON_Delete(root);
    return len;
}
