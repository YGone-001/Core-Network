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
 * Reconciliation Anomaly History Tracking
 *
 * Tracks anomaly lifecycle across scans:
 *   NEW → OPEN → PERSISTING → RESOLVED → (reopened) → OPEN
 *
 * Writes ONLY to ocs_reconciliation_anomalies collection.
 * Never modifies business collections.
 */

#ifndef OCS_RECONCILIATION_HISTORY_H
#define OCS_RECONCILIATION_HISTORY_H

#include "reconciliation.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
struct MHD_Connection;

/*
 * Anomaly lifecycle status.
 */
typedef enum ocs_recon_anomaly_status_e {
    OCS_RECON_ANOMALY_OPEN = 0,         /* newly detected or persisting */
    OCS_RECON_ANOMALY_RESOLVED,         /* missing for N consecutive scans */
} ocs_recon_anomaly_status_t;

/*
 * Resolution: how many consecutive complete scans an anomaly must be
 * missing before it transitions to RESOLVED.
 */
#define OCS_RECON_RESOLUTION_MISSING_SCANS 2

/*
 * Anomaly history record (stored in ocs_reconciliation_anomalies).
 */
typedef struct ocs_recon_anomaly_history_s {
    char     anomaly_id[65];            /* stable SHA-256 hex */
    ocs_recon_anomaly_type_t type;
    ocs_recon_severity_t severity_base; /* severity at first detection */

    char     imsi[64];
    char     session_id[256];
    char     reservation_id[256];
    char     extra_key[256];

    ocs_recon_anomaly_status_t status;
    char     first_seen_at[32];         /* ISO-8601 */
    char     last_seen_at[32];          /* ISO-8601 */
    int      observation_count;         /* total times observed */
    int      consecutive_scans;         /* consecutive scans seen */

    int      resolution_missing_scans;  /* consecutive complete scans missing */
    char     resolved_at[32];           /* ISO-8601, empty if OPEN */
    int      reopened_count;            /* times reopened after RESOLVED */

    char     first_scan_id[64];
    char     last_scan_id[64];
} ocs_recon_anomaly_history_t;

/*
 * Process anomalies from a completed scan and update history.
 *
 * scan_id:        ID of the completed scan.
 * scan_success:   true if scan completed fully (not FAILED/INCOMPLETE/ABORTED).
 * subscriber_anomalies: array of per-subscriber anomalies (from ocs_recon_subscriber_result_t).
 * subscriber_anomaly_count: number of per-subscriber anomalies.
 * deferred_anomalies: array of deferred global anomalies.
 * deferred_anomaly_count: number of deferred anomalies.
 * test_db:        if non-NULL, use this DB instead of production.
 *
 * Returns OGS_OK on success, OGS_ERROR on failure.
 * WRITES to ocs_reconciliation_anomalies ONLY.
 */
int ocs_recon_history_update(const char *scan_id, bool scan_success,
        const ocs_recon_anomaly_t *subscriber_anomalies,
        int subscriber_anomaly_count,
        const ocs_recon_deferred_anomaly_t *deferred_anomalies,
        int deferred_anomaly_count,
        const char *test_db);

/*
 * HTTP endpoint handler for /reconciliation/history.
 * Returns anomaly history records.
 *
 * Query params:
 *   ?status=OPEN|RESOLVED  (filter by status, optional)
 *   ?imsi=<imsi>           (filter by IMSI, optional)
 *   ?limit=<n>             (max records, default 100)
 *   ?test_db=<name>        (test isolation)
 */
size_t ocs_dump_reconciliation_history(struct MHD_Connection *connection,
                                        char *buf, size_t buflen,
                                        size_t page, size_t page_size);

#ifdef __cplusplus
}
#endif

#endif /* OCS_RECONCILIATION_HISTORY_H */
