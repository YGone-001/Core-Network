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

#include "ogs-dbi.h"
#include "ocs-context.h"
#include "ocs-db.h"

static struct {
    bool initialized;
    struct {
        void *session;      /* mongoc_collection_t* for ocs_sessions */
        void *usage;        /* mongoc_collection_t* for ocs_usage_records */
        void *subscriber;   /* mongoc_collection_t* for ocs_subscribers */
        void *balance;      /* mongoc_collection_t* for ocs_balances */
        void *tariff_plan;  /* mongoc_collection_t* for ocs_tariff_plans */
    } collection;
} db_state;

static void get_iso8601(char *buf, size_t len)
{
    time_t now;
    struct tm tm;

    time(&now);
    gmtime_r(&now, &tm);
    strftime(buf, len, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

int ocs_db_init(void)
{
    mongoc_client_t *client = NULL;

    if (!ogs_mongoc()->client) {
        ogs_error("MongoDB client not initialized");
        return OGS_ERROR;
    }

    client = (mongoc_client_t *)ogs_mongoc()->client;

    db_state.collection.session =
        mongoc_client_get_collection(client, ogs_mongoc()->name,
                "ocs_sessions");
    if (!db_state.collection.session) {
        ogs_error("Failed to open ocs_sessions collection");
        return OGS_ERROR;
    }

    db_state.collection.usage =
        mongoc_client_get_collection(client, ogs_mongoc()->name,
                "ocs_usage_records");
    if (!db_state.collection.usage) {
        ogs_error("Failed to open ocs_usage_records collection");
        return OGS_ERROR;
    }

    db_state.collection.subscriber =
        mongoc_client_get_collection(client, ogs_mongoc()->name,
                "ocs_subscribers");
    if (!db_state.collection.subscriber) {
        ogs_error("Failed to open ocs_subscribers collection");
        return OGS_ERROR;
    }

    db_state.collection.balance =
        mongoc_client_get_collection(client, ogs_mongoc()->name,
                "ocs_balances");
    if (!db_state.collection.balance) {
        ogs_error("Failed to open ocs_balances collection");
        return OGS_ERROR;
    }

    db_state.collection.tariff_plan =
        mongoc_client_get_collection(client, ogs_mongoc()->name,
                "ocs_tariff_plans");
    if (!db_state.collection.tariff_plan) {
        ogs_error("Failed to open ocs_tariff_plans collection");
        return OGS_ERROR;
    }

    db_state.initialized = true;

    ogs_info("[ocs] MongoDB collections initialized: "
             "ocs_sessions, ocs_usage_records, "
             "ocs_subscribers, ocs_balances, ocs_tariff_plans");

    return OGS_OK;
}

void ocs_db_final(void)
{
    if (db_state.collection.session)
        mongoc_collection_destroy(
                (mongoc_collection_t *)db_state.collection.session);
    if (db_state.collection.usage)
        mongoc_collection_destroy(
                (mongoc_collection_t *)db_state.collection.usage);
    if (db_state.collection.subscriber)
        mongoc_collection_destroy(
                (mongoc_collection_t *)db_state.collection.subscriber);
    if (db_state.collection.balance)
        mongoc_collection_destroy(
                (mongoc_collection_t *)db_state.collection.balance);
    if (db_state.collection.tariff_plan)
        mongoc_collection_destroy(
                (mongoc_collection_t *)db_state.collection.tariff_plan);

    db_state.initialized = false;
}

int ocs_db_find_subscriber_by_imsi(const char *imsi,
        ocs_db_subscriber_t *sub)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bson_iter_t iter;
    int found = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!imsi || !sub) return OGS_ERROR;

    memset(sub, 0, sizeof(ocs_db_subscriber_t));

    query = BCON_NEW("imsi", BCON_UTF8(imsi));
    opts = BCON_NEW("limit", BCON_INT64(1));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.subscriber,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc)) {
        if (bson_iter_init_find(&iter, doc, "imsi") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(sub->imsi, bson_iter_utf8(&iter, NULL),
                    sizeof(sub->imsi));
        if (bson_iter_init_find(&iter, doc, "msisdn") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(sub->msisdn, bson_iter_utf8(&iter, NULL),
                    sizeof(sub->msisdn));
        if (bson_iter_init_find(&iter, doc, "status") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(sub->status, bson_iter_utf8(&iter, NULL),
                    sizeof(sub->status));
        if (bson_iter_init_find(&iter, doc, "plan_id") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(sub->plan_id, bson_iter_utf8(&iter, NULL),
                    sizeof(sub->plan_id));
        found = 1;
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(opts);

    return found ? OGS_OK : OGS_ERROR;
}

int ocs_db_find_balance_by_imsi(const char *imsi,
        ocs_db_balance_t *bal)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bson_iter_t iter;
    int found = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!imsi || !bal) return OGS_ERROR;

    memset(bal, 0, sizeof(ocs_db_balance_t));

    query = BCON_NEW("imsi", BCON_UTF8(imsi));
    opts = BCON_NEW("limit", BCON_INT64(1));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.balance,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc)) {
        if (bson_iter_init_find(&iter, doc, "imsi") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(bal->imsi, bson_iter_utf8(&iter, NULL),
                    sizeof(bal->imsi));
        if (bson_iter_init_find(&iter, doc, "data_total") &&
            BSON_ITER_HOLDS_INT64(&iter))
            bal->data_total = bson_iter_int64(&iter);
        if (bson_iter_init_find(&iter, doc, "data_used") &&
            BSON_ITER_HOLDS_INT64(&iter))
            bal->data_used = bson_iter_int64(&iter);
        if (bson_iter_init_find(&iter, doc, "data_reserved") &&
            BSON_ITER_HOLDS_INT64(&iter))
            bal->data_reserved = bson_iter_int64(&iter);
        if (bson_iter_init_find(&iter, doc, "data_available") &&
            BSON_ITER_HOLDS_INT64(&iter))
            bal->data_available = bson_iter_int64(&iter);
        found = 1;
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(opts);

    return found ? OGS_OK : OGS_ERROR;
}

int ocs_db_find_tariff_plan(const char *plan_id,
        ocs_db_tariff_plan_t *plan)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bson_iter_t iter;
    int found = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!plan_id || !plan) return OGS_ERROR;

    memset(plan, 0, sizeof(ocs_db_tariff_plan_t));

    query = BCON_NEW("plan_id", BCON_UTF8(plan_id));
    opts = BCON_NEW("limit", BCON_INT64(1));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.tariff_plan,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc)) {
        if (bson_iter_init_find(&iter, doc, "plan_id") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(plan->plan_id, bson_iter_utf8(&iter, NULL),
                    sizeof(plan->plan_id));
        if (bson_iter_init_find(&iter, doc, "quota_per_grant") &&
            BSON_ITER_HOLDS_INT64(&iter))
            plan->quota_per_grant = bson_iter_int64(&iter);
        if (bson_iter_init_find(&iter, doc, "validity_time") &&
            BSON_ITER_HOLDS_INT32(&iter))
            plan->validity_time = bson_iter_int32(&iter);
        if (bson_iter_init_find(&iter, doc, "volume_threshold") &&
            BSON_ITER_HOLDS_INT64(&iter))
            plan->volume_threshold = bson_iter_int64(&iter);
        found = 1;
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(opts);

    return found ? OGS_OK : OGS_ERROR;
}

int ocs_db_find_tariff_rule_by_apn(const char *plan_id, const char *apn,
        ocs_db_tariff_rule_t *rule)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bson_iter_t iter, rules_iter, child_iter;
    int found = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!plan_id || !apn || !rule) return OGS_ERROR;

    memset(rule, 0, sizeof(ocs_db_tariff_rule_t));

    query = BCON_NEW("plan_id", BCON_UTF8(plan_id));
    opts = BCON_NEW("limit", BCON_INT64(1));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.tariff_plan,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc)) {
        if (bson_iter_init_find(&iter, doc, "rules") &&
            BSON_ITER_HOLDS_ARRAY(&iter) &&
            bson_iter_recurse(&iter, &rules_iter)) {
            while (bson_iter_next(&rules_iter)) {
                if (BSON_ITER_HOLDS_DOCUMENT(&rules_iter) &&
                    bson_iter_recurse(&rules_iter, &child_iter)) {
                    const char *rule_apn = NULL;
                    while (bson_iter_next(&child_iter)) {
                        const char *key = bson_iter_key(&child_iter);
                        if (!strcmp(key, "apn") &&
                            BSON_ITER_HOLDS_UTF8(&child_iter)) {
                            rule_apn = bson_iter_utf8(&child_iter, NULL);
                        }
                    }
                    if (rule_apn && !strcmp(rule_apn, apn)) {
                        /* Found matching rule, parse all fields */
                        bson_iter_recurse(&rules_iter, &child_iter);
                        while (bson_iter_next(&child_iter)) {
                            const char *key = bson_iter_key(&child_iter);
                            if (!strcmp(key, "apn") &&
                                BSON_ITER_HOLDS_UTF8(&child_iter))
                                ogs_cpystrn(rule->apn,
                                        bson_iter_utf8(&child_iter, NULL),
                                        sizeof(rule->apn));
                            else if (!strcmp(key, "rating_group") &&
                                BSON_ITER_HOLDS_INT64(&child_iter))
                                rule->rating_group =
                                        bson_iter_int64(&child_iter);
                            else if (!strcmp(key, "service_identifier") &&
                                BSON_ITER_HOLDS_INT64(&child_iter))
                                rule->service_identifier =
                                        bson_iter_int64(&child_iter);
                            else if (!strcmp(key, "unit") &&
                                BSON_ITER_HOLDS_UTF8(&child_iter))
                                ogs_cpystrn(rule->unit,
                                        bson_iter_utf8(&child_iter, NULL),
                                        sizeof(rule->unit));
                            else if (!strcmp(key, "quota_per_grant") &&
                                BSON_ITER_HOLDS_INT64(&child_iter))
                                rule->quota_per_grant =
                                        bson_iter_int64(&child_iter);
                            else if (!strcmp(key, "validity_time") &&
                                BSON_ITER_HOLDS_INT32(&child_iter))
                                rule->validity_time =
                                        bson_iter_int32(&child_iter);
                            else if (!strcmp(key, "validity_time") &&
                                BSON_ITER_HOLDS_INT64(&child_iter))
                                rule->validity_time =
                                        bson_iter_int64(&child_iter);
                            else if (!strcmp(key, "volume_threshold") &&
                                BSON_ITER_HOLDS_INT64(&child_iter))
                                rule->volume_threshold =
                                        bson_iter_int64(&child_iter);
                            else if (!strcmp(key, "charging_type") &&
                                BSON_ITER_HOLDS_UTF8(&child_iter))
                                ogs_cpystrn(rule->charging_type,
                                        bson_iter_utf8(&child_iter, NULL),
                                        sizeof(rule->charging_type));
                        }
                        found = 1;
                        break;
                    }
                }
            }
        }
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(opts);

    return found ? OGS_OK : OGS_ERROR;
}

