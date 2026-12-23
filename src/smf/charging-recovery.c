/*
 * SMF PFCP/charging recovery coordinator.
 *
 * Runs in the SMF main loop after PFCP association is established.  For each
 * open charging session with durable PFCP identity it:
 *   1. checks UPF recovery timestamp (State A/B),
 *   2. replays any pending durable Nchf operation,
 *   3. sends a combined Query URR + FAR drop gate modification,
 *   4. persists recovered incremental usage and settles through an Update on
 *      the original charging resource,
 *   5. deletes the PFCP session and completes an Nchf Release.
 *
 * Unresolved states fail closed and preserve the journal/CHF exposure; they
 * never silently release a reservation with unknown usage.
 */
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>

#include "context.h"
#include "charging-journal.h"
#include "charging-recovery.h"

typedef enum {
    REC_WAIT_NONE = 0,
    REC_WAIT_NCHF_REPLAY,
    REC_WAIT_NCHF_UPDATE,
    REC_WAIT_NCHF_RELEASE,
    REC_WAIT_PFCP_QUERY,
    REC_WAIT_PFCP_DELETE,
} rec_wait_e;

typedef struct rec_ctx_s {
    struct rec_ctx_s *next;
    char session_id[65];
    smf_nchf_recovery_meta_t meta;
    smf_journal_op_t record;
    ogs_pfcp_node_t *node;
    bool active;
    bool finished;
    rec_wait_e wait_kind;
    int pfcp_phase; /* 1 query+gate, 2 delete */
    char waiting_op_id[65];
} rec_ctx_t;

static rec_ctx_t *g_ctxs = NULL;
#define SMF_RECOVERY_MAX_ATTEMPTS 8

static uint64_t rec_sat_add(uint64_t a, uint64_t b)
{
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

static void rec_make_record_id(const char *session_id, char out[65])
{
    smf_nchf_recovery_make_op_id(session_id, SMF_JOP_RECOVERY, 0, out);
}

static void rec_record_base(rec_ctx_t *ctx)
{
    smf_journal_op_t *r = &ctx->record;
    const smf_nchf_recovery_meta_t *m = &ctx->meta;

    memset(r, 0, sizeof(*r));
    r->schema_version = SMF_JOURNAL_SCHEMA_VERSION;
    rec_make_record_id(ctx->session_id, r->op_id);
    r->op_type = SMF_JOP_RECOVERY;
    r->state = SMF_JOP_STATE_RECOVERY_REQUIRED;
    ogs_cpystrn(r->charging_session_id, ctx->session_id,
            sizeof(r->charging_session_id));
    ogs_cpystrn(r->subscriber_ref, m->subscriber_ref,
            sizeof(r->subscriber_ref));
    r->psi = m->psi;
    ogs_cpystrn(r->dnn, m->dnn, sizeof(r->dnn));
    ogs_cpystrn(r->charging_path, "nchf", sizeof(r->charging_path));
    ogs_cpystrn(r->session_state, "recovery", sizeof(r->session_state));
    ogs_cpystrn(r->ref, m->ref, sizeof(r->ref));
    ogs_cpystrn(r->producer_id, m->producer_id, sizeof(r->producer_id));
    ogs_cpystrn(r->target_apiroot, m->target_apiroot,
            sizeof(r->target_apiroot));
    ogs_cpystrn(r->api_version, m->api_version[0] ? m->api_version : "v3",
            sizeof(r->api_version));
    r->charging_id = m->charging_id;
    r->urr_id = m->urr_id;
    r->pfcp_cp_seid = m->pfcp_cp_seid;
    r->pfcp_up_seid = m->pfcp_up_seid;
    ogs_cpystrn(r->pfcp_node_addr, m->pfcp_node_addr,
            sizeof(r->pfcp_node_addr));
    r->pfcp_upf_recovery = m->pfcp_upf_recovery;
    r->pfcp_assoc_generation = m->pfcp_assoc_generation;
    r->pfcp_node_id_type = m->pfcp_node_id_type;
    ogs_cpystrn(r->pfcp_node_id_value, m->pfcp_node_id_value,
            sizeof(r->pfcp_node_id_value));
    r->pfcp_cp_node_id_type = m->pfcp_cp_node_id_type;
    ogs_cpystrn(r->pfcp_cp_node_id_value, m->pfcp_cp_node_id_value,
            sizeof(r->pfcp_cp_node_id_value));
    r->pfcp_ul_far_id = m->pfcp_ul_far_id;
    r->pfcp_dl_far_id = m->pfcp_dl_far_id;
    ogs_cpystrn(r->pfcp_op_id, r->op_id, sizeof(r->pfcp_op_id));
    r->recovery_stage = SMF_JOP_REC_STAGE_STARTED;
    r->recovery_class = SMF_JOP_REC_CLASS_NONE;
    r->created_at = (uint64_t)time(NULL);
    r->updated_at = r->created_at;
}

static void rec_merge_meta(rec_ctx_t *ctx)
{
    smf_journal_op_t *r = &ctx->record;
    const smf_nchf_recovery_meta_t *m = &ctx->meta;

    if (!r->subscriber_ref[0])
        ogs_cpystrn(r->subscriber_ref, m->subscriber_ref,
                sizeof(r->subscriber_ref));
    if (!r->psi)
        r->psi = m->psi;
    if (!r->dnn[0])
        ogs_cpystrn(r->dnn, m->dnn, sizeof(r->dnn));
    if (!r->ref[0])
        ogs_cpystrn(r->ref, m->ref, sizeof(r->ref));
    if (!r->producer_id[0])
        ogs_cpystrn(r->producer_id, m->producer_id,
                sizeof(r->producer_id));
    if (!r->target_apiroot[0])
        ogs_cpystrn(r->target_apiroot, m->target_apiroot,
                sizeof(r->target_apiroot));
    if (!r->charging_id)
        r->charging_id = m->charging_id;
    if (!r->urr_id)
        r->urr_id = m->urr_id;
    if (!r->pfcp_cp_seid)
        r->pfcp_cp_seid = m->pfcp_cp_seid;
    if (!r->pfcp_up_seid)
        r->pfcp_up_seid = m->pfcp_up_seid;
    if (!r->pfcp_node_addr[0])
        ogs_cpystrn(r->pfcp_node_addr, m->pfcp_node_addr,
                sizeof(r->pfcp_node_addr));
    if (!r->pfcp_upf_recovery)
        r->pfcp_upf_recovery = m->pfcp_upf_recovery;
    if (!r->pfcp_assoc_generation)
        r->pfcp_assoc_generation = m->pfcp_assoc_generation;
    if (!r->pfcp_node_id_type)
        r->pfcp_node_id_type = m->pfcp_node_id_type;
    if (!r->pfcp_node_id_value[0])
        ogs_cpystrn(r->pfcp_node_id_value, m->pfcp_node_id_value,
                sizeof(r->pfcp_node_id_value));
    if (!r->pfcp_cp_node_id_type)
        r->pfcp_cp_node_id_type = m->pfcp_cp_node_id_type;
    if (!r->pfcp_cp_node_id_value[0])
        ogs_cpystrn(r->pfcp_cp_node_id_value, m->pfcp_cp_node_id_value,
                sizeof(r->pfcp_cp_node_id_value));
    if (!r->pfcp_ul_far_id)
        r->pfcp_ul_far_id = m->pfcp_ul_far_id;
    if (!r->pfcp_dl_far_id)
        r->pfcp_dl_far_id = m->pfcp_dl_far_id;
    if (!r->pfcp_op_id[0])
        ogs_cpystrn(r->pfcp_op_id, r->op_id, sizeof(r->pfcp_op_id));
}

static bool rec_save(rec_ctx_t *ctx)
{
    ctx->record.updated_at = (uint64_t)time(NULL);
    if (!smf_charging_journal_append(&ctx->record)) {
        ogs_error("[recovery] journal append failed session=%s op=%s",
                ctx->session_id, ctx->record.op_id);
        return false;
    }
    return true;
}

static void rec_set_state(rec_ctx_t *ctx, uint32_t stage, uint32_t cls,
        uint32_t state, const char *note)
{
    ctx->record.recovery_stage = stage;
    ctx->record.recovery_class = cls;
    ctx->record.state = state;
    if (note)
        ogs_cpystrn(ctx->record.outcome_note, note,
                sizeof(ctx->record.outcome_note));
    (void)rec_save(ctx);
}

static void rec_free(rec_ctx_t *ctx)
{
    rec_ctx_t **pp = &g_ctxs;
    while (*pp) {
        if (*pp == ctx) {
            *pp = ctx->next;
            break;
        }
        pp = &(*pp)->next;
    }
    ogs_free(ctx);
}

static void rec_finish(rec_ctx_t *ctx)
{
    ctx->finished = true;
    ctx->active = false;
    rec_free(ctx);
}

static void rec_unresolve(rec_ctx_t *ctx, uint32_t cls, const char *note)
{
    ctx->record.pfcp_pending = 0;
    ctx->record.recovery_financial_settled = false;
    rec_set_state(ctx, SMF_JOP_REC_STAGE_UNRESOLVED, cls,
            SMF_JOP_STATE_UNRESOLVED, note);
    ogs_error("[recovery] UNRESOLVED session=%s class=%u note=%s "
              "ref=%s reserved_exposure=unresolved",
            ctx->session_id, cls, note ? note : "",
            ctx->record.ref[0] ? ctx->record.ref : "-");
    ctx->finished = true;
    ctx->active = false;
}

static void rec_format_node_id(const ogs_pfcp_node_id_t *nid,
        uint32_t *type_out, char *value, size_t size)
{
    char tmp[128] = {0};
    size_t i;

    if (!type_out || !value || !size)
        return;
    value[0] = '\0';
    *type_out = 0;
    if (!nid)
        return;
    *type_out = nid->type;
    switch (nid->type) {
    case OGS_PFCP_NODE_ID_IPV4:
        if (inet_ntop(AF_INET, &nid->addr, tmp, sizeof(tmp)))
            ogs_cpystrn(value, tmp, size);
        break;
    case OGS_PFCP_NODE_ID_IPV6:
        if (inet_ntop(AF_INET6, nid->addr6, tmp, sizeof(tmp)))
            ogs_cpystrn(value, tmp, size);
        break;
    case OGS_PFCP_NODE_ID_FQDN:
    {
        char decoded[OGS_MAX_FQDN_LEN + 1];
        int flen = (int)strlen(nid->fqdn);
        int dlen = flen > 0 ? ogs_fqdn_parse(decoded, nid->fqdn, flen) : -1;

        if (dlen > 0 && dlen < (int)sizeof(decoded)) {
            decoded[dlen] = '\0';
            ogs_cpystrn(tmp, decoded, sizeof(tmp));
        } else {
            ogs_cpystrn(tmp, nid->fqdn, sizeof(tmp));
        }
        for (i = 0; tmp[i]; i++)
            tmp[i] = (char)tolower((unsigned char)tmp[i]);
        ogs_cpystrn(value, tmp, size);
        break;
    }
    default:
        break;
    }
}

static void rec_current_upf_identity(const rec_ctx_t *ctx,
        uint32_t *type_out, char *value, size_t size)
{
    if (!ctx || !ctx->node) {
        if (type_out)
            *type_out = 0;
        if (value && size)
            value[0] = '\0';
        return;
    }
    rec_format_node_id(&ctx->node->node_id, type_out, value, size);
}

static void rec_current_smf_identity(uint32_t *type_out, char *value,
        size_t size)
{
    ogs_pfcp_node_id_t nid;
    int len = 0;

    if (type_out)
        *type_out = 0;
    if (value && size)
        value[0] = '\0';
    if (ogs_pfcp_sockaddr_to_node_id(&nid, &len) == OGS_OK)
        rec_format_node_id(&nid, type_out, value, size);
}

static bool rec_stored_node_value_matches(uint32_t type,
        const char *stored, const char *current)
{
    char decoded[OGS_MAX_FQDN_LEN + 1];
    int len, dlen, i;

    if (!strcmp(stored, current))
        return true;
    if (type != OGS_PFCP_NODE_ID_FQDN || !stored[0] ||
            (unsigned char)stored[0] >= 64)
        return false;
    len = (int)strlen(stored);
    dlen = ogs_fqdn_parse(decoded, stored, len);
    if (dlen <= 0 || dlen >= (int)sizeof(decoded))
        return false;
    decoded[dlen] = '\0';
    for (i = 0; decoded[i]; i++)
        decoded[i] = (char)tolower((unsigned char)decoded[i]);
    return strcmp(decoded, current) == 0;
}

static uint32_t rec_identity_failure(const rec_ctx_t *ctx, bool *legacy)
{
    uint32_t upf_type = 0, cp_type = 0;
    char upf_value[128] = {0}, cp_value[128] = {0};
    const smf_journal_op_t *r = &ctx->record;

    if (legacy)
        *legacy = false;
    if (!r->pfcp_node_id_value[0]) {
        if (legacy)
            *legacy = true;
        return 0; /* old v2 record: endpoint + generation fallback */
    }
    rec_current_upf_identity(ctx, &upf_type, upf_value, sizeof(upf_value));
    if (upf_type != r->pfcp_node_id_type ||
            !rec_stored_node_value_matches(upf_type,
                r->pfcp_node_id_value, upf_value))
        return SMF_JOP_REC_CLASS_UPF_IDENTITY_MISMATCH;
    if (r->pfcp_cp_node_id_value[0]) {
        rec_current_smf_identity(&cp_type, cp_value, sizeof(cp_value));
        if (cp_type != r->pfcp_cp_node_id_type ||
                !rec_stored_node_value_matches(cp_type,
                    r->pfcp_cp_node_id_value, cp_value))
            return SMF_JOP_REC_CLASS_RECOVERY_OWNER_MISMATCH;
    }
    if (r->pfcp_assoc_generation && ctx->node &&
            ctx->node->remote_recovery &&
            r->pfcp_assoc_generation != ctx->node->remote_recovery)
        return SMF_JOP_REC_CLASS_UPF_RESTARTED;
    return 0;
}

static bool rec_node_matches(ogs_pfcp_node_t *node, const char *stored)
{
    const char *cur;

    if (!stored || !stored[0])
        return true;
    if (!node || !node->addr_list)
        return false;
    cur = ogs_sockaddr_to_string_static(node->addr_list);
    return cur && !strcmp(cur, stored);
}

static bool rec_node_associated(rec_ctx_t *ctx)
{
    if (!ctx->node)
        return false;
    return OGS_FSM_CHECK(&ctx->node->sm, smf_pfcp_state_associated);
}

static void rec_refresh_meta(rec_ctx_t *ctx)
{
    smf_nchf_recovery_meta_t fresh;

    if (smf_nchf_recovery_meta(ctx->session_id, &fresh)) {
        smf_nchf_recovery_meta_t old = ctx->meta;
        ctx->meta = fresh;
        if (!ctx->meta.pfcp_cp_seid)
            ctx->meta.pfcp_cp_seid = old.pfcp_cp_seid;
        if (!ctx->meta.pfcp_up_seid)
            ctx->meta.pfcp_up_seid = old.pfcp_up_seid;
        if (!ctx->meta.pfcp_node_addr[0])
            ogs_cpystrn(ctx->meta.pfcp_node_addr, old.pfcp_node_addr,
                    sizeof(ctx->meta.pfcp_node_addr));
        if (!ctx->meta.urr_id)
            ctx->meta.urr_id = old.urr_id;
        if (!ctx->meta.pfcp_ul_far_id)
            ctx->meta.pfcp_ul_far_id = old.pfcp_ul_far_id;
        if (!ctx->meta.pfcp_dl_far_id)
            ctx->meta.pfcp_dl_far_id = old.pfcp_dl_far_id;
        if (!ctx->meta.pfcp_upf_recovery)
            ctx->meta.pfcp_upf_recovery = old.pfcp_upf_recovery;
        if (!ctx->meta.pfcp_assoc_generation)
            ctx->meta.pfcp_assoc_generation = old.pfcp_assoc_generation;
        if (!ctx->meta.pfcp_node_id_type)
            ctx->meta.pfcp_node_id_type = old.pfcp_node_id_type;
        if (!ctx->meta.pfcp_node_id_value[0])
            ogs_cpystrn(ctx->meta.pfcp_node_id_value,
                    old.pfcp_node_id_value,
                    sizeof(ctx->meta.pfcp_node_id_value));
        if (!ctx->meta.pfcp_cp_node_id_type)
            ctx->meta.pfcp_cp_node_id_type = old.pfcp_cp_node_id_type;
        if (!ctx->meta.pfcp_cp_node_id_value[0])
            ogs_cpystrn(ctx->meta.pfcp_cp_node_id_value,
                    old.pfcp_cp_node_id_value,
                    sizeof(ctx->meta.pfcp_cp_node_id_value));
        rec_merge_meta(ctx);
    }
}

static bool rec_op_pending(const smf_journal_op_t *op)
{
    return op->state == SMF_JOP_STATE_PREPARED ||
        op->state == SMF_JOP_STATE_DISPATCHED ||
        op->state == SMF_JOP_STATE_OUTCOME_UNKNOWN ||
        op->state == SMF_JOP_STATE_RECOVERY_REQUIRED;
}

static bool rec_find_pending(const char *session_id, bool release,
        smf_journal_op_t *out)
{
    smf_journal_op_t *all;
    size_t count = 0, i;
    bool found = false;

    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (strcmp(op->charging_session_id, session_id))
            continue;
        if (op->release_handoff_version == SMF_RELEASE_HANDOFF_VERSION)
            continue;
        if (release) {
            if (op->op_type != SMF_JOP_RELEASE || !rec_op_pending(op))
                continue;
        } else {
            if ((op->op_type != SMF_JOP_CREATE &&
                 op->op_type != SMF_JOP_UPDATE) || !rec_op_pending(op))
                continue;
        }
        if (!found || op->seq > out->seq)
            *out = *op;
        found = true;
    }
    smf_charging_journal_free_ops(all);
    return found;
}

