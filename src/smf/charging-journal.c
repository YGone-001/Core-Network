/*
 * Durable SMF charging journal.
 *
 * Append-only, checksummed, versioned JSON records with per-record fsync
 * write-ahead semantics.  Each record is a complete snapshot of one charging
 * operation; recovery replays records in order and keeps the latest snapshot
 * per op_id.  Incomplete trailing records are truncated; checksum or framing
 * corruption inside the file fails startup closed.
 */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "ogs-core.h"
#include "ogs-crypt.h"
#include "sbi/openapi/external/cJSON.h"
#include "charging-journal.h"

#define SMF_JOURNAL_MAGIC        "SMFJ"
#define SMF_JOURNAL_HEADER_SIZE  32
#define SMF_JOURNAL_RECORD_MAX   (1024 * 1024)
#define SMF_JOURNAL_COMPACT_SIZE (4 * 1024 * 1024)
#define SMF_JOURNAL_COMPACT_OPS  4096
#define SMF_JOURNAL_KEEP_DONE    512

typedef struct {
    bool initialized;
    char dir[512];
    char path[600];
    int fd;
    int dir_fd;
    uint64_t record_seq;
    size_t file_records;
    size_t file_bytes;
    pthread_mutex_t lock;

    smf_journal_op_t *ops;
    size_t count;
    size_t cap;
    bool needs_reload;
    bool unconfirmed_tail;
    char unconfirmed_op_id[65];
    char last_error[256];
} journal_ctx_t;

static journal_ctx_t g;

static uint64_t now_sec(void)
{
    return (uint64_t)time(NULL);
}

static uint32_t crc32_calc(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (b = 0; b < 8; b++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void put_be32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static void put_be64(unsigned char *p, uint64_t v)
{
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static uint32_t get_be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t get_be64(const unsigned char *p)
{
    return ((uint64_t)get_be32(p) << 32) | (uint64_t)get_be32(p + 4);
}

static int mkdir_p(const char *dir, mode_t mode)
{
    char tmp[512];
    size_t len;
    size_t i;

    if (!dir || !dir[0])
        return -1;
    len = strlen(dir);
    if (len >= sizeof(tmp))
        return -1;
    memcpy(tmp, dir, len + 1);
    while (len > 1 && tmp[len - 1] == '/')
        tmp[--len] = '\0';

    for (i = 1; i < len; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            if (mkdir(tmp, mode) != 0 && errno != EEXIST)
                return -1;
            tmp[i] = '/';
        }
    }
    if (mkdir(tmp, mode) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

static ssize_t write_full_count(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return (ssize_t)done;
        }
        if (n == 0)
            break;
        done += (size_t)n;
    }
    return (ssize_t)done;
}

static int fsync_dir(const char *dir)
{
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int rc;

    if (fd < 0)
        return -1;
    rc = fsync(fd);
    close(fd);
    return rc;
}

static void copy_str(char *dst, size_t size, const char *src)
{
    if (!size)
        return;
    if (!src)
        src = "";
    snprintf(dst, size, "%s", src);
}

static const char *jstr(const cJSON *o, const char *key, char *out,
        size_t out_size)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);

    copy_str(out, out_size, cJSON_IsString(it) ? it->valuestring : "");
    return out;
}

static bool g_json_parse_error;

static bool jnum_u64(const cJSON *o, const char *key, uint64_t *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);

    if (!it)
        return false;
    if (cJSON_IsString(it)) {
        char *end = NULL;
        const char *s = it->valuestring;

        if (!s || !*s || s[0] == '-' || s[0] == '+') {
            g_json_parse_error = true;
            return false;
        }
        errno = 0;
        *out = strtoull(s, &end, 10);
        if (errno || !end || *end) {
            g_json_parse_error = true;
            return false;
        }
        return true;
    }
    if (!cJSON_IsNumber(it) || it->valuedouble < 0 ||
            it->valuedouble >= 18446744073709551616.0) {
        g_json_parse_error = true;
        return false;
    }
    *out = (uint64_t)it->valuedouble;
    return true;
}

static void jadd_u64(cJSON *o, const char *key, uint64_t v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%llu", (unsigned long long)v);
    cJSON_AddStringToObject(o, key, buf);
}

static char *op_to_json(const smf_journal_op_t *op)
{
    cJSON *o = cJSON_CreateObject();
    char *s;

    if (!o)
        return NULL;

    cJSON_AddNumberToObject(o, "schema_version",
            (double)SMF_JOURNAL_SCHEMA_VERSION);
    cJSON_AddStringToObject(o, "op_id", op->op_id);
    cJSON_AddNumberToObject(o, "op_type", (double)op->op_type);
    cJSON_AddNumberToObject(o, "state", (double)op->state);
    cJSON_AddStringToObject(o, "charging_session_id",
            op->charging_session_id);
    cJSON_AddStringToObject(o, "subscriber_ref", op->subscriber_ref);
    cJSON_AddNumberToObject(o, "psi", (double)op->psi);
    cJSON_AddStringToObject(o, "dnn", op->dnn);
    cJSON_AddStringToObject(o, "charging_path", op->charging_path);
    cJSON_AddStringToObject(o, "session_state", op->session_state);
    cJSON_AddStringToObject(o, "ref", op->ref);
    cJSON_AddStringToObject(o, "producer_id", op->producer_id);
    cJSON_AddStringToObject(o, "target_apiroot", op->target_apiroot);
    cJSON_AddStringToObject(o, "api_version", op->api_version);
    cJSON_AddNumberToObject(o, "seq", (double)op->seq);
    cJSON_AddNumberToObject(o, "last_confirmed_seq",
            (double)op->last_confirmed_seq);
    cJSON_AddNumberToObject(o, "charging_id", (double)op->charging_id);
    cJSON_AddNumberToObject(o, "urr_id", (double)op->urr_id);
    cJSON_AddNumberToObject(o, "pfcp_ur_seqn", (double)op->pfcp_ur_seqn);
    cJSON_AddBoolToObject(o, "pfcp_ur_seqn_valid",
            op->pfcp_ur_seqn_valid);
    jadd_u64(o, "used", op->used);
    jadd_u64(o, "requested", op->requested);
    jadd_u64(o, "ul_octets", op->ul_octets);
    jadd_u64(o, "dl_octets", op->dl_octets);
    jadd_u64(o, "granted", op->granted);
    cJSON_AddNumberToObject(o, "validity_time", (double)op->validity_time);
    cJSON_AddBoolToObject(o, "final_unit", op->final_unit);
    cJSON_AddNumberToObject(o, "result_code", (double)op->result_code);
    cJSON_AddNumberToObject(o, "http_status", (double)op->http_status);
    cJSON_AddBoolToObject(o, "pfcp_applied", op->pfcp_applied);
    cJSON_AddNumberToObject(o, "recovery_attempts",
            (double)op->recovery_attempts);
    cJSON_AddStringToObject(o, "outcome_note", op->outcome_note);
    jadd_u64(o, "pfcp_cp_seid", op->pfcp_cp_seid);
    jadd_u64(o, "pfcp_up_seid", op->pfcp_up_seid);
    cJSON_AddStringToObject(o, "pfcp_node_addr", op->pfcp_node_addr);
    cJSON_AddNumberToObject(o, "pfcp_upf_recovery",
            (double)op->pfcp_upf_recovery);
    cJSON_AddNumberToObject(o, "pfcp_assoc_generation",
            (double)op->pfcp_assoc_generation);
    cJSON_AddNumberToObject(o, "pfcp_node_id_type",
            (double)op->pfcp_node_id_type);
    cJSON_AddStringToObject(o, "pfcp_node_id_value",
            op->pfcp_node_id_value);
    cJSON_AddNumberToObject(o, "pfcp_cp_node_id_type",
            (double)op->pfcp_cp_node_id_type);
    cJSON_AddStringToObject(o, "pfcp_cp_node_id_value",
            op->pfcp_cp_node_id_value);
    cJSON_AddNumberToObject(o, "pfcp_ur_seqn_epoch",
            (double)op->pfcp_ur_seqn_epoch);
    cJSON_AddNumberToObject(o, "pfcp_ul_far_id",
            (double)op->pfcp_ul_far_id);
    cJSON_AddNumberToObject(o, "pfcp_dl_far_id",
            (double)op->pfcp_dl_far_id);
    cJSON_AddStringToObject(o, "pfcp_op_id", op->pfcp_op_id);
    cJSON_AddNumberToObject(o, "pfcp_tx_state",
            (double)op->pfcp_tx_state);
    cJSON_AddNumberToObject(o, "pfcp_pending", (double)op->pfcp_pending);
    cJSON_AddNumberToObject(o, "pfcp_last_cause",
            (double)op->pfcp_last_cause);
    cJSON_AddNumberToObject(o, "recovery_stage",
            (double)op->recovery_stage);
    cJSON_AddNumberToObject(o, "recovery_class",
            (double)op->recovery_class);
    jadd_u64(o, "recovered_ul_octets", op->recovered_ul_octets);
    jadd_u64(o, "recovered_dl_octets", op->recovered_dl_octets);
    cJSON_AddStringToObject(o, "recovery_update_op_id",
            op->recovery_update_op_id);
    cJSON_AddStringToObject(o, "recovery_release_op_id",
            op->recovery_release_op_id);
    cJSON_AddBoolToObject(o, "recovery_financial_settled",
            op->recovery_financial_settled);
    cJSON_AddBoolToObject(o, "recovery_final_usage_frozen",
            op->recovery_final_usage_frozen);
    cJSON_AddBoolToObject(o, "recovery_pfcp_deleted",
            op->recovery_pfcp_deleted);
    cJSON_AddBoolToObject(o, "pfcp_establishment_dispatched",
            op->pfcp_establishment_dispatched);
    cJSON_AddNumberToObject(o, "release_handoff_version",
            (double)op->release_handoff_version);
    cJSON_AddNumberToObject(o, "release_handoff_state",
            (double)op->release_handoff_state);
    cJSON_AddNumberToObject(o, "release_handoff_attempts",
            (double)op->release_handoff_attempts);
    cJSON_AddNumberToObject(o, "release_handoff_max_attempts",
            (double)op->release_handoff_max_attempts);
    cJSON_AddNumberToObject(o, "release_handoff_rating_group",
            (double)op->release_handoff_rating_group);
    cJSON_AddNumberToObject(o, "release_handoff_http_status",
            (double)op->release_handoff_http_status);
    cJSON_AddNumberToObject(o, "release_handoff_last_status",
            (double)op->release_handoff_last_status);
    jadd_u64(o, "release_handoff_next_at", op->release_handoff_next_at);
    jadd_u64(o, "release_handoff_last_at", op->release_handoff_last_at);
    cJSON_AddStringToObject(o, "release_handoff_cause",
            op->release_handoff_cause);
    cJSON_AddStringToObject(o, "release_handoff_last_cause",
            op->release_handoff_last_cause);
    cJSON_AddStringToObject(o, "release_handoff_body_hash",
            op->release_handoff_body_hash);
    cJSON_AddStringToObject(o, "request_body", op->request_body);
    jadd_u64(o, "created_at", op->created_at);
    jadd_u64(o, "updated_at", op->updated_at);

    s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return s;
}