int ocs_db_insert_session(const char *session_id, const char *imsi,
        const char *apn, int cc_request_number, uint64_t granted_octets)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *doc = NULL;
    bson_error_t error;
    char timestamp[32];

    if (!db_state.initialized) return OGS_OK;

    get_iso8601(timestamp, sizeof(timestamp));

    doc = BCON_NEW(
            "session_id", BCON_UTF8(session_id ? session_id : ""),
            "imsi", BCON_UTF8(imsi ? imsi : ""),
            "apn", BCON_UTF8(apn ? apn : ""),
            "state", BCON_UTF8("active"),
            "cc_request_number", BCON_INT32(cc_request_number),
            "granted_total", BCON_INT64((int64_t)granted_octets),
            "used_total", BCON_INT64(0),
            "started_at", BCON_UTF8(timestamp),
            "last_update_at", BCON_UTF8(timestamp));

    ogs_thread_mutex_lock(&ctx->db_lock);
    if (!mongoc_collection_insert(
            (mongoc_collection_t *)db_state.collection.session,
            MONGOC_INSERT_NONE, doc, NULL, &error)) {
        ogs_error("[ocs] MongoDB insert session failed: %s", error.message);
    }
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(doc);
    return OGS_OK;
}

int ocs_db_update_session(const char *session_id, int cc_request_number,
        uint64_t used_octets)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *update = NULL;
    bson_error_t error;
    char timestamp[32];

    if (!db_state.initialized) return OGS_OK;

    get_iso8601(timestamp, sizeof(timestamp));

    query = BCON_NEW("session_id", BCON_UTF8(session_id ? session_id : ""));
    update = BCON_NEW(
            "$set",
            "{",
                "cc_request_number", BCON_INT32(cc_request_number),
                "last_update_at", BCON_UTF8(timestamp),
            "}",
            "$inc",
            "{",
                "used_total", BCON_INT64((int64_t)used_octets),
            "}");

    ogs_thread_mutex_lock(&ctx->db_lock);
    if (!mongoc_collection_update(
            (mongoc_collection_t *)db_state.collection.session,
            MONGOC_UPDATE_NONE, query, update, NULL, &error)) {
        ogs_error("[ocs] MongoDB update session failed: %s", error.message);
    }
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(update);
    return OGS_OK;
}