static bool rec_mark_op_completed(const char *op_id, const char *note)
{
    smf_journal_op_t op;

    if (!smf_charging_journal_get(op_id, &op))
        return false;
    if (op.state == SMF_JOP_STATE_COMPLETED)
        return true;
    op.state = SMF_JOP_STATE_COMPLETED;
    op.last_confirmed_seq = op.seq;
    op.pfcp_applied = true;
    op.updated_at = (uint64_t)time(NULL);
    if (note)
        ogs_cpystrn(op.outcome_note, note, sizeof(op.outcome_note));
    return smf_charging_journal_append(&op);
}

static void rec_query_ref(const rec_ctx_t *ctx, uint8_t out[8])
{
    size_t i;
    const char *id = ctx->record.op_id;

    for (i = 0; i < 8; i++)
        out[i] = (uint8_t)id[i];
}

static ogs_pkbuf_t *rec_build_query_gate(rec_ctx_t *ctx)
{
    ogs_pfcp_message_t *msg;
    ogs_pfcp_session_modification_request_t *req;
    ogs_pkbuf_t *pkbuf;
    uint32_t fars[2];
    int nfars = 0;
    uint8_t ref[8];

    msg = ogs_calloc(1, sizeof(*msg));
    if (!msg)
        return NULL;
    req = &msg->pfcp_session_modification_request;

    if (ctx->meta.pfcp_ul_far_id) {
        fars[nfars++] = ctx->meta.pfcp_ul_far_id;
    }
    if (ctx->meta.pfcp_dl_far_id &&
            ctx->meta.pfcp_dl_far_id != ctx->meta.pfcp_ul_far_id) {
        fars[nfars++] = ctx->meta.pfcp_dl_far_id;
    }
    for (int i = 0; i < nfars; i++) {
        req->update_far[i].presence = 1;
        req->update_far[i].far_id.presence = 1;
        req->update_far[i].far_id.u32 = fars[i];
        req->update_far[i].apply_action.presence = 1;
        req->update_far[i].apply_action.u16 = OGS_PFCP_APPLY_ACTION_DROP;
    }

    req->query_urr.presence = 1;
    req->query_urr.urr_id.presence = 1;
    req->query_urr.urr_id.u32 = ctx->meta.urr_id;

    rec_query_ref(ctx, ref);
    req->query_urr_reference.presence = 1;
    req->query_urr_reference.data = ref;
    req->query_urr_reference.len = sizeof(ref);

    msg->h.type = OGS_PFCP_SESSION_MODIFICATION_REQUEST_TYPE;
    pkbuf = ogs_pfcp_build_msg(msg);
    ogs_free(msg);
    return pkbuf;
}

static void rec_pfcp_timeout(ogs_pfcp_xact_t *xact, void *data);

static bool rec_send_pfcp_query(rec_ctx_t *ctx)
{
    ogs_pkbuf_t *pkbuf;
    ogs_pfcp_header_t h;
    ogs_pfcp_xact_t *xact;
    int rv;

    pkbuf = rec_build_query_gate(ctx);
    if (!pkbuf)
        return false;
    memset(&h, 0, sizeof(h));
    h.type = OGS_PFCP_SESSION_MODIFICATION_REQUEST_TYPE;
    h.seid = ctx->meta.pfcp_up_seid;

    xact = ogs_pfcp_xact_local_create(ctx->node, rec_pfcp_timeout, ctx);
    if (!xact) {
        ogs_pkbuf_free(pkbuf);
        return false;
    }
    xact->local_seid = ctx->meta.pfcp_cp_seid;
    xact->app_recovery = 1;
    xact->data = ctx;

    rv = ogs_pfcp_xact_update_tx(xact, &h, pkbuf);
    if (rv != OGS_OK)
        return false;
    rv = ogs_pfcp_xact_commit(xact);
    return rv == OGS_OK;
}

static bool rec_send_pfcp_delete(rec_ctx_t *ctx)
{
    ogs_pfcp_message_t *msg;
    ogs_pkbuf_t *pkbuf;
    ogs_pfcp_header_t h;
    ogs_pfcp_xact_t *xact;
    int rv;

    msg = ogs_calloc(1, sizeof(*msg));
    if (!msg)
        return false;
    msg->h.type = OGS_PFCP_SESSION_DELETION_REQUEST_TYPE;
    pkbuf = ogs_pfcp_build_msg(msg);
    ogs_free(msg);
    if (!pkbuf)
        return false;

    memset(&h, 0, sizeof(h));
    h.type = OGS_PFCP_SESSION_DELETION_REQUEST_TYPE;
    h.seid = ctx->meta.pfcp_up_seid;

    xact = ogs_pfcp_xact_local_create(ctx->node, rec_pfcp_timeout, ctx);
    if (!xact) {
        ogs_pkbuf_free(pkbuf);
        return false;
    }
    xact->local_seid = ctx->meta.pfcp_cp_seid;
    xact->app_recovery = 1;
    xact->data = ctx;
    rv = ogs_pfcp_xact_update_tx(xact, &h, pkbuf);
    if (rv != OGS_OK)
        return false;
    rv = ogs_pfcp_xact_commit(xact);
    return rv == OGS_OK;
}

