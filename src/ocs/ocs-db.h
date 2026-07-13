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

#ifndef OCS_DB_H
#define OCS_DB_H

#include "ogs-app.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Subscriber info from ocs_subscribers */
typedef struct ocs_db_subscriber_s {
    char imsi[16];
    char msisdn[32];
    char status[16];
    char plan_id[64];
} ocs_db_subscriber_t;

/* Balance info from ocs_balances */
typedef struct ocs_db_balance_s {
    char imsi[16];
    int64_t data_total;
    int64_t data_used;
    int64_t data_reserved;
    int64_t data_available;
} ocs_db_balance_t;

/* Tariff plan info from ocs_tariff_plans */
typedef struct ocs_db_tariff_plan_s {
    char plan_id[64];
    int64_t quota_per_grant;
    int32_t validity_time;
    int64_t volume_threshold;
} ocs_db_tariff_plan_t;

/* Single APN tariff rule from ocs_tariff_plans.rules[] */
typedef struct ocs_db_tariff_rule_s {
    char apn[100];
    int64_t rating_group;
    int64_t service_identifier;
    char unit[16];
    int64_t quota_per_grant;
    int64_t validity_time;
    int64_t volume_threshold;
    char charging_type[32];
} ocs_db_tariff_rule_t;

int ocs_db_init(void);
void ocs_db_final(void);

int ocs_db_find_subscriber_by_imsi(const char *imsi,
        ocs_db_subscriber_t *sub);
int ocs_db_find_balance_by_imsi(const char *imsi,
        ocs_db_balance_t *bal);
int ocs_db_find_tariff_plan(const char *plan_id,
        ocs_db_tariff_plan_t *plan);

int ocs_db_find_tariff_rule_by_apn(const char *plan_id, const char *apn,
        ocs_db_tariff_rule_t *rule);

int ocs_db_insert_session(const char *session_id, const char *imsi,
        const char *apn, int cc_request_number, uint64_t granted_octets);

int ocs_db_update_session(const char *session_id, int cc_request_number,
        uint64_t used_octets);

int ocs_db_close_session(const char *session_id, uint64_t final_octets);

int ocs_db_insert_usage(const char *session_id, const char *imsi,
        const char *apn, int cc_request_type, int cc_request_number,
        uint64_t input_octets, uint64_t output_octets, uint64_t total_octets,
        const char *charging_type);

/*
 * Check if a usage record already exists for the given idempotency key.
 * Key: session_id + cc_request_type + cc_request_number
 * Returns OGS_OK if exists (duplicate), OGS_ERROR if not found.
 */
int ocs_db_usage_exists(const char *session_id, int cc_request_type,
        int cc_request_number);

/* Cached CCA result from a previous usage record */
typedef struct ocs_db_cached_cca_s {
    int result_code;
    uint64_t granted_octets;
    uint32_t validity_time;
    char charging_type[32];
    int charged;
    int final_unit;
    int final_unit_action;
} ocs_db_cached_cca_t;

/*
 * Load cached CCA result from an existing usage record.
 * Key: session_id + cc_request_type + cc_request_number
 * Returns OGS_OK if found, OGS_ERROR if not found or missing fields.
 */
int ocs_db_find_cached_cca(const char *session_id, int cc_request_type,
        int cc_request_number, ocs_db_cached_cca_t *cached);

/*
 * Insert usage record with CCA result fields for replay.
 * Saves result_code, granted_octets, validity_time alongside usage data.
 */
int ocs_db_insert_usage_with_cca(const char *session_id, const char *imsi,
        const char *apn, int cc_request_type, int cc_request_number,
        uint64_t input_octets, uint64_t output_octets, uint64_t total_octets,
        const char *charging_type,
        int result_code, uint64_t granted_octets, uint32_t validity_time,
        int final_unit, int final_unit_action);

/*
 * Deduct used_octets from balance for the given IMSI.
 * - If used_octets <= data_available: deduct normally.
 * - If used_octets > data_available: cap at data_available.
 * Returns new data_available via *new_available.
 * Returns *exhausted = 1 if balance is now 0.
 */
int ocs_db_debit_balance_by_imsi(const char *imsi, uint64_t used_octets,
        int64_t *new_available, int *exhausted);

#ifdef __cplusplus
}
#endif

#endif /* OCS_DB_H */