int ocs_db_close_session(const char *session_id, uint64_t final_octets)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *update = NULL;
    bson_error_t error;
    char timestamp[32];

    if (!db_state.initialized) return OGS_OK;

    get_iso8601(timestamp, sizeof(timestamp));

    query = BCON_NEW("session_id", BCON_UTF8(session_id ? session_id : ""));
    update = BCON_NEW(
            "$set",
            "{",
                "state", BCON_UTF8("closed"),
                "closed_at", BCON_UTF8(timestamp),
                "last_update_at", BCON_UTF8(timestamp),
            "}",
            "$inc",
            "{",
                "used_total", BCON_INT64((int64_t)final_octets),
            "}");

    ogs_thread_mutex_lock(&ctx->db_lock);
    if (!mongoc_collection_update(
            (mongoc_collection_t *)db_state.collection.session,
            MONGOC_UPDATE_NONE, query, update, NULL, &error)) {
        ogs_error("[ocs] MongoDB close session failed: %s", error.message);
    }
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(update);
    return OGS_OK;
}

int ocs_db_insert_usage(const char *session_id, const char *imsi,
        const char *apn, int cc_request_type, int cc_request_number,
        uint64_t input_octets, uint64_t output_octets, uint64_t total_octets,
        const char *charging_type)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *doc = NULL;
    bson_error_t error;
    char timestamp[32];
    const char *type_str;
    int charged;

    if (!db_state.initialized) return OGS_OK;

    get_iso8601(timestamp, sizeof(timestamp));

    type_str = (cc_request_type == 3) ? "TERMINATION" : "UPDATE";
    charged = (charging_type && !strcmp(charging_type, "data_volume")) ? 1 : 0;

    doc = BCON_NEW(
            "session_id", BCON_UTF8(session_id ? session_id : ""),
            "imsi", BCON_UTF8(imsi ? imsi : ""),
            "apn", BCON_UTF8(apn ? apn : ""),
            "cc_request_type", BCON_UTF8(type_str),
            "cc_request_number", BCON_INT32(cc_request_number),
            "input_octets", BCON_INT64((int64_t)input_octets),
            "output_octets", BCON_INT64((int64_t)output_octets),
            "total_octets", BCON_INT64((int64_t)total_octets),
            "charging_type", BCON_UTF8(charging_type ? charging_type : ""),
            "charged", BCON_BOOL(charged),
            "created_at", BCON_UTF8(timestamp));

    ogs_thread_mutex_lock(&ctx->db_lock);
    if (!mongoc_collection_insert(
            (mongoc_collection_t *)db_state.collection.usage,
            MONGOC_INSERT_NONE, doc, NULL, &error)) {
        ogs_error("[ocs] MongoDB insert usage failed: %s", error.message);
    }
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(doc);
    return OGS_OK;
}