static bool rec_seqn_seen(const rec_ctx_t *ctx, uint32_t seqn)
{
    const smf_nchf_recovery_meta_t *m = &ctx->meta;
    uint32_t generation = m->pfcp_assoc_generation ?
        m->pfcp_assoc_generation : m->pfcp_upf_recovery;

    if (ctx->record.pfcp_ur_seqn_valid) {
        if (seqn == ctx->record.pfcp_ur_seqn ||
                (uint32_t)(ctx->record.pfcp_ur_seqn - seqn) <
                    0x80000000u)
            return true;
    }
    return smf_charging_journal_seqn_seen(ctx->session_id,
            m->pfcp_cp_seid, m->pfcp_up_seid,
            m->pfcp_node_id_type, m->pfcp_node_id_value,
            generation, m->urr_id, seqn);
}

typedef struct {
    bool present;
    uint64_t ul;
    uint64_t dl;
    bool new_seqn_valid;
    uint32_t new_seqn;
} rec_usage_sum_t;

static bool rec_parse_mod_usage(rec_ctx_t *ctx,
        ogs_pfcp_session_modification_response_t *rsp,
        rec_usage_sum_t *sum)
{
    unsigned int i;
    uint32_t urr_id = ctx->meta.urr_id;

    memset(sum, 0, sizeof(*sum));
    for (i = 0; i < OGS_ARRAY_SIZE(rsp->usage_report); i++) {
        ogs_pfcp_tlv_usage_report_session_modification_response_t *ur =
            &rsp->usage_report[i];
        ogs_pfcp_volume_measurement_t vol;
        bool seen = false;
        int16_t decoded;

        if (!ur->presence)
            break;
        if (!ur->urr_id.presence)
            continue;
        if (urr_id && ur->urr_id.u32 != urr_id)
            continue;
        if (!ur->volume_measurement.presence)
            continue;
        decoded = ogs_pfcp_parse_volume_measurement(
                &vol, &ur->volume_measurement);
        if (decoded != ur->volume_measurement.len) {
            ogs_error("[recovery] invalid volume measurement in Query URR");
            return false;
        }
        if (ur->ur_seqn.presence)
            seen = rec_seqn_seen(ctx, ur->ur_seqn.u32);
        if (seen) {
            ogs_info("[recovery] session=%s skipping already-durable "
                     "UR-SEQN=%u report in Query URR response",
                    ctx->session_id, ur->ur_seqn.u32);
            sum->present = true;
            continue;
        }
        if (vol.ulvol)
            sum->ul = rec_sat_add(sum->ul, vol.uplink_volume);
        if (vol.dlvol)
            sum->dl = rec_sat_add(sum->dl, vol.downlink_volume);
        sum->present = true;
        if (ur->ur_seqn.presence) {
            if (!sum->new_seqn_valid ||
                    (uint32_t)(ur->ur_seqn.u32 - sum->new_seqn) <
                        0x80000000u) {
                sum->new_seqn_valid = true;
                sum->new_seqn = ur->ur_seqn.u32;
            }
        }
    }
    return true;
}

static bool rec_parse_delete_usage(rec_ctx_t *ctx,
        ogs_pfcp_session_deletion_response_t *rsp,
        rec_usage_sum_t *sum)
{
    unsigned int i;
    uint32_t urr_id = ctx->meta.urr_id;

    memset(sum, 0, sizeof(*sum));
    for (i = 0; i < OGS_ARRAY_SIZE(rsp->usage_report); i++) {
        ogs_pfcp_tlv_usage_report_session_deletion_response_t *ur =
            &rsp->usage_report[i];
        ogs_pfcp_volume_measurement_t vol;
        bool seen = false;
        int16_t decoded;

        if (!ur->presence)
            break;
        if (!ur->urr_id.presence)
            continue;
        if (urr_id && ur->urr_id.u32 != urr_id)
            continue;
        if (!ur->volume_measurement.presence)
            continue;
        decoded = ogs_pfcp_parse_volume_measurement(
                &vol, &ur->volume_measurement);
        if (decoded != ur->volume_measurement.len)
            return false;
        if (ur->ur_seqn.presence)
            seen = rec_seqn_seen(ctx, ur->ur_seqn.u32);
        if (seen) {
            ogs_info("[recovery] session=%s skipping already-durable "
                     "UR-SEQN=%u report in deletion response",
                    ctx->session_id, ur->ur_seqn.u32);
            sum->present = true;
            continue;
        }
        if (vol.ulvol)
            sum->ul = rec_sat_add(sum->ul, vol.uplink_volume);
        if (vol.dlvol)
            sum->dl = rec_sat_add(sum->dl, vol.downlink_volume);
        sum->present = true;
        if (ur->ur_seqn.presence) {
            if (!sum->new_seqn_valid ||
                    (uint32_t)(ur->ur_seqn.u32 - sum->new_seqn) <
                        0x80000000u) {
                sum->new_seqn_valid = true;
                sum->new_seqn = ur->ur_seqn.u32;
            }
        }
    }
    return true;
}

static void rec_plan_update_after_volume(rec_ctx_t *ctx,
        uint64_t used, uint64_t ul_cum, uint64_t dl_cum)
{
    rec_refresh_meta(ctx);
    ctx->record.seq = ctx->meta.max_seq + 1;
    smf_nchf_recovery_make_op_id(ctx->session_id, SMF_JOP_UPDATE,
            ctx->record.seq, ctx->record.recovery_update_op_id);
    ctx->record.recovery_stage = SMF_JOP_REC_STAGE_USAGE_PERSISTED;
    ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
    ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
    ogs_cpystrn(ctx->record.outcome_note, "query_usage_persisted",
            sizeof(ctx->record.outcome_note));
    (void)rec_save(ctx);
    ogs_info("[recovery] session=%s recovered ul=%llu dl=%llu "
             "cumulative_ul=%llu cumulative_dl=%llu update_seq=%u",
            ctx->session_id,
            (unsigned long long)ctx->record.recovered_ul_octets,
            (unsigned long long)ctx->record.recovered_dl_octets,
            (unsigned long long)ul_cum, (unsigned long long)dl_cum,
            ctx->record.seq);
}

static bool rec_find_release_response_persisted(const char *session_id,
        smf_journal_op_t *out)
{
    smf_journal_op_t *all;
    size_t count = 0, i;
    bool found = false;

    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        if (op->op_type != SMF_JOP_RELEASE)
            continue;
        if (strcmp(op->charging_session_id, session_id))
            continue;
        if (op->state == SMF_JOP_STATE_RESPONSE_RECEIVED) {
            *out = *op;
            found = true;
        }
    }
    smf_charging_journal_free_ops(all);
    return found;
}

static void rec_finalize_response_known_ops(rec_ctx_t *ctx)
{
    smf_journal_op_t *all;
    size_t count = 0, i;

    all = smf_charging_journal_get_all(&count);
    if (!all)
        return;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY ||
                op->op_type == SMF_JOP_RELEASE)
            continue;
        if (strcmp(op->charging_session_id, ctx->session_id))
            continue;
        if (op->state == SMF_JOP_STATE_RESPONSE_RECEIVED ||
                op->state == SMF_JOP_STATE_PFCP_APPLIED) {
            op->state = SMF_JOP_STATE_COMPLETED;
            op->last_confirmed_seq = op->seq;
            op->pfcp_applied = true;
            op->updated_at = (uint64_t)time(NULL);
            ogs_cpystrn(op->outcome_note,
                    "recovery_response_persisted_settled",
                    sizeof(op->outcome_note));
            (void)smf_charging_journal_append(op);
        }
    }
    smf_charging_journal_free_ops(all);
}

static void rec_advance(rec_ctx_t *ctx);

static void rec_pfcp_timeout(ogs_pfcp_xact_t *xact, void *data)
{
    rec_ctx_t *ctx = data;

    (void)xact;
    if (!ctx || ctx->finished)
        return;
    if (ctx->pfcp_phase == 1) {
        rec_set_state(ctx, SMF_JOP_REC_STAGE_QUERY_PENDING,
                SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                SMF_JOP_STATE_RECOVERY_REQUIRED, "pfcp_query_timeout");
    } else {
        rec_set_state(ctx, SMF_JOP_REC_STAGE_DELETE_PENDING,
                SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                SMF_JOP_STATE_RECOVERY_REQUIRED, "pfcp_delete_timeout");
    }
    ctx->record.pfcp_pending = 0;
    (void)rec_save(ctx);
    rec_finish(ctx);
}

static bool rec_record_terminal(const smf_journal_op_t *r)
{
    return r->state == SMF_JOP_STATE_COMPLETED ||
        r->state == SMF_JOP_STATE_UNRESOLVED;
}

static bool rec_session_has_active_handoff(const char *session_id)
{
    smf_journal_op_t *all;
    size_t count = 0, i;
    bool found = false;

    if (!session_id || !session_id[0])
        return false;
    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        if (op->op_type != SMF_JOP_RELEASE)
            continue;
        if (strcmp(op->charging_session_id, session_id))
            continue;
        /* Any durable Release handoff (pending, review, exhausted or
         * unresolved) owns this session's terminal disposition; generic
         * recovery must not create a new cleanup Release to bypass it. */
        if (op->release_handoff_version == SMF_RELEASE_HANDOFF_VERSION) {
            found = true;
            break;
        }
    }
    smf_charging_journal_free_ops(all);
    return found;
}