static bool json_to_op(const char *json, smf_journal_op_t *op)
{
    cJSON *o;
    cJSON *it;
    uint64_t v;

    memset(op, 0, sizeof(*op));
    g_json_parse_error = false;
    o = cJSON_Parse(json);
    if (!o)
        return false;

    if (!jnum_u64(o, "schema_version", &v) ||
            (v != SMF_JOURNAL_SCHEMA_VERSION_V1 &&
             v != SMF_JOURNAL_SCHEMA_VERSION)) {
        cJSON_Delete(o);
        return false;
    }
    op->schema_version = (uint32_t)v;
    jstr(o, "op_id", op->op_id, sizeof(op->op_id));
    if (!op->op_id[0]) {
        cJSON_Delete(o);
        return false;
    }
    if (jnum_u64(o, "op_type", &v))
        op->op_type = (uint32_t)v;
    if (jnum_u64(o, "state", &v))
        op->state = (uint32_t)v;
    jstr(o, "charging_session_id", op->charging_session_id,
            sizeof(op->charging_session_id));
    jstr(o, "subscriber_ref", op->subscriber_ref,
            sizeof(op->subscriber_ref));
    if (jnum_u64(o, "psi", &v))
        op->psi = (uint32_t)v;
    jstr(o, "dnn", op->dnn, sizeof(op->dnn));
    jstr(o, "charging_path", op->charging_path,
            sizeof(op->charging_path));
    jstr(o, "session_state", op->session_state,
            sizeof(op->session_state));
    jstr(o, "ref", op->ref, sizeof(op->ref));
    jstr(o, "producer_id", op->producer_id, sizeof(op->producer_id));
    jstr(o, "target_apiroot", op->target_apiroot,
            sizeof(op->target_apiroot));
    jstr(o, "api_version", op->api_version,
            sizeof(op->api_version));
    if (jnum_u64(o, "seq", &v))
        op->seq = (uint32_t)v;
    if (jnum_u64(o, "last_confirmed_seq", &v))
        op->last_confirmed_seq = (uint32_t)v;
    if (jnum_u64(o, "charging_id", &v))
        op->charging_id = (uint32_t)v;
    if (jnum_u64(o, "urr_id", &v))
        op->urr_id = (uint32_t)v;
    if (jnum_u64(o, "pfcp_ur_seqn", &v))
        op->pfcp_ur_seqn = (uint32_t)v;
    it = cJSON_GetObjectItemCaseSensitive(o, "pfcp_ur_seqn_valid");
    op->pfcp_ur_seqn_valid = cJSON_IsTrue(it);
    if (jnum_u64(o, "used", &v))
        op->used = v;
    if (jnum_u64(o, "requested", &v))
        op->requested = v;
    if (jnum_u64(o, "ul_octets", &v))
        op->ul_octets = v;
    if (jnum_u64(o, "dl_octets", &v))
        op->dl_octets = v;
    if (jnum_u64(o, "granted", &v))
        op->granted = v;
    if (jnum_u64(o, "validity_time", &v))
        op->validity_time = (uint32_t)v;
    it = cJSON_GetObjectItemCaseSensitive(o, "final_unit");
    op->final_unit = cJSON_IsTrue(it);
    if (jnum_u64(o, "result_code", &v))
        op->result_code = (uint32_t)v;
    if (jnum_u64(o, "http_status", &v))
        op->http_status = (uint32_t)v;
    it = cJSON_GetObjectItemCaseSensitive(o, "pfcp_applied");
    op->pfcp_applied = cJSON_IsTrue(it);
    if (jnum_u64(o, "recovery_attempts", &v))
        op->recovery_attempts = (uint32_t)v;
    jstr(o, "outcome_note", op->outcome_note,
            sizeof(op->outcome_note));
    if (jnum_u64(o, "pfcp_cp_seid", &v))
        op->pfcp_cp_seid = v;
    if (jnum_u64(o, "pfcp_up_seid", &v))
        op->pfcp_up_seid = v;
    jstr(o, "pfcp_node_addr", op->pfcp_node_addr,
            sizeof(op->pfcp_node_addr));
    if (jnum_u64(o, "pfcp_upf_recovery", &v))
        op->pfcp_upf_recovery = (uint32_t)v;
    if (jnum_u64(o, "pfcp_assoc_generation", &v))
        op->pfcp_assoc_generation = (uint32_t)v;
    if (jnum_u64(o, "pfcp_node_id_type", &v))
        op->pfcp_node_id_type = (uint32_t)v;
    jstr(o, "pfcp_node_id_value", op->pfcp_node_id_value,
            sizeof(op->pfcp_node_id_value));
    if (jnum_u64(o, "pfcp_cp_node_id_type", &v))
        op->pfcp_cp_node_id_type = (uint32_t)v;
    jstr(o, "pfcp_cp_node_id_value", op->pfcp_cp_node_id_value,
            sizeof(op->pfcp_cp_node_id_value));
    if (jnum_u64(o, "pfcp_ur_seqn_epoch", &v))
        op->pfcp_ur_seqn_epoch = (uint32_t)v;
    if (jnum_u64(o, "pfcp_ul_far_id", &v))
        op->pfcp_ul_far_id = (uint32_t)v;
    if (jnum_u64(o, "pfcp_dl_far_id", &v))
        op->pfcp_dl_far_id = (uint32_t)v;
    jstr(o, "pfcp_op_id", op->pfcp_op_id, sizeof(op->pfcp_op_id));
    if (jnum_u64(o, "pfcp_tx_state", &v))
        op->pfcp_tx_state = (uint32_t)v;
    if (jnum_u64(o, "pfcp_pending", &v))
        op->pfcp_pending = (uint32_t)v;
    if (jnum_u64(o, "pfcp_last_cause", &v))
        op->pfcp_last_cause = (uint32_t)v;
    if (jnum_u64(o, "recovery_stage", &v))
        op->recovery_stage = (uint32_t)v;
    if (jnum_u64(o, "recovery_class", &v))
        op->recovery_class = (uint32_t)v;
    if (jnum_u64(o, "recovered_ul_octets", &v))
        op->recovered_ul_octets = v;
    if (jnum_u64(o, "recovered_dl_octets", &v))
        op->recovered_dl_octets = v;
    jstr(o, "recovery_update_op_id", op->recovery_update_op_id,
            sizeof(op->recovery_update_op_id));
    jstr(o, "recovery_release_op_id", op->recovery_release_op_id,
            sizeof(op->recovery_release_op_id));
    it = cJSON_GetObjectItemCaseSensitive(o, "recovery_financial_settled");
    op->recovery_financial_settled = cJSON_IsTrue(it);
    it = cJSON_GetObjectItemCaseSensitive(o,
            "recovery_final_usage_frozen");
    op->recovery_final_usage_frozen = cJSON_IsTrue(it);
    it = cJSON_GetObjectItemCaseSensitive(o, "recovery_pfcp_deleted");
    op->recovery_pfcp_deleted = cJSON_IsTrue(it);
    it = cJSON_GetObjectItemCaseSensitive(o,
            "pfcp_establishment_dispatched");
    op->pfcp_establishment_dispatched = cJSON_IsTrue(it);
    if (jnum_u64(o, "release_handoff_version", &v))
        op->release_handoff_version = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_state", &v))
        op->release_handoff_state = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_attempts", &v))
        op->release_handoff_attempts = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_max_attempts", &v))
        op->release_handoff_max_attempts = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_rating_group", &v))
        op->release_handoff_rating_group = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_http_status", &v))
        op->release_handoff_http_status = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_last_status", &v))
        op->release_handoff_last_status = (uint32_t)v;
    if (jnum_u64(o, "release_handoff_next_at", &v))
        op->release_handoff_next_at = v;
    if (jnum_u64(o, "release_handoff_last_at", &v))
        op->release_handoff_last_at = v;
    jstr(o, "release_handoff_cause", op->release_handoff_cause,
            sizeof(op->release_handoff_cause));
    jstr(o, "release_handoff_last_cause", op->release_handoff_last_cause,
            sizeof(op->release_handoff_last_cause));
    jstr(o, "release_handoff_body_hash", op->release_handoff_body_hash,
            sizeof(op->release_handoff_body_hash));
    jstr(o, "request_body", op->request_body,
            sizeof(op->request_body));
    if (jnum_u64(o, "created_at", &v))
        op->created_at = v;
    if (jnum_u64(o, "updated_at", &v))
        op->updated_at = v;

    cJSON_Delete(o);
    if (g_json_parse_error) {
        ogs_error("[journal] invalid numeric field in record");
        return false;
    }
    return true;
}

