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

#ifndef OCS_SESSION_LIFECYCLE_H
#define OCS_SESSION_LIFECYCLE_H

#include "ogs-core.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Session age classification based on inactivity duration.
 *   FRESH:       inactivity <= 600s
 *   SUSPECT:     600s < inactivity <= inactivity_timeout
 *   STALE:       inactivity_timeout < inactivity <= very_stale_timeout
 *   VERY_STALE:  inactivity > very_stale_timeout
 */
typedef enum ocs_lifecycle_class_e {
    OCS_LIFECYCLE_FRESH = 0,
    OCS_LIFECYCLE_SUSPECT,
    OCS_LIFECYCLE_STALE,
    OCS_LIFECYCLE_VERY_STALE,
} ocs_lifecycle_class_t;

/*
 * Cleanup decision for a candidate session.
 */
typedef enum ocs_cleanup_decision_e {
    OCS_CLEANUP_SAFE = 0,          /* Reservation + session can be safely closed */
    OCS_CLEANUP_SESSION_ONLY,      /* No active reservation, close session only */
    OCS_CLEANUP_BLOCKED,           /* Account anomaly prevents auto-close */
    OCS_CLEANUP_ALREADY_CLOSED,    /* Session already closed */
} ocs_cleanup_decision_t;

/*
 * Reason for BLOCKED decision.
 */
typedef enum ocs_blocked_reason_e {
    OCS_BLOCKED_NONE = 0,
    OCS_BLOCKED_ACTIVE_RESERVATION_NOT_IN_BALANCE,
    OCS_BLOCKED_BALANCE_RESERVED_WITHOUT_ACTIVE_RESERVATION,
    OCS_BLOCKED_BALANCE_INVARIANT_MISMATCH,
    OCS_BLOCKED_DUPLICATE_ACTIVE_RESERVATION,
    OCS_BLOCKED_MISSING_ACTIVITY_TIMESTAMP,
} ocs_blocked_reason_t;

/*
 * Close reason for lifecycle events.
 */
typedef enum ocs_close_reason_e {
    OCS_CLOSE_INACTIVITY_TIMEOUT = 0,
    OCS_CLOSE_MAX_LIFETIME,
} ocs_close_reason_t;

/*
 * Cleanup plan for a single session.
 */
typedef struct ocs_cleanup_plan_s {
    char session_id[256];
    char imsi[16];
    char apn[100];
    char state[16];
    char created_at[32];
    char last_activity_at[32];

    int64_t age_seconds;            /* now - last_activity_at */
    int64_t lifetime_seconds;       /* now - created_at */

    ocs_lifecycle_class_t classification;
    ocs_close_reason_t close_reason;
    ocs_cleanup_decision_t decision;
    ocs_blocked_reason_t blocked_reason;

    int active_reservation_count;
    int64_t active_reservation_bytes;

    int64_t balance_data_reserved;
    int64_t balance_data_available;
    bool balance_invariant_ok;
    bool reservation_sum_matches_balance;

    int64_t planned_released_bytes;
} ocs_cleanup_plan_t;

/*
 * Scan summary from the last lifecycle scan.
 */
typedef struct ocs_lifecycle_summary_s {
    bool enabled;
    bool dry_run;
    bool periodic_scan;
    char last_scan_at[32];

    int scanned;
    int fresh;
    int suspect;
    int stale;
    int very_stale;
    int safe;
    int session_only;
    int blocked;
    int already_closed;
    int64_t planned_release_bytes;
} ocs_lifecycle_summary_t;

/*
 * Lifecycle configuration.
 */
typedef struct ocs_lifecycle_config_s {
    bool enabled;
    bool dry_run;
    bool startup_scan;
    bool periodic_scan;
    bool allow_manual_cleanup;  /* default false; enables single-session cleanup CLI */
    int inactivity_timeout;     /* seconds, default 3600 */
    int very_stale_timeout;     /* seconds, default 86400 */
    int max_lifetime;           /* seconds, default 86400 */
    int fui_grace_timeout;      /* seconds, default 300 */
    int scan_interval;          /* seconds, default 600 */
} ocs_lifecycle_config_t;

/*
 * Run a full lifecycle scan of all active Gy sessions.
 * If dry_run is true, no database writes are performed.
 * Returns true if scan completed successfully.
 */
bool ocs_session_lifecycle_scan(bool dry_run);

/*
 * Get the summary from the last scan.
 */
const ocs_lifecycle_summary_t *ocs_session_lifecycle_get_summary(void);

/*
 * Get the lifecycle configuration.
 */
const ocs_lifecycle_config_t *ocs_session_lifecycle_get_config(void);

/*
 * Initialize lifecycle module (parse config, etc).
 * Called during OCS startup.
 */
void ocs_session_lifecycle_init(void);

/*
 * Run startup scan if configured.
 * Called after MongoDB is initialized.
 */
void ocs_session_lifecycle_startup_scan(void);

/*
 * Dump lifecycle info as JSON for HTTP endpoint.
 */
struct MHD_Connection;
size_t ocs_dump_session_lifecycle_info(struct MHD_Connection *connection,
        char *buf, size_t buflen, size_t page, size_t page_size);

/*
 * Parse session_lifecycle config block from YAML.
 * Called from ocs_context_parse_config.
 */
void ocs_session_lifecycle_parse_config(void *yaml_iter);

#ifdef __cplusplus
}
#endif

#endif /* OCS_SESSION_LIFECYCLE_H */