static void rec_advance(rec_ctx_t *ctx)
{
    if (!ctx || ctx->finished)
        return;

    if (rec_session_has_active_handoff(ctx->session_id)) {
        ogs_info("[recovery] session=%s release handoff owns delivery; "
                 "generic recovery paused", ctx->session_id);
        ogs_cpystrn(ctx->record.outcome_note, "release_handoff_pending",
                sizeof(ctx->record.outcome_note));
        (void)rec_save(ctx);
        rec_finish(ctx);
        return;
    }

    for (;;) {
        smf_journal_op_t op;
        bool has_release_pending, has_other_pending;

        rec_refresh_meta(ctx);
        if (ctx->record.recovery_attempts >= SMF_RECOVERY_MAX_ATTEMPTS &&
                ctx->record.state != SMF_JOP_STATE_COMPLETED &&
                ctx->record.state != SMF_JOP_STATE_UNRESOLVED) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_RETRY_EXHAUSTED,
                    "recovery_retry_limit_exceeded");
            rec_finish(ctx);
            return;
        }

        switch (ctx->record.recovery_stage) {
        case SMF_JOP_REC_STAGE_STARTED:
        case SMF_JOP_REC_STAGE_REPLAY_NCHF:
            if (!rec_node_associated(ctx)) {
                rec_set_state(ctx, ctx->record.recovery_stage,
                        SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "association_unavailable");
                rec_finish(ctx);
                return;
            }
            {
                bool legacy = false;
                uint32_t idfail = rec_identity_failure(ctx, &legacy);
                if (legacy) {
                    ogs_warn("[recovery] legacy v2 identity fallback "
                             "session=%s (node-id fields absent)",
                            ctx->session_id);
                }
                if (idfail) {
                    rec_unresolve(ctx, idfail,
                            idfail == SMF_JOP_REC_CLASS_UPF_RESTARTED ?
                                "upf_association_generation_changed" :
                                idfail == SMF_JOP_REC_CLASS_RECOVERY_OWNER_MISMATCH ?
                                "recovery_owner_mismatch" :
                                "upf_identity_mismatch");
                    rec_finish(ctx);
                    return;
                }
            }
            if (ctx->meta.pfcp_upf_recovery &&
                    ctx->node->remote_recovery &&
                    ctx->meta.pfcp_upf_recovery !=
                        ctx->node->remote_recovery) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_UPF_RESTARTED,
                        "upf_restarted_usage_lost");
                rec_finish(ctx);
                return;
            }
            rec_finalize_response_known_ops(ctx);
            if (rec_find_release_response_persisted(
                        ctx->session_id, &op)) {
                smf_journal_op_t cur;
                bool local_pending = false;

                if (smf_nchf_release_is_trusted_receipt(&op)) {
                    if (!smf_nchf_recovery_complete_receipt(&op,
                                "recovery_release_completed")) {
                        local_pending = true;
                    }
                    if (!smf_charging_journal_get(op.op_id, &cur) ||
                            cur.state != SMF_JOP_STATE_COMPLETED ||
                            !smf_charging_journal_op_confirmed(cur.op_id))
                        local_pending = true;
                } else {
                    if (!rec_mark_op_completed(op.op_id,
                                "recovery_release_response_persisted"))
                        local_pending = true;
                    if (!smf_charging_journal_get(op.op_id, &cur) ||
                            cur.state != SMF_JOP_STATE_COMPLETED ||
                            !smf_charging_journal_op_confirmed(cur.op_id))
                        local_pending = true;
                }
                if (local_pending) {
                    ogs_warn("[recovery] trusted Release receipt op=%s "
                             "awaits local terminal persistence; no "
                             "settlement/teardown marker",
                            op.op_id);
                    return;
                }
                if (!smf_nchf_local_finalize_session(ctx->session_id)) {
                    ogs_warn("[recovery] Release local finalize pending "
                             "session=%s", ctx->session_id);
                    return;
                }
                ctx->record.recovery_financial_settled = true;
                ctx->record.recovery_final_usage_frozen = true;
                ctx->record.recovery_release_op_id[0] = '\0';
                ogs_cpystrn(ctx->record.recovery_release_op_id,
                        op.op_id,
                        sizeof(ctx->record.recovery_release_op_id));
                ctx->record.last_confirmed_seq = op.seq;
                ctx->record.recovery_stage =
                    SMF_JOP_REC_STAGE_DELETE_PENDING;
                ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
                ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
                ogs_cpystrn(ctx->record.outcome_note,
                        "release_response_persisted_cleanup",
                        sizeof(ctx->record.outcome_note));
                (void)rec_save(ctx);
                continue;
            }
            has_release_pending = rec_find_pending(
                    ctx->session_id, true, &op);
            if (has_release_pending) {
                ctx->record.recovery_stage =
                    SMF_JOP_REC_STAGE_RELEASE_PENDING;
                ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
                ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
                ctx->record.last_confirmed_seq = op.seq;
                ogs_cpystrn(ctx->record.recovery_release_op_id,
                        op.op_id,
                        sizeof(ctx->record.recovery_release_op_id));
                ogs_cpystrn(ctx->record.outcome_note,
                        "replay_pending_release",
                        sizeof(ctx->record.outcome_note));
                (void)rec_save(ctx);
                if (!smf_nchf_recovery_dispatch(&op)) {
                    rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "release_dispatch_failed");
                    rec_finish(ctx);
                    return;
                }
                ctx->wait_kind = REC_WAIT_NCHF_RELEASE;
                ogs_cpystrn(ctx->waiting_op_id, op.op_id,
                        sizeof(ctx->waiting_op_id));
                return;
            }
            has_other_pending = rec_find_pending(
                    ctx->session_id, false, &op);
            if (has_other_pending) {
                ctx->record.recovery_stage =
                    SMF_JOP_REC_STAGE_REPLAY_NCHF;
                ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
                ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
                ogs_cpystrn(ctx->record.outcome_note,
                        "replay_pending_operation",
                        sizeof(ctx->record.outcome_note));
                (void)rec_save(ctx);
                if (!smf_nchf_recovery_dispatch(&op)) {
                    rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "replay_dispatch_failed");
                    rec_finish(ctx);
                    return;
                }
                ctx->wait_kind = REC_WAIT_NCHF_REPLAY;
                ogs_cpystrn(ctx->waiting_op_id, op.op_id,
                        sizeof(ctx->waiting_op_id));
                return;
            }
            /* No pending Nchf op: send Query URR + drop gate. */
            ctx->record.recovery_stage =
                SMF_JOP_REC_STAGE_QUERY_PENDING;
            ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
            ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
            ctx->record.pfcp_tx_state = 1;
            ctx->record.pfcp_pending = 1;
            ctx->record.recovery_attempts++;
            ogs_cpystrn(ctx->record.outcome_note, "query_gate_dispatch",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            smf_test_failpoint("before-recovery-query-send");
            if (!rec_send_pfcp_query(ctx)) {
                rec_set_state(ctx, SMF_JOP_REC_STAGE_QUERY_PENDING,
                        SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "query_dispatch_failed");
                rec_finish(ctx);
                return;
            }
            ctx->wait_kind = REC_WAIT_PFCP_QUERY;
            ctx->pfcp_phase = 1;
            return;

        case SMF_JOP_REC_STAGE_QUERY_PENDING:
            if (!rec_node_associated(ctx)) {
                rec_set_state(ctx, SMF_JOP_REC_STAGE_QUERY_PENDING,
                        SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "association_unavailable");
                rec_finish(ctx);
                return;
            }
            ctx->record.recovery_attempts++;
            ogs_cpystrn(ctx->record.outcome_note, "query_gate_retry",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            if (!rec_send_pfcp_query(ctx)) {
                rec_set_state(ctx, SMF_JOP_REC_STAGE_QUERY_PENDING,
                        SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "query_retry_dispatch_failed");
                rec_finish(ctx);
                return;
            }
            ctx->wait_kind = REC_WAIT_PFCP_QUERY;
            ctx->pfcp_phase = 1;
            return;

        case SMF_JOP_REC_STAGE_USAGE_PERSISTED:
        case SMF_JOP_REC_STAGE_UPDATE_PENDING:
            if (!ctx->record.recovery_update_op_id[0] ||
                    !ctx->record.seq) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                        "missing_recovery_update_plan");
                rec_finish(ctx);
                return;
            }
            if (smf_charging_journal_get(
                        ctx->record.recovery_update_op_id, &op)) {
                if (op.state == SMF_JOP_STATE_COMPLETED ||
                        op.state == SMF_JOP_STATE_RESPONSE_RECEIVED) {
                    if (op.state != SMF_JOP_STATE_COMPLETED)
                        (void)rec_mark_op_completed(op.op_id,
                                "recovery_update_settled");
                    ctx->record.recovery_financial_settled = true;
                    ctx->record.recovery_stage =
                        SMF_JOP_REC_STAGE_FINANCIAL_SETTLED;
                    ctx->record.recovery_class = SMF_JOP_REC_CLASS_RECOVERED;
                    ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
                    ogs_cpystrn(ctx->record.outcome_note,
                            "recovery_update_settled",
                            sizeof(ctx->record.outcome_note));
                    (void)rec_save(ctx);
                    smf_test_failpoint("after-update-settled");
                    continue;
                }
                if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE) {
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "recovery_update_rejected");
                    rec_finish(ctx);
                    return;
                }
                /* Pending/unknown: replay same immutable op. */
                if (!smf_nchf_recovery_dispatch(&op)) {
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "update_dispatch_failed");
                    rec_finish(ctx);
                    return;
                }
                ctx->wait_kind = REC_WAIT_NCHF_UPDATE;
                ogs_cpystrn(ctx->waiting_op_id, op.op_id,
                        sizeof(ctx->waiting_op_id));
                rec_set_state(ctx, SMF_JOP_REC_STAGE_UPDATE_PENDING,
                        SMF_JOP_REC_CLASS_UPF_ALIVE,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "recovery_update_pending");
                return;
            }
            rec_refresh_meta(ctx);
            {
                uint64_t used = rec_sat_add(
                        ctx->record.recovered_ul_octets,
                        ctx->record.recovered_dl_octets);
                uint64_t ul_cum = rec_sat_add(ctx->meta.last_ul_octets,
                        ctx->record.recovered_ul_octets);
                uint64_t dl_cum = rec_sat_add(ctx->meta.last_dl_octets,
                        ctx->record.recovered_dl_octets);

                if (ctx->record.recovered_ul_octets > 9007199254740991ULL ||
                        ctx->record.recovered_dl_octets > 9007199254740991ULL ||
                        ctx->record.recovered_ul_octets >
                            UINT64_MAX - ctx->record.recovered_dl_octets ||
                        used > 9007199254740991ULL) {
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED,
                            "persisted_usage_exceeds_supported_range");
                    rec_finish(ctx);
                    return;
                }
                if (!smf_nchf_recovery_prepare_update(ctx->session_id,
                            ctx->record.seq, used, ul_cum, dl_cum, &op)) {
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "update_plan_failed");
                    rec_finish(ctx);
                    return;
                }
            }
            if (!smf_nchf_recovery_dispatch(&op)) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                        "update_dispatch_failed");
                rec_finish(ctx);
                return;
            }
            ctx->wait_kind = REC_WAIT_NCHF_UPDATE;
            ogs_cpystrn(ctx->waiting_op_id, op.op_id,
                    sizeof(ctx->waiting_op_id));
            rec_set_state(ctx, SMF_JOP_REC_STAGE_UPDATE_PENDING,
                    SMF_JOP_REC_CLASS_UPF_ALIVE,
                    SMF_JOP_STATE_RECOVERY_REQUIRED,
                    "recovery_update_pending");
            return;

        case SMF_JOP_REC_STAGE_FINANCIAL_SETTLED:
        case SMF_JOP_REC_STAGE_DELETE_PENDING:
            if (ctx->record.recovery_pfcp_deleted) {
                ctx->record.recovery_stage =
                    SMF_JOP_REC_STAGE_PFCP_DELETED;
                (void)rec_save(ctx);
                continue;
            }
            if (!rec_node_associated(ctx)) {
                rec_set_state(ctx, SMF_JOP_REC_STAGE_DELETE_PENDING,
                        SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "association_unavailable");
                rec_finish(ctx);
                return;
            }
            ctx->record.recovery_stage =
                SMF_JOP_REC_STAGE_DELETE_PENDING;
            ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
            ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
            ctx->record.pfcp_tx_state = 3;
            ctx->record.pfcp_pending = 2;
            ogs_cpystrn(ctx->record.outcome_note, "pfcp_delete_dispatch",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            smf_test_failpoint("before-recovery-delete-send");
            if (!rec_send_pfcp_delete(ctx)) {
                rec_set_state(ctx, SMF_JOP_REC_STAGE_DELETE_PENDING,
                        SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                        SMF_JOP_STATE_RECOVERY_REQUIRED,
                        "pfcp_delete_dispatch_failed");
                rec_finish(ctx);
                return;
            }
            ctx->wait_kind = REC_WAIT_PFCP_DELETE;
            ctx->pfcp_phase = 2;
            return;

        case SMF_JOP_REC_STAGE_PFCP_DELETED:
        case SMF_JOP_REC_STAGE_RELEASE_PENDING:
            if (!ctx->record.recovery_release_op_id[0]) {
                uint32_t seq;
                rec_refresh_meta(ctx);
                seq = ctx->meta.max_seq + 1;
                ctx->record.last_confirmed_seq = seq;
                smf_nchf_recovery_make_op_id(ctx->session_id,
                        SMF_JOP_RELEASE, seq,
                        ctx->record.recovery_release_op_id);
                ctx->record.recovery_stage =
                    SMF_JOP_REC_STAGE_RELEASE_PENDING;
                ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
                ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
                ogs_cpystrn(ctx->record.outcome_note,
                        "recovery_release_plan",
                        sizeof(ctx->record.outcome_note));
                (void)rec_save(ctx);
            }
            if (smf_charging_journal_get(
                        ctx->record.recovery_release_op_id, &op)) {
                if (op.state == SMF_JOP_STATE_COMPLETED) {
                    if (!smf_charging_journal_op_confirmed(op.op_id)) {
                        ogs_warn("[recovery] Release op=%s COMPLETED is "
                                 "unconfirmed; waiting local persistence",
                                op.op_id);
                        return;
                    }
                    if (!smf_nchf_local_finalize_session(ctx->session_id)) {
                        ogs_warn("[recovery] Release local finalize pending "
                                 "session=%s", ctx->session_id);
                        return;
                    }
                    ctx->record.recovery_financial_settled = true;
                    ctx->record.recovery_final_usage_frozen = true;
                    ctx->record.recovery_pfcp_deleted = true;
                    rec_set_state(ctx, SMF_JOP_REC_STAGE_COMPLETED,
                            SMF_JOP_REC_CLASS_RECOVERED,
                            SMF_JOP_STATE_COMPLETED,
                            "recovery_completed");
                    smf_test_failpoint("after-recovery-complete");
                    ogs_info("[recovery] COMPLETED session=%s ref=%s",
                            ctx->session_id, ctx->record.ref);
                    rec_finish(ctx);
                    return;
                }
                if (smf_nchf_release_is_trusted_receipt(&op)) {
                    ogs_warn("[recovery] trusted Release receipt op=%s "
                             "session=%s; local completion only",
                            op.op_id, ctx->session_id);
                    (void)smf_nchf_recovery_complete_receipt(&op,
                            "release_completed");
                    ogs_cpystrn(ctx->record.outcome_note,
                            "release_receipt_local_completion_pending",
                            sizeof(ctx->record.outcome_note));
                    (void)rec_save(ctx);
                    rec_finish(ctx);
                    return;
                }
                if (op.release_handoff_version ==
                        SMF_RELEASE_HANDOFF_VERSION) {
                    if (op.state == SMF_JOP_STATE_HANDOFF_PENDING) {
                        ogs_info("[recovery] session=%s release handoff "
                                 "pending op=%s; waiting for handoff worker",
                                ctx->session_id, op.op_id);
                        ogs_cpystrn(ctx->record.outcome_note,
                                "release_handoff_pending",
                                sizeof(ctx->record.outcome_note));
                        (void)rec_save(ctx);
                        rec_finish(ctx);
                        return;
                    }
                    ctx->record.used = op.used;
                    ctx->record.ul_octets = op.ul_octets;
                    ctx->record.dl_octets = op.dl_octets;
                    ctx->record.http_status = op.http_status;
                    ctx->record.result_code = op.result_code;
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE,
                            op.outcome_note[0] ? op.outcome_note :
                                "release_final_usage_unresolved");
                    rec_finish(ctx);
                    return;
                }
                if (op.state == SMF_JOP_STATE_UNRESOLVED) {
                    ctx->record.used = op.used;
                    ctx->record.ul_octets = op.ul_octets;
                    ctx->record.dl_octets = op.dl_octets;
                    ctx->record.http_status = op.http_status;
                    ctx->record.result_code = op.result_code;
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE,
                            op.outcome_note[0] ? op.outcome_note :
                                "release_final_usage_unresolved");
                    rec_finish(ctx);
                    return;
                }
                if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE) {
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "recovery_release_rejected");
                    rec_finish(ctx);
                    return;
                }
                if (!smf_nchf_recovery_dispatch(&op)) {
                    rec_unresolve(ctx,
                            SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                            "release_dispatch_failed");
                    rec_finish(ctx);
                    return;
                }
                ctx->wait_kind = REC_WAIT_NCHF_RELEASE;
                ogs_cpystrn(ctx->waiting_op_id, op.op_id,
                        sizeof(ctx->waiting_op_id));
                return;
            }
            if (!smf_nchf_recovery_prepare_release(ctx->session_id,
                        ctx->record.last_confirmed_seq, &op)) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                        "release_plan_failed");
                rec_finish(ctx);
                return;
            }
            if (!smf_nchf_recovery_dispatch(&op)) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                        "release_dispatch_failed");
                rec_finish(ctx);
                return;
            }
            ctx->wait_kind = REC_WAIT_NCHF_RELEASE;
            ogs_cpystrn(ctx->waiting_op_id, op.op_id,
                    sizeof(ctx->waiting_op_id));
            return;

        case SMF_JOP_REC_STAGE_COMPLETED:
        case SMF_JOP_REC_STAGE_UNRESOLVED:
        default:
            rec_finish(ctx);
            return;
        }
    }
}