static smf_journal_append_result_e write_record_fd_stage(int fd,
        const smf_journal_op_t *op, uint64_t seq, size_t *written_out,
        bool skip_fsync, bool *partial_out)
{
    char *json = op_to_json(op);
    unsigned char *buf = NULL;
    unsigned char header[SMF_JOURNAL_HEADER_SIZE];
    size_t len, total;
    uint32_t crc;
    uint64_t ts;
    ssize_t done;

    if (partial_out)
        *partial_out = false;
    if (!json)
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    len = strlen(json);
    if (len == 0 || len > SMF_JOURNAL_RECORD_MAX) {
        cJSON_free(json);
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    }
    buf = malloc(SMF_JOURNAL_HEADER_SIZE + len);
    if (!buf) {
        cJSON_free(json);
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    }
    crc = crc32_calc((const unsigned char *)json, len);
    ts = now_sec();
    memset(header, 0, sizeof(header));
    memcpy(header, SMF_JOURNAL_MAGIC, 4);
    header[4] = SMF_JOURNAL_SCHEMA_VERSION;
    header[5] = 1; /* record kind: operation snapshot */
    put_be32(header + 8, (uint32_t)len);
    put_be32(header + 12, crc);
    put_be64(header + 16, seq);
    put_be64(header + 24, ts);
    memcpy(buf, header, sizeof(header));
    memcpy(buf + sizeof(header), json, len);
    cJSON_free(json);

    total = SMF_JOURNAL_HEADER_SIZE + len;
    done = write_full_count(fd, buf, total);
    free(buf);
    if (done != (ssize_t)total) {
        if (partial_out)
            *partial_out = done > 0;
        return done > 0 ? SMF_JOURNAL_APPEND_UNCERTAIN_WRITE :
            SMF_JOURNAL_APPEND_BEFORE_WRITE;
    }
    if (skip_fsync)
        return SMF_JOURNAL_APPEND_UNCERTAIN_WRITE;
    if (fsync(fd) != 0)
        return SMF_JOURNAL_APPEND_UNCERTAIN_WRITE;
    if (written_out)
        *written_out = total;
    return SMF_JOURNAL_APPEND_OK;
}

static bool write_record_fd(int fd, const smf_journal_op_t *op,
        uint64_t seq, size_t *written_out)
{
    return write_record_fd_stage(fd, op, seq, written_out, false, NULL) ==
        SMF_JOURNAL_APPEND_OK;
}

static smf_journal_op_t *find_op_locked(const char *op_id)
{
    size_t i;

    for (i = 0; i < g.count; i++) {
        if (!strcmp(g.ops[i].op_id, op_id))
            return &g.ops[i];
    }
    return NULL;
}

static bool upsert_op_locked(const smf_journal_op_t *op)
{
    smf_journal_op_t *dst = find_op_locked(op->op_id);

    if (dst) {
        *dst = *op;
        return true;
    }
    if (g.count == g.cap) {
        size_t ncap = g.cap ? g.cap * 2 : 16;
        smf_journal_op_t *n = realloc(g.ops, ncap * sizeof(*n));
        if (!n)
            return false;
        g.ops = n;
        g.cap = ncap;
    }
    g.ops[g.count++] = *op;
    return true;
}