int ocs_db_usage_exists(const char *session_id, int cc_request_type,
        int cc_request_number)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    const char *type_str;
    int found = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!session_id) return OGS_ERROR;

    type_str = (cc_request_type == 3) ? "TERMINATION" : "UPDATE";

    query = BCON_NEW(
            "session_id", BCON_UTF8(session_id),
            "cc_request_type", BCON_UTF8(type_str),
            "cc_request_number", BCON_INT32(cc_request_number));
    opts = BCON_NEW("limit", BCON_INT64(1),
            "projection", "{", "_id", BCON_INT32(1), "}");

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.usage,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc))
        found = 1;

    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(opts);

    return found ? OGS_OK : OGS_ERROR;
}

int ocs_db_find_cached_cca(const char *session_id, int cc_request_type,
        int cc_request_number, ocs_db_cached_cca_t *cached)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bson_iter_t iter;
    const char *type_str;
    int found = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!session_id || !cached) return OGS_ERROR;

    memset(cached, 0, sizeof(ocs_db_cached_cca_t));

    type_str = (cc_request_type == 3) ? "TERMINATION" : "UPDATE";

    query = BCON_NEW(
            "session_id", BCON_UTF8(session_id),
            "cc_request_type", BCON_UTF8(type_str),
            "cc_request_number", BCON_INT32(cc_request_number));
    opts = BCON_NEW("limit", BCON_INT64(1));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.usage,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc)) {
        if (bson_iter_init_find(&iter, doc, "result_code") &&
            BSON_ITER_HOLDS_INT32(&iter))
            cached->result_code = bson_iter_int32(&iter);
        if (bson_iter_init_find(&iter, doc, "granted_octets") &&
            BSON_ITER_HOLDS_INT64(&iter))
            cached->granted_octets = (uint64_t)bson_iter_int64(&iter);
        if (bson_iter_init_find(&iter, doc, "validity_time") &&
            BSON_ITER_HOLDS_INT32(&iter))
            cached->validity_time = (uint32_t)bson_iter_int32(&iter);
        if (bson_iter_init_find(&iter, doc, "charging_type") &&
            BSON_ITER_HOLDS_UTF8(&iter))
            ogs_cpystrn(cached->charging_type,
                    bson_iter_utf8(&iter, NULL),
                    sizeof(cached->charging_type));
        if (bson_iter_init_find(&iter, doc, "charged") &&
            BSON_ITER_HOLDS_BOOL(&iter))
            cached->charged = bson_iter_bool(&iter) ? 1 : 0;
        if (bson_iter_init_find(&iter, doc, "final_unit") &&
            BSON_ITER_HOLDS_BOOL(&iter))
            cached->final_unit = bson_iter_bool(&iter) ? 1 : 0;
        if (bson_iter_init_find(&iter, doc, "final_unit_action") &&
            BSON_ITER_HOLDS_INT32(&iter))
            cached->final_unit_action = bson_iter_int32(&iter);

        /* Consider found only if result_code was saved */
        if (cached->result_code > 0)
            found = 1;
    }
    mongoc_cursor_destroy(cursor);
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(opts);

    return found ? OGS_OK : OGS_ERROR;
}