void smf_charging_recovery_handle_pfcp(ogs_pfcp_node_t *node,
        ogs_pfcp_xact_t *xact, ogs_pfcp_message_t *message)
{
    rec_ctx_t *ctx;
    rec_usage_sum_t sum;

    if (!xact || xact->app_recovery != 1 || !message)
        return;
    ctx = xact->data;
    xact->app_recovery = 0;
    ogs_pfcp_xact_commit(xact);
    if (!ctx || ctx->finished)
        return;
    ctx->node = node;
    ctx->wait_kind = REC_WAIT_NONE;
    ctx->waiting_op_id[0] = '\0';

    if (message->h.type == OGS_PFCP_SESSION_MODIFICATION_RESPONSE_TYPE &&
            ctx->pfcp_phase == 1) {
        ogs_pfcp_session_modification_response_t *rsp =
            &message->pfcp_session_modification_response;
        uint8_t cause = rsp->cause.presence ? rsp->cause.u8 : 0;

        smf_test_failpoint("after-recovery-query-response");
        ctx->record.pfcp_last_cause = cause;
        if (cause == OGS_PFCP_CAUSE_SESSION_CONTEXT_NOT_FOUND) {
            /* Absence is not proof that final usage was settled.  Probe with
             * identity-scoped deletion tombstone before any release decision. */
            ctx->record.recovery_final_usage_frozen = false;
            ctx->record.recovery_stage = SMF_JOP_REC_STAGE_DELETE_PENDING;
            ctx->record.recovery_class = SMF_JOP_REC_CLASS_SESSION_ABSENT;
            ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
            ctx->record.pfcp_pending = 2;
            ctx->record.pfcp_tx_state = 3;
            ogs_cpystrn(ctx->record.outcome_note,
                    "query_absent_probe_final_usage",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            ctx->wait_kind = REC_WAIT_NONE;
            rec_advance(ctx);
            return;
        }
        if (cause != OGS_PFCP_CAUSE_REQUEST_ACCEPTED) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                    "query_urr_rejected");
            rec_finish(ctx);
            return;
        }
        if (!rec_parse_mod_usage(ctx, rsp, &sum)) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                    "query_urr_parse_failed");
            rec_finish(ctx);
            return;
        }
        rec_refresh_meta(ctx);
        if (sum.ul > UINT64_MAX - sum.dl ||
                sum.ul > 9007199254740991ULL ||
                sum.dl > 9007199254740991ULL ||
                sum.ul + sum.dl > 9007199254740991ULL) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED,
                    "recovered_usage_out_of_supported_range");
            rec_finish(ctx);
            return;
        }
        ctx->record.recovered_ul_octets = sum.ul;
        ctx->record.recovered_dl_octets = sum.dl;
        if (sum.new_seqn_valid) {
            ctx->record.pfcp_ur_seqn = sum.new_seqn;
            ctx->record.pfcp_ur_seqn_valid = true;
        }
        ctx->record.pfcp_tx_state = 2;
        ctx->record.pfcp_pending = 0;
        ctx->record.recovery_final_usage_frozen = true;
        ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
        ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        if (!sum.present) {
            ogs_info("[recovery] session=%s Query URR accepted with no "
                     "usage report (confirmed zero delta)", ctx->session_id);
        }
        if (sum.ul == 0 && sum.dl == 0) {
            ctx->record.recovery_financial_settled = true;
            ctx->record.recovery_stage =
                SMF_JOP_REC_STAGE_FINANCIAL_SETTLED;
            ctx->record.recovery_class = SMF_JOP_REC_CLASS_RECOVERED;
            ogs_cpystrn(ctx->record.outcome_note,
                    "confirmed_zero_recovered_usage",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            if (sum.new_seqn_valid)
                (void)smf_charging_journal_note_ur_seqn(
                        ctx->session_id, ctx->meta.pfcp_cp_seid,
                        ctx->meta.pfcp_up_seid, ctx->meta.pfcp_node_id_type,
                        ctx->meta.pfcp_node_id_value,
                        ctx->meta.pfcp_assoc_generation ?
                            ctx->meta.pfcp_assoc_generation :
                            ctx->meta.pfcp_upf_recovery,
                        ctx->meta.urr_id, sum.new_seqn);
            smf_test_failpoint("after-recovery-usage-persisted");
            rec_advance(ctx);
            return;
        }
        {
            uint64_t ul_cum = rec_sat_add(ctx->meta.last_ul_octets, sum.ul);
            uint64_t dl_cum = rec_sat_add(ctx->meta.last_dl_octets, sum.dl);
            ctx->record.recovery_final_usage_frozen = true;
            rec_plan_update_after_volume(ctx, rec_sat_add(sum.ul, sum.dl),
                    ul_cum, dl_cum);
            if (sum.new_seqn_valid)
                (void)smf_charging_journal_note_ur_seqn(
                        ctx->session_id, ctx->meta.pfcp_cp_seid,
                        ctx->meta.pfcp_up_seid, ctx->meta.pfcp_node_id_type,
                        ctx->meta.pfcp_node_id_value,
                        ctx->meta.pfcp_assoc_generation ?
                            ctx->meta.pfcp_assoc_generation :
                            ctx->meta.pfcp_upf_recovery,
                        ctx->meta.urr_id, sum.new_seqn);
        }
        smf_test_failpoint("after-recovery-usage-persisted");
        rec_advance(ctx);
        return;
    }

    if (message->h.type == OGS_PFCP_SESSION_DELETION_RESPONSE_TYPE &&
            ctx->pfcp_phase == 2) {
        ogs_pfcp_session_deletion_response_t *rsp =
            &message->pfcp_session_deletion_response;
        uint8_t cause = rsp->cause.presence ? rsp->cause.u8 : 0;

        smf_test_failpoint("after-recovery-delete-response");
        ctx->record.pfcp_last_cause = cause;
        if (cause != OGS_PFCP_CAUSE_REQUEST_ACCEPTED &&
                cause != OGS_PFCP_CAUSE_SESSION_CONTEXT_NOT_FOUND) {
            rec_set_state(ctx, SMF_JOP_REC_STAGE_DELETE_PENDING,
                    SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                    SMF_JOP_STATE_RECOVERY_REQUIRED,
                    "pfcp_delete_rejected");
            rec_finish(ctx);
            return;
        }
        if (cause == OGS_PFCP_CAUSE_SESSION_CONTEXT_NOT_FOUND) {
            if (!ctx->record.recovery_final_usage_frozen) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE,
                        "cause65_without_durable_final_usage");
                rec_finish(ctx);
                return;
            }
            ctx->record.recovery_pfcp_deleted = true;
            ctx->record.pfcp_tx_state = 4;
            ctx->record.pfcp_pending = 0;
            ctx->record.recovery_stage = SMF_JOP_REC_STAGE_PFCP_DELETED;
            ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
            ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
            ogs_cpystrn(ctx->record.outcome_note,
                    "pfcp_absent_with_durable_final_usage",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            rec_advance(ctx);
            return;
        }
        if (!rec_parse_delete_usage(ctx, rsp, &sum)) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                    "delete_usage_parse_failed");
            rec_finish(ctx);
            return;
        }
        if (!sum.present && !ctx->record.recovery_final_usage_frozen) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE,
                    "deletion_response_without_usage_evidence");
            rec_finish(ctx);
            return;
        }
        if (sum.present) {
            if (sum.ul > UINT64_MAX - sum.dl ||
                    sum.ul > 9007199254740991ULL ||
                    sum.dl > 9007199254740991ULL ||
                    sum.ul + sum.dl > 9007199254740991ULL) {
                rec_unresolve(ctx, SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED,
                        "deletion_usage_out_of_supported_range");
                rec_finish(ctx);
                return;
            }
            ctx->record.recovery_final_usage_frozen = true;
            if (sum.new_seqn_valid) {
                ctx->record.pfcp_ur_seqn = sum.new_seqn;
                ctx->record.pfcp_ur_seqn_valid = true;
            }
            if (sum.ul > 0 || sum.dl > 0) {
                /* Additional usage captured by deletion/tombstone:
                 * settle it with another Update before closing. */
                ctx->record.recovered_ul_octets =
                    rec_sat_add(ctx->record.recovered_ul_octets, sum.ul);
                ctx->record.recovered_dl_octets =
                    rec_sat_add(ctx->record.recovered_dl_octets, sum.dl);
                ctx->record.recovery_pfcp_deleted = true;
                rec_refresh_meta(ctx);
                {
                    uint64_t ul_cum = rec_sat_add(
                            ctx->meta.last_ul_octets, sum.ul);
                    uint64_t dl_cum = rec_sat_add(
                            ctx->meta.last_dl_octets, sum.dl);
                    rec_plan_update_after_volume(ctx,
                            rec_sat_add(sum.ul, sum.dl),
                            ul_cum, dl_cum);
                }
                ctx->record.recovery_pfcp_deleted = true;
                (void)rec_save(ctx);
                if (sum.new_seqn_valid)
                    (void)smf_charging_journal_note_ur_seqn(
                            ctx->session_id, ctx->meta.pfcp_cp_seid,
                            ctx->meta.pfcp_up_seid,
                            ctx->meta.pfcp_node_id_type,
                            ctx->meta.pfcp_node_id_value,
                            ctx->meta.pfcp_assoc_generation ?
                                ctx->meta.pfcp_assoc_generation :
                                ctx->meta.pfcp_upf_recovery,
                            ctx->meta.urr_id, sum.new_seqn);
                rec_advance(ctx);
                return;
            }
        }
        ctx->record.recovery_pfcp_deleted = true;
        ctx->record.pfcp_tx_state = 4;
        ctx->record.pfcp_pending = 0;
        ctx->record.recovery_stage = SMF_JOP_REC_STAGE_PFCP_DELETED;
        ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
        ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        ogs_cpystrn(ctx->record.outcome_note, "pfcp_session_deleted",
                sizeof(ctx->record.outcome_note));
        (void)rec_save(ctx);
        if (sum.new_seqn_valid)
            (void)smf_charging_journal_note_ur_seqn(
                    ctx->session_id, ctx->meta.pfcp_cp_seid,
                    ctx->meta.pfcp_up_seid, ctx->meta.pfcp_node_id_type,
                    ctx->meta.pfcp_node_id_value,
                    ctx->meta.pfcp_assoc_generation ?
                        ctx->meta.pfcp_assoc_generation :
                        ctx->meta.pfcp_upf_recovery,
                    ctx->meta.urr_id, sum.new_seqn);
        rec_advance(ctx);
        return;
    }

    ogs_error("[recovery] unexpected PFCP response type=%u session=%s",
            message->h.type, ctx->session_id);
    ctx->wait_kind = REC_WAIT_NONE;
}