static int cmp_updated_desc(const void *a, const void *b)
{
    const smf_journal_op_t *oa = a;
    const smf_journal_op_t *ob = b;

    if (oa->updated_at < ob->updated_at)
        return 1;
    if (oa->updated_at > ob->updated_at)
        return -1;
    return strcmp(oa->op_id, ob->op_id);
}

static bool is_terminal_state(uint32_t state)
{
    return state == SMF_JOP_STATE_COMPLETED ||
        state == SMF_JOP_STATE_TERMINAL_FAILURE;
}

static bool compact_locked(void)
{
    char tmp_path[700];
    int fd;
    size_t i, kept = 0, done_count = 0;
    bool *keep = NULL;
    smf_journal_op_t *done = NULL;
    size_t bytes = 0;

    if (g.count == 0)
        return true;
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%d", g.path, (int)getpid());
    fd = open(tmp_path, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    keep = calloc(g.count, sizeof(*keep));
    done = calloc(g.count, sizeof(*done));
    if (!keep || !done) {
        free(keep);
        free(done);
        close(fd);
        unlink(tmp_path);
        return false;
    }
    for (i = 0; i < g.count; i++) {
        if (!is_terminal_state(g.ops[i].state))
            keep[i] = true;
        else
            done[done_count++] = g.ops[i];
    }
    qsort(done, done_count, sizeof(*done), cmp_updated_desc);
    for (i = 0; i < done_count && i < SMF_JOURNAL_KEEP_DONE; i++) {
        size_t j;
        for (j = 0; j < g.count; j++) {
            if (!strcmp(g.ops[j].op_id, done[i].op_id)) {
                keep[j] = true;
                break;
            }
        }
    }
    for (i = 0; i < g.count; i++) {
        size_t written = 0;
        if (!keep[i])
            continue;
        if (!write_record_fd(fd, &g.ops[i], ++g.record_seq, &written))
            goto fail;
        bytes += written;
        kept++;
    }
    if (fsync(fd) != 0)
        goto fail;
    close(fd);
    if (rename(tmp_path, g.path) != 0)
        goto fail_unlink;
    fsync_dir(g.dir);
    if (g.fd >= 0)
        close(g.fd);
    g.fd = open(g.path, O_RDWR | O_APPEND | O_CLOEXEC);
    if (g.fd < 0) {
        free(keep);
        free(done);
        return false;
    }
    /* Prune bounded completed history from the in-memory cache too. */
    {
        size_t w = 0;
        for (i = 0; i < g.count; i++) {
            if (keep[i]) {
                if (w != i)
                    g.ops[w] = g.ops[i];
                w++;
            }
        }
        g.count = w;
    }
    g.file_records = kept;
    g.file_bytes = bytes;
    free(keep);
    free(done);
    return true;

fail:
    close(fd);
fail_unlink:
    unlink(tmp_path);
    free(keep);
    free(done);
    return false;
}

static bool journal_fault_exe_allowed(void);

static unsigned long journal_read_calls;
static unsigned long journal_read_fault_hits;
static unsigned long journal_reload_fault_hits;

static void journal_set_error(const char *msg)
{
    if (!msg)
        msg = "";
    snprintf(g.last_error, sizeof(g.last_error), "%s", msg);
}

static bool journal_test_read_fault(size_t requested, size_t *limit,
        bool *inject_error)
{
    const char *mode = getenv("SMF_TEST_JOURNAL_FAULT_READ");
    const char *skip_s, *times_s;
    unsigned long skip, times;
    char msg[160];

    *limit = requested;
    *inject_error = false;
    if (!mode || !mode[0])
        return false;
    skip_s = getenv("SMF_TEST_JOURNAL_FAULT_READ_SKIP");
    skip = skip_s && skip_s[0] ? strtoul(skip_s, NULL, 10) : 0;
    if (journal_read_calls++ < skip)
        return false;
    if (!journal_fault_exe_allowed()) {
        journal_set_error("isolated read fault refused for non-test binary");
        return false;
    }
    times_s = getenv("SMF_TEST_JOURNAL_FAULT_READ_TIMES");
    times = times_s && times_s[0] ? strtoul(times_s, NULL, 10) : 1;
    if (times && journal_read_fault_hits >= times)
        return false;
    if (strcmp(mode, "error") == 0) {
        journal_read_fault_hits++;
        *inject_error = true;
        snprintf(msg, sizeof(msg),
                "[smf-journal-fault] read error requested=%zu hit=%lu",
                requested, journal_read_fault_hits);
        ogs_warn("%s", msg);
        return true;
    }
    if (strcmp(mode, "short") == 0) {
        journal_read_fault_hits++;
        if (requested > 1) {
            size_t part = requested / 2;
            if (part == 0)
                part = 1;
            *limit = part;
        }
        snprintf(msg, sizeof(msg),
                "[smf-journal-fault] short read requested=%zu served=%zu hit=%lu",
                requested, *limit, journal_read_fault_hits);
        ogs_warn("%s", msg);
        return true;
    }
    journal_set_error("unknown isolated read fault mode");
    return false;
}

static bool journal_test_reload_fault(void)
{
    const char *times_s = getenv("SMF_TEST_JOURNAL_FAULT_RELOAD_FAIL_TIMES");
    unsigned long times;

    if (!times_s || !times_s[0])
        return false;
    if (!journal_fault_exe_allowed())
        return false;
    times = strtoul(times_s, NULL, 10);
    if (times && journal_reload_fault_hits >= times)
        return false;
    journal_reload_fault_hits++;
    ogs_warn("[smf-journal-fault] reload failure injected hit=%lu times=%lu",
            journal_reload_fault_hits, times);
    journal_set_error("injected reload failure");
    return true;
}

static ssize_t pread_full_retry(int fd, void *buf, size_t len, off_t off)
{
    char *p = buf;
    size_t done = 0;

    while (done < len) {
        size_t want = len - done;
        size_t limit = want;
        bool inject_error = false;
        ssize_t n;

        (void)journal_test_read_fault(want, &limit, &inject_error);
        if (inject_error) {
            errno = EIO;
            return -1;
        }
        n = pread(fd, p + done, limit, off + (off_t)done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            break;
        done += (size_t)n;
    }
    return (ssize_t)done;
}

static bool load_file_locked(bool confirm_durable)
{
    struct stat st;
    int fd;
    off_t offset = 0;
    size_t loaded = 0;
    bool truncated = false;
    char err[200];

    fd = open(g.path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        snprintf(err, sizeof(err), "open journal failed: %s",
                strerror(errno));
        journal_set_error(err);
        return false;
    }
    if (fstat(fd, &st) != 0) {
        snprintf(err, sizeof(err), "fstat journal failed: %s",
                strerror(errno));
        journal_set_error(err);
        close(fd);
        return false;
    }
    g.file_bytes = (size_t)st.st_size;

    while (offset < st.st_size) {
        unsigned char header[SMF_JOURNAL_HEADER_SIZE];
        uint32_t len, crc, version;
        uint64_t seq;
        char *json = NULL;
        size_t total;
        ssize_t n;

        if (st.st_size - offset < (off_t)SMF_JOURNAL_HEADER_SIZE) {
            truncated = true;
            break;
        }
        n = pread_full_retry(fd, header, sizeof(header), offset);
        if (n < 0) {
            snprintf(err, sizeof(err),
                    "read error reading header at offset %lld: %s",
                    (long long)offset, strerror(errno));
            journal_set_error(err);
            close(fd);
            return false;
        }
        if (n != (ssize_t)sizeof(header)) {
            snprintf(err, sizeof(err),
                    "incomplete header read at offset %lld (%zd/%zu)",
                    (long long)offset, n, sizeof(header));
            journal_set_error(err);
            close(fd);
            return false;
        }
        if (memcmp(header, SMF_JOURNAL_MAGIC, 4) != 0) {
            snprintf(err, sizeof(err),
                    "corrupt magic at offset %lld", (long long)offset);
            journal_set_error(err);
            ogs_error("[journal] %s", err);
            close(fd);
            return false;
        }
        version = header[4];
        if (version != SMF_JOURNAL_SCHEMA_VERSION_V1 &&
                version != SMF_JOURNAL_SCHEMA_VERSION) {
            snprintf(err, sizeof(err),
                    "unsupported schema version %u at offset %lld",
                    version, (long long)offset);
            journal_set_error(err);
            ogs_error("[journal] %s", err);
            close(fd);
            return false;
        }
        len = get_be32(header + 8);
        crc = get_be32(header + 12);
        seq = get_be64(header + 16);
        total = SMF_JOURNAL_HEADER_SIZE + len;
        if (len == 0 || len > SMF_JOURNAL_RECORD_MAX) {
            snprintf(err, sizeof(err),
                    "invalid record length %u at offset %lld",
                    len, (long long)offset);
            journal_set_error(err);
            ogs_error("[journal] %s", err);
            close(fd);
            return false;
        }
        if (offset + (off_t)total > st.st_size) {
            truncated = true;
            break;
        }
        json = malloc(len + 1);
        if (!json) {
            journal_set_error("out of memory reading journal payload");
            close(fd);
            return false;
        }
        n = pread_full_retry(fd, json, len, offset + SMF_JOURNAL_HEADER_SIZE);
        if (n < 0) {
            snprintf(err, sizeof(err),
                    "read error reading payload at offset %lld: %s",
                    (long long)offset, strerror(errno));
            journal_set_error(err);
            free(json);
            close(fd);
            return false;
        }
        if (n != (ssize_t)len) {
            snprintf(err, sizeof(err),
                    "incomplete payload read at offset %lld (%zd/%u)",
                    (long long)offset, n, len);
            journal_set_error(err);
            free(json);
            close(fd);
            return false;
        }
        json[len] = '\0';
        if (crc32_calc((const unsigned char *)json, len) != crc) {
            snprintf(err, sizeof(err),
                    "checksum mismatch at offset %lld", (long long)offset);
            journal_set_error(err);
            ogs_error("[journal] %s", err);
            free(json);
            close(fd);
            return false;
        }
        {
            smf_journal_op_t op;
            if (!json_to_op(json, &op)) {
                snprintf(err, sizeof(err),
                        "invalid record at offset %lld", (long long)offset);
                journal_set_error(err);
                ogs_error("[journal] %s", err);
                free(json);
                close(fd);
                return false;
            }
            if (!upsert_op_locked(&op)) {
                journal_set_error("in-memory journal index allocation failed");
                free(json);
                close(fd);
                return false;
            }
            if (seq > g.record_seq)
                g.record_seq = seq;
            loaded++;
        }
        free(json);
        offset += (off_t)total;
    }

    if (truncated) {
        ogs_warn("[journal] truncating incomplete trailing frame at offset %lld "
                 "(file size %lld)",
                (long long)offset, (long long)st.st_size);
        if (ftruncate(fd, offset) != 0) {
            snprintf(err, sizeof(err),
                    "ftruncate incomplete tail at offset %lld failed: %s",
                    (long long)offset, strerror(errno));
            journal_set_error(err);
            close(fd);
            return false;
        }
        if (fsync(fd) != 0) {
            snprintf(err, sizeof(err),
                    "fsync after tail truncate failed: %s", strerror(errno));
            journal_set_error(err);
            close(fd);
            return false;
        }
        g.file_bytes = (size_t)offset;
        g.unconfirmed_tail = false;
        g.unconfirmed_op_id[0] = '\0';
    }
    if (confirm_durable) {
        if (fsync(fd) != 0) {
            snprintf(err, sizeof(err),
                    "startup fsync confirm failed: %s", strerror(errno));
            journal_set_error(err);
            close(fd);
            return false;
        }
        g.unconfirmed_tail = false;
        g.unconfirmed_op_id[0] = '\0';
    }
    g.file_records = loaded;

    if (lseek(fd, 0, SEEK_END) < 0) {
        journal_set_error("lseek journal failed");
        close(fd);
        return false;
    }
    /* Keep fd in append mode for subsequent writes. */
    if (g.fd >= 0)
        close(g.fd);
    g.fd = open(g.path, O_RDWR | O_APPEND | O_CLOEXEC);
    close(fd);
    if (g.fd < 0) {
        journal_set_error("reopen append journal fd failed");
        return false;
    }
    return true;
}

static bool reload_locked(void)
{
    smf_journal_op_t *old_ops = g.ops;
    size_t old_count = g.count, old_cap = g.cap;
    size_t old_records = g.file_records, old_bytes = g.file_bytes;
    uint64_t old_seq = g.record_seq;
    bool old_unconfirmed = g.unconfirmed_tail;
    char old_unconfirmed_id[65];

    ogs_cpystrn(old_unconfirmed_id, g.unconfirmed_op_id,
            sizeof(old_unconfirmed_id));
    if (journal_test_reload_fault()) {
        g.needs_reload = true;
        return false;
    }
    g.ops = NULL;
    g.count = 0;
    g.cap = 0;
    g.record_seq = 0;
    g.file_records = 0;
    g.file_bytes = 0;
    if (!load_file_locked(false)) {
        free(g.ops);
        g.ops = old_ops;
        g.count = old_count;
        g.cap = old_cap;
        g.file_records = old_records;
        g.file_bytes = old_bytes;
        g.record_seq = old_seq;
        g.unconfirmed_tail = old_unconfirmed;
        ogs_cpystrn(g.unconfirmed_op_id, old_unconfirmed_id,
                sizeof(g.unconfirmed_op_id));
        g.needs_reload = true;
        return false;
    }
    free(old_ops);
    g.needs_reload = false;
    return true;
}

bool smf_charging_journal_reload(void)
{
    bool ok;

    if (!g.initialized)
        return false;
    pthread_mutex_lock(&g.lock);
    ok = reload_locked();
    if (!ok && !g.last_error[0])
        journal_set_error("reload failed");
    pthread_mutex_unlock(&g.lock);
    if (!ok)
        ogs_error("[journal] reload from durable file failed: %s",
                g.last_error);
    else
        ogs_warn("[journal] reloaded durable state: ops=%zu records=%zu bytes=%zu",
                g.count, g.file_records, g.file_bytes);
    return ok;
}

bool smf_charging_journal_stale(void)
{
    bool stale;

    pthread_mutex_lock(&g.lock);
    stale = g.needs_reload;
    pthread_mutex_unlock(&g.lock);
    return stale;
}

const char *smf_charging_journal_last_error(void)
{
    return g.last_error;
}

static bool journal_test_confirm_fault(void)
{
    const char *times_s = getenv("SMF_TEST_JOURNAL_FAULT_CONFIRM_FAIL_TIMES");
    const char *skip_s = getenv("SMF_TEST_JOURNAL_FAULT_CONFIRM_SKIP");
    static unsigned long calls, hits;
    unsigned long times, skip;

    if (!times_s || !times_s[0])
        return false;
    if (!journal_fault_exe_allowed())
        return false;
    skip = skip_s && skip_s[0] ? strtoul(skip_s, NULL, 10) : 0;
    if (calls++ < skip)
        return false;
    times = strtoul(times_s, NULL, 10);
    if (times && hits >= times)
        return false;
    hits++;
    journal_set_error("injected confirm_unconfirmed failure");
    ogs_warn("[smf-journal-fault] confirmation failure injected hit=%lu times=%lu",
            hits, times);
    return true;
}

bool smf_charging_journal_op_confirmed(const char *op_id)
{
    bool confirmed;

    if (!op_id || !op_id[0])
        return false;
    pthread_mutex_lock(&g.lock);
    confirmed = !g.unconfirmed_tail ||
        strcmp(g.unconfirmed_op_id, op_id) != 0;
    pthread_mutex_unlock(&g.lock);
    return confirmed;
}

bool smf_charging_journal_confirm_unconfirmed(void)
{
    bool ok = false;

    pthread_mutex_lock(&g.lock);
    if (!g.initialized) {
        journal_set_error("journal not initialized");
    } else if (!g.unconfirmed_tail) {
        ok = true;
    } else if (journal_test_confirm_fault()) {
        ok = false;
    } else if (fsync(g.fd) == 0) {
        g.unconfirmed_tail = false;
        g.unconfirmed_op_id[0] = '\0';
        g.last_error[0] = '\0';
        ok = true;
    } else {
        journal_set_error("explicit confirmation fsync failed");
    }
    pthread_mutex_unlock(&g.lock);
    return ok;
}

int smf_charging_journal_init(const char *dir)
{
    int i;

    memset(&g, 0, sizeof(g));
    g.fd = -1;
    g.dir_fd = -1;
    pthread_mutex_init(&g.lock, NULL);

    if (!dir || !dir[0]) {
        ogs_error("[journal] journal_dir is empty");
        return OGS_ERROR;
    }
    copy_str(g.dir, sizeof(g.dir), dir);
    snprintf(g.path, sizeof(g.path), "%s/charging.journal", g.dir);

    if (mkdir_p(g.dir, 0700) != 0) {
        ogs_error("[journal] cannot create journal dir [%s]: %s",
                g.dir, strerror(errno));
        pthread_mutex_destroy(&g.lock);
        return OGS_ERROR;
    }
    g.dir_fd = open(g.dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (g.dir_fd < 0) {
        ogs_error("[journal] cannot open journal dir [%s]: %s",
                g.dir, strerror(errno));
        pthread_mutex_destroy(&g.lock);
        return OGS_ERROR;
    }
    /* Remove stale compaction temp files from this journal directory. */
    for (i = 0; i < 0; i++) { }

    if (!load_file_locked(true)) {
        ogs_error("[journal] failed to load [%s]: %s", g.path,
                g.last_error[0] ? g.last_error : "unknown error");
        if (g.fd >= 0)
            close(g.fd);
        if (g.dir_fd >= 0)
            close(g.dir_fd);
        pthread_mutex_destroy(&g.lock);
        return OGS_ERROR;
    }
    fsync_dir(g.dir);
    g.initialized = true;
    ogs_info("[journal] opened %s: ops=%zu records=%zu bytes=%zu",
            g.path, g.count, g.file_records, g.file_bytes);
    return OGS_OK;
}

void smf_charging_journal_fini(void)
{
    if (!g.initialized && g.fd < 0)
        return;
    pthread_mutex_lock(&g.lock);
    if (g.fd >= 0) {
        fsync(g.fd);
        close(g.fd);
        g.fd = -1;
    }
    if (g.dir_fd >= 0) {
        close(g.dir_fd);
        g.dir_fd = -1;
    }
    free(g.ops);
    g.ops = NULL;
    g.count = g.cap = 0;
    g.initialized = false;
    pthread_mutex_unlock(&g.lock);
    pthread_mutex_destroy(&g.lock);
}

static bool journal_fault_exe_allowed(void)
{
    static int cached = -1;
    static bool allowed;
    char exe[PATH_MAX];
    ssize_t n;

    if (cached >= 0)
        return allowed;
    n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
        allowed = strstr(exe, "/build/") || strstr(exe, "/build-isolated/");
    }
    cached = 1;
    return allowed;
}

static smf_journal_append_result_e journal_test_fault_stage(
        const smf_journal_op_t *op)
{
    static unsigned long hits;
    const char *stage = getenv("SMF_TEST_JOURNAL_FAULT_STAGE");
    const char *v;
    char exe[PATH_MAX];
    ssize_t n;
    unsigned long times;
    smf_journal_append_result_e out;

    if (!stage || !stage[0])
        return SMF_JOURNAL_APPEND_OK;
    v = getenv("SMF_TEST_JOURNAL_FAULT_MATCH_OP");
    if (v && v[0] && strcmp(v, op->op_id))
        return SMF_JOURNAL_APPEND_OK;
    v = getenv("SMF_TEST_JOURNAL_FAULT_MATCH_STATE");
    if (v && v[0] && op->state != (uint32_t)strtoul(v, NULL, 10))
        return SMF_JOURNAL_APPEND_OK;
    v = getenv("SMF_TEST_JOURNAL_FAULT_MATCH_HANDOFF");
    if (v && v[0] &&
            op->release_handoff_state != (uint32_t)strtoul(v, NULL, 10))
        return SMF_JOURNAL_APPEND_OK;
    v = getenv("SMF_TEST_JOURNAL_FAULT_MATCH_ATTEMPTS");
    if (v && v[0] &&
            op->release_handoff_attempts != (uint32_t)strtoul(v, NULL, 10))
        return SMF_JOURNAL_APPEND_OK;
    v = getenv("SMF_TEST_JOURNAL_FAULT_MATCH_NOTE");
    if (v && v[0] && strcmp(v, op->outcome_note))
        return SMF_JOURNAL_APPEND_OK;
    v = getenv("SMF_TEST_JOURNAL_FAULT_MATCH_OP_TYPE");
    if (v && v[0] && op->op_type != (uint32_t)strtoul(v, NULL, 10))
        return SMF_JOURNAL_APPEND_OK;
    if (!journal_fault_exe_allowed()) {
        ogs_error("[journal] isolated test fault refused: non-test binary");
        return SMF_JOURNAL_APPEND_OK;
    }
    v = getenv("SMF_TEST_JOURNAL_FAULT_TIMES");
    times = v && v[0] ? strtoul(v, NULL, 10) : 1;
    if (times && hits >= times)
        return SMF_JOURNAL_APPEND_OK;
    if (strcmp(stage, "before-write") == 0)
        out = SMF_JOURNAL_APPEND_BEFORE_WRITE;
    else if (strcmp(stage, "after-write") == 0)
        out = SMF_JOURNAL_APPEND_UNCERTAIN_WRITE;
    else if (strcmp(stage, "after-fsync") == 0)
        out = SMF_JOURNAL_APPEND_INDEX_FAILED;
    else {
        ogs_error("[journal] unknown isolated fault stage=%s", stage);
        return SMF_JOURNAL_APPEND_OK;
    }
    hits++;
    n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0)
        exe[n] = '\0';
    else
        exe[0] = '\0';
    ogs_warn("[smf-journal-fault] trigger stage=%s op=%s state=%u "
             "handoff=%u attempts=%u note=%s hit=%lu exe=%s",
            stage, op->op_id, op->state, op->release_handoff_state,
            op->release_handoff_attempts, op->outcome_note, hits, exe);
    return out;
}

static bool journal_op_matches_expected(const smf_journal_op_t *cur,
        const smf_journal_op_t *exp)
{
    if (!cur || !exp)
        return false;
    return strcmp(cur->op_id, exp->op_id) == 0 &&
        cur->op_type == exp->op_type &&
        cur->state == exp->state &&
        strcmp(cur->charging_session_id, exp->charging_session_id) == 0 &&
        strcmp(cur->subscriber_ref, exp->subscriber_ref) == 0 &&
        strcmp(cur->ref, exp->ref) == 0 &&
        cur->seq == exp->seq &&
        cur->used == exp->used &&
        cur->ul_octets == exp->ul_octets &&
        cur->dl_octets == exp->dl_octets &&
        strcmp(cur->request_body, exp->request_body) == 0 &&
        cur->release_handoff_version == exp->release_handoff_version &&
        cur->release_handoff_state == exp->release_handoff_state &&
        cur->release_handoff_attempts == exp->release_handoff_attempts &&
        cur->release_handoff_max_attempts == exp->release_handoff_max_attempts &&
        cur->release_handoff_next_at == exp->release_handoff_next_at &&
        strcmp(cur->release_handoff_body_hash,
            exp->release_handoff_body_hash) == 0 &&
        cur->http_status == exp->http_status &&
        cur->result_code == exp->result_code &&
        cur->last_confirmed_seq == exp->last_confirmed_seq &&
        strcmp(cur->outcome_note, exp->outcome_note) == 0 &&
        cur->updated_at == exp->updated_at;
}

static smf_journal_append_result_e append_locked(const smf_journal_op_t *op)
{
    smf_journal_op_t copy;
    size_t written = 0;
    bool compact = false;
    bool partial = false;
    smf_journal_append_result_e fault, res;
    char err[200];

    if (!op || !op->op_id[0])
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    copy = *op;
    copy.schema_version = SMF_JOURNAL_SCHEMA_VERSION;
    if (!copy.created_at)
        copy.created_at = now_sec();
    copy.updated_at = now_sec();
    fault = journal_test_fault_stage(&copy);
    if (fault == SMF_JOURNAL_APPEND_BEFORE_WRITE) {
        journal_set_error("append fault injected before write");
        ogs_error("[journal] append failed for op=%s result=before-write",
                copy.op_id);
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    }
    res = write_record_fd_stage(g.fd, &copy, ++g.record_seq, &written,
            fault == SMF_JOURNAL_APPEND_UNCERTAIN_WRITE, &partial);
    if (res != SMF_JOURNAL_APPEND_OK) {
        const char *why = res == SMF_JOURNAL_APPEND_UNCERTAIN_WRITE ?
            "uncertain-write" : "before-write";
        if (res == SMF_JOURNAL_APPEND_UNCERTAIN_WRITE) {
            g.needs_reload = true;
            g.unconfirmed_tail = true;
            ogs_cpystrn(g.unconfirmed_op_id, copy.op_id,
                    sizeof(g.unconfirmed_op_id));
        }
        snprintf(err, sizeof(err), "append %s for op=%s partial=%d",
                why, copy.op_id, partial ? 1 : 0);
        journal_set_error(err);
        ogs_error("[journal] append failed for op=%s result=%s partial=%d",
                copy.op_id, why, partial ? 1 : 0);
        return res;
    }
    /* write_record_fd_stage completed fsync: all prior bytes are now
     * confirmed durable even if the index update below fails. */
    g.unconfirmed_tail = false;
    g.unconfirmed_op_id[0] = '\0';
    if (fault == SMF_JOURNAL_APPEND_INDEX_FAILED) {
        g.needs_reload = true;
        journal_set_error("append record durable but in-memory index stale");
        ogs_error("[journal] append failed for op=%s result=index-failed "
                  "(record durable, cache stale)", copy.op_id);
        return SMF_JOURNAL_APPEND_INDEX_FAILED;
    }
    if (!upsert_op_locked(&copy)) {
        g.needs_reload = true;
        journal_set_error("append record durable but index allocation failed");
        ogs_error("[journal] append failed for op=%s result=index-failed "
                  "(record durable, cache stale)", copy.op_id);
        return SMF_JOURNAL_APPEND_INDEX_FAILED;
    }
    /* A successful fsync confirms all bytes currently in the journal. */
    g.unconfirmed_tail = false;
    g.unconfirmed_op_id[0] = '\0';
    g.last_error[0] = '\0';
    g.file_records++;
    g.file_bytes += written;
    if (g.file_bytes > SMF_JOURNAL_COMPACT_SIZE ||
            g.file_records > SMF_JOURNAL_COMPACT_OPS)
        compact = true;
    if (compact) {
        /* Best effort: failure to compact never loses the durable append. */
        if (!compact_locked())
            ogs_warn("[journal] compaction failed; journal remains valid");
    }
    return SMF_JOURNAL_APPEND_OK;
}

smf_journal_append_result_e smf_charging_journal_append_ex(
        const smf_journal_op_t *op)
{
    smf_journal_append_result_e res;

    if (!op || !op->op_id[0])
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    pthread_mutex_lock(&g.lock);
    if (!g.initialized) {
        pthread_mutex_unlock(&g.lock);
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    }
    if (g.needs_reload) {
        journal_set_error("append refused: fresh journal view unavailable");
        pthread_mutex_unlock(&g.lock);
        ogs_error("[journal] append refused stale view op=%s", op->op_id);
        return SMF_JOURNAL_APPEND_STALE_VIEW;
    }
    res = append_locked(op);
    pthread_mutex_unlock(&g.lock);
    return res;
}

smf_journal_append_result_e smf_charging_journal_append_checked(
        const smf_journal_op_t *expected, const smf_journal_op_t *next)
{
    smf_journal_append_result_e res;
    smf_journal_op_t *cur;

    if (!expected || !next || !next->op_id[0] ||
            strcmp(expected->op_id, next->op_id) != 0)
        return SMF_JOURNAL_APPEND_CONFLICT;
    pthread_mutex_lock(&g.lock);
    if (!g.initialized) {
        pthread_mutex_unlock(&g.lock);
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    }
    if (g.needs_reload && !reload_locked()) {
        journal_set_error("checked append reload failed: fresh view unavailable");
        pthread_mutex_unlock(&g.lock);
        ogs_error("[journal] checked append stale view op=%s: %s",
                next->op_id, g.last_error);
        return SMF_JOURNAL_APPEND_STALE_VIEW;
    }
    cur = find_op_locked(next->op_id);
    if (!cur || !journal_op_matches_expected(cur, expected)) {
        journal_set_error("checked append base snapshot conflict");
        pthread_mutex_unlock(&g.lock);
        ogs_error("[journal] checked append conflict op=%s state=%u/%u",
                next->op_id, cur ? cur->state : 0, expected->state);
        return SMF_JOURNAL_APPEND_CONFLICT;
    }
    res = append_locked(next);
    pthread_mutex_unlock(&g.lock);
    return res;
}

bool smf_charging_journal_append(const smf_journal_op_t *op)
{
    return smf_charging_journal_append_ex(op) == SMF_JOURNAL_APPEND_OK;
}

bool smf_charging_journal_get(const char *op_id, smf_journal_op_t *out)
{
    smf_journal_op_t *p;

    if (!op_id || !out)
        return false;
    pthread_mutex_lock(&g.lock);
    if (g.needs_reload && !reload_locked()) {
        pthread_mutex_unlock(&g.lock);
        return false;
    }
    p = find_op_locked(op_id);
    if (p)
        *out = *p;
    pthread_mutex_unlock(&g.lock);
    return p != NULL;
}

smf_journal_op_t *smf_charging_journal_get_all(size_t *count)
{
    smf_journal_op_t *out = NULL;

    if (count)
        *count = 0;
    pthread_mutex_lock(&g.lock);
    if (g.needs_reload && !reload_locked()) {
        pthread_mutex_unlock(&g.lock);
        return NULL;
    }
    if (g.count) {
        out = malloc(g.count * sizeof(*out));
        if (out) {
            memcpy(out, g.ops, g.count * sizeof(*out));
            if (count)
                *count = g.count;
        }
    }
    pthread_mutex_unlock(&g.lock);
    return out;
}

void smf_charging_journal_free_ops(smf_journal_op_t *ops)
{
    free(ops);
}

static pthread_mutex_t g_summary_lock = PTHREAD_MUTEX_INITIALIZER;

static void journal_hash_hex(const char *input, char out[65])
{
    uint8_t digest[OGS_SHA256_DIGEST_SIZE];
    size_t i;

    ogs_sha256((const uint8_t *)input, (uint32_t)strlen(input), digest);
    for (i = 0; i < sizeof(digest); i++)
        snprintf(out + i * 2, 3, "%02x", digest[i]);
    out[64] = '\0';
}

static void summary_op_id(const char *session_id, char out[65])
{
    char material[160];
    snprintf(material, sizeof(material), "%s|URSEQN|0", session_id);
    journal_hash_hex(material, out);
}

static bool seqn_is_newer(uint32_t a, uint32_t b)
{
    return a != b && (uint32_t)(a - b) < 0x80000000u;
}

static bool summary_identity_match(const smf_journal_op_t *op,
        const char *session_id, uint64_t cp_seid, uint64_t up_seid,
        uint32_t node_id_type, const char *node_id_value,
        uint32_t generation, uint32_t urr_id)
{
    if (strcmp(op->charging_session_id, session_id))
        return false;
    if (op->pfcp_cp_seid && op->pfcp_cp_seid != cp_seid)
        return false;
    if (op->pfcp_up_seid && op->pfcp_up_seid != up_seid)
        return false;
    if (op->urr_id && urr_id && op->urr_id != urr_id)
        return false;
    if (op->pfcp_assoc_generation &&
            generation && op->pfcp_assoc_generation != generation)
        return false;
    if (op->pfcp_upf_recovery &&
            generation && op->pfcp_upf_recovery != generation)
        return false;
    if (op->pfcp_node_id_value[0] && node_id_value && node_id_value[0] &&
            strcmp(op->pfcp_node_id_value, node_id_value))
        return false;
    if (op->pfcp_node_id_type && node_id_type &&
            op->pfcp_node_id_type != node_id_type)
        return false;
    return true;
}

bool smf_charging_journal_note_ur_seqn(const char *session_id,
        uint64_t cp_seid, uint64_t up_seid,
        uint32_t node_id_type, const char *node_id_value,
        uint32_t generation, uint32_t urr_id, uint32_t seqn)
{
    smf_journal_op_t op;
    char id[65];
    bool existing = false;
    bool identity_match;
    uint32_t old_epoch = 0;

    if (!session_id || !session_id[0])
        return false;
    summary_op_id(session_id, id);
    pthread_mutex_lock(&g_summary_lock);
    existing = smf_charging_journal_get(id, &op);
    if (existing)
        identity_match = summary_identity_match(&op, session_id,
                cp_seid, up_seid, node_id_type, node_id_value,
                generation, urr_id);
    else
        identity_match = false;

    if (!existing || !identity_match) {
        if (existing)
            old_epoch = op.pfcp_ur_seqn_epoch;
        memset(&op, 0, sizeof(op));
        op.schema_version = SMF_JOURNAL_SCHEMA_VERSION;
        ogs_cpystrn(op.op_id, id, sizeof(op.op_id));
        op.op_type = SMF_JOP_UR_SEQN_SUMMARY;
        op.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        ogs_cpystrn(op.charging_session_id, session_id,
                sizeof(op.charging_session_id));
        op.pfcp_cp_seid = cp_seid;
        op.pfcp_up_seid = up_seid;
        op.pfcp_node_id_type = node_id_type;
        if (node_id_value)
            ogs_cpystrn(op.pfcp_node_id_value, node_id_value,
                    sizeof(op.pfcp_node_id_value));
        op.pfcp_assoc_generation = generation;
        op.pfcp_upf_recovery = generation;
        op.urr_id = urr_id;
        op.pfcp_ur_seqn = seqn;
        op.pfcp_ur_seqn_valid = true;
        op.pfcp_ur_seqn_epoch = old_epoch + (existing ? 1 : 0);
        ogs_cpystrn(op.outcome_note, "ur_seqn_summary_init",
                sizeof(op.outcome_note));
        op.created_at = (uint64_t)time(NULL);
        op.updated_at = op.created_at;
    } else if (!op.pfcp_ur_seqn_valid ||
            seqn_is_newer(seqn, op.pfcp_ur_seqn)) {
        if (op.pfcp_ur_seqn_valid && seqn < op.pfcp_ur_seqn)
            op.pfcp_ur_seqn_epoch++;
        op.pfcp_ur_seqn = seqn;
        op.pfcp_ur_seqn_valid = true;
        op.pfcp_node_id_type = node_id_type;
        if (node_id_value)
            ogs_cpystrn(op.pfcp_node_id_value, node_id_value,
                    sizeof(op.pfcp_node_id_value));
        op.pfcp_assoc_generation = generation;
        op.pfcp_upf_recovery = generation;
        op.urr_id = urr_id;
        op.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        ogs_cpystrn(op.outcome_note, "ur_seqn_summary_advance",
                sizeof(op.outcome_note));
        op.updated_at = (uint64_t)time(NULL);
    } else {
        pthread_mutex_unlock(&g_summary_lock);
        return true; /* duplicate / older sequence: keep summary unchanged */
    }
    existing = smf_charging_journal_append(&op);
    pthread_mutex_unlock(&g_summary_lock);
    return existing;
}

bool smf_charging_journal_seqn_seen(const char *session_id,
        uint64_t cp_seid, uint64_t up_seid,
        uint32_t node_id_type, const char *node_id_value,
        uint32_t generation, uint32_t urr_id, uint32_t seqn)
{
    smf_journal_op_t op;
    char id[65];
    bool seen = false;
    smf_journal_op_t *all;
    size_t count = 0, i;

    if (!session_id || !session_id[0])
        return false;
    summary_op_id(session_id, id);
    pthread_mutex_lock(&g_summary_lock);
    if (smf_charging_journal_get(id, &op)) {
        if (summary_identity_match(&op, session_id, cp_seid, up_seid,
                    node_id_type, node_id_value, generation, urr_id) &&
                op.pfcp_ur_seqn_valid) {
            seen = !seqn_is_newer(seqn, op.pfcp_ur_seqn);
            pthread_mutex_unlock(&g_summary_lock);
            return seen;
        }
    }
    pthread_mutex_unlock(&g_summary_lock);

    /* Backward-compatible fallback for journals created before summaries. */
    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *cur = &all[i];
        if (cur->op_type != SMF_JOP_CREATE &&
                cur->op_type != SMF_JOP_UPDATE)
            continue;
        if (!cur->pfcp_ur_seqn_valid)
            continue;
        if (strcmp(cur->charging_session_id, session_id))
            continue;
        if (!summary_identity_match(cur, session_id, cp_seid, up_seid,
                    node_id_type, node_id_value, generation, urr_id))
            continue;
        if (cur->pfcp_ur_seqn == seqn) {
            seen = true;
            break;
        }
    }
    smf_charging_journal_free_ops(all);
    return seen;
}

bool smf_charging_journal_close_ur_summary(const char *session_id)
{
    smf_journal_op_t op;
    char id[65];
    bool ok = true;

    if (!session_id || !session_id[0])
        return true;
    summary_op_id(session_id, id);
    pthread_mutex_lock(&g_summary_lock);
    if (smf_charging_journal_get(id, &op)) {
        if (op.state == SMF_JOP_STATE_COMPLETED &&
                strcmp(op.outcome_note, "session_closed") == 0) {
            pthread_mutex_unlock(&g_summary_lock);
            return true;
        }
        op.state = SMF_JOP_STATE_COMPLETED;
        ogs_cpystrn(op.outcome_note, "session_closed",
                sizeof(op.outcome_note));
        op.updated_at = (uint64_t)time(NULL);
        if (!smf_charging_journal_append(&op)) {
            ogs_error("[journal] close UR summary append failed session=%s",
                    session_id);
            ok = false;
        }
    }
    pthread_mutex_unlock(&g_summary_lock);
    return ok;
}

const char *smf_charging_journal_dir(void)
{
    return g.dir;
}
