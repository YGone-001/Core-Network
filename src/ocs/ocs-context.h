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

#ifndef OCS_CONTEXT_H
#define OCS_CONTEXT_H

#include "ogs-diameter-gy.h"
#include "ogs-app.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int __ocs_log_domain;

#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __ocs_log_domain

typedef struct fd_config_s fd_config_t;

typedef struct ocs_context_s {
    const char          *diam_conf_path;  /* OCS Diameter conf path */
    ogs_diam_config_t   *diam_config;     /* OCS Diameter config */
    ogs_thread_mutex_t   db_lock;         /* MongoDB operation lock */
} ocs_context_t;

void ocs_context_init(void);
void ocs_context_final(void);
ocs_context_t *ocs_self(void);

int ocs_context_parse_config(void);

#ifdef __cplusplus
}
#endif

#endif /* OCS_CONTEXT_H */