static rec_ctx_t *rec_find_ctx(const char *session_id, const char *op_id)
{
    rec_ctx_t *ctx;

    for (ctx = g_ctxs; ctx; ctx = ctx->next) {
        if (!ctx->active || ctx->finished)
            continue;
        if (op_id && ctx->waiting_op_id[0] &&
                !strcmp(ctx->waiting_op_id, op_id))
            return ctx;
        if (session_id && session_id[0] &&
                !strcmp(ctx->session_id, session_id))
            return ctx;
    }
    return NULL;
}

void smf_charging_recovery_on_nchf(const smf_nchf_message_t *msg)
{
    rec_ctx_t *ctx;
    smf_journal_op_t op;
    const char *op_id;
    rec_wait_e wait_kind;



    if (!msg)
        return;
    op_id = msg->op_id[0] ? msg->op_id : NULL;
    ctx = rec_find_ctx(msg->session_id, op_id);
    if (!ctx) {
        ogs_warn("[recovery] no context for Nchf response op=%s session=%s",
                msg->op_id, msg->session_id);
        return;
    }
    wait_kind = ctx->wait_kind;
    ctx->wait_kind = REC_WAIT_NONE;
    ctx->waiting_op_id[0] = '\0';

    if (!smf_charging_journal_get(msg->op_id, &op)) {
        ogs_error("[recovery] response op=%s absent from journal",
                msg->op_id);
        rec_set_state(ctx, ctx->record.recovery_stage,
                SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                SMF_JOP_STATE_RECOVERY_REQUIRED,
                "response_op_missing");
        rec_finish(ctx);
        return;
    }

    if (op.op_type == SMF_JOP_RELEASE) {
        if (op.state == SMF_JOP_STATE_COMPLETED) {
            if (!smf_charging_journal_op_confirmed(op.op_id)) {
                ogs_warn("[recovery] Release op=%s COMPLETED is unconfirmed; "
                         "no settlement/cleanup marker", op.op_id);
                return;
            }
            if (!smf_nchf_local_finalize_session(ctx->session_id)) {
                ogs_warn("[recovery] Release local finalize pending "
                         "session=%s", ctx->session_id);
                return;
            }
            ctx->record.recovery_financial_settled = true;
            ctx->record.recovery_final_usage_frozen = true;
            ctx->record.recovery_pfcp_deleted = true;
            rec_set_state(ctx, SMF_JOP_REC_STAGE_COMPLETED,
                    SMF_JOP_REC_CLASS_RECOVERED,
                    SMF_JOP_STATE_COMPLETED, "recovery_completed");
            smf_test_failpoint("after-recovery-complete");
            ogs_info("[recovery] COMPLETED session=%s ref=%s",
                    ctx->session_id, ctx->record.ref);
            rec_finish(ctx);
            return;
        }
        if (smf_nchf_release_is_trusted_receipt(&op)) {
            ogs_warn("[recovery] trusted Release receipt op=%s session=%s; "
                     "local completion only", op.op_id, ctx->session_id);
            (void)smf_nchf_recovery_complete_receipt(&op,
                    "release_completed");
            ogs_cpystrn(ctx->record.outcome_note,
                    "release_receipt_local_completion_pending",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            rec_finish(ctx);
            return;
        }
        if (op.state == SMF_JOP_STATE_OUTCOME_UNKNOWN) {
            rec_set_state(ctx, SMF_JOP_REC_STAGE_RELEASE_PENDING,
                    SMF_JOP_REC_CLASS_UPF_ALIVE,
                    SMF_JOP_STATE_RECOVERY_REQUIRED,
                    "release_transport_unknown");
            rec_finish(ctx);
            return;
        }
        if (op.release_handoff_version ==
                SMF_RELEASE_HANDOFF_VERSION) {
            if (op.state == SMF_JOP_STATE_HANDOFF_PENDING) {
                ogs_info("[recovery] Nchf response for session=%s "
                         "release handoff pending op=%s",
                        ctx->session_id, op.op_id);
                ogs_cpystrn(ctx->record.outcome_note,
                        "release_handoff_pending",
                        sizeof(ctx->record.outcome_note));
                (void)rec_save(ctx);
                rec_finish(ctx);
                return;
            }
            ctx->record.used = op.used;
            ctx->record.ul_octets = op.ul_octets;
            ctx->record.dl_octets = op.dl_octets;
            ctx->record.http_status = op.http_status;
            ctx->record.result_code = op.result_code;
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE,
                    op.outcome_note[0] ? op.outcome_note :
                        "release_final_usage_unresolved");
            rec_finish(ctx);
            return;
        }
        if (op.state == SMF_JOP_STATE_UNRESOLVED) {
            ctx->record.used = op.used;
            ctx->record.ul_octets = op.ul_octets;
            ctx->record.dl_octets = op.dl_octets;
            ctx->record.http_status = op.http_status;
            ctx->record.result_code = op.result_code;
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE,
                    op.outcome_note[0] ? op.outcome_note :
                        "release_final_usage_unresolved");
            rec_finish(ctx);
            return;
        }
        if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                    "recovery_release_rejected");
            rec_finish(ctx);
            return;
        }
        rec_advance(ctx);
        return;
    }

    if (op.op_type == SMF_JOP_UPDATE) {
        bool replay = (wait_kind == REC_WAIT_NCHF_REPLAY) ||
            (ctx->record.recovery_update_op_id[0] &&
             strcmp(ctx->record.recovery_update_op_id, op.op_id) != 0);
        if (op.state == SMF_JOP_STATE_RESPONSE_RECEIVED ||
                op.state == SMF_JOP_STATE_COMPLETED) {
            if (op.state != SMF_JOP_STATE_COMPLETED)
                (void)rec_mark_op_completed(op.op_id,
                        replay ? "recovery_replayed_settled" :
                                 "recovery_update_settled");
            if (replay) {
                ctx->record.recovery_stage =
                    SMF_JOP_REC_STAGE_REPLAY_NCHF;
                ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
                ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
                ogs_cpystrn(ctx->record.outcome_note, "replay_settled",
                        sizeof(ctx->record.outcome_note));
                (void)rec_save(ctx);
                rec_advance(ctx);
                return;
            }
            ctx->record.recovery_financial_settled = true;
            ctx->record.recovery_stage =
                SMF_JOP_REC_STAGE_FINANCIAL_SETTLED;
            ctx->record.recovery_class = SMF_JOP_REC_CLASS_RECOVERED;
            ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
            ogs_cpystrn(ctx->record.outcome_note,
                    "recovery_update_settled",
                    sizeof(ctx->record.outcome_note));
            (void)rec_save(ctx);
            smf_test_failpoint("after-update-settled");
            rec_advance(ctx);
            return;
        }
        if (op.state == SMF_JOP_STATE_OUTCOME_UNKNOWN) {
            rec_set_state(ctx, SMF_JOP_REC_STAGE_UPDATE_PENDING,
                    SMF_JOP_REC_CLASS_UPF_ALIVE,
                    SMF_JOP_STATE_RECOVERY_REQUIRED,
                    "update_transport_unknown");
            rec_finish(ctx);
            return;
        }
        if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE) {
            rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                    "recovery_update_rejected");
            rec_finish(ctx);
            return;
        }
        rec_advance(ctx);
        return;
    }

    /* Replay of a pending CREATE/UPDATE. */
    if (op.state == SMF_JOP_STATE_RESPONSE_RECEIVED ||
            op.state == SMF_JOP_STATE_COMPLETED ||
            op.state == SMF_JOP_STATE_PFCP_APPLIED) {
        if (op.state != SMF_JOP_STATE_COMPLETED)
            (void)rec_mark_op_completed(op.op_id,
                    "recovery_replayed_settled");
        ctx->record.recovery_stage = SMF_JOP_REC_STAGE_REPLAY_NCHF;
        ctx->record.recovery_class = SMF_JOP_REC_CLASS_UPF_ALIVE;
        ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        ogs_cpystrn(ctx->record.outcome_note, "replay_settled",
                sizeof(ctx->record.outcome_note));
        (void)rec_save(ctx);
        rec_advance(ctx);
        return;
    }
    if (op.state == SMF_JOP_STATE_OUTCOME_UNKNOWN) {
        rec_set_state(ctx, SMF_JOP_REC_STAGE_REPLAY_NCHF,
                SMF_JOP_REC_CLASS_URR_QUERY_FAILED,
                SMF_JOP_STATE_RECOVERY_REQUIRED,
                "nchf_replay_transport_unknown");
        rec_finish(ctx);
        return;
    }
    if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE) {
        rec_unresolve(ctx, SMF_JOP_REC_CLASS_UNRESOLVED_USAGE,
                "nchf_replay_rejected");
        rec_finish(ctx);
        return;
    }
    rec_advance(ctx);
}