int ocs_db_insert_usage_with_cca(const char *session_id, const char *imsi,
        const char *apn, int cc_request_type, int cc_request_number,
        uint64_t input_octets, uint64_t output_octets, uint64_t total_octets,
        const char *charging_type,
        int result_code, uint64_t granted_octets, uint32_t validity_time,
        int final_unit, int final_unit_action)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *doc = NULL;
    bson_error_t error;
    char timestamp[32];
    const char *type_str;
    int charged;

    if (!db_state.initialized) return OGS_OK;

    get_iso8601(timestamp, sizeof(timestamp));

    type_str = (cc_request_type == 3) ? "TERMINATION" : "UPDATE";
    charged = (charging_type && !strcmp(charging_type, "data_volume")) ? 1 : 0;

    doc = BCON_NEW(
            "session_id", BCON_UTF8(session_id ? session_id : ""),
            "imsi", BCON_UTF8(imsi ? imsi : ""),
            "apn", BCON_UTF8(apn ? apn : ""),
            "cc_request_type", BCON_UTF8(type_str),
            "cc_request_number", BCON_INT32(cc_request_number),
            "input_octets", BCON_INT64((int64_t)input_octets),
            "output_octets", BCON_INT64((int64_t)output_octets),
            "total_octets", BCON_INT64((int64_t)total_octets),
            "charging_type", BCON_UTF8(charging_type ? charging_type : ""),
            "charged", BCON_BOOL(charged),
            "result_code", BCON_INT32(result_code),
            "granted_octets", BCON_INT64((int64_t)granted_octets),
            "validity_time", BCON_INT32((int32_t)validity_time),
            "final_unit", BCON_BOOL(final_unit ? true : false),
            "final_unit_action", BCON_INT32(final_unit_action),
            "created_at", BCON_UTF8(timestamp));

    ogs_thread_mutex_lock(&ctx->db_lock);
    if (!mongoc_collection_insert(
            (mongoc_collection_t *)db_state.collection.usage,
            MONGOC_INSERT_NONE, doc, NULL, &error)) {
        ogs_error("[ocs] MongoDB insert usage with CCA failed: %s",
                error.message);
    }
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(doc);
    return OGS_OK;
}

