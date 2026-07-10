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

    db_state.initialized = true;

    ogs_info("[ocs] MongoDB collections initialized: "
             "ocs_sessions, ocs_usage_records");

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

    db_state.initialized = false;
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
        uint64_t input_octets, uint64_t output_octets, uint64_t total_octets)
{
    ocs_context_t *ctx = ocs_self();
    bson_t *doc = NULL;
    bson_error_t error;
    char timestamp[32];
    const char *type_str;

    if (!db_state.initialized) return OGS_OK;

    get_iso8601(timestamp, sizeof(timestamp));

    type_str = (cc_request_type == 3) ? "TERMINATION" : "UPDATE";

    doc = BCON_NEW(
            "session_id", BCON_UTF8(session_id ? session_id : ""),
            "imsi", BCON_UTF8(imsi ? imsi : ""),
            "apn", BCON_UTF8(apn ? apn : ""),
            "cc_request_type", BCON_UTF8(type_str),
            "cc_request_number", BCON_INT32(cc_request_number),
            "input_octets", BCON_INT64((int64_t)input_octets),
            "output_octets", BCON_INT64((int64_t)output_octets),
            "total_octets", BCON_INT64((int64_t)total_octets),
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