static bool rec_session_live(const char *session_id)
{
    smf_ue_t *smf_ue = NULL;

    if (!session_id || !session_id[0])
        return false;
    ogs_list_for_each(&smf_self()->smf_ue_list, smf_ue) {
        smf_sess_t *sess = NULL;
        ogs_list_for_each(&smf_ue->sess_list, sess) {
            if (sess->nchf.session_id[0] &&
                    !strcmp(sess->nchf.session_id, session_id))
                return true;
        }
    }
    return false;
}

static rec_ctx_t *rec_load_or_create(const char *session_id,
        ogs_pfcp_node_t *node, bool create_ctx)
{
    rec_ctx_t *ctx;
    char id[65];
    smf_nchf_recovery_meta_t meta;

    for (ctx = g_ctxs; ctx; ctx = ctx->next) {
        if (!ctx->finished && !strcmp(ctx->session_id, session_id))
            return create_ctx ? NULL : ctx;
    }
    if (!smf_nchf_recovery_meta(session_id, &meta))
        return NULL;
    if (!meta.pfcp_cp_seid || !meta.pfcp_up_seid)
        return NULL;
    if (meta.release_completed)
        return NULL;
    if (!rec_node_matches(node, meta.pfcp_node_addr))
        return NULL;

    rec_make_record_id(session_id, id);
    {
        smf_journal_op_t existing;
        if (smf_charging_journal_get(id, &existing)) {
            if (rec_record_terminal(&existing)) {
                smf_journal_op_t pending;
                bool resume_retry_exhausted = create_ctx &&
                    existing.state == SMF_JOP_STATE_UNRESOLVED &&
                    existing.recovery_class ==
                        SMF_JOP_REC_CLASS_RETRY_EXHAUSTED &&
                    existing.recovery_stage ==
                        SMF_JOP_REC_STAGE_UNRESOLVED &&
                    !existing.recovery_update_op_id[0] &&
                    !existing.recovery_release_op_id[0] &&
                    existing.recovered_ul_octets == 0 &&
                    existing.recovered_dl_octets == 0 &&
                    rec_find_pending(session_id, false, &pending) &&
                    pending.op_type == SMF_JOP_UPDATE &&
                    pending.state == SMF_JOP_STATE_OUTCOME_UNKNOWN;

                if (!resume_retry_exhausted)
                    return NULL;
                ogs_warn("[recovery] resuming retry-exhausted UNRESOLVED "
                         "session=%s op=%s on cold start",
                        session_id, existing.op_id);
            }
        }
    }

    ctx = ogs_calloc(1, sizeof(*ctx));
    if (!ctx)
        return NULL;
    ogs_cpystrn(ctx->session_id, session_id, sizeof(ctx->session_id));
    ctx->meta = meta;
    ctx->node = node;
    rec_record_base(ctx);
    {
        smf_journal_op_t existing;
        if (smf_charging_journal_get(ctx->record.op_id, &existing))
            ctx->record = existing;
        rec_merge_meta(ctx);
    }
    if (ctx->record.state == SMF_JOP_STATE_UNRESOLVED &&
            ctx->record.recovery_class == SMF_JOP_REC_CLASS_RETRY_EXHAUSTED &&
            ctx->record.recovery_stage == SMF_JOP_REC_STAGE_UNRESOLVED &&
            !ctx->record.recovery_update_op_id[0] &&
            !ctx->record.recovery_release_op_id[0] &&
            ctx->record.recovered_ul_octets == 0 &&
            ctx->record.recovered_dl_octets == 0) {
        ctx->record.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        ctx->record.recovery_stage = SMF_JOP_REC_STAGE_STARTED;
        ctx->record.recovery_class = SMF_JOP_REC_CLASS_NONE;
        ctx->record.recovery_attempts = 0;
        ctx->record.pfcp_pending = 0;
        ctx->record.pfcp_tx_state = 0;
        ctx->record.recovery_financial_settled = false;
        ctx->record.recovery_final_usage_frozen = false;
        ctx->record.recovery_pfcp_deleted = false;
        ogs_cpystrn(ctx->record.outcome_note,
                "cold_start_recovery_resume",
                sizeof(ctx->record.outcome_note));
    }
    if (!ctx->record.recovery_stage)
        ctx->record.recovery_stage = SMF_JOP_REC_STAGE_STARTED;

    if (!create_ctx) {
        /* Update-classification helper only; preserve record to journal. */
        if (ctx->record.state != SMF_JOP_STATE_COMPLETED &&
                ctx->record.state != SMF_JOP_STATE_UNRESOLVED) {
            rec_set_state(ctx, ctx->record.recovery_stage,
                    SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE,
                    SMF_JOP_STATE_RECOVERY_REQUIRED,
                    "association_unavailable");
            ogs_warn("[recovery] association unavailable session=%s "
                     "state=pending_unresolved", session_id);
        }
        ogs_free(ctx);
        return NULL;
    }

    if (ctx->record.recovery_attempts >= SMF_RECOVERY_MAX_ATTEMPTS) {
        ctx->record.pfcp_pending = 0;
        rec_set_state(ctx, SMF_JOP_REC_STAGE_UNRESOLVED,
                SMF_JOP_REC_CLASS_RETRY_EXHAUSTED,
                SMF_JOP_STATE_UNRESOLVED,
                "automatic_retry_limit_exceeded");
        ogs_error("[recovery] UNRESOLVED session=%s class=RETRY_EXHAUSTED "
                  "attempts=%u", session_id,
                ctx->record.recovery_attempts);
        ogs_free(ctx);
        return NULL;
    }
    if (ctx->record.recovery_attempts || ctx->record.updated_at) {
        ctx->record.recovery_attempts++;
        (void)rec_save(ctx);
    }
    ctx->active = true;
    ctx->next = g_ctxs;
    g_ctxs = ctx;
    return ctx;
}

static bool rec_session_unknown_establishment(const char *session_id)
{
    smf_journal_op_t *all;
    smf_nchf_recovery_meta_t meta;
    size_t count = 0, i;
    bool found = false;

    /* Completed/released resources and sessions whose PFCP establishment
     * already recorded an UP F-SEID are not unknown establishments. */
    if (!smf_nchf_recovery_meta(session_id, &meta))
        return false;
    if (meta.release_completed || meta.pfcp_up_seid)
        return false;

    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (strcmp(op->charging_session_id, session_id))
            continue;
        if (op->pfcp_establishment_dispatched) {
            found = true;
            break;
        }
    }
    smf_charging_journal_free_ops(all);
    return found;
}

static void rec_mark_unknown_establishment(const char *session_id)
{
    rec_ctx_t *ctx;
    char id[65];
    smf_journal_op_t existing;
    smf_nchf_recovery_meta_t meta;

    rec_make_record_id(session_id, id);
    if (smf_charging_journal_get(id, &existing)) {
        if (rec_record_terminal(&existing))
            return;
    }
    ctx = ogs_calloc(1, sizeof(*ctx));
    if (!ctx)
        return;
    ogs_cpystrn(ctx->session_id, session_id, sizeof(ctx->session_id));
    if (smf_nchf_recovery_meta(session_id, &meta))
        ctx->meta = meta;
    rec_record_base(ctx);
    if (smf_charging_journal_get(id, &existing)) {
        uint64_t created = existing.created_at;
        uint32_t attempts = existing.recovery_attempts;
        ctx->record = existing;
        if (!ctx->record.op_id[0])
            rec_record_base(ctx);
        if (created)
            ctx->record.created_at = created;
        ctx->record.recovery_attempts = attempts;
    }
    rec_merge_meta(ctx);
    ctx->record.pfcp_pending = 0;
    rec_set_state(ctx, SMF_JOP_REC_STAGE_UNRESOLVED,
            SMF_JOP_REC_CLASS_UNKNOWN_ESTABLISHMENT,
            SMF_JOP_STATE_UNRESOLVED,
            "unknown_pfcp_establishment_response");
    ogs_error("[recovery] UNRESOLVED session=%s class=UNKNOWN_ESTABLISHMENT "
              "note=unknown_pfcp_establishment_response ref=%s",
            session_id, ctx->record.ref[0] ? ctx->record.ref : "-");
    ogs_free(ctx);
}

static bool rec_operator_retry_allowed(const smf_journal_op_t *op)
{
    if (op->state != SMF_JOP_STATE_RECOVERY_REQUIRED &&
            op->state != SMF_JOP_STATE_UNRESOLVED)
        return false;
    if (op->recovery_stage == SMF_JOP_REC_STAGE_COMPLETED)
        return false;
    if (op->recovery_stage == SMF_JOP_REC_STAGE_UNRESOLVED &&
            op->recovery_class != SMF_JOP_REC_CLASS_RETRY_EXHAUSTED &&
            op->recovery_class != SMF_JOP_REC_CLASS_URR_QUERY_FAILED &&
            op->recovery_class != SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE)
        return false;
    switch (op->recovery_class) {
    case SMF_JOP_REC_CLASS_ASSOC_UNAVAILABLE:
    case SMF_JOP_REC_CLASS_URR_QUERY_FAILED:
    case SMF_JOP_REC_CLASS_RETRY_EXHAUSTED:
    case SMF_JOP_REC_CLASS_NONE:
        return true;
    default:
        return false; /* review required: never auto/operator retry blindly */
    }
}

void smf_charging_recovery_process_operator_requests(void)
{
    char dir[700];
    DIR *dp;
    struct dirent *de;

    if (!smf_charging_journal_dir() || !smf_charging_journal_dir()[0])
        return;
    snprintf(dir, sizeof(dir), "%s/operator_retry",
            smf_charging_journal_dir());
    dp = opendir(dir);
    if (!dp)
        return;
    while ((de = readdir(dp)) != NULL) {
        char path[1280], processed[1280], id[65];
        size_t len;
        smf_journal_op_t op;
        struct stat st;

        if (de->d_name[0] == '.')
            continue;
        len = strlen(de->d_name);
        if (len < 5 || strcmp(de->d_name + len - 4, ".req") != 0)
            continue;
        if (len != 68)
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
        /* Only regular, non-symlink files are accepted. */
        if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        memcpy(id, de->d_name, 64);
        id[64] = '\0';
        {
            size_t k;
            bool hex = true;
            for (k = 0; k < 64; k++) {
                if (!isxdigit((unsigned char)id[k])) {
                    hex = false;
                    break;
                }
            }
            if (!hex) {
                snprintf(processed, sizeof(processed), "%s/%s.rejected",
                        dir, de->d_name);
                (void)rename(path, processed);
                continue;
            }
        }
        if (!smf_charging_journal_get(id, &op) ||
                op.op_type != SMF_JOP_RECOVERY) {
            memset(processed, 0, sizeof(processed));
            snprintf(processed, sizeof(processed), "%s/%s.rejected",
                    dir, de->d_name);
            (void)rename(path, processed);
            ogs_error("[recovery] rejected operator retry: unknown %s", id);
            continue;
        }
        if (!rec_operator_retry_allowed(&op)) {
            snprintf(processed, sizeof(processed), "%s/%s.rejected",
                    dir, de->d_name);
            (void)rename(path, processed);
            ogs_error("[recovery] rejected operator retry op=%s "
                      "state=%u class=%u stage=%u (review required)",
                    id, op.state, op.recovery_class, op.recovery_stage);
            continue;
        }
        memset(processed, 0, sizeof(processed));
        snprintf(processed, sizeof(processed), "%s/%s.done",
                dir, de->d_name);
        op.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        op.recovery_attempts = 0;
        op.updated_at = (uint64_t)time(NULL);
        {
            char note[128];
            snprintf(note, sizeof(note),
                    "operator_retry_requested_from_class_%u",
                    op.recovery_class);
            ogs_cpystrn(op.outcome_note, note, sizeof(op.outcome_note));
        }
        if (smf_charging_journal_append(&op)) {
            (void)rename(path, processed);
            ogs_warn("[recovery] operator retry armed op=%s session=%s",
                    id, op.charging_session_id);
        } else {
            ogs_error("[recovery] operator retry journal update failed op=%s",
                    id);
        }
    }
    closedir(dp);
}

