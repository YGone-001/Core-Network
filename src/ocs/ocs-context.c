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

#include "ocs-context.h"

static ocs_context_t self;

int __ocs_log_domain;

static int context_initialized = 0;

ocs_context_t *ocs_self(void)
{
    return &self;
}

void ocs_context_init(void)
{
    ogs_assert(context_initialized == 0);

    memset(&self, 0, sizeof(ocs_context_t));

    ogs_log_install_domain(&__ocs_log_domain, "ocs", ogs_core()->log.level);

    context_initialized = 1;
}

void ocs_context_final(void)
{
    ogs_assert(context_initialized == 1);

    context_initialized = 0;
}

int ocs_context_parse_config(void)
{
    /* TODO: parse ocs.yaml configuration */
    return OGS_OK;
}