int ocs_db_debit_balance_by_imsi(const char *imsi, uint64_t used_octets,
        int64_t *new_available, int *exhausted)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *query = NULL;
    bson_t *update = NULL;
    bson_t *opts = NULL;
    mongoc_cursor_t *cursor = NULL;
    const bson_t *doc = NULL;
    bson_iter_t iter;
    bson_error_t error;
    char timestamp[32];

    int64_t current_available = 0;
    int64_t current_used = 0;
    int64_t actual_debit = 0;
    int64_t after_available = 0;
    int64_t after_used = 0;

    if (!db_state.initialized) return OGS_ERROR;
    if (!imsi || !new_available || !exhausted) return OGS_ERROR;

    *new_available = 0;
    *exhausted = 0;

    get_iso8601(timestamp, sizeof(timestamp));

    /* Step 1: Read current balance */
    query = BCON_NEW("imsi", BCON_UTF8(imsi));
    opts = BCON_NEW("limit", BCON_INT64(1));

    ogs_thread_mutex_lock(&ctx->db_lock);
    cursor = mongoc_collection_find_with_opts(
            (mongoc_collection_t *)db_state.collection.balance,
            query, opts, NULL);

    if (mongoc_cursor_next(cursor, &doc)) {
        if (bson_iter_init_find(&iter, doc, "data_available") &&
            BSON_ITER_HOLDS_INT64(&iter))
            current_available = bson_iter_int64(&iter);
        if (bson_iter_init_find(&iter, doc, "data_used") &&
            BSON_ITER_HOLDS_INT64(&iter))
            current_used = bson_iter_int64(&iter);
    }
    mongoc_cursor_destroy(cursor);
    bson_destroy(query);
    bson_destroy(opts);

    /* Step 2: Calculate actual deduction */
    if (current_available <= 0) {
        actual_debit = 0;
    } else if ((int64_t)used_octets <= current_available) {
        actual_debit = (int64_t)used_octets;
    } else {
        actual_debit = current_available;
    }

    after_used = current_used + actual_debit;
    after_available = current_available - actual_debit;
    if (after_available < 0) after_available = 0;

    /* Step 3: Update balance in MongoDB */
    query = BCON_NEW("imsi", BCON_UTF8(imsi));
    update = BCON_NEW(
            "$set",
            "{",
                "data_used", BCON_INT64(after_used),
                "data_available", BCON_INT64(after_available),
                "updated_at", BCON_UTF8(timestamp),
            "}",
            "$inc",
            "{",
                "version", BCON_INT64(1),
            "}");

    if (!mongoc_collection_update(
            (mongoc_collection_t *)db_state.collection.balance,
            MONGOC_UPDATE_NONE, query, update, NULL, &error)) {
        ogs_error("[ocs] MongoDB debit balance failed: %s", error.message);
        ogs_thread_mutex_unlock(&ctx->db_lock);
        bson_destroy(query);
        bson_destroy(update);
        return OGS_ERROR;
    }
    ogs_thread_mutex_unlock(&ctx->db_lock);

    bson_destroy(query);
    bson_destroy(update);

    *new_available = after_available;
    *exhausted = (after_available <= 0) ? 1 : 0;

    ogs_info("[ocs] debit imsi=%s used_octets=%lu "
             "before_available=%ld after_available=%ld exhausted=%d",
            imsi, (unsigned long)used_octets,
            (long)current_available, (long)after_available, *exhausted);

    return OGS_OK;
}