void smf_charging_recovery_start(ogs_pfcp_node_t *node)
{
    smf_journal_op_t *all;
    size_t count = 0, i;

    if (!node)
        return;
    all = smf_charging_journal_get_all(&count);
    if (!all)
        return;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        rec_ctx_t *ctx;
        size_t j;
        bool seen = false;

        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (!op->charging_session_id[0])
            continue;
        if (rec_session_live(op->charging_session_id))
            continue;
        for (j = 0; j < i; j++) {
            if (all[j].op_type != SMF_JOP_RECOVERY &&
                    all[j].op_type != SMF_JOP_UR_SEQN_SUMMARY &&
                    !strcmp(all[j].charging_session_id,
                        op->charging_session_id)) {
                seen = true;
                break;
            }
        }
        if (seen)
            continue;
        if (rec_session_has_active_handoff(op->charging_session_id)) {
            ogs_info("[recovery] session=%s release handoff owns delivery; "
                     "skip generic start", op->charging_session_id);
            continue;
        }
        ctx = rec_load_or_create(op->charging_session_id, node, true);
        if (ctx) {
            rec_advance(ctx);
        } else if (rec_session_unknown_establishment(
                    op->charging_session_id)) {
            rec_mark_unknown_establishment(op->charging_session_id);
        }
    }
    smf_charging_journal_free_ops(all);
}

void smf_charging_recovery_assoc_unavailable(ogs_pfcp_node_t *node)
{
    smf_journal_op_t *all;
    size_t count = 0, i;

    if (!node)
        return;
    all = smf_charging_journal_get_all(&count);
    if (!all)
        return;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        size_t j;
        bool seen = false;

        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (!op->charging_session_id[0])
            continue;
        if (rec_session_live(op->charging_session_id))
            continue;
        for (j = 0; j < i; j++) {
            if (all[j].op_type != SMF_JOP_RECOVERY &&
                    all[j].op_type != SMF_JOP_UR_SEQN_SUMMARY &&
                    !strcmp(all[j].charging_session_id,
                        op->charging_session_id)) {
                seen = true;
                break;
            }
        }
        if (seen)
            continue;
        if (rec_find_ctx(op->charging_session_id, NULL))
            continue;
        (void)rec_load_or_create(op->charging_session_id, node, false);
    }
    smf_charging_journal_free_ops(all);
}

bool smf_charging_recovery_mark_unresolved(ogs_pfcp_node_t *node,
        const char *session_id, uint32_t cls, const char *note)
{
    rec_ctx_t *ctx;
    char id[65];
    smf_journal_op_t existing;
    smf_nchf_recovery_meta_t meta;

    if (!session_id || !session_id[0])
        return false;
    if (!note)
        note = "marked_unresolved";
    rec_make_record_id(session_id, id);
    if (!smf_charging_journal_get(id, &existing)) {
        ctx = ogs_calloc(1, sizeof(*ctx));
        if (!ctx)
            return true;
        ogs_cpystrn(ctx->session_id, session_id,
                sizeof(ctx->session_id));
        if (smf_nchf_recovery_meta(session_id, &meta))
            ctx->meta = meta;
        rec_record_base(ctx);
        rec_merge_meta(ctx);
        ctx->node = node;
        rec_unresolve(ctx, cls, note);
        ogs_free(ctx);
        return true;
    }
    if (existing.state == SMF_JOP_STATE_UNRESOLVED ||
            existing.state == SMF_JOP_STATE_COMPLETED)
        return true;
    existing.state = SMF_JOP_STATE_UNRESOLVED;
    existing.recovery_stage = SMF_JOP_REC_STAGE_UNRESOLVED;
    existing.recovery_class = cls;
    existing.pfcp_pending = 0;
    existing.recovery_financial_settled = false;
    existing.updated_at = (uint64_t)time(NULL);
    ogs_cpystrn(existing.outcome_note, note,
            sizeof(existing.outcome_note));
    (void)smf_charging_journal_append(&existing);
    ogs_error("[recovery] UNRESOLVED session=%s class=%u note=%s",
            session_id, cls, note);
    return true;
}

bool smf_charging_recovery_mark_release_unresolved(ogs_pfcp_node_t *node,
        const char *session_id, const char *note, uint64_t used,
        uint64_t ul_octets, uint64_t dl_octets, uint32_t http_status,
        uint32_t cls)
{
    rec_ctx_t *ctx;
    char id[65];
    smf_journal_op_t existing;
    smf_nchf_recovery_meta_t meta;

    if (!session_id || !session_id[0])
        return false;
    if (!note)
        note = "release_final_usage_unresolved";
    if (!cls)
        cls = SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE;
    rec_make_record_id(session_id, id);
    if (!smf_charging_journal_get(id, &existing)) {
        ctx = ogs_calloc(1, sizeof(*ctx));
        if (!ctx)
            return true;
        ogs_cpystrn(ctx->session_id, session_id,
                sizeof(ctx->session_id));
        if (smf_nchf_recovery_meta(session_id, &meta))
            ctx->meta = meta;
        rec_record_base(ctx);
        rec_merge_meta(ctx);
        ctx->node = node;
        ctx->record.state = SMF_JOP_STATE_UNRESOLVED;
        ctx->record.recovery_stage = SMF_JOP_REC_STAGE_UNRESOLVED;
        ctx->record.recovery_class = cls;
        ctx->record.pfcp_pending = 0;
        ctx->record.recovery_financial_settled = false;
        ctx->record.used = used;
        ctx->record.ul_octets = ul_octets;
        ctx->record.dl_octets = dl_octets;
        ctx->record.http_status = http_status;
        ctx->record.result_code = 5012;
        ogs_cpystrn(ctx->record.outcome_note, note,
                sizeof(ctx->record.outcome_note));
        if (!rec_save(ctx)) {
            ogs_error("[recovery] UNRESOLVED exposure append failed "
                      "session=%s class=%u note=%s",
                    session_id, cls, note);
            ogs_free(ctx);
            return false;
        }
        ogs_free(ctx);
        ogs_error("[recovery] UNRESOLVED session=%s class=%u note=%s "
                  "used=%llu ul=%llu dl=%llu http=%u",
                session_id, cls, note, (unsigned long long)used,
                (unsigned long long)ul_octets,
                (unsigned long long)dl_octets, http_status);
        return true;
    }
    if (existing.state == SMF_JOP_STATE_COMPLETED)
        return true;
    existing.state = SMF_JOP_STATE_UNRESOLVED;
    existing.recovery_stage = SMF_JOP_REC_STAGE_UNRESOLVED;
    existing.recovery_class = cls;
    existing.pfcp_pending = 0;
    existing.recovery_financial_settled = false;
    existing.used = used;
    existing.ul_octets = ul_octets;
    existing.dl_octets = dl_octets;
    existing.http_status = http_status;
    existing.result_code = 5012;
    existing.updated_at = (uint64_t)time(NULL);
    ogs_cpystrn(existing.outcome_note, note,
            sizeof(existing.outcome_note));
    if (!smf_charging_journal_append(&existing)) {
        ogs_error("[recovery] UNRESOLVED exposure append failed "
                  "session=%s op=%s class=%u note=%s",
                session_id, existing.op_id, cls, note);
        return false;
    }
    ogs_error("[recovery] UNRESOLVED session=%s class=%u note=%s "
              "used=%llu ul=%llu dl=%llu http=%u",
            session_id, cls, note, (unsigned long long)used,
            (unsigned long long)ul_octets,
            (unsigned long long)dl_octets, http_status);
    return true;
}

bool smf_charging_recovery_mark_usage_range(ogs_pfcp_node_t *node,
        const char *session_id, uint64_t raw_ul, uint64_t raw_dl,
        uint64_t cum_ul, uint64_t cum_dl, uint32_t urr_id,
        uint32_t ur_seqn, bool ur_seqn_valid, const char *note)
{
    rec_ctx_t *ctx;
    char id[65];
    char text[128];
    smf_journal_op_t existing;
    smf_nchf_recovery_meta_t meta;

    if (!session_id || !session_id[0])
        return false;
    snprintf(text, sizeof(text), "%s raw_ul=%llu raw_dl=%llu",
            note ? note : "usage_range_unsupported",
            (unsigned long long)raw_ul, (unsigned long long)raw_dl);
    rec_make_record_id(session_id, id);
    if (!smf_charging_journal_get(id, &existing)) {
        ctx = ogs_calloc(1, sizeof(*ctx));
        if (!ctx)
            return true;
        ogs_cpystrn(ctx->session_id, session_id,
                sizeof(ctx->session_id));
        if (smf_nchf_recovery_meta(session_id, &meta))
            ctx->meta = meta;
        rec_record_base(ctx);
        rec_merge_meta(ctx);
        ctx->node = node;
        ctx->record.state = SMF_JOP_STATE_UNRESOLVED;
        ctx->record.recovery_stage = SMF_JOP_REC_STAGE_UNRESOLVED;
        ctx->record.recovery_class =
            SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED;
        ctx->record.pfcp_pending = 0;
        ctx->record.recovery_financial_settled = false;
        ctx->record.recovered_ul_octets = raw_ul;
        ctx->record.recovered_dl_octets = raw_dl;
        ctx->record.ul_octets = cum_ul;
        ctx->record.dl_octets = cum_dl;
        if (urr_id)
            ctx->record.urr_id = urr_id;
        if (ur_seqn_valid) {
            ctx->record.pfcp_ur_seqn = ur_seqn;
            ctx->record.pfcp_ur_seqn_valid = true;
        }
        ogs_cpystrn(ctx->record.outcome_note, text,
                sizeof(ctx->record.outcome_note));
        (void)rec_save(ctx);
        ogs_free(ctx);
        ogs_error("[recovery] UNRESOLVED session=%s class=USAGE_RANGE_UNSUPPORTED "
                  "note=%s cum_ul=%llu cum_dl=%llu",
                session_id, text,
                (unsigned long long)cum_ul, (unsigned long long)cum_dl);
        return true;
    }
    existing.state = SMF_JOP_STATE_UNRESOLVED;
    existing.recovery_stage = SMF_JOP_REC_STAGE_UNRESOLVED;
    existing.recovery_class = SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED;
    existing.pfcp_pending = 0;
    existing.recovery_financial_settled = false;
    existing.recovered_ul_octets = raw_ul;
    existing.recovered_dl_octets = raw_dl;
    existing.ul_octets = cum_ul;
    existing.dl_octets = cum_dl;
    if (urr_id)
        existing.urr_id = urr_id;
    if (ur_seqn_valid) {
        existing.pfcp_ur_seqn = ur_seqn;
        existing.pfcp_ur_seqn_valid = true;
    }
    existing.updated_at = (uint64_t)time(NULL);
    ogs_cpystrn(existing.outcome_note, text,
            sizeof(existing.outcome_note));
    (void)smf_charging_journal_append(&existing);
    ogs_error("[recovery] UNRESOLVED session=%s class=USAGE_RANGE_UNSUPPORTED "
              "note=%s cum_ul=%llu cum_dl=%llu",
            session_id, text,
            (unsigned long long)cum_ul, (unsigned long long)cum_dl);
    return true;
}

bool smf_charging_recovery_upf_restarted(ogs_pfcp_node_t *node,
        const char *session_id)
{
    if (!node)
        return false;
    return smf_charging_recovery_mark_unresolved(node, session_id,
            SMF_JOP_REC_CLASS_UPF_RESTARTED,
            "upf_restart_during_session");
}
