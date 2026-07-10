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

int ocs_db_init(void);
void ocs_db_final(void);

int ocs_db_insert_session(const char *session_id, const char *imsi,
        const char *apn, int cc_request_number, uint64_t granted_octets);

int ocs_db_update_session(const char *session_id, int cc_request_number,
        uint64_t used_octets);

int ocs_db_close_session(const char *session_id, uint64_t final_octets);

int ocs_db_insert_usage(const char *session_id, const char *imsi,
        const char *apn, int cc_request_type, int cc_request_number,
        uint64_t input_octets, uint64_t output_octets, uint64_t total_octets);

#ifdef __cplusplus
}
#endif

#endif /* OCS_DB_H */
