/*
 * SMF Nchf charging client.
 *
 * Transport is HTTP/2 to the CHF. When an SCP URI is configured the Create
 * uses SCP delegated discovery (User-Agent SMF + Discovery headers), the
 * SCP-returned Producer-Id is stored, and Update/Release reuse the bound
 * target-apiRoot instead of re-discovering. A single worker thread performs
 * the blocking exchange; responses are converted into the existing Gy CCA
 * event so the established PFCP URR, Final-Unit and session lifecycle
 * handling is reused unchanged. Gy and Nchf are mutually exclusive.
 */
#include <arpa/inet.h>
#include <ctype.h>
#include <strings.h>
#include <curl/curl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ogs-crypt.h"
#include "context.h"
#include "event.h"
#include "nchf.h"
#include "nchf-response.h"
#include "charging-journal.h"
#include "charging-recovery.h"

#include "sbi/openapi/external/cJSON.h"

#define NCHF_RESPONSE_MAX   (64 * 1024)
#define NCHF_MAX_EXACT_INT  9007199254740991ULL

typedef struct nchf_job_s {
    struct nchf_job_s *next;
    ogs_pool_id_t sess_id;
    ogs_pool_id_t xact_id;
    uint32_t type;              /* 1 initial, 2 update, 3 termination */
    uint32_t seq;
    uint32_t charging_id;
    uint8_t psi;
    char imsi[32];
    char dnn[100];
    char ref[128];
    char producer_id[64];
    char target_apiroot[256];
    char timestamp[40];
    char op_id[65];
    char charging_session_id[65];
    char subscriber_ref[65];
    char api_version[16];
    uint64_t used;
    uint64_t requested;
    uint64_t ul_octets;
    uint64_t dl_octets;
    uint64_t pfcp_cp_seid;
    uint64_t pfcp_up_seid;
    char pfcp_node_addr[128];
    uint32_t pfcp_upf_recovery;
    uint32_t pfcp_assoc_generation;
    uint32_t pfcp_node_id_type;
    char pfcp_node_id_value[128];
    uint32_t pfcp_cp_node_id_type;
    char pfcp_cp_node_id_value[128];
    uint32_t pfcp_ul_far_id;
    uint32_t pfcp_dl_far_id;
    uint32_t pfcp_urr_id;
    uint32_t pfcp_ur_seqn;
    bool pfcp_ur_seqn_valid;
    char *body;
    bool recovery;
    bool release_handoff;
    bool reply_response_received;
    bool reply_unknown;
    bool reply_known_refusal;
    bool reply_resource_closed;
    bool reply_unresolved_financial;
    bool reply_settlement_committed;
    bool reply_release_503_retryable;
    char reply_cause[64];
    long reply_status;
} nchf_job_t;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    char location[256];
    char producer_id[64];
    char content_type[128];
} http_buf_t;

typedef enum {
    NCHF_LOCAL_RECEIPT_COMPLETE = 1,
    NCHF_LOCAL_FINALIZE_SESSION = 2,
} nchf_local_task_kind_e;

typedef struct nchf_local_task_s {
    struct nchf_local_task_s *next;
    nchf_local_task_kind_e kind;
    char op_id[65];
    char session_id[65];
    char note[64];
} nchf_local_task_t;

static struct {
    bool enabled;
    bool running;
    bool stop;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    nchf_job_t *head;
    nchf_job_t *tail;
    nchf_local_task_t *local_head;
    nchf_local_task_t *local_tail;
    char nf_instance_id[64];
    char **recovery_sessions;
    size_t recovery_count;
    size_t recovery_cap;
} nchf;

/* Only the Nchf worker thread may touch handoff_pending/handoff_defers.
 * Non-worker callers must enqueue a local task instead. */
static __thread bool nchf_worker_tls;

static const char *nchf_local_task_kind_name(nchf_local_task_kind_e kind)
{
    switch (kind) {
    case NCHF_LOCAL_RECEIPT_COMPLETE: return "receipt-complete";
    case NCHF_LOCAL_FINALIZE_SESSION: return "finalize-session";
    default: return "unknown";
    }
}

static int nchf_local_task_enqueue(nchf_local_task_kind_e kind,
        const char *op_id, const char *session_id, const char *note)
{
    nchf_local_task_t *p, *t;

    if (!nchf.enabled || !nchf.running)
        return 0;
    t = ogs_calloc(1, sizeof(*t));
    if (!t) {
        ogs_error("[nchf] local task allocation failed kind=%s",
                nchf_local_task_kind_name(kind));
        return 0;
    }
    t->kind = kind;
    if (op_id)
        ogs_cpystrn(t->op_id, op_id, sizeof(t->op_id));
    if (session_id)
        ogs_cpystrn(t->session_id, session_id, sizeof(t->session_id));
    if (note)
        ogs_cpystrn(t->note, note, sizeof(t->note));
    pthread_mutex_lock(&nchf.lock);
    if (nchf.stop) {
        pthread_mutex_unlock(&nchf.lock);
        ogs_free(t);
        return 0;
    }
    for (p = nchf.local_head; p; p = p->next) {
        if (p->kind != kind)
            continue;
        if (kind == NCHF_LOCAL_RECEIPT_COMPLETE &&
                strcmp(p->op_id, t->op_id) == 0) {
            pthread_mutex_unlock(&nchf.lock);
            ogs_warn("[nchf] local task deduplicated kind=%s op=%s context=event-loop",
                    nchf_local_task_kind_name(kind), t->op_id);
            ogs_free(t);
            return 2;
        }
        if (kind == NCHF_LOCAL_FINALIZE_SESSION &&
                strcmp(p->session_id, t->session_id) == 0) {
            pthread_mutex_unlock(&nchf.lock);
            ogs_warn("[nchf] local task deduplicated kind=%s session=%s context=event-loop",
                    nchf_local_task_kind_name(kind), t->session_id);
            ogs_free(t);
            return 2;
        }
    }
    if (!nchf.local_head)
        nchf.local_head = t;
    else
        nchf.local_tail->next = t;
    nchf.local_tail = t;
    pthread_cond_signal(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);
    ogs_warn("[nchf] local task queued kind=%s op=%s session=%s context=event-loop -> worker",
            nchf_local_task_kind_name(kind),
            op_id ? op_id : "", session_id ? session_id : "");
    return 1;
}

static bool nchf_worker_recovery_complete_receipt(const char *op_id,
        const char *note);
static bool nchf_worker_local_finalize_session(const char *session_id);
static void nchf_local_task_run(nchf_local_task_t *task);

static void nchf_hash_hex(const char *input, char out[65])
{
    uint8_t digest[OGS_SHA256_DIGEST_SIZE];
    size_t i;

    ogs_sha256((const uint8_t *)input, (uint32_t)strlen(input), digest);
    for (i = 0; i < sizeof(digest); i++)
        snprintf(out + i * 2, 3, "%02x", digest[i]);
    out[64] = '\0';
}

static void nchf_make_session_id(smf_sess_t *sess, const char *imsi,
        char out[65])
{
    char material[512];
    struct timespec ts;

    clock_gettime(CLOCK_REALTIME, &ts);
    snprintf(material, sizeof(material), "%s|%s|%u|%s|%lld.%09ld",
            nchf.nf_instance_id, imsi, sess->psi, sess->session.name,
            (long long)ts.tv_sec, ts.tv_nsec);
    nchf_hash_hex(material, out);
}

static void nchf_make_op_id(const char *session_id, uint32_t type,
        uint32_t seq, char out[65])
{
    char material[256];

    snprintf(material, sizeof(material), "%s|%u|%u",
            session_id, type, seq);
    nchf_hash_hex(material, out);
}

static void nchf_format_node_id(const ogs_pfcp_node_id_t *nid,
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

static void nchf_local_node_id(uint32_t *type_out, char *value, size_t size)
{
    ogs_pfcp_node_id_t nid;
    int len = 0;

    if (type_out)
        *type_out = 0;
    if (value && size)
        value[0] = '\0';
    if (ogs_pfcp_sockaddr_to_node_id(&nid, &len) == OGS_OK)
        nchf_format_node_id(&nid, type_out, value, size);
}

static void nchf_timestamp_text(char out[40])
{
    time_t now = time(NULL);
    struct tm tm;

    gmtime_r(&now, &tm);
    strftime(out, 40, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

void smf_test_failpoint(const char *name)
{
    const char *want = getenv("SMF_TEST_FAILPOINT");
    const char *mode = getenv("SMF_TEST_FAILPOINT_MODE");
    char exe[PATH_MAX];
    ssize_t n;

    if (!want || !name || strcmp(want, name) != 0)
        return;
    n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0)
        return;
    exe[n] = '\0';
    /* Failpoints are only allowed for build-tree test binaries. */
    if (!strstr(exe, "/build/") && !strstr(exe, "/build-isolated/"))
        return;
    if (mode && strcmp(mode, "hold") == 0) {
        const char *marker = getenv("SMF_TEST_FAILPOINT_MARKER");
        const char *release = getenv("SMF_TEST_FAILPOINT_RELEASE");
        const char *timeout = getenv("SMF_TEST_FAILPOINT_TIMEOUT");
        int wait_ms = timeout && atoi(timeout) > 0 ? atoi(timeout) * 1000 : 30000;
        int waited = 0;

        if (marker && marker[0]) {
            FILE *fp = fopen(marker, "w");
            if (fp) {
                fprintf(fp, "failpoint=%s pid=%d\n", name, (int)getpid());
                fclose(fp);
            }
        }
        fprintf(stderr, "[smf-journal-failpoint] hold %s exe=%s\n",
                name, exe);
        fflush(stderr);
        while (waited < wait_ms) {
            if (release && release[0] && access(release, F_OK) == 0)
                break;
            usleep(50000);
            waited += 50;
        }
        return;
    }
    fprintf(stderr, "[smf-journal-failpoint] %s exe=%s\n", name, exe);
    fflush(stderr);
    _exit(90);
}

static void nchf_test_failpoint(const char *name)
{
    smf_test_failpoint(name);
}

static size_t write_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    http_buf_t *buf = userdata;
    size_t len = size * nmemb;

    if (buf->len + len + 1 > NCHF_RESPONSE_MAX)
        return 0;
    if (buf->len + len + 1 > buf->cap) {
        size_t cap = buf->cap ? buf->cap : 512;
        char *p;

        while (cap < buf->len + len + 1)
            cap *= 2;
        p = realloc(buf->data, cap);
        if (!p)
            return 0;
        buf->data = p;
        buf->cap = cap;
    }
    memcpy(buf->data + buf->len, ptr, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return len;
}

static size_t header_cb(char *buffer, size_t size, size_t nitems, void *userdata)
{
    http_buf_t *buf = userdata;
    size_t len = size * nitems;

    if (len > 13 && !strncasecmp(buffer, "location:", 9)) {
        const char *v = buffer + 9;
        size_t n;

        while (*v == ' ')
            v++;
        n = len - (size_t)(v - buffer);
        while (n > 0 && (v[n-1] == '\r' || v[n-1] == '\n'))
            n--;
        if (n >= sizeof(buf->location))
            n = sizeof(buf->location) - 1;
        memcpy(buf->location, v, n);
        buf->location[n] = '\0';
    } else if (len > 24 &&
               !strncasecmp(buffer, "3gpp-sbi-producer-id:", 21)) {
        const char *v = buffer + 21;
        size_t n;

        while (*v == ' ')
            v++;
        n = len - (size_t)(v - buffer);
        while (n > 0 && (v[n-1] == '\r' || v[n-1] == '\n'))
            n--;
        if (n >= sizeof(buf->producer_id))
            n = sizeof(buf->producer_id) - 1;
        memcpy(buf->producer_id, v, n);
        buf->producer_id[n] = '\0';
    } else if (len > 14 &&
               !strncasecmp(buffer, "content-type:", 13)) {
        const char *v = buffer + 13;
        size_t n;

        while (*v == ' ' || *v == '\t')
            v++;
        n = len - (size_t)(v - buffer);
        while (n > 0 && (v[n-1] == '\r' || v[n-1] == '\n'))
            n--;
        if (n >= sizeof(buf->content_type))
            n = sizeof(buf->content_type) - 1;
        memcpy(buf->content_type, v, n);
        buf->content_type[n] = '\0';
    }
    return len;
}

static int http_call(const char *method, const char *url, const char *body,
        const char *const *extra_headers, int num_extra,
        long timeout_ms, long *status, http_buf_t *resp)
{
    CURL *curl;
    CURLcode rc;
    struct curl_slist *headers = NULL;
    int i;

    memset(resp, 0, sizeof(*resp));
    curl = curl_easy_init();
    if (!curl)
        return -1;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION,
            CURL_HTTP_VERSION_2_PRIOR_KNOWLEDGE);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 2000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, resp);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, resp);

    headers = curl_slist_append(headers, "User-Agent: SMF");
    headers = curl_slist_append(headers, "Accept: application/json");
    if (body)
        headers = curl_slist_append(headers,
                "Content-Type: application/json");
    for (i = 0; i < num_extra; i++)
        headers = curl_slist_append(headers, extra_headers[i]);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    if (body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    }
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);

    rc = curl_easy_perform(curl);
    if (status)
        (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK) {
        ogs_warn("[nchf] HTTP error %d: %s", (int)rc,
                curl_easy_strerror(rc));
        if (resp->data) {
            free(resp->data);
            resp->data = NULL;
            resp->len = 0;
        }
        return -1;
    }
    return 0;
}

/* Emit exact unsigned decimal JSON numbers without double rounding. */
static void nchf_json_add_u64(cJSON *obj, const char *key, uint64_t v)
{
    char buf[32];
    cJSON *raw;

    snprintf(buf, sizeof(buf), "%llu", (unsigned long long)v);
    raw = cJSON_CreateRaw(buf);
    if (raw)
        cJSON_AddItemToObject(obj, key, raw);
}

static char *build_body(const nchf_job_t *job)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *units, *unit, *requested, *used, *nf, *pdu_chg, *pdu_info;
    char *json;

    if (!root)
        return NULL;
    if (job->used > NCHF_MAX_EXACT_INT ||
            job->requested > NCHF_MAX_EXACT_INT) {
        ogs_error("[nchf] unsupported volume range used=%llu requested=%llu",
                (unsigned long long)job->used,
                (unsigned long long)job->requested);
        cJSON_Delete(root);
        return NULL;
    }

    cJSON_AddStringToObject(root, "invocationTimeStamp", job->timestamp);
    nchf_json_add_u64(root, "invocationSequenceNumber", job->seq);
    {
        char supi[48];
        snprintf(supi, sizeof(supi), "imsi-%s", job->imsi);
        cJSON_AddStringToObject(root, "subscriberIdentifier", supi);
    }

    nf = cJSON_CreateObject();
    if (nf) {
        cJSON_AddStringToObject(nf, "nFName", nchf.nf_instance_id);
        cJSON_AddStringToObject(nf, "nodeFunctionality", "SMF");
        cJSON_AddItemToObject(root, "nfConsumerIdentification", nf);
    }

    units = cJSON_CreateArray();
    unit = cJSON_CreateObject();
    if (!units || !unit) {
        if (units) cJSON_Delete(units);
        if (unit) cJSON_Delete(unit);
        cJSON_Delete(root);
        return NULL;
    }
    nchf_json_add_u64(unit, "ratingGroup",
            smf_self()->charging.nchf_rating_group);
    requested = cJSON_CreateObject();
    if (requested) {
        nchf_json_add_u64(requested, "totalVolume", job->requested);
        cJSON_AddItemToObject(unit, "requestedUnit", requested);
    }
    if (job->used > 0) {
        used = cJSON_CreateArray();
        if (used) {
            cJSON *container = cJSON_CreateObject();

            if (container) {
                nchf_json_add_u64(container, "totalVolume", job->used);
                nchf_json_add_u64(container, "localSequenceNumber", 1);
                cJSON_AddItemToArray(used, container);
            }
            cJSON_AddItemToObject(unit, "usedUnitContainer", used);
        }
    }
    cJSON_AddItemToArray(units, unit);
    cJSON_AddItemToObject(root, "multipleUnitUsage", units);

    pdu_chg = cJSON_CreateObject();
    nchf_json_add_u64(pdu_chg, "chargingId", job->charging_id);
    pdu_info = cJSON_CreateObject();
    if (pdu_info) {
        char dnn[sizeof(job->dnn)];
        size_t di;

        ogs_cpystrn(dnn, job->dnn, sizeof(dnn));
        for (di = 0; dnn[di]; di++)
            dnn[di] = (char)tolower((unsigned char)dnn[di]);
        nchf_json_add_u64(pdu_info, "pduSessionID", job->psi);
        cJSON_AddStringToObject(pdu_info, "dnnId", dnn);
        cJSON_AddItemToObject(pdu_chg, "pduSessionInformation", pdu_info);
    }
    cJSON_AddItemToObject(root, "pDUSessionChargingInformation", pdu_chg);

    json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}

static bool smf_nchf_uses_scp(void)
{
    return smf_self()->charging.nchf_scp_uri[0] != 0;
}

/* Resolve the CHF api root via Nnrf discovery through the same transport. */
static bool discover_chf_apiroot(char *out, size_t out_size)
{
    char url[768];
    const char *base = smf_nchf_uses_scp() ?
        smf_self()->charging.nchf_scp_uri :
        smf_self()->charging.nchf_uri;
    const char *headers[2];
    int num_headers = 0;
    http_buf_t resp;
    long status = 0;
    cJSON *root = NULL, *instances, *inst, *services, *svc, *endpoints, *ep;
    cJSON *arr, *item;
    const char *scheme = "http";
    const char *addr = NULL;
    int port = 80;
    bool ok = false;

    if (smf_nchf_uses_scp()) {
        headers[num_headers++] =
            "3gpp-Sbi-Discovery-target-nf-type: NRF";
        headers[num_headers++] =
            "3gpp-Sbi-Discovery-service-names: nnrf-disc";
    }
    snprintf(url, sizeof(url),
        "%s/nnrf-disc/v1/nf-instances?"
        "target-nf-type=CHF&requester-nf-type=SMF"
        "&service-names=nchf-convergedcharging", base);

    if (http_call("GET", url, NULL, headers, num_headers,
                smf_self()->charging.nchf_timeout_ms, &status, &resp) != 0)
        return false;
    if (status != 200 || !resp.data) {
        free(resp.data);
        return false;
    }
    root = cJSON_Parse(resp.data);
    free(resp.data);
    if (!root)
        return false;

    instances = cJSON_GetObjectItemCaseSensitive(root, "nfInstances");
    inst = cJSON_IsArray(instances) ? cJSON_GetArrayItem(instances, 0) : NULL;
    if (!inst)
        goto end;

    services = cJSON_GetObjectItemCaseSensitive(inst, "nfServices");
    svc = cJSON_IsArray(services) ? cJSON_GetArrayItem(services, 0) : NULL;
    if (svc) {
        item = cJSON_GetObjectItemCaseSensitive(svc, "scheme");
        if (cJSON_IsString(item) && item->valuestring[0])
            scheme = item->valuestring;
        endpoints = cJSON_GetObjectItemCaseSensitive(svc, "ipEndPoints");
        ep = cJSON_IsArray(endpoints) ? cJSON_GetArrayItem(endpoints, 0) : NULL;
        if (ep) {
            item = cJSON_GetObjectItemCaseSensitive(ep, "ipv4Address");
            if (cJSON_IsString(item) && item->valuestring[0])
                addr = item->valuestring;
            item = cJSON_GetObjectItemCaseSensitive(ep, "port");
            if (cJSON_IsNumber(item) && item->valuedouble > 0)
                port = (int)item->valuedouble;
        }
    }
    if (!addr) {
        arr = cJSON_GetObjectItemCaseSensitive(inst, "ipv4Addresses");
        item = cJSON_IsArray(arr) ? cJSON_GetArrayItem(arr, 0) : NULL;
        if (cJSON_IsString(item) && item->valuestring[0])
            addr = item->valuestring;
    }
    if (!addr) {
        item = cJSON_GetObjectItemCaseSensitive(inst, "fqdn");
        if (cJSON_IsString(item) && item->valuestring[0])
            addr = item->valuestring;
    }
    if (addr && addr[0]) {
        snprintf(out, out_size, "%s://%s:%d", scheme, addr, port);
        ok = true;
    }

end:
    cJSON_Delete(root);
    return ok;
}

static void deliver(nchf_job_t *job, ogs_diam_gy_message_t *gy,
        const char *ref, const char *producer, const char *apiroot,
        uint32_t seq)
{
    smf_event_t *e;
    smf_nchf_message_t *msg;

    msg = ogs_calloc(1, sizeof(*msg));
    if (!msg) {
        ogs_free(gy);
        return;
    }
    msg->gy_message = gy;
    msg->seq = seq;
    if (ref)
        ogs_cpystrn(msg->ref, ref, sizeof(msg->ref));
    if (producer)
        ogs_cpystrn(msg->producer_id, producer, sizeof(msg->producer_id));
    if (apiroot)
        ogs_cpystrn(msg->target_apiroot, apiroot,
                sizeof(msg->target_apiroot));
    if (job->op_id[0])
        ogs_cpystrn(msg->op_id, job->op_id, sizeof(msg->op_id));
    if (job->charging_session_id[0])
        ogs_cpystrn(msg->session_id, job->charging_session_id,
                sizeof(msg->session_id));
    msg->recovery = job->recovery;
    msg->response_received = job->reply_response_received;
    msg->transport_unknown = job->reply_unknown;
    msg->known_refusal = job->reply_known_refusal;
    msg->resource_closed = job->reply_resource_closed;
    msg->unresolved_financial = job->reply_unresolved_financial;
    msg->settlement_committed = job->reply_settlement_committed;
    msg->release_503_retryable = job->reply_release_503_retryable;
    ogs_cpystrn(msg->cause, job->reply_cause, sizeof(msg->cause));
    msg->http_status = job->reply_status;
    msg->used = job->used;
    msg->ul_octets = job->ul_octets;
    msg->dl_octets = job->dl_octets;

    e = smf_event_new(SMF_EVT_NCHF_MESSAGE);
    if (!e) {
        ogs_free(gy);
        ogs_free(msg);
        return;
    }
    e->sess_id = job->sess_id;
    e->gtp_xact_id = job->xact_id;
    e->pfcp_xact_id = job->xact_id;
    e->nchf_message = msg;

    if (ogs_queue_push(ogs_app()->queue, e) != OGS_OK) {
        ogs_error("[nchf] cannot queue charging response");
        ogs_free(gy);
        ogs_free(msg);
        ogs_free(e);
    } else {
        ogs_pollset_notify(ogs_app()->pollset);
    }
}

static ogs_diam_gy_message_t *make_gy(uint32_t type, uint32_t rc,
        uint64_t granted, uint32_t validity, bool final_unit)
{
    ogs_diam_gy_message_t *gy = ogs_calloc(1, sizeof(*gy));

    if (!gy)
        return NULL;
    gy->cmd_code = OGS_DIAM_GY_CMD_CODE_CREDIT_CONTROL;
    gy->cc_request_type = type;
    gy->result_code = (rc == 2001) ? ER_DIAMETER_SUCCESS :
        ER_DIAMETER_UNABLE_TO_COMPLY;
    gy->err = &gy->result_code;
    gy->cca.result_code = rc;
    if (type != 3) {
        gy->cca.granted.cc_total_octets_present = true;
        gy->cca.granted.cc_total_octets = granted;
        gy->cca.validity_time = validity;
        /* Ask UPF to report at 90% of the granted volume. */
        if (granted / 10 <= UINT32_MAX)
            gy->cca.volume_threshold = (uint32_t)(granted / 10);
        if (final_unit) {
            gy->cca.final.cc_final_action_present = true;
            gy->cca.final.cc_final_action =
                OGS_DIAM_GY_FINAL_UNIT_ACTION_TERMINATE;
        }
    }
    return gy;
}

typedef struct {
    bool response_received;
    bool success;
    long status;
    uint32_t unit_rc;
    uint64_t granted;
    uint32_t validity;
    bool final_unit;
    bool well_formed;
    bool known_refusal;
    bool ambiguous;
    bool resource_closed;
    bool unresolved_financial;
    bool settlement_committed;
    bool late_outcome_retryable;
    char cause[64];
    char ref[128];
    char producer[64];
    char apiroot[256];
} nchf_result_t;

static void nchf_job_free(nchf_job_t *job)
{
    if (!job)
        return;
    if (job->body)
        cJSON_free(job->body);
    ogs_free(job);
}

static void nchf_journal_fill_op(const nchf_job_t *job, smf_journal_op_t *op)
{
    memset(op, 0, sizeof(*op));
    op->schema_version = SMF_JOURNAL_SCHEMA_VERSION;
    ogs_cpystrn(op->op_id, job->op_id, sizeof(op->op_id));
    op->op_type = job->type;
    ogs_cpystrn(op->charging_session_id, job->charging_session_id,
            sizeof(op->charging_session_id));
    ogs_cpystrn(op->subscriber_ref, job->subscriber_ref,
            sizeof(op->subscriber_ref));
    op->psi = job->psi;
    ogs_cpystrn(op->dnn, job->dnn, sizeof(op->dnn));
    ogs_cpystrn(op->charging_path, "nchf", sizeof(op->charging_path));
    ogs_cpystrn(op->session_state,
            job->type == SMF_JOP_RELEASE ? "closing" : "open",
            sizeof(op->session_state));
    ogs_cpystrn(op->ref, job->ref, sizeof(op->ref));
    ogs_cpystrn(op->producer_id, job->producer_id, sizeof(op->producer_id));
    ogs_cpystrn(op->target_apiroot, job->target_apiroot,
            sizeof(op->target_apiroot));
    ogs_cpystrn(op->api_version,
            job->api_version[0] ? job->api_version : "v3",
            sizeof(op->api_version));
    op->seq = job->seq;
    op->last_confirmed_seq = job->seq;
    op->charging_id = job->charging_id;
    op->used = job->used;
    op->requested = job->requested;
    op->ul_octets = job->ul_octets;
    op->dl_octets = job->dl_octets;
    if (job->pfcp_cp_seid)
        op->pfcp_cp_seid = job->pfcp_cp_seid;
    if (job->pfcp_up_seid)
        op->pfcp_up_seid = job->pfcp_up_seid;
    if (job->pfcp_node_addr[0])
        ogs_cpystrn(op->pfcp_node_addr, job->pfcp_node_addr,
                sizeof(op->pfcp_node_addr));
    if (job->pfcp_upf_recovery)
        op->pfcp_upf_recovery = job->pfcp_upf_recovery;
    if (job->pfcp_assoc_generation)
        op->pfcp_assoc_generation = job->pfcp_assoc_generation;
    if (job->pfcp_node_id_type)
        op->pfcp_node_id_type = job->pfcp_node_id_type;
    if (job->pfcp_node_id_value[0])
        ogs_cpystrn(op->pfcp_node_id_value, job->pfcp_node_id_value,
                sizeof(op->pfcp_node_id_value));
    if (job->pfcp_cp_node_id_type)
        op->pfcp_cp_node_id_type = job->pfcp_cp_node_id_type;
    if (job->pfcp_cp_node_id_value[0])
        ogs_cpystrn(op->pfcp_cp_node_id_value, job->pfcp_cp_node_id_value,
                sizeof(op->pfcp_cp_node_id_value));
    if (job->pfcp_ul_far_id)
        op->pfcp_ul_far_id = job->pfcp_ul_far_id;
    if (job->pfcp_dl_far_id)
        op->pfcp_dl_far_id = job->pfcp_dl_far_id;
    if (job->pfcp_urr_id)
        op->urr_id = job->pfcp_urr_id;
    if (job->pfcp_ur_seqn_valid) {
        op->pfcp_ur_seqn = job->pfcp_ur_seqn;
        op->pfcp_ur_seqn_valid = true;
    }
    if (job->body)
        ogs_cpystrn(op->request_body, job->body,
                sizeof(op->request_body));
    op->created_at = (uint64_t)time(NULL);
    op->updated_at = op->created_at;
}

static bool nchf_journal_build(const nchf_job_t *job, uint32_t state,
        const nchf_result_t *res, const char *note, smf_journal_op_t *out)
{
    smf_journal_op_t op;

    if (!job || !job->op_id[0] || !out)
        return false;
    if (!smf_charging_journal_get(job->op_id, &op))
        nchf_journal_fill_op(job, &op);
    op.state = state;
    if (res) {
        if (res->ref[0])
            ogs_cpystrn(op.ref, res->ref, sizeof(op.ref));
        if (res->producer[0])
            ogs_cpystrn(op.producer_id, res->producer, sizeof(op.producer_id));
        if (res->apiroot[0])
            ogs_cpystrn(op.target_apiroot, res->apiroot,
                    sizeof(op.target_apiroot));
        op.granted = res->granted;
        op.validity_time = res->validity;
        op.final_unit = res->final_unit;
        if (res->unit_rc)
            op.result_code = res->unit_rc;
        if (res->status > 0)
            op.http_status = (uint32_t)res->status;
        if (state == SMF_JOP_STATE_PFCP_APPLIED)
            op.pfcp_applied = true;
        if (state == SMF_JOP_STATE_COMPLETED) {
            op.last_confirmed_seq = job->seq;
            if (job->type == SMF_JOP_RELEASE)
                ogs_cpystrn(op.session_state, "closed",
                        sizeof(op.session_state));
        }
    }
    if (note)
        ogs_cpystrn(op.outcome_note, note, sizeof(op.outcome_note));
    op.updated_at = (uint64_t)time(NULL);
    *out = op;
    return true;
}

static bool nchf_journal_record(const nchf_job_t *job, uint32_t state,
        const nchf_result_t *res, const char *note)
{
    smf_journal_op_t op;

    if (!nchf_journal_build(job, state, res, note, &op))
        return false;
    if (!smf_charging_journal_append(&op))
        return false;
    if (state == SMF_JOP_STATE_PREPARED && job->pfcp_ur_seqn_valid)
        (void)smf_charging_journal_note_ur_seqn(
                job->charging_session_id,
                job->pfcp_cp_seid, job->pfcp_up_seid,
                job->pfcp_node_id_type, job->pfcp_node_id_value,
                job->pfcp_assoc_generation ? job->pfcp_assoc_generation :
                    job->pfcp_upf_recovery,
                job->pfcp_urr_id, job->pfcp_ur_seqn);
    return true;
}

static bool nchf_build_request(nchf_job_t *job, char *url, size_t url_size,
        const char *headers[], int *num_headers)
{
    char base[768];
    bool uses_scp = smf_nchf_uses_scp();
    static char apiroot_hdr[300];
    static char producer_hdr[100];
    int n = 0;

    if (uses_scp)
        snprintf(base, sizeof(base), "%s", smf_self()->charging.nchf_scp_uri);
    else
        snprintf(base, sizeof(base), "%s", smf_self()->charging.nchf_uri);
    if (!base[0])
        return false;

    if (job->type == SMF_JOP_CREATE) {
        snprintf(url, url_size,
                "%s/nchf-convergedcharging/v3/chargingdata", base);
        if (uses_scp) {
            headers[n++] = "3gpp-Sbi-Discovery-target-nf-type: CHF";
            headers[n++] =
                "3gpp-Sbi-Discovery-service-names: nchf-convergedcharging";
        }
    } else {
        if (!job->ref[0])
            return false;
        if (uses_scp && !job->target_apiroot[0])
            (void)discover_chf_apiroot(job->target_apiroot,
                    sizeof(job->target_apiroot));
        if (job->type == SMF_JOP_UPDATE)
            snprintf(url, url_size,
                    "%s/nchf-convergedcharging/v3/chargingdata/%s",
                    base, job->ref);
        else
            snprintf(url, url_size,
                    "%s/nchf-convergedcharging/v3/chargingdata/%s/release",
                    base, job->ref);
        if (uses_scp) {
            if (!job->target_apiroot[0])
                return false;
            snprintf(apiroot_hdr, sizeof(apiroot_hdr),
                    "3gpp-Sbi-Target-apiRoot: %s", job->target_apiroot);
            headers[n++] = apiroot_hdr;
            if (job->producer_id[0]) {
                snprintf(producer_hdr, sizeof(producer_hdr),
                        "3gpp-Sbi-Producer-Id: %s", job->producer_id);
                headers[n++] = producer_hdr;
            }
        }
    }
    *num_headers = n;
    return true;
}

static bool nchf_perform_request_attempts(nchf_job_t *job,
        nchf_result_t *res, int retries)
{
    char url[768];
    const char *headers[4];
    int num_headers = 0;
    int attempt;
    bool uses_scp = smf_nchf_uses_scp();
    bool done = false;

    memset(res, 0, sizeof(*res));
    res->unit_rc = 5012;
    ogs_cpystrn(res->producer, job->producer_id, sizeof(res->producer));
    ogs_cpystrn(res->apiroot, job->target_apiroot, sizeof(res->apiroot));

    if (!nchf_build_request(job, url, sizeof(url), headers, &num_headers))
        return false;

    for (attempt = 0; attempt <= retries && !done; attempt++) {
        http_buf_t resp;
        long status = 0;
        int rc;

        /*
         * A bounded gap between existing attempts lets a restarted CHF/SCP
         * accept the same immutable request identity again.  The attempt
         * count and per-attempt timeout are unchanged; no new retry budget
         * or background resend is introduced.
         */
        if (attempt > 0 && !done)
            ogs_msleep(750);
        rc = http_call("POST", url, job->body, headers, num_headers,
                smf_self()->charging.nchf_timeout_ms, &status, &resp);
        if (rc != 0) {
            ogs_warn("[nchf] %s attempt %d: transport failure",
                    job->type == SMF_JOP_CREATE ? "Create" :
                    job->type == SMF_JOP_UPDATE ? "Update" : "Release",
                    attempt + 1);
            continue;
        }
        res->response_received = true;
        res->status = status;
        if (job->type == SMF_JOP_CREATE && status == 201) {
            if (resp.location[0]) {
                const char *slash = strrchr(resp.location, '/');
                if (slash && slash[1])
                    ogs_cpystrn(res->ref, slash + 1, sizeof(res->ref));
            }
            if (resp.producer_id[0])
                ogs_cpystrn(res->producer, resp.producer_id,
                        sizeof(res->producer));
        } else if (job->type == SMF_JOP_UPDATE && status == 200) {
            if (resp.producer_id[0])
                ogs_cpystrn(res->producer, resp.producer_id,
                        sizeof(res->producer));
        }
        {
            smf_nchf_response_result_t ev;
            smf_nchf_evaluate_response_ex(job->type, status, true,
                    resp.content_type, resp.data,
                    job->producer_id, resp.producer_id,
                    smf_self()->charging.nchf_rating_group, &ev);
            res->unit_rc = ev.unit_rc;
            res->granted = ev.granted;
            res->validity = ev.validity;
            res->final_unit = ev.final_unit;
            res->well_formed = ev.well_formed;
            res->success = ev.success;
            res->known_refusal = ev.known_refusal;
            res->ambiguous = ev.ambiguous;
            res->resource_closed = ev.resource_closed;
            res->unresolved_financial = ev.unresolved_financial;
            res->settlement_committed = ev.settlement_committed;
            res->late_outcome_retryable = ev.late_outcome_retryable;
            ogs_cpystrn(res->cause, ev.cause, sizeof(res->cause));
        }
        if (job->type == SMF_JOP_RELEASE &&
                (status == 200 || status == 204 || status == 410)) {
            done = true;
        } else if (job->type == SMF_JOP_CREATE && status == 201) {
            done = true;
        } else if (job->type == SMF_JOP_UPDATE && status == 200) {
            done = true;
        } else if (status >= 400 && status < 500) {
            done = true;
        } else {
            ogs_warn("[nchf] %s HTTP %ld",
                    job->type == SMF_JOP_CREATE ? "Create" :
                    job->type == SMF_JOP_UPDATE ? "Update" : "Release",
                    status);
        }
        if (resp.data) {
            free(resp.data);
            resp.data = NULL;
        }
    }

    if (res->success && uses_scp && !res->apiroot[0])
        (void)discover_chf_apiroot(res->apiroot, sizeof(res->apiroot));
    return res->response_received;
}

static bool nchf_perform_request(nchf_job_t *job, nchf_result_t *res)
{
    return nchf_perform_request_attempts(job, res,
            smf_self()->charging.nchf_retries);
}

static const char *nchf_type_name(uint32_t type)
{
    switch (type) {
    case SMF_JOP_CREATE: return "create";
    case SMF_JOP_UPDATE: return "update";
    case SMF_JOP_RELEASE: return "release";
    default: return "op";
    }
}

static void nchf_failpoint_type(uint32_t type, const char *suffix)
{
    char name[64];

    snprintf(name, sizeof(name), "%s-%s", suffix, nchf_type_name(type));
    nchf_test_failpoint(name);
}

static smf_journal_append_result_e nchf_handoff_write_checked(
        const smf_journal_op_t *expected, smf_journal_op_t *op,
        const char *phase);

static bool nchf_finalize_after_release(const char *session_id)
{
    smf_journal_op_t *all;
    size_t count = 0, i;
    bool ok = true;

    if (!session_id || !session_id[0])
        return true;
    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];
        smf_journal_op_t base;
        uint32_t state;

        if (strcmp(op->charging_session_id, session_id))
            continue;
        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY ||
                op->op_type == SMF_JOP_RELEASE)
            continue;
        if (op->state == SMF_JOP_STATE_RESPONSE_RECEIVED ||
                op->state == SMF_JOP_STATE_RECOVERY_REQUIRED) {
            state = SMF_JOP_STATE_RECOVERY_CLEANED;
            base = *op;
            op->state = state;
            ogs_cpystrn(op->outcome_note, "session_absent_cleanup_release",
                    sizeof(op->outcome_note));
        } else if (op->state == SMF_JOP_STATE_PFCP_APPLIED) {
            state = SMF_JOP_STATE_COMPLETED;
            base = *op;
            op->state = state;
            op->last_confirmed_seq = op->seq;
            ogs_cpystrn(op->outcome_note, "completed_before_cleanup_release",
                    sizeof(op->outcome_note));
        } else {
            continue;
        }
        op->updated_at = (uint64_t)time(NULL);
        if (nchf_handoff_write_checked(&base, op, "finalize-related") !=
                SMF_JOURNAL_APPEND_OK) {
            ogs_error("[nchf] local finalize related write failed op=%s "
                      "state=%u session=%s",
                    op->op_id, state, session_id);
            ok = false;
        }
    }
    smf_charging_journal_free_ops(all);
    if (!smf_charging_journal_close_ur_summary(session_id)) {
        ogs_error("[nchf] local finalize UR summary close failed session=%s",
                session_id);
        ok = false;
    }
    return ok;
}

static bool nchf_result_ambiguous(const nchf_job_t *job,
        const nchf_result_t *final)
{
    (void)job;
    return final->ambiguous || !final->response_received;
}

#define NCHF_RELEASE_HANDOFF_MAX_ATTEMPTS 3
#define NCHF_RELEASE_HANDOFF_BASE_SEC 1

static bool nchf_json_u64(const cJSON *obj, const char *key, uint64_t *out)
{
    cJSON *it;

    if (!obj || !cJSON_IsObject(obj))
        return false;
    it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(it))
        return false;
    if (!(it->valuedouble >= 0) ||
            it->valuedouble > (double)NCHF_MAX_EXACT_INT ||
            it->valuedouble > (double)(uint64_t)it->valuedouble)
        return false;
    *out = (uint64_t)it->valuedouble;
    return true;
}

static bool nchf_json_u32(const cJSON *obj, const char *key, uint32_t *out)
{
    uint64_t v;

    if (!nchf_json_u64(obj, key, &v) || v > UINT32_MAX)
        return false;
    *out = (uint32_t)v;
    return true;
}

static bool nchf_str_ieq(const char *a, const char *b)
{
    if (!a || !b)
        return false;
    return strcasecmp(a, b) == 0;
}

/*
 * Validate that the journaled request body is the immutable original Nchf
 * Release request (single supported rating group, exact invocation sequence,
 * subscriber binding, resource binding and used volume).  Missing or
 * inconsistent fields are never repaired or resent; they are isolated for
 * review.
 */
static bool nchf_handoff_validate_body(const smf_journal_op_t *op,
        uint32_t *rg_out, const char **why)
{
    cJSON *root = NULL, *units, *unit, *arr, *container, *req;
    cJSON *pdu_chg, *pdu_info, *nf, *item;
    const char *sub_prefix = "imsi-";
    const char *sub_id;
    char hash[65];
    uint64_t v;
    uint32_t u;
    uint32_t rg = 0;
    bool ok = false;

    if (why)
        *why = "handoff_body_invalid";
    if (!op || op->op_type != SMF_JOP_RELEASE) {
        if (why) *why = "handoff_not_release";
        return false;
    }
    if (!op->request_body[0] || !op->charging_session_id[0] ||
            !op->ref[0] || !op->op_id[0] || !op->seq || !op->used ||
            !op->subscriber_ref[0]) {
        if (why) *why = "handoff_identity_missing";
        return false;
    }
    if (op->ul_octets > UINT64_MAX - op->dl_octets ||
            op->ul_octets + op->dl_octets < op->used) {
        if (why) *why = "handoff_usage_inconsistent";
        return false;
    }
    root = cJSON_ParseWithOpts(op->request_body, NULL, 1);
    if (!root || !cJSON_IsObject(root)) {
        if (why) *why = "handoff_body_json_invalid";
        goto done;
    }
    if (!nchf_json_u32(root, "invocationSequenceNumber", &u) ||
            u != op->seq) {
        if (why) *why = "handoff_sequence_mismatch";
        goto done;
    }
    item = cJSON_GetObjectItemCaseSensitive(root, "invocationTimeStamp");
    if (!cJSON_IsString(item) || !item->valuestring ||
            !item->valuestring[0]) {
        if (why) *why = "handoff_timestamp_missing";
        goto done;
    }
    item = cJSON_GetObjectItemCaseSensitive(root, "subscriberIdentifier");
    if (!cJSON_IsString(item) || !item->valuestring ||
            strncmp(item->valuestring, sub_prefix, strlen(sub_prefix)) != 0) {
        if (why) *why = "handoff_subscriber_missing";
        goto done;
    }
    sub_id = item->valuestring + strlen(sub_prefix);
    nchf_hash_hex(sub_id, hash);
    if (strcmp(hash, op->subscriber_ref) != 0) {
        if (why) *why = "handoff_subscriber_mismatch";
        goto done;
    }
    nf = cJSON_GetObjectItemCaseSensitive(root, "nfConsumerIdentification");
    if (!cJSON_IsObject(nf)) {
        if (why) *why = "handoff_consumer_missing";
        goto done;
    }
    item = cJSON_GetObjectItemCaseSensitive(nf, "nFName");
    if (!cJSON_IsString(item) || !item->valuestring ||
            !item->valuestring[0]) {
        if (why) *why = "handoff_consumer_missing";
        goto done;
    }
    item = cJSON_GetObjectItemCaseSensitive(nf, "nodeFunctionality");
    if (!cJSON_IsString(item) || !item->valuestring ||
            strcmp(item->valuestring, "SMF") != 0) {
        if (why) *why = "handoff_consumer_mismatch";
        goto done;
    }
    units = cJSON_GetObjectItemCaseSensitive(root, "multipleUnitUsage");
    if (!cJSON_IsArray(units) || cJSON_GetArraySize(units) != 1) {
        if (why) *why = "handoff_group_count_mismatch";
        goto done;
    }
    unit = cJSON_GetArrayItem(units, 0);
    if (!cJSON_IsObject(unit) ||
            !nchf_json_u32(unit, "ratingGroup", &rg)) {
        if (why) *why = "handoff_rating_group_missing";
        goto done;
    }
    if (smf_self()->charging.nchf_rating_group &&
            rg != smf_self()->charging.nchf_rating_group) {
        if (why) *why = "handoff_rating_group_mismatch";
        goto done;
    }
    if (op->release_handoff_rating_group &&
            rg != op->release_handoff_rating_group) {
        if (why) *why = "handoff_rating_group_mismatch";
        goto done;
    }
    req = cJSON_GetObjectItemCaseSensitive(unit, "requestedUnit");
    if (req) {
        if (!cJSON_IsObject(req)) {
            if (why) *why = "handoff_requested_invalid";
            goto done;
        }
        item = cJSON_GetObjectItemCaseSensitive(req, "totalVolume");
        if (item && !nchf_json_u64(req, "totalVolume", &v)) {
            if (why) *why = "handoff_requested_invalid";
            goto done;
        }
    }
    arr = cJSON_GetObjectItemCaseSensitive(unit, "usedUnitContainer");
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != 1) {
        if (why) *why = "handoff_used_group_missing";
        goto done;
    }
    container = cJSON_GetArrayItem(arr, 0);
    if (!cJSON_IsObject(container) ||
            !nchf_json_u64(container, "totalVolume", &v) ||
            v != op->used) {
        if (why) *why = "handoff_used_total_mismatch";
        goto done;
    }
    item = cJSON_GetObjectItemCaseSensitive(container,
            "localSequenceNumber");
    if (item) {
        if (!nchf_json_u32(container, "localSequenceNumber", &u) ||
                u != 1) {
            if (why) *why = "handoff_used_sequence_invalid";
            goto done;
        }
    }
    pdu_chg = cJSON_GetObjectItemCaseSensitive(root,
            "pDUSessionChargingInformation");
    if (!cJSON_IsObject(pdu_chg) ||
            !nchf_json_u32(pdu_chg, "chargingId", &u) ||
            u != op->charging_id) {
        if (why) *why = "handoff_charging_id_mismatch";
        goto done;
    }
    pdu_info = cJSON_GetObjectItemCaseSensitive(pdu_chg,
            "pduSessionInformation");
    if (!cJSON_IsObject(pdu_info) ||
            !nchf_json_u32(pdu_info, "pduSessionID", &u) ||
            u != op->psi) {
        if (why) *why = "handoff_psi_mismatch";
        goto done;
    }
    item = cJSON_GetObjectItemCaseSensitive(pdu_info, "dnnId");
    if (!cJSON_IsString(item) || !item->valuestring ||
            !nchf_str_ieq(item->valuestring, op->dnn)) {
        if (why) *why = "handoff_dnn_mismatch";
        goto done;
    }
    if (rg_out)
        *rg_out = rg;
    ok = true;

done:
    if (root)
        cJSON_Delete(root);
    return ok;
}

static bool nchf_handoff_body_hash_ok(const smf_journal_op_t *op)
{
    char hash[65];

    if (!op || !op->release_handoff_body_hash[0] ||
            !op->request_body[0])
        return false;
    nchf_hash_hex(op->request_body, hash);
    return strcmp(hash, op->release_handoff_body_hash) == 0;
}

static uint64_t nchf_handoff_now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static uint64_t nchf_handoff_backoff_ms(uint32_t attempts)
{
    uint64_t shift = attempts > 4 ? 4 : attempts;

    return ((uint64_t)NCHF_RELEASE_HANDOFF_BASE_SEC << shift) * 1000ULL;
}

#define NCHF_HANDOFF_WRITE_BACKOFF_BASE_MS 500ULL
#define NCHF_HANDOFF_WRITE_BACKOFF_MAX_MS  4000ULL
#define NCHF_HANDOFF_WRITE_DEGRADED_AFTER  3U

typedef enum {
    NCHF_HANDOFF_PENDING_APPEND = 1,
    NCHF_HANDOFF_PENDING_EXPOSURE = 2,
    NCHF_HANDOFF_PENDING_FINALIZE = 3,
} nchf_handoff_pending_kind_e;

typedef struct nchf_handoff_pending_s {
    struct nchf_handoff_pending_s *next;
    nchf_handoff_pending_kind_e kind;
    smf_journal_op_t base;
    smf_journal_op_t op;
    char session_id[65];
    char phase[48];
    uint64_t next_try_ms;
    uint32_t failures;
    bool degraded;
} nchf_handoff_pending_t;

typedef struct nchf_handoff_defer_s {
    struct nchf_handoff_defer_s *next;
    char op_id[65];
    uint64_t next_try_ms;
    uint32_t failures;
    bool degraded;
} nchf_handoff_defer_t;

/* Nchf worker thread is the single owner of both lists. */
static nchf_handoff_pending_t *handoff_pending;
static nchf_handoff_defer_t *handoff_defers;

static uint64_t nchf_handoff_write_backoff_ms(uint32_t failures)
{
    uint64_t delay = NCHF_HANDOFF_WRITE_BACKOFF_BASE_MS;

    while (failures-- && delay < NCHF_HANDOFF_WRITE_BACKOFF_MAX_MS)
        delay <<= 1;
    return delay > NCHF_HANDOFF_WRITE_BACKOFF_MAX_MS ?
        NCHF_HANDOFF_WRITE_BACKOFF_MAX_MS : delay;
}

static bool nchf_handoff_snapshot_equal(const smf_journal_op_t *a,
        const smf_journal_op_t *b)
{
    if (!a || !b)
        return false;
    return strcmp(a->op_id, b->op_id) == 0 &&
        a->op_type == b->op_type &&
        a->state == b->state &&
        strcmp(a->charging_session_id, b->charging_session_id) == 0 &&
        strcmp(a->ref, b->ref) == 0 &&
        a->seq == b->seq &&
        a->used == b->used &&
        a->ul_octets == b->ul_octets &&
        a->dl_octets == b->dl_octets &&
        strcmp(a->release_handoff_body_hash,
            b->release_handoff_body_hash) == 0 &&
        a->release_handoff_state == b->release_handoff_state &&
        a->release_handoff_attempts == b->release_handoff_attempts &&
        a->release_handoff_max_attempts == b->release_handoff_max_attempts &&
        a->release_handoff_next_at == b->release_handoff_next_at &&
        a->release_handoff_last_status == b->release_handoff_last_status &&
        a->http_status == b->http_status &&
        strcmp(a->release_handoff_last_cause,
            b->release_handoff_last_cause) == 0 &&
        strcmp(a->outcome_note, b->outcome_note) == 0 &&
        a->result_code == b->result_code &&
        a->last_confirmed_seq == b->last_confirmed_seq &&
        strcmp(a->session_state, b->session_state) == 0;
}

static const char *nchf_handoff_pending_key(
        const nchf_handoff_pending_t *p)
{
    if (p->kind == NCHF_HANDOFF_PENDING_FINALIZE)
        return p->session_id;
    return p->op.op_id;
}

static bool nchf_handoff_pending_contains(const char *op_id)
{
    nchf_handoff_pending_t *p;

    for (p = handoff_pending; p; p = p->next) {
        if (p->kind == NCHF_HANDOFF_PENDING_APPEND &&
                strcmp(p->op.op_id, op_id) == 0)
            return true;
    }
    return false;
}

static nchf_handoff_defer_t *nchf_handoff_defer_find(const char *op_id)
{
    nchf_handoff_defer_t *d;

    for (d = handoff_defers; d; d = d->next) {
        if (strcmp(d->op_id, op_id) == 0)
            return d;
    }
    return NULL;
}

static bool nchf_handoff_defer_blocked(const char *op_id, uint64_t now)
{
    nchf_handoff_defer_t *d = nchf_handoff_defer_find(op_id);

    return d && d->next_try_ms > now;
}

static void nchf_handoff_defer_clear(const char *op_id)
{
    nchf_handoff_defer_t **pp = &handoff_defers;

    while (*pp) {
        if (strcmp((*pp)->op_id, op_id) == 0) {
            nchf_handoff_defer_t *d = *pp;
            *pp = d->next;
            ogs_free(d);
            return;
        }
        pp = &(*pp)->next;
    }
}

static void nchf_handoff_defer_fail(const char *op_id, const char *phase,
        smf_journal_append_result_e result, uint64_t not_before_ms)
{
    nchf_handoff_defer_t *d = nchf_handoff_defer_find(op_id);
    uint64_t now = nchf_handoff_now_ms();
    uint64_t delay;
    bool just_degraded = false;

    if (!d) {
        d = ogs_calloc(1, sizeof(*d));
        if (!d)
            return;
        ogs_cpystrn(d->op_id, op_id, sizeof(d->op_id));
        d->next = handoff_defers;
        handoff_defers = d;
    }
    delay = nchf_handoff_write_backoff_ms(d->failures);
    d->failures++;
    if (d->failures >= NCHF_HANDOFF_WRITE_DEGRADED_AFTER && !d->degraded) {
        d->degraded = true;
        just_degraded = true;
    }
    d->next_try_ms = now + delay;
    if (not_before_ms > d->next_try_ms)
        d->next_try_ms = not_before_ms;
    if (d->failures <= 3 || d->failures % 5 == 0 || just_degraded) {
        ogs_error("[nchf] Release handoff %s write deferred op=%s "
                  "result=%d failures=%u backoff_ms=%llu degraded=%d; "
                  "no HTTP sent",
                phase, op_id, (int)result, d->failures,
                (unsigned long long)(d->next_try_ms > now ?
                    d->next_try_ms - now : 0), d->degraded ? 1 : 0);
    }
}

static bool nchf_handoff_recovery_exposed(const smf_journal_op_t *op)
{
    char id[65];
    smf_journal_op_t rec;
    const char *note;
    uint32_t status;

    if (!op || !op->charging_session_id[0])
        return true;
    note = op->outcome_note[0] ? op->outcome_note :
        "release_final_usage_unresolved";
    status = op->release_handoff_last_status ?
        op->release_handoff_last_status : op->http_status;
    smf_nchf_recovery_make_op_id(op->charging_session_id, SMF_JOP_RECOVERY,
            0, id);
    if (!smf_charging_journal_get(id, &rec))
        return false;
    return rec.op_type == SMF_JOP_RECOVERY &&
        strcmp(rec.charging_session_id, op->charging_session_id) == 0 &&
        rec.state == SMF_JOP_STATE_UNRESOLVED &&
        rec.recovery_stage == SMF_JOP_REC_STAGE_UNRESOLVED &&
        rec.recovery_class == SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE &&
        rec.used == op->used &&
        rec.ul_octets == op->ul_octets &&
        rec.dl_octets == op->dl_octets &&
        rec.http_status == status &&
        strcmp(rec.outcome_note, note) == 0 &&
        !rec.recovery_financial_settled &&
        rec.pfcp_pending == 0 &&
        smf_charging_journal_op_confirmed(id);
}

static bool nchf_handoff_needs_unresolved(const smf_journal_op_t *op)
{
    if (!op || !op->charging_session_id[0])
        return false;
    if (op->state == SMF_JOP_STATE_UNRESOLVED ||
            op->state == SMF_JOP_STATE_HANDOFF_REVIEW ||
            op->state == SMF_JOP_STATE_HANDOFF_EXHAUSTED)
        return true;
    return op->state == SMF_JOP_STATE_TERMINAL_FAILURE &&
        op->release_handoff_state == SMF_RELEASE_HANDOFF_REVIEW;
}

static void nchf_handoff_pending_enqueue_append(
        const smf_journal_op_t *expected, const smf_journal_op_t *op,
        const char *phase)
{
    nchf_handoff_pending_t *p;

    if (!expected || !op)
        return;
    for (p = handoff_pending; p; p = p->next) {
        if (p->kind == NCHF_HANDOFF_PENDING_APPEND &&
                strcmp(p->op.op_id, op->op_id) == 0) {
            bool first_refresh = p->failures == 0 && !p->degraded;
            p->base = *expected;
            p->op = *op;
            ogs_cpystrn(p->phase, phase ? phase : "transition",
                    sizeof(p->phase));
            if (first_refresh)
                ogs_warn("[nchf] Release handoff %s op=%s pending append "
                         "deduplicated without replacing identity",
                        p->phase, p->op.op_id);
            return;
        }
    }
    p = ogs_calloc(1, sizeof(*p));
    if (!p) {
        ogs_error("[nchf] handoff pending retry allocation failed op=%s",
                op->op_id);
        return;
    }
    p->kind = NCHF_HANDOFF_PENDING_APPEND;
    p->base = *expected;
    p->op = *op;
    ogs_cpystrn(p->phase, phase ? phase : "transition", sizeof(p->phase));
    p->next_try_ms = nchf_handoff_now_ms() +
        nchf_handoff_write_backoff_ms(0);
    p->next = handoff_pending;
    handoff_pending = p;
    ogs_error("[nchf] Release handoff %s op=%s not yet durable; queued "
              "local write retry (no HTTP resend)",
            p->phase, op->op_id);
}

static void nchf_handoff_pending_enqueue_exposure(
        const smf_journal_op_t *op)
{
    nchf_handoff_pending_t *p;

    if (!op || !op->op_id[0])
        return;
    for (p = handoff_pending; p; p = p->next) {
        if (p->kind == NCHF_HANDOFF_PENDING_EXPOSURE &&
                strcmp(p->op.op_id, op->op_id) == 0) {
            p->op = *op;
            return;
        }
    }
    p = ogs_calloc(1, sizeof(*p));
    if (!p) {
        ogs_error("[nchf] exposure retry allocation failed op=%s",
                op->op_id);
        return;
    }
    p->kind = NCHF_HANDOFF_PENDING_EXPOSURE;
    p->op = *op;
    ogs_cpystrn(p->phase, "recovery-exposure", sizeof(p->phase));
    p->next_try_ms = nchf_handoff_now_ms() +
        nchf_handoff_write_backoff_ms(0);
    p->next = handoff_pending;
    handoff_pending = p;
    ogs_error("[nchf] Release unresolved exposure write pending op=%s; "
              "queued local retry (no HTTP resend)", op->op_id);
}

static void nchf_handoff_pending_enqueue_finalize(const char *session_id)
{
    nchf_handoff_pending_t *p;

    if (!session_id || !session_id[0])
        return;
    for (p = handoff_pending; p; p = p->next) {
        if (p->kind == NCHF_HANDOFF_PENDING_FINALIZE &&
                strcmp(p->session_id, session_id) == 0)
            return;
    }
    p = ogs_calloc(1, sizeof(*p));
    if (!p) {
        ogs_error("[nchf] finalize retry allocation failed session=%s",
                session_id);
        return;
    }
    p->kind = NCHF_HANDOFF_PENDING_FINALIZE;
    ogs_cpystrn(p->session_id, session_id, sizeof(p->session_id));
    ogs_cpystrn(p->phase, "finalize", sizeof(p->phase));
    p->next_try_ms = nchf_handoff_now_ms() +
        nchf_handoff_write_backoff_ms(0);
    p->next = handoff_pending;
    handoff_pending = p;
    ogs_error("[nchf] Release local finalize write pending session=%s; "
              "queued local retry (no HTTP resend)", session_id);
}

/* Confirm a single durable transition.  A durable record with stale cache is
 * accepted only after reload proves the exact snapshot; an unconfirmed fsync
 * is never accepted as durable. */
static void nchf_schedule_exposure_retry(const char *session_id,
        const char *op_id)
{
    smf_journal_op_t op, *all;
    size_t count = 0, i;
    bool have = false;

    if (op_id && smf_charging_journal_get(op_id, &op) &&
            nchf_handoff_needs_unresolved(&op) &&
            op.state == SMF_JOP_STATE_UNRESOLVED) {
        have = true;
    } else {
        all = smf_charging_journal_get_all(&count);
        for (i = 0; all && i < count; i++) {
            if (all[i].op_type != SMF_JOP_RELEASE ||
                    all[i].state != SMF_JOP_STATE_UNRESOLVED ||
                    strcmp(all[i].charging_session_id, session_id))
                continue;
            if (!have || all[i].updated_at >= op.updated_at) {
                op = all[i];
                have = true;
            }
        }
        smf_charging_journal_free_ops(all);
    }
    if (have)
        nchf_handoff_pending_enqueue_exposure(&op);
}

static smf_journal_append_result_e nchf_handoff_write_checked(
        const smf_journal_op_t *expected, smf_journal_op_t *op,
        const char *phase)
{
    smf_journal_append_result_e r;
    smf_journal_op_t current;
    bool have_current;

    if (!op)
        return SMF_JOURNAL_APPEND_BEFORE_WRITE;
    have_current = smf_charging_journal_get(op->op_id, &current);
    if (have_current && nchf_handoff_snapshot_equal(&current, op)) {
        if (smf_charging_journal_op_confirmed(op->op_id)) {
            ogs_warn("[nchf] handoff %s op=%s already durable", phase,
                    op->op_id);
            return SMF_JOURNAL_APPEND_OK;
        }
        if (smf_charging_journal_confirm_unconfirmed()) {
            ogs_warn("[nchf] handoff %s op=%s unconfirmed tail confirmed",
                    phase, op->op_id);
            return SMF_JOURNAL_APPEND_OK;
        }
        ogs_error("[nchf] handoff %s op=%s unconfirmed tail confirm failed",
                phase, op->op_id);
        return SMF_JOURNAL_APPEND_UNCERTAIN_WRITE;
    }
    if (expected)
        r = smf_charging_journal_append_checked(expected, op);
    else
        r = smf_charging_journal_append_ex(op);
    if (r == SMF_JOURNAL_APPEND_OK)
        return r;
    if (r == SMF_JOURNAL_APPEND_INDEX_FAILED) {
        if (smf_charging_journal_reload() &&
                smf_charging_journal_get(op->op_id, &current) &&
                nchf_handoff_snapshot_equal(&current, op) &&
                smf_charging_journal_op_confirmed(op->op_id)) {
            ogs_warn("[nchf] handoff %s op=%s durable; cache reload "
                     "confirmed stale-index append", phase, op->op_id);
            return SMF_JOURNAL_APPEND_OK;
        }
    } else if (r == SMF_JOURNAL_APPEND_UNCERTAIN_WRITE) {
        /* Reconcile readable state; keep unconfirmed marker until a real
         * fsync succeeds. */
        (void)smf_charging_journal_reload();
    }
    ogs_error("[nchf] Release handoff %s append failed op=%s result=%d "
              "state=%u handoff=%u; terminal/finalize deferred",
            phase, op->op_id, (int)r, op->state,
            op->release_handoff_state);
    return r;
}

static void nchf_handoff_after_durable(const smf_journal_op_t *op);
static void nchf_complete_recovery_record(const char *session_id);

static bool nchf_handoff_finish_transition(const smf_journal_op_t *expected,
        smf_journal_op_t *op, const char *phase)
{
    smf_journal_append_result_e r;

    if (!op)
        return false;
    r = nchf_handoff_write_checked(expected, op, phase);
    if (r == SMF_JOURNAL_APPEND_OK) {
        nchf_handoff_defer_clear(op->op_id);
        nchf_handoff_after_durable(op);
        return true;
    }
    if (r == SMF_JOURNAL_APPEND_CONFLICT) {
        ogs_error("[nchf] Release handoff %s op=%s base conflict; stale "
                  "transition dropped", phase, op->op_id);
        return false;
    }
    nchf_handoff_pending_enqueue_append(expected, op, phase);
    return false;
}

static void nchf_handoff_pending_defer(nchf_handoff_pending_t *p,
        uint64_t now)
{
    p->failures++;
    if (p->failures >= NCHF_HANDOFF_WRITE_DEGRADED_AFTER)
        p->degraded = true;
    p->next_try_ms = now + nchf_handoff_write_backoff_ms(p->failures - 1);
    if (p->failures <= 3 || p->failures % 5 == 0) {
        ogs_error("[nchf] Release handoff %s local retry still failing "
                  "key=%s failures=%u next_retry_ms=%llu degraded=%d",
                p->phase, nchf_handoff_pending_key(p), p->failures,
                (unsigned long long)(p->next_try_ms - now),
                p->degraded ? 1 : 0);
    }
}

static bool nchf_handoff_process_pending(void)
{
    nchf_handoff_pending_t **pp, *p = NULL;
    uint64_t now = nchf_handoff_now_ms();

    for (pp = &handoff_pending; *pp; pp = &(*pp)->next) {
        if ((*pp)->next_try_ms <= now) {
            p = *pp;
            break;
        }
    }
    if (!p)
        return false;

    if (p->kind == NCHF_HANDOFF_PENDING_APPEND) {
        smf_journal_op_t done = p->op;
        smf_journal_append_result_e r;

        r = nchf_handoff_write_checked(&p->base, &done, p->phase);
        if (r == SMF_JOURNAL_APPEND_OK) {
            char phase[48];
            ogs_cpystrn(phase, p->phase, sizeof(phase));
            *pp = p->next;
            ogs_free(p);
            nchf_handoff_defer_clear(done.op_id);
            ogs_warn("[nchf] Release handoff %s durable after local retry "
                     "op=%s state=%u handoff=%u",
                    phase, done.op_id, done.state,
                    done.release_handoff_state);
            nchf_handoff_after_durable(&done);
            return true;
        }
        if (r == SMF_JOURNAL_APPEND_CONFLICT) {
            ogs_error("[nchf] Release handoff %s op=%s base conflict on "
                      "local retry; dropping stale transition",
                    p->phase, p->op.op_id);
            *pp = p->next;
            ogs_free(p);
            return true;
        }
        nchf_handoff_pending_defer(p, now);
        return true;
    }

    if (p->kind == NCHF_HANDOFF_PENDING_EXPOSURE) {
        const char *note = p->op.outcome_note[0] ?
            p->op.outcome_note : "release_final_usage_unresolved";
        uint32_t status = p->op.release_handoff_last_status ?
            p->op.release_handoff_last_status : p->op.http_status;

        if (nchf_handoff_recovery_exposed(&p->op)) {
            *pp = p->next;
            ogs_free(p);
            return true;
        }
        if (smf_charging_recovery_mark_release_unresolved(
                    NULL, p->op.charging_session_id, note,
                    p->op.used, p->op.ul_octets, p->op.dl_octets,
                    status, SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE) &&
                nchf_handoff_recovery_exposed(&p->op)) {
            ogs_warn("[nchf] Release unresolved exposure repaired op=%s "
                     "session=%s used=%llu",
                    p->op.op_id, p->op.charging_session_id,
                    (unsigned long long)p->op.used);
            *pp = p->next;
            ogs_free(p);
            return true;
        }
        nchf_handoff_pending_defer(p, now);
        return true;
    }

    if (p->kind == NCHF_HANDOFF_PENDING_FINALIZE) {
        if (nchf_finalize_after_release(p->session_id)) {
            ogs_warn("[nchf] Release local finalize repaired session=%s",
                    p->session_id);
            *pp = p->next;
            ogs_free(p);
            return true;
        }
        nchf_handoff_pending_defer(p, now);
        return true;
    }

    *pp = p->next;
    ogs_free(p);
    return true;
}

static bool nchf_worker_local_finalize_session(const char *session_id)
{
    if (!session_id || !session_id[0])
        return true;
    if (nchf_finalize_after_release(session_id))
        return true;
    nchf_handoff_pending_enqueue_finalize(session_id);
    return false;
}

bool smf_nchf_local_finalize_session(const char *session_id)
{
    if (!session_id || !session_id[0])
        return true;
    if (nchf_worker_tls || !nchf.running || !nchf.enabled)
        return nchf_worker_local_finalize_session(session_id);
    if (!nchf_local_task_enqueue(NCHF_LOCAL_FINALIZE_SESSION, NULL,
                session_id, NULL)) {
        ogs_error("[nchf] local task enqueue failed kind=finalize-session session=%s",
                session_id);
        return false;
    }
    /* Queued on the single-owner worker; caller must not publish completion. */
    return false;
}

static void nchf_handoff_after_durable(const smf_journal_op_t *op)
{
    const char *note;
    uint32_t status;

    if (!op)
        return;
    if (op->state == SMF_JOP_STATE_COMPLETED &&
            op->op_type == SMF_JOP_RELEASE &&
            (op->release_handoff_state == SMF_RELEASE_HANDOFF_COMMITTED ||
             op->release_handoff_version != SMF_RELEASE_HANDOFF_VERSION)) {
        if (op->release_handoff_version == SMF_RELEASE_HANDOFF_VERSION) {
            ogs_info("[nchf] Release handoff committed op=%s session=%s "
                     "status=%u", op->op_id, op->charging_session_id,
                    op->release_handoff_last_status);
        } else {
            ogs_info("[nchf] Release terminal committed op=%s session=%s "
                     "status=%u; local finalize",
                    op->op_id, op->charging_session_id, op->http_status);
        }
        if (!smf_nchf_local_finalize_session(op->charging_session_id)) {
            ogs_error("[nchf] Release local finalize incomplete op=%s "
                      "session=%s; retry queued",
                    op->op_id, op->charging_session_id);
        } else {
            nchf_complete_recovery_record(op->charging_session_id);
        }
        return;
    }
    if (nchf_handoff_needs_unresolved(op)) {
        note = op->outcome_note[0] ? op->outcome_note :
            "release_final_usage_unresolved";
        status = op->release_handoff_last_status ?
            op->release_handoff_last_status : op->http_status;
        if (!nchf_handoff_recovery_exposed(op)) {
            ogs_error("[nchf] Release handoff unresolved durable op=%s "
                      "session=%s state=%u status=%u note=%s used=%llu",
                    op->op_id, op->charging_session_id, op->state,
                    status, note, (unsigned long long)op->used);
            if (!smf_charging_recovery_mark_release_unresolved(
                        NULL, op->charging_session_id, note,
                        op->used, op->ul_octets, op->dl_octets, status,
                        SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE) ||
                    !nchf_handoff_recovery_exposed(op)) {
                ogs_error("[nchf] Release unresolved exposure write failed "
                          "op=%s session=%s; local retry queued",
                        op->op_id, op->charging_session_id);
                nchf_handoff_pending_enqueue_exposure(op);
            }
        }
        return;
    }
    if (op->state == SMF_JOP_STATE_HANDOFF_PENDING &&
            op->release_handoff_state == SMF_RELEASE_HANDOFF_PENDING) {
        ogs_warn("[nchf] Release handoff durable reschedule op=%s "
                 "attempts=%u/%u next_at=%llu note=%s",
                op->op_id, op->release_handoff_attempts,
                op->release_handoff_max_attempts,
                (unsigned long long)op->release_handoff_next_at,
                op->outcome_note);
    }
}

static bool nchf_handoff_mark_review(smf_journal_op_t *op, uint32_t status,
        const char *cause, const char *note)
{
    smf_journal_op_t base;

    if (!op)
        return false;
    base = *op;
    op->state = SMF_JOP_STATE_HANDOFF_REVIEW;
    op->release_handoff_version = SMF_RELEASE_HANDOFF_VERSION;
    op->release_handoff_state = SMF_RELEASE_HANDOFF_REVIEW;
    op->release_handoff_next_at = 0;
    if (status)
        op->release_handoff_last_status = status;
    if (cause)
        ogs_cpystrn(op->release_handoff_last_cause, cause,
                sizeof(op->release_handoff_last_cause));
    if (note)
        ogs_cpystrn(op->outcome_note, note, sizeof(op->outcome_note));
    op->updated_at = (uint64_t)time(NULL);
    return nchf_handoff_finish_transition(&base, op, "review");
}

static bool nchf_handoff_mark_exhausted(const smf_journal_op_t *expected,
        smf_journal_op_t *op)
{
    smf_journal_op_t base;

    if (!op)
        return false;
    base = expected ? *expected : *op;
    op->state = SMF_JOP_STATE_HANDOFF_EXHAUSTED;
    op->release_handoff_state = SMF_RELEASE_HANDOFF_EXHAUSTED;
    op->release_handoff_next_at = 0;
    op->release_handoff_last_status = 503;
    ogs_cpystrn(op->release_handoff_last_cause,
            "LATE_USAGE_OUTCOME_PERSIST_FAILED",
            sizeof(op->release_handoff_last_cause));
    ogs_cpystrn(op->outcome_note, "release_503_handoff_exhausted",
            sizeof(op->outcome_note));
    op->updated_at = (uint64_t)time(NULL);
    return nchf_handoff_finish_transition(&base, op, "exhausted");
}

static bool nchf_handoff_mark_stopped_unresolved(smf_journal_op_t *op,
        uint32_t status, const char *cause)
{
    smf_journal_op_t base;

    if (!op)
        return false;
    base = *op;
    op->state = SMF_JOP_STATE_UNRESOLVED;
    op->release_handoff_state = SMF_RELEASE_HANDOFF_STOPPED_UNRESOLVED;
    op->release_handoff_next_at = 0;
    if (status) {
        op->http_status = status;
        op->release_handoff_last_status = status;
    }
    if (cause && cause[0])
        ogs_cpystrn(op->release_handoff_last_cause, cause,
                sizeof(op->release_handoff_last_cause));
    ogs_cpystrn(op->outcome_note, "release_final_usage_unresolved",
            sizeof(op->outcome_note));
    op->updated_at = (uint64_t)time(NULL);
    return nchf_handoff_finish_transition(&base, op, "unresolved");
}

static bool nchf_handoff_mark_committed(smf_journal_op_t *op, uint32_t status)
{
    smf_journal_op_t base;

    if (!op)
        return false;
    base = *op;
    op->state = SMF_JOP_STATE_COMPLETED;
    op->release_handoff_state = SMF_RELEASE_HANDOFF_COMMITTED;
    op->release_handoff_next_at = 0;
    op->http_status = status;
    op->release_handoff_last_status = status;
    op->last_confirmed_seq = op->seq;
    ogs_cpystrn(op->outcome_note, "release_completed",
            sizeof(op->outcome_note));
    op->updated_at = (uint64_t)time(NULL);
    return nchf_handoff_finish_transition(&base, op, "committed");
}

static void nchf_handoff_wake(void)
{
    if (!nchf.running)
        return;
    pthread_mutex_lock(&nchf.lock);
    pthread_cond_signal(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);
}

/*
 * Persist durable redelivery eligibility for the original immutable Release
 * operation.  Returns 1 when PENDING is durable, 2 when the record was
 * isolated for review, 0 when persistence failed (caller keeps conservative
 * behavior).  No request is dispatched here.
 */
static int nchf_handoff_persist_503(const char *op_id,
        const nchf_result_t *res)
{
    smf_journal_op_t op;
    uint32_t rg = 0;
    const char *why = NULL;
    char hash[65];
    uint64_t now = nchf_handoff_now_ms();

    if (!op_id || !op_id[0] || !res)
        return 0;
    if (!smf_charging_journal_get(op_id, &op)) {
        ogs_error("[nchf] handoff persist: op=%s missing from journal",
                op_id);
        return 0;
    }
    if (op.op_type != SMF_JOP_RELEASE || op.used == 0) {
        nchf_handoff_mark_review(&op, 503, res->cause,
                "release_handoff_identity_incomplete");
        return 2;
    }
    if (op.release_handoff_version == SMF_RELEASE_HANDOFF_VERSION &&
            op.release_handoff_body_hash[0] &&
            !nchf_handoff_body_hash_ok(&op)) {
        nchf_handoff_mark_review(&op, 503, res->cause,
                "release_handoff_body_mismatch");
        return 2;
    }
    if (!nchf_handoff_validate_body(&op, &rg, &why)) {
        nchf_handoff_mark_review(&op, 503, res->cause, why);
        return 2;
    }
    nchf_hash_hex(op.request_body, hash);
    if (op.release_handoff_body_hash[0] &&
            strcmp(hash, op.release_handoff_body_hash) != 0) {
        nchf_handoff_mark_review(&op, 503, res->cause,
                "release_handoff_body_mismatch");
        return 2;
    }
    {
    smf_journal_op_t base = op;

    op.state = SMF_JOP_STATE_HANDOFF_PENDING;
    op.release_handoff_version = SMF_RELEASE_HANDOFF_VERSION;
    op.release_handoff_state = SMF_RELEASE_HANDOFF_PENDING;
    op.release_handoff_attempts = 0;
    op.release_handoff_max_attempts = NCHF_RELEASE_HANDOFF_MAX_ATTEMPTS;
    op.release_handoff_rating_group = rg;
    op.release_handoff_http_status = 503;
    op.release_handoff_last_status = 503;
    ogs_cpystrn(op.release_handoff_cause,
            res->cause[0] ? res->cause : "LATE_USAGE_OUTCOME_PERSIST_FAILED",
            sizeof(op.release_handoff_cause));
    ogs_cpystrn(op.release_handoff_last_cause,
            res->cause[0] ? res->cause : "LATE_USAGE_OUTCOME_PERSIST_FAILED",
            sizeof(op.release_handoff_last_cause));
    ogs_cpystrn(op.release_handoff_body_hash, hash,
            sizeof(op.release_handoff_body_hash));
    op.release_handoff_next_at = now + nchf_handoff_backoff_ms(0);
    op.release_handoff_last_at = 0;
    op.http_status = 503;
    ogs_cpystrn(op.outcome_note, "release_503_late_outcome_persist_failed",
            sizeof(op.outcome_note));
    op.updated_at = (uint64_t)time(NULL);
    if (!nchf_handoff_finish_transition(&base, &op, "eligibility")) {
        ogs_error("[nchf] handoff eligibility append deferred op=%s",
                op_id);
        nchf_handoff_wake();
        return 3;
    }
    }
    ogs_warn("[nchf] Release handoff persisted op=%s session=%s ref=%s "
             "seq=%u used=%llu rg=%u max=%u next_at=%llu cause=%s",
            op.op_id, op.charging_session_id, op.ref, op.seq,
            (unsigned long long)op.used, rg,
            op.release_handoff_max_attempts,
            (unsigned long long)op.release_handoff_next_at,
            op.release_handoff_cause);
    nchf_handoff_wake();
    return 1;
}

bool smf_nchf_release_is_trusted_receipt(const smf_journal_op_t *op)
{
    return op && op->op_type == SMF_JOP_RELEASE &&
        op->state == SMF_JOP_STATE_RESPONSE_RECEIVED &&
        op->result_code == 2001 &&
        (op->http_status == 200 || op->http_status == 204);
}

static bool nchf_release_persist_trusted_204(const nchf_job_t *job,
        const nchf_result_t *final, const char *note, bool run_failpoint,
        bool *local_pending)
{
    smf_journal_op_t base, receipt, completed, current;
    smf_journal_append_result_e r;
    bool receipt_ok = false;

    if (local_pending)
        *local_pending = false;
    if (!job || !final || !job->op_id[0])
        return false;
    if (!smf_charging_journal_get(job->op_id, &base)) {
        ogs_error("[nchf] trusted 204 cannot read journal base op=%s",
                job->op_id);
        return false;
    }
    if (!nchf_journal_build(job, SMF_JOP_STATE_RESPONSE_RECEIVED,
            final, NULL, &receipt))
        return false;
    r = nchf_handoff_write_checked(&base, &receipt, "release-receipt");
    if (run_failpoint)
        nchf_test_failpoint("after-release-response");
    if (r == SMF_JOURNAL_APPEND_OK) {
        if (smf_charging_journal_get(job->op_id, &base) &&
                nchf_handoff_snapshot_equal(&base, &receipt))
            receipt_ok = true;
    } else if (r == SMF_JOURNAL_APPEND_UNCERTAIN_WRITE ||
            r == SMF_JOURNAL_APPEND_INDEX_FAILED ||
            r == SMF_JOURNAL_APPEND_STALE_VIEW) {
        if (smf_charging_journal_get(job->op_id, &current) &&
                nchf_handoff_snapshot_equal(&current, &receipt)) {
            base = current;
            receipt_ok = true;
        }
    }
    if (!receipt_ok) {
        ogs_error("[nchf] Release 204 receipt not confirmed op=%s "
                  "result=%d; attempting durable terminal snapshot",
                job->op_id, (int)r);
        if (!nchf_journal_build(job, SMF_JOP_STATE_COMPLETED,
                final, note, &completed))
            return false;
        if (nchf_handoff_finish_transition(&base, &completed,
                    "trusted-204-terminal"))
            return true;
        if (local_pending && nchf_handoff_pending_contains(job->op_id))
            *local_pending = true;
        return false;
    }
    if (!nchf_journal_build(job, SMF_JOP_STATE_COMPLETED,
            final, note, &completed))
        return false;
    if (nchf_handoff_finish_transition(&base, &completed,
                "trusted-204-terminal"))
        return true;
    if (local_pending && nchf_handoff_pending_contains(job->op_id))
        *local_pending = true;
    return false;
}

static bool nchf_worker_recovery_complete_receipt(const char *op_id,
        const char *note)
{
    smf_journal_op_t current, base, done;

    if (!op_id || !op_id[0])
        return false;
    if (!smf_charging_journal_get(op_id, &current))
        return false;
    if (current.state == SMF_JOP_STATE_COMPLETED)
        return true;
    if (!smf_nchf_release_is_trusted_receipt(&current))
        return false;
    base = current;
    done = current;
    done.state = SMF_JOP_STATE_COMPLETED;
    done.last_confirmed_seq = done.seq;
    ogs_cpystrn(done.session_state, "closed", sizeof(done.session_state));
    ogs_cpystrn(done.outcome_note,
            note && note[0] ? note : "release_completed",
            sizeof(done.outcome_note));
    done.updated_at = (uint64_t)time(NULL);
    if (nchf_handoff_finish_transition(&base, &done,
                "receipt-local-complete"))
        return true;
    return nchf_handoff_pending_contains(done.op_id);
}

bool smf_nchf_recovery_complete_receipt(const smf_journal_op_t *receipt,
        const char *note)
{
    if (!receipt || !smf_nchf_release_is_trusted_receipt(receipt))
        return false;
    if (nchf_worker_tls || !nchf.running || !nchf.enabled)
        return nchf_worker_recovery_complete_receipt(receipt->op_id, note);
    if (!nchf_local_task_enqueue(NCHF_LOCAL_RECEIPT_COMPLETE,
                receipt->op_id, receipt->charging_session_id, note)) {
        ogs_error("[nchf] local task enqueue failed kind=receipt-complete op=%s",
                receipt->op_id);
        return false;
    }
    /* Queued on the single-owner worker; caller must not publish completion. */
    return false;
}

static uint32_t nchf_classify_failure(const nchf_job_t *job,
        const nchf_result_t *final, const char **note, bool *unknown)
{
    if (job->type == SMF_JOP_RELEASE) {
        if (!final->response_received) {
            *unknown = true;
            *note = "release_transport_unknown";
            return SMF_JOP_STATE_OUTCOME_UNKNOWN;
        }
        if (final->resource_closed) {
            if (final->unresolved_financial || job->used > 0) {
                *unknown = false;
                *note = "release_final_usage_unresolved";
                return SMF_JOP_STATE_UNRESOLVED;
            }
            *unknown = false;
            *note = "release_resource_closed";
            return SMF_JOP_STATE_TERMINAL_FAILURE;
        }
        if (final->known_refusal) {
            *unknown = false;
            *note = "release_rejected";
            return SMF_JOP_STATE_TERMINAL_FAILURE;
        }
        *unknown = true;
        *note = "release_outcome_unknown";
        return SMF_JOP_STATE_OUTCOME_UNKNOWN;
    }
    if (!final->response_received) {
        *unknown = true;
        *note = "transport_unknown";
        return SMF_JOP_STATE_OUTCOME_UNKNOWN;
    }
    if (final->resource_closed) {
        if (final->unresolved_financial || job->used > 0) {
            *unknown = false;
            *note = "final_usage_unresolved_after_release";
            return SMF_JOP_STATE_UNRESOLVED;
        }
        *unknown = false;
        *note = "resource_closed";
        return SMF_JOP_STATE_TERMINAL_FAILURE;
    }
    if (nchf_result_ambiguous(job, final)) {
        *unknown = true;
        *note = "response_unknown_http_status";
        return SMF_JOP_STATE_OUTCOME_UNKNOWN;
    }
    *unknown = false;
    *note = "remote_rejected";
    return SMF_JOP_STATE_TERMINAL_FAILURE;
}

static void process_job(nchf_job_t *job)
{
    nchf_result_t res, final;
    ogs_diam_gy_message_t *gy;
    uint32_t state;
    const char *note = NULL;
    bool unknown = false;
    bool accepted;

    if (!job)
        return;
    if (!job->body)
        job->body = build_body(job);
    if (!job->body) {
        job->reply_response_received = false;
        job->reply_unknown = true;
        job->reply_known_refusal = false;
        job->reply_status = 0;
        gy = make_gy(job->type, 5012, 0, 0, false);
        if (gy)
            deliver(job, gy, job->ref, job->producer_id,
                    job->target_apiroot, job->seq);
        return;
    }

    if (!nchf_journal_record(job, SMF_JOP_STATE_DISPATCHED, NULL, NULL)) {
        job->reply_response_received = false;
        job->reply_unknown = true;
        job->reply_known_refusal = false;
        job->reply_status = 0;
        gy = make_gy(job->type, 5012, 0, 0, false);
        if (gy)
            deliver(job, gy, job->ref, job->producer_id,
                    job->target_apiroot, job->seq);
        return;
    }
    nchf_failpoint_type(job->type, "after-dispatch");

    memset(&res, 0, sizeof(res));
    res.unit_rc = 5012;
    if (!nchf_perform_request(job, &res)) {
        res.success = false;
        res.response_received = false;
        res.unit_rc = 5012;
    }
    final = res;
    accepted = final.response_received && final.success &&
        final.well_formed && final.unit_rc == 2001;
    if (!accepted) {
        final.granted = 0;
        final.validity = 0;
        final.final_unit = false;
    }

    job->reply_response_received = final.response_received;
    job->reply_status = final.status;
    job->reply_known_refusal = final.response_received &&
        !final.success && final.known_refusal;
    job->reply_resource_closed = final.response_received &&
        !final.success && final.resource_closed;
    job->reply_unresolved_financial = final.response_received &&
        !final.success &&
        (final.unresolved_financial ||
         (final.resource_closed && job->used > 0));
    job->reply_settlement_committed =
        accepted && final.settlement_committed;
    job->reply_release_503_retryable =
        final.response_received && !final.success &&
        final.late_outcome_retryable;
    ogs_cpystrn(job->reply_cause, final.cause,
            sizeof(job->reply_cause));
    if (res.response_received)
        nchf_failpoint_type(job->type, "after-response-unpersisted");

    if (job->type == SMF_JOP_RELEASE) {
        if (accepted) {
            bool local_pending = false;

            job->reply_unknown = false;
            (void)nchf_release_persist_trusted_204(job, &final,
                    "release_completed", true, &local_pending);
            if (local_pending)
                ogs_error("[nchf] Release 204 terminal deferred op=%s; "
                          "no finalize/UR close", job->op_id);
        } else if (final.late_outcome_retryable) {
            int hrc = nchf_handoff_persist_503(job->op_id, &final);

            job->reply_unknown = false;
            if (hrc == 1) {
                ogs_warn("[nchf] Release queued for durable handoff op=%s "
                         "session=%s ref=%s seq=%u used=%llu",
                        job->op_id, job->charging_session_id, job->ref,
                        job->seq, (unsigned long long)job->used);
            } else if (hrc == 2) {
                ogs_error("[nchf] Release 503 isolated for review op=%s "
                          "session=%s cause=%s",
                        job->op_id, job->charging_session_id,
                        final.cause);
            } else if (hrc == 3) {
                job->reply_unknown = true;
                ogs_error("[nchf] Release 503 handoff persistence deferred "
                          "op=%s session=%s; no false terminal written",
                        job->op_id, job->charging_session_id);
            } else {
                state = nchf_classify_failure(job, &final, &note, &unknown);
                job->reply_unknown = unknown;
                nchf_journal_record(job, state, &final, note);
                if (job->charging_session_id[0] &&
                        !smf_charging_recovery_mark_release_unresolved(
                            NULL, job->charging_session_id, note,
                            job->used, job->ul_octets, job->dl_octets,
                            (uint32_t)job->reply_status,
                            SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE))
                    nchf_schedule_exposure_retry(job->charging_session_id,
                            job->op_id);
                if (final.response_received)
                    nchf_test_failpoint("after-release-response");
            }
        } else {
            state = nchf_classify_failure(job, &final, &note, &unknown);
            job->reply_unknown = unknown;
            nchf_journal_record(job, state, &final, note);
            if (state == SMF_JOP_STATE_UNRESOLVED &&
                    job->charging_session_id[0] &&
                    !smf_charging_recovery_mark_release_unresolved(
                        NULL, job->charging_session_id, note,
                        job->used, job->ul_octets, job->dl_octets,
                        (uint32_t)job->reply_status,
                        SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE))
                nchf_schedule_exposure_retry(job->charging_session_id,
                        job->op_id);
            if (final.response_received &&
                    state == SMF_JOP_STATE_OUTCOME_UNKNOWN)
                nchf_test_failpoint("after-release-response");
        }
    } else if (accepted) {
        job->reply_unknown = false;
        state = SMF_JOP_STATE_RESPONSE_RECEIVED;
        nchf_journal_record(job, state, &final, "response_persisted");
        nchf_failpoint_type(job->type, "after-response-persisted");
    } else {
        state = nchf_classify_failure(job, &final, &note, &unknown);
        job->reply_unknown = unknown;
        nchf_journal_record(job, state, &final, note);
        if (state == SMF_JOP_STATE_UNRESOLVED &&
                job->charging_session_id[0])
            (void)smf_charging_recovery_mark_release_unresolved(
                    NULL, job->charging_session_id, note,
                    job->used, job->ul_octets, job->dl_octets,
                    (uint32_t)job->reply_status,
                    SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE);
    }

    if (final.ref[0])
        ogs_cpystrn(job->ref, final.ref, sizeof(job->ref));
    if (final.producer[0])
        ogs_cpystrn(job->producer_id, final.producer,
                sizeof(job->producer_id));
    if (final.apiroot[0])
        ogs_cpystrn(job->target_apiroot, final.apiroot,
                sizeof(job->target_apiroot));

    gy = make_gy(job->type, accepted ? 2001 : 5012,
            accepted ? final.granted : 0,
            accepted ? final.validity : 0,
            accepted ? final.final_unit : false);
    if (gy)
        deliver(job, gy,
                job->type == SMF_JOP_CREATE ?
                    (final.ref[0] ? final.ref : job->ref) : job->ref,
                final.producer[0] ? final.producer : job->producer_id,
                final.apiroot[0] ? final.apiroot : job->target_apiroot,
                job->seq);
}

static int nchf_op_cmp(const void *a, const void *b)
{
    const smf_journal_op_t *oa = a;
    const smf_journal_op_t *ob = b;

    if (oa->seq < ob->seq)
        return -1;
    if (oa->seq > ob->seq)
        return 1;
    if (oa->op_type < ob->op_type)
        return -1;
    if (oa->op_type > ob->op_type)
        return 1;
    return strcmp(oa->op_id, ob->op_id);
}

static char *nchf_body_strdup(const char *src)
{
    size_t len;
    char *p;

    if (!src)
        return NULL;
    len = strlen(src);
    p = cJSON_malloc(len + 1);
    if (!p)
        return NULL;
    memcpy(p, src, len + 1);
    return p;
}

static bool nchf_job_from_op(const smf_journal_op_t *op, nchf_job_t **out)
{
    nchf_job_t *job = ogs_calloc(1, sizeof(*job));

    if (!job)
        return false;
    job->type = op->op_type;
    job->psi = (uint8_t)op->psi;
    ogs_cpystrn(job->dnn, op->dnn, sizeof(job->dnn));
    ogs_cpystrn(job->ref, op->ref, sizeof(job->ref));
    ogs_cpystrn(job->producer_id, op->producer_id,
            sizeof(job->producer_id));
    ogs_cpystrn(job->target_apiroot, op->target_apiroot,
            sizeof(job->target_apiroot));
    ogs_cpystrn(job->api_version,
            op->api_version[0] ? op->api_version : "v3",
            sizeof(job->api_version));
    job->seq = op->seq;
    job->used = op->used;
    job->requested = op->requested;
    job->ul_octets = op->ul_octets;
    job->dl_octets = op->dl_octets;
    job->pfcp_cp_seid = op->pfcp_cp_seid;
    job->pfcp_up_seid = op->pfcp_up_seid;
    ogs_cpystrn(job->pfcp_node_addr, op->pfcp_node_addr,
            sizeof(job->pfcp_node_addr));
    job->pfcp_upf_recovery = op->pfcp_upf_recovery;
    job->pfcp_assoc_generation = op->pfcp_assoc_generation;
    job->pfcp_node_id_type = op->pfcp_node_id_type;
    ogs_cpystrn(job->pfcp_node_id_value, op->pfcp_node_id_value,
            sizeof(job->pfcp_node_id_value));
    job->pfcp_cp_node_id_type = op->pfcp_cp_node_id_type;
    ogs_cpystrn(job->pfcp_cp_node_id_value, op->pfcp_cp_node_id_value,
            sizeof(job->pfcp_cp_node_id_value));
    job->pfcp_ul_far_id = op->pfcp_ul_far_id;
    job->pfcp_dl_far_id = op->pfcp_dl_far_id;
    job->pfcp_urr_id = op->urr_id;
    job->pfcp_ur_seqn = op->pfcp_ur_seqn;
    job->pfcp_ur_seqn_valid = op->pfcp_ur_seqn_valid;
    job->charging_id = op->charging_id;
    ogs_cpystrn(job->op_id, op->op_id, sizeof(job->op_id));
    ogs_cpystrn(job->charging_session_id, op->charging_session_id,
            sizeof(job->charging_session_id));
    ogs_cpystrn(job->subscriber_ref, op->subscriber_ref,
            sizeof(job->subscriber_ref));
    job->body = nchf_body_strdup(op->request_body);
    job->recovery = true;
    if (!job->body) {
        ogs_free(job);
        return false;
    }
    *out = job;
    return true;
}

static char *nchf_build_cleanup_release_body(const char *prior_body,
        uint32_t seq)
{
    cJSON *root, *units, *unit, *item;
    char ts[40];
    char *out;

    if (!prior_body || !prior_body[0])
        return NULL;
    root = cJSON_Parse(prior_body);
    if (!root)
        return NULL;
    nchf_timestamp_text(ts);
    cJSON_DeleteItemFromObjectCaseSensitive(root, "invocationTimeStamp");
    cJSON_AddStringToObject(root, "invocationTimeStamp", ts);
    cJSON_DeleteItemFromObjectCaseSensitive(root, "invocationSequenceNumber");
    nchf_json_add_u64(root, "invocationSequenceNumber", seq);

    units = cJSON_GetObjectItemCaseSensitive(root, "multipleUnitUsage");
    unit = cJSON_IsArray(units) ? cJSON_GetArrayItem(units, 0) : NULL;
    if (!unit) {
        cJSON_Delete(root);
        return NULL;
    }
    cJSON_DeleteItemFromObjectCaseSensitive(unit, "usedUnitContainer");
    item = cJSON_GetObjectItemCaseSensitive(unit, "requestedUnit");
    if (item) {
        cJSON_DeleteItemFromObjectCaseSensitive(item, "totalVolume");
        nchf_json_add_u64(item, "totalVolume", 0);
    }
    out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

static bool nchf_append_existing_state(smf_journal_op_t *op,
        uint32_t state, const char *note)
{
    smf_journal_op_t base = *op;

    op->state = state;
    op->updated_at = (uint64_t)time(NULL);
    if (note)
        ogs_cpystrn(op->outcome_note, note, sizeof(op->outcome_note));
    if (nchf_handoff_write_checked(&base, op, "recovery-state") !=
            SMF_JOURNAL_APPEND_OK) {
        ogs_error("[journal] recovery state append failed op=%s state=%u",
                op->op_id, state);
        return false;
    }
    return true;
}

static void process_recovery_session(const char *session_id)
{
    smf_journal_op_t *all = NULL, *arr = NULL;
    size_t all_count = 0, count = 0, i;
    bool release_done = false;
    bool transport_failed = false;
    bool handoff_deferred = false;
    bool local_completion_pending = false;
    uint32_t max_seq = 0;
    char ref[128] = {0};
    char producer[64] = {0};
    char apiroot[256] = {0};
    char prior_body[SMF_JOURNAL_REQUEST_MAX] = {0};
    char last_dnn[100] = {0};
    char last_sub_ref[65] = {0};
    uint32_t last_psi = 0;
    uint32_t last_charging_id = 0;
    bool have_resource = false;

    if (!session_id || !session_id[0])
        return;

    all = smf_charging_journal_get_all(&all_count);
    if (!all || !all_count) {
        smf_charging_journal_free_ops(all);
        return;
    }
    arr = calloc(all_count, sizeof(*arr));
    if (!arr) {
        smf_charging_journal_free_ops(all);
        return;
    }
    for (i = 0; i < all_count; i++) {
        if (!strcmp(all[i].charging_session_id, session_id))
            arr[count++] = all[i];
    }
    smf_charging_journal_free_ops(all);
    if (!count) {
        free(arr);
        return;
    }
    qsort(arr, count, sizeof(*arr), nchf_op_cmp);
    for (i = 0; i < count; i++) {
        if (arr[i].op_type == SMF_JOP_RELEASE &&
                arr[i].release_handoff_version ==
                    SMF_RELEASE_HANDOFF_VERSION) {
            ogs_info("[journal] session %s owns release handoff op=%s "
                     "state=%u handoff=%u; generic recovery skipped",
                    session_id, arr[i].op_id, arr[i].state,
                    arr[i].release_handoff_state);
            free(arr);
            return;
        }
    }
    ogs_info("[journal] recovering charging session %s ops=%zu",
            session_id, count);

    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &arr[i];
        nchf_job_t *job = NULL;
        nchf_result_t res;

        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (op->state == SMF_JOP_STATE_COMPLETED) {
            if (op->op_type == SMF_JOP_RELEASE) {
                if (!smf_charging_journal_op_confirmed(op->op_id)) {
                    ogs_warn("[journal] recovery sees readable but "
                             "unconfirmed COMPLETED Release op=%s; "
                             "awaiting local persistence", op->op_id);
                    local_completion_pending = true;
                    continue;
                }
                release_done = true;
            }
            if (op->op_type == SMF_JOP_CREATE ||
                    op->op_type == SMF_JOP_UPDATE) {
                if (op->ref[0]) {
                    have_resource = true;
                    ogs_cpystrn(ref, op->ref, sizeof(ref));
                    if (op->producer_id[0])
                        ogs_cpystrn(producer, op->producer_id,
                                sizeof(producer));
                    if (op->target_apiroot[0])
                        ogs_cpystrn(apiroot, op->target_apiroot,
                                sizeof(apiroot));
                    if (op->request_body[0])
                        ogs_cpystrn(prior_body, op->request_body,
                                sizeof(prior_body));
                }
            }
            if (op->seq > max_seq)
                max_seq = op->seq;
            continue;
        }
        if (op->state == SMF_JOP_STATE_TERMINAL_FAILURE ||
                op->state == SMF_JOP_STATE_RECOVERY_CLEANED ||
                op->state == SMF_JOP_STATE_UNRESOLVED) {
            if (op->op_type == SMF_JOP_RELEASE) {
                if (!smf_charging_journal_op_confirmed(op->op_id)) {
                    ogs_warn("[journal] recovery sees unconfirmed terminal "
                             "Release op=%s; awaiting local persistence",
                            op->op_id);
                    local_completion_pending = true;
                    continue;
                }
                release_done = true;
            }
            if (op->seq > max_seq)
                max_seq = op->seq;
            continue;
        }
        if (op->seq > max_seq)
            max_seq = op->seq;
        if (op->dnn[0])
            ogs_cpystrn(last_dnn, op->dnn, sizeof(last_dnn));
        if (op->psi)
            last_psi = op->psi;
        if (op->charging_id)
            last_charging_id = op->charging_id;
        if (op->subscriber_ref[0])
            ogs_cpystrn(last_sub_ref, op->subscriber_ref,
                    sizeof(last_sub_ref));

        if (op->ref[0]) {
            have_resource = true;
            ogs_cpystrn(ref, op->ref, sizeof(ref));
            if (op->producer_id[0])
                ogs_cpystrn(producer, op->producer_id, sizeof(producer));
            if (op->target_apiroot[0])
                ogs_cpystrn(apiroot, op->target_apiroot, sizeof(apiroot));
            if (op->request_body[0])
                ogs_cpystrn(prior_body, op->request_body,
                        sizeof(prior_body));
        }

        if (op->op_type == SMF_JOP_RELEASE &&
                smf_nchf_release_is_trusted_receipt(op)) {
            ogs_warn("[journal] recovery trusted Release receipt op=%s "
                     "session=%s; local completion only, no CHF resend",
                    op->op_id, op->charging_session_id);
            (void)smf_nchf_recovery_complete_receipt(op,
                    "release_completed");
            local_completion_pending = true;
            continue;
        }
        if (op->state == SMF_JOP_STATE_RESPONSE_RECEIVED ||
                op->state == SMF_JOP_STATE_PFCP_APPLIED) {
            /* Response persisted; original PDU session is gone after
             * restart.  Do not reissue it; cleanup Release below closes
             * the CHF resource. */
            continue;
        }

        if (!nchf_job_from_op(op, &job)) {
            nchf_append_existing_state(op, SMF_JOP_STATE_RECOVERY_REQUIRED,
                    "recovery_job_build_failed");
            transport_failed = true;
            break;
        }
        if (!nchf_journal_record(job, SMF_JOP_STATE_DISPATCHED, NULL,
                    "recovery_dispatch")) {
            nchf_job_free(job);
            transport_failed = true;
            break;
        }
        memset(&res, 0, sizeof(res));
        res.unit_rc = 5012;
        if (!nchf_perform_request(job, &res)) {
            res.response_received = false;
            res.success = false;
            res.unit_rc = 5012;
        }
        {
            bool accepted = res.response_received && res.success &&
                res.well_formed && res.unit_rc == 2001;
            if (!accepted) {
                res.granted = 0;
                res.validity = 0;
                res.final_unit = false;
            }
            if (accepted && job->type == SMF_JOP_RELEASE) {
                bool lp = false;
                if (nchf_release_persist_trusted_204(job, &res,
                            "release_completed", false, &lp)) {
                    release_done = true;
                } else {
                    (void)lp;
                    local_completion_pending = true;
                }
                if (local_completion_pending) {
                    nchf_job_free(job);
                    break;
                }
            } else if (job->type == SMF_JOP_RELEASE &&
                    res.late_outcome_retryable) {
                int hrc = nchf_handoff_persist_503(op->op_id, &res);
                if (hrc != 0) {
                    ogs_warn("[journal] recovery Release exact 503 turned "
                             "into durable handoff op=%s session=%s hrc=%d",
                            op->op_id, session_id, hrc);
                    handoff_deferred = true;
                    nchf_job_free(job);
                    break;
                }
                nchf_journal_record(job, SMF_JOP_STATE_OUTCOME_UNKNOWN,
                        &res, "recovery_release_outcome_unknown");
                transport_failed = true;
            } else if (accepted) {
                nchf_journal_record(job, SMF_JOP_STATE_RESPONSE_RECEIVED,
                        &res, "recovery_response_persisted");
                if (res.ref[0]) {
                    have_resource = true;
                    ogs_cpystrn(ref, res.ref, sizeof(ref));
                }
                if (res.producer[0])
                    ogs_cpystrn(producer, res.producer, sizeof(producer));
                if (res.apiroot[0])
                    ogs_cpystrn(apiroot, res.apiroot, sizeof(apiroot));
                if (op->request_body[0])
                    ogs_cpystrn(prior_body, op->request_body,
                            sizeof(prior_body));
            } else if (res.resource_closed) {
                bool unresolved = res.unresolved_financial ||
                    job->used > 0;
                const char *rnote = job->type == SMF_JOP_RELEASE ?
                    (unresolved ?
                        "recovery_release_final_usage_unresolved" :
                        "recovery_release_resource_closed") :
                    (unresolved ?
                        "recovery_final_usage_unresolved" :
                        "recovery_resource_closed");
                nchf_journal_record(job,
                        unresolved ? SMF_JOP_STATE_UNRESOLVED :
                            SMF_JOP_STATE_TERMINAL_FAILURE,
                        &res, rnote);
                if (unresolved && job->charging_session_id[0] &&
                        !smf_charging_recovery_mark_release_unresolved(
                            NULL, job->charging_session_id, rnote,
                            job->used, job->ul_octets, job->dl_octets,
                            (uint32_t)res.status,
                            SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE))
                    nchf_schedule_exposure_retry(job->charging_session_id,
                            job->op_id);
                if (job->type == SMF_JOP_RELEASE)
                    release_done = true;
            } else if (nchf_result_ambiguous(job, &res)) {
                nchf_journal_record(job,
                        SMF_JOP_STATE_RECOVERY_REQUIRED, &res,
                        job->type == SMF_JOP_RELEASE ?
                            "recovery_release_outcome_unknown" :
                            "recovery_response_unknown");
                transport_failed = true;
            } else {
                nchf_journal_record(job,
                        SMF_JOP_STATE_TERMINAL_FAILURE, &res,
                        job->type == SMF_JOP_RELEASE ?
                            "recovery_release_rejected" :
                            "recovery_remote_rejected");
                if (job->type == SMF_JOP_RELEASE)
                    release_done = true;
            }
        }
        nchf_job_free(job);
        if (transport_failed)
            break;
    }
    free(arr);

    if (local_completion_pending) {
        ogs_warn("[journal] recovery for %s waits for local durable "
                "terminal completion (no CHF resend)", session_id);
        return;
    }
    if (handoff_deferred) {
        ogs_warn("[journal] recovery for %s delegated to durable handoff",
                session_id);
        return;
    }
    if (transport_failed) {
        ogs_warn("[journal] recovery for %s remains pending (transport)",
                session_id);
        return;
    }

    if (have_resource && !release_done) {
        cJSON *tmp = NULL;
        nchf_job_t *job = ogs_calloc(1, sizeof(*job));
        nchf_result_t res;
        uint32_t new_seq = max_seq + 1;
        char *body = NULL;

        body = nchf_build_cleanup_release_body(prior_body, new_seq);
        (void)tmp;
        if (job && body && ref[0]) {
            job->type = SMF_JOP_RELEASE;
            job->psi = (uint8_t)last_psi;
            ogs_cpystrn(job->dnn, last_dnn, sizeof(job->dnn));
            job->seq = new_seq;
            job->used = 0;
            job->requested = 0;
            job->charging_id = last_charging_id;
            ogs_cpystrn(job->subscriber_ref, last_sub_ref,
                    sizeof(job->subscriber_ref));
            ogs_cpystrn(job->ref, ref, sizeof(job->ref));
            ogs_cpystrn(job->producer_id, producer,
                    sizeof(job->producer_id));
            ogs_cpystrn(job->target_apiroot, apiroot,
                    sizeof(job->target_apiroot));
            ogs_cpystrn(job->api_version, "v3", sizeof(job->api_version));
            ogs_cpystrn(job->charging_session_id, session_id,
                    sizeof(job->charging_session_id));
            nchf_make_op_id(session_id, SMF_JOP_RELEASE, new_seq,
                    job->op_id);
            job->body = body;
            job->recovery = true;

            {
                smf_journal_op_t op;
                memset(&op, 0, sizeof(op));
                op.schema_version = SMF_JOURNAL_SCHEMA_VERSION;
                ogs_cpystrn(op.op_id, job->op_id, sizeof(op.op_id));
                op.op_type = SMF_JOP_RELEASE;
                op.state = SMF_JOP_STATE_PREPARED;
                ogs_cpystrn(op.charging_session_id, session_id,
                        sizeof(op.charging_session_id));
                ogs_cpystrn(op.subscriber_ref, last_sub_ref,
                        sizeof(op.subscriber_ref));
                op.psi = last_psi;
                ogs_cpystrn(op.dnn, last_dnn, sizeof(op.dnn));
                op.charging_id = last_charging_id;
                ogs_cpystrn(op.charging_path, "nchf",
                        sizeof(op.charging_path));
                ogs_cpystrn(op.session_state, "closing",
                        sizeof(op.session_state));
                ogs_cpystrn(op.ref, ref, sizeof(op.ref));
                ogs_cpystrn(op.producer_id, producer,
                        sizeof(op.producer_id));
                ogs_cpystrn(op.target_apiroot, apiroot,
                        sizeof(op.target_apiroot));
                ogs_cpystrn(op.api_version, "v3",
                        sizeof(op.api_version));
                op.seq = new_seq;
                op.last_confirmed_seq = max_seq;
                ogs_cpystrn(op.request_body, body,
                        sizeof(op.request_body));
                op.created_at = (uint64_t)time(NULL);
                op.updated_at = op.created_at;
                if (smf_charging_journal_append(&op))
                    nchf_journal_record(job, SMF_JOP_STATE_DISPATCHED,
                            NULL, "recovery_cleanup_release");
            }
            memset(&res, 0, sizeof(res));
            res.unit_rc = 5012;
            if (!nchf_perform_request(job, &res)) {
                res.response_received = false;
                res.success = false;
                res.unit_rc = 5012;
                nchf_journal_record(job, SMF_JOP_STATE_RECOVERY_REQUIRED,
                        &res, "cleanup_release_transport_unknown");
                ogs_warn("[journal] cleanup Release for %s remains pending",
                        session_id);
                nchf_job_free(job);
                return;
            }
            if (res.success && res.well_formed && res.unit_rc == 2001) {
                bool lp = false;
                if (nchf_release_persist_trusted_204(job, &res,
                            "cleanup_release_completed", false, &lp)) {
                    release_done = true;
                } else {
                    ogs_warn("[journal] cleanup Release trusted 204 local "
                             "completion pending session=%s", session_id);
                    nchf_job_free(job);
                    return;
                }
            } else if (res.resource_closed) {
                bool unresolved = res.unresolved_financial ||
                    job->used > 0;
                if (unresolved) {
                    nchf_journal_record(job, SMF_JOP_STATE_RESPONSE_RECEIVED,
                            &res, NULL);
                    nchf_journal_record(job, SMF_JOP_STATE_UNRESOLVED,
                            &res,
                            "cleanup_release_final_usage_unresolved");
                    if (!smf_charging_recovery_mark_release_unresolved(
                            NULL, session_id,
                            "cleanup_release_final_usage_unresolved",
                            job->used, job->ul_octets, job->dl_octets,
                            (uint32_t)res.status,
                            SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE))
                        nchf_schedule_exposure_retry(session_id,
                                job->op_id);
                } else {
                    nchf_journal_record(job, SMF_JOP_STATE_RESPONSE_RECEIVED,
                            &res, NULL);
                    nchf_journal_record(job,
                            SMF_JOP_STATE_TERMINAL_FAILURE, &res,
                            "cleanup_release_resource_closed");
                    release_done = true;
                }
            } else if (res.known_refusal) {
                nchf_journal_record(job, SMF_JOP_STATE_RESPONSE_RECEIVED,
                        &res, NULL);
                nchf_journal_record(job, SMF_JOP_STATE_TERMINAL_FAILURE,
                        &res, "cleanup_release_rejected");
            } else {
                nchf_journal_record(job, SMF_JOP_STATE_RECOVERY_REQUIRED,
                        &res, "cleanup_release_outcome_unknown");
                ogs_warn("[journal] cleanup Release for %s outcome unknown",
                        session_id);
                nchf_job_free(job);
                return;
            }
            nchf_job_free(job);
        } else {
            if (body)
                cJSON_free(body);
            else if (job)
                ogs_free(job);
        }
    }

    /* Finalize response-known operations that could not be applied to PFCP
     * because the original PDU session no longer exists. */
    if (release_done) {
        if (!smf_nchf_local_finalize_session(session_id))
            ogs_warn("[journal] recovery local finalize pending for %s",
                    session_id);
    }
    ogs_info("[journal] recovery finished for %s release_done=%d "
             "have_resource=%d", session_id, release_done, have_resource);
}

static nchf_job_t *nchf_handoff_job_from_op(const smf_journal_op_t *op)
{
    nchf_job_t *job;

    if (!op || !op->request_body[0])
        return NULL;
    job = ogs_calloc(1, sizeof(*job));
    if (!job)
        return NULL;
    job->sess_id = OGS_INVALID_POOL_ID;
    job->xact_id = OGS_INVALID_POOL_ID;
    job->type = SMF_JOP_RELEASE;
    job->seq = op->seq;
    job->charging_id = op->charging_id;
    job->psi = (uint8_t)op->psi;
    ogs_cpystrn(job->dnn, op->dnn, sizeof(job->dnn));
    ogs_cpystrn(job->ref, op->ref, sizeof(job->ref));
    ogs_cpystrn(job->producer_id, op->producer_id,
            sizeof(job->producer_id));
    ogs_cpystrn(job->target_apiroot, op->target_apiroot,
            sizeof(job->target_apiroot));
    ogs_cpystrn(job->api_version,
            op->api_version[0] ? op->api_version : "v3",
            sizeof(job->api_version));
    ogs_cpystrn(job->op_id, op->op_id, sizeof(job->op_id));
    ogs_cpystrn(job->charging_session_id, op->charging_session_id,
            sizeof(job->charging_session_id));
    ogs_cpystrn(job->subscriber_ref, op->subscriber_ref,
            sizeof(job->subscriber_ref));
    job->used = op->used;
    job->requested = op->requested;
    job->ul_octets = op->ul_octets;
    job->dl_octets = op->dl_octets;
    job->pfcp_cp_seid = op->pfcp_cp_seid;
    job->pfcp_up_seid = op->pfcp_up_seid;
    ogs_cpystrn(job->pfcp_node_addr, op->pfcp_node_addr,
            sizeof(job->pfcp_node_addr));
    job->pfcp_upf_recovery = op->pfcp_upf_recovery;
    job->pfcp_assoc_generation = op->pfcp_assoc_generation;
    job->pfcp_node_id_type = op->pfcp_node_id_type;
    ogs_cpystrn(job->pfcp_node_id_value, op->pfcp_node_id_value,
            sizeof(job->pfcp_node_id_value));
    job->pfcp_cp_node_id_type = op->pfcp_cp_node_id_type;
    ogs_cpystrn(job->pfcp_cp_node_id_value, op->pfcp_cp_node_id_value,
            sizeof(job->pfcp_cp_node_id_value));
    job->pfcp_ul_far_id = op->pfcp_ul_far_id;
    job->pfcp_dl_far_id = op->pfcp_dl_far_id;
    job->pfcp_urr_id = op->urr_id;
    job->pfcp_ur_seqn = op->pfcp_ur_seqn;
    job->pfcp_ur_seqn_valid = op->pfcp_ur_seqn_valid;
    job->body = nchf_body_strdup(op->request_body);
    job->recovery = true;
    job->release_handoff = true;
    if (!job->body) {
        ogs_free(job);
        return NULL;
    }
    return job;
}

static bool nchf_handoff_validate_persisted(smf_journal_op_t *op,
        uint32_t *rg_out)
{
    const char *why = NULL;
    uint32_t rg = 0;

    if (!op || op->op_type != SMF_JOP_RELEASE ||
            op->release_handoff_version != SMF_RELEASE_HANDOFF_VERSION ||
            op->state != SMF_JOP_STATE_HANDOFF_PENDING) {
        nchf_handoff_mark_review(op, op ? op->release_handoff_last_status : 0,
                op ? op->release_handoff_last_cause : NULL,
                "release_handoff_state_invalid");
        return false;
    }
    if (!nchf_handoff_body_hash_ok(op)) {
        nchf_handoff_mark_review(op, op->release_handoff_last_status,
                op->release_handoff_last_cause,
                "release_handoff_body_mismatch");
        return false;
    }
    if (!nchf_handoff_validate_body(op, &rg, &why)) {
        nchf_handoff_mark_review(op, op->release_handoff_last_status,
                op->release_handoff_last_cause, why);
        return false;
    }
    if (op->release_handoff_rating_group != rg) {
        nchf_handoff_mark_review(op, op->release_handoff_last_status,
                op->release_handoff_last_cause,
                "release_handoff_rating_group_mismatch");
        return false;
    }
    if (rg_out)
        *rg_out = rg;
    return true;
}

/*
 * Process at most one durable due Release handoff.  The Nchf worker thread is
 * the only dispatcher, and the journal record is durably marked IN_FLIGHT with
 * attempts incremented before the HTTP call, so live/detached/restart triggers
 * cannot concurrently own the same original request.  Returns true when work
 * was done (a dispatch, a review isolation, or budget exhaustion).
 */
static bool nchf_handoff_process_due(void)
{
    smf_journal_op_t *all = NULL;
    size_t count = 0, i;
    smf_journal_op_t chosen;
    bool have = false;
    uint64_t now;

    if (nchf_handoff_process_pending())
        return true;
    now = nchf_handoff_now_ms();

    all = smf_charging_journal_get_all(&count);
    if (!all)
        return false;
    for (i = 0; i < count; i++) {
        smf_journal_op_t *op = &all[i];

        if (op->op_type != SMF_JOP_RELEASE ||
                op->release_handoff_version !=
                    SMF_RELEASE_HANDOFF_VERSION ||
                op->state != SMF_JOP_STATE_HANDOFF_PENDING)
            continue;
        if (op->release_handoff_state != SMF_RELEASE_HANDOFF_PENDING &&
                op->release_handoff_state != SMF_RELEASE_HANDOFF_IN_FLIGHT)
            continue;
        if (op->release_handoff_next_at > now)
            continue;
        if (nchf_handoff_pending_contains(op->op_id))
            continue;
        if (nchf_handoff_defer_blocked(op->op_id, now))
            continue;
        if (!have || op->updated_at < chosen.updated_at ||
                (op->updated_at == chosen.updated_at &&
                 strcmp(op->op_id, chosen.op_id) < 0)) {
            chosen = *op;
            have = true;
        }
    }
    smf_charging_journal_free_ops(all);
    if (!have)
        return false;

    if (!nchf_handoff_validate_persisted(&chosen, NULL))
        return true;
    if (chosen.release_handoff_max_attempts == 0)
        chosen.release_handoff_max_attempts = NCHF_RELEASE_HANDOFF_MAX_ATTEMPTS;
    if (chosen.release_handoff_attempts >=
            chosen.release_handoff_max_attempts) {
        nchf_handoff_mark_exhausted(NULL, &chosen);
        return true;
    }

    {
        nchf_job_t *job;
        nchf_result_t res;
        smf_journal_op_t current;
        smf_journal_append_result_e ar;
        bool accepted;
        bool claim_confirmed = false;

        {
        smf_journal_op_t base = chosen;
        smf_journal_op_t claim = chosen;

        claim.release_handoff_attempts++;
        claim.release_handoff_last_at = now;
        claim.release_handoff_state = SMF_RELEASE_HANDOFF_IN_FLIGHT;
        claim.release_handoff_next_at =
            now + nchf_handoff_backoff_ms(claim.release_handoff_attempts);
        ogs_cpystrn(claim.outcome_note, "release_handoff_attempt",
                sizeof(claim.outcome_note));
        claim.updated_at = (uint64_t)time(NULL);
        ar = smf_charging_journal_append_checked(&base, &claim);
        if (ar != SMF_JOURNAL_APPEND_OK) {
            if (ar == SMF_JOURNAL_APPEND_INDEX_FAILED) {
                if (smf_charging_journal_reload()) {
                    smf_journal_op_t got;
                    if (smf_charging_journal_get(claim.op_id, &got) &&
                            nchf_handoff_snapshot_equal(&got, &claim) &&
                            smf_charging_journal_op_confirmed(claim.op_id))
                        claim_confirmed = true;
                }
            } else if (ar == SMF_JOURNAL_APPEND_UNCERTAIN_WRITE) {
                /* Reconcile readable state for the next attempt, but never
                 * treat unconfirmed fsync as a durable claim. */
                (void)smf_charging_journal_reload();
            }
            nchf_handoff_defer_fail(claim.op_id, "claim", ar,
                    claim_confirmed ? claim.release_handoff_next_at : 0);
            return true;
        }
        chosen = claim;
        nchf_handoff_defer_clear(chosen.op_id);
        }
        job = nchf_handoff_job_from_op(&chosen);
        if (!job) {
            nchf_handoff_mark_review(&chosen, 0, NULL,
                    "release_handoff_job_build_failed");
            return true;
        }
        ogs_warn("[nchf] Release handoff attempt %u/%u op=%s session=%s "
                 "ref=%s seq=%u used=%llu rg=%u",
                chosen.release_handoff_attempts,
                chosen.release_handoff_max_attempts, chosen.op_id,
                chosen.charging_session_id, chosen.ref, chosen.seq,
                (unsigned long long)chosen.used,
                chosen.release_handoff_rating_group);
        memset(&res, 0, sizeof(res));
        res.unit_rc = 5012;
        if (!nchf_perform_request_attempts(job, &res, 0)) {
            res.response_received = false;
            res.success = false;
            res.unit_rc = 5012;
        }
        accepted = res.response_received && res.success &&
            res.well_formed && res.unit_rc == 2001;
        if (!smf_charging_journal_get(chosen.op_id, &current)) {
            ogs_error("[nchf] handoff op=%s vanished after attempt",
                    chosen.op_id);
            nchf_job_free(job);
            return true;
        }
        now = nchf_handoff_now_ms();
        if (accepted) {
            nchf_handoff_mark_committed(&current, (uint32_t)res.status);
        } else if (res.late_outcome_retryable) {
            smf_journal_op_t base = current;

            current.state = SMF_JOP_STATE_HANDOFF_PENDING;
            current.release_handoff_state = SMF_RELEASE_HANDOFF_PENDING;
            current.http_status = (uint32_t)res.status;
            current.release_handoff_last_status = (uint32_t)res.status;
            ogs_cpystrn(current.release_handoff_last_cause,
                    res.cause[0] ? res.cause :
                        "LATE_USAGE_OUTCOME_PERSIST_FAILED",
                    sizeof(current.release_handoff_last_cause));
            if (current.release_handoff_attempts >=
                    current.release_handoff_max_attempts) {
                nchf_handoff_mark_exhausted(&base, &current);
            } else {
                current.release_handoff_next_at =
                    now + nchf_handoff_backoff_ms(
                            current.release_handoff_attempts);
                ogs_cpystrn(current.outcome_note,
                        "release_503_late_outcome_persist_failed",
                        sizeof(current.outcome_note));
                current.updated_at = (uint64_t)time(NULL);
                nchf_handoff_finish_transition(&base, &current,
                        "reschedule");
            }
        } else if (res.response_received &&
                (res.status >= 400 && res.status < 500)) {
            if (res.resource_closed) {
                nchf_handoff_mark_stopped_unresolved(&current,
                        (uint32_t)res.status, res.cause);
            } else {
                smf_journal_op_t base = current;

                current.state = SMF_JOP_STATE_TERMINAL_FAILURE;
                current.release_handoff_state = SMF_RELEASE_HANDOFF_REVIEW;
                current.release_handoff_next_at = 0;
                current.http_status = (uint32_t)res.status;
                current.release_handoff_last_status =
                    (uint32_t)res.status;
                current.result_code = res.unit_rc;
                ogs_cpystrn(current.release_handoff_last_cause,
                        res.cause, sizeof(current.release_handoff_last_cause));
                ogs_cpystrn(current.outcome_note, "release_rejected",
                        sizeof(current.outcome_note));
                current.updated_at = (uint64_t)time(NULL);
                nchf_handoff_finish_transition(&base, &current,
                        "rejected");
            }
        } else if (!res.response_received) {
            smf_journal_op_t base = current;

            current.state = SMF_JOP_STATE_HANDOFF_PENDING;
            current.release_handoff_state = SMF_RELEASE_HANDOFF_PENDING;
            current.release_handoff_last_status = 0;
            current.release_handoff_last_cause[0] = '\0';
            if (current.release_handoff_attempts >=
                    current.release_handoff_max_attempts) {
                nchf_handoff_mark_exhausted(&base, &current);
            } else {
                current.release_handoff_next_at =
                    now + nchf_handoff_backoff_ms(
                            current.release_handoff_attempts);
                ogs_cpystrn(current.outcome_note,
                        "release_handoff_transport_unknown",
                        sizeof(current.outcome_note));
                current.updated_at = (uint64_t)time(NULL);
                nchf_handoff_finish_transition(&base, &current,
                        "transport");
            }
        } else {
            nchf_handoff_mark_review(&current, (uint32_t)res.status,
                    res.cause, "release_handoff_trust_boundary");
        }
        nchf_job_free(job);
    }
    return true;
}

static void nchf_recovery_add(const char *session_id)
{
    size_t i;

    if (!session_id || !session_id[0])
        return;
    for (i = 0; i < nchf.recovery_count; i++) {
        if (!strcmp(nchf.recovery_sessions[i], session_id))
            return;
    }
    if (nchf.recovery_count == nchf.recovery_cap) {
        size_t ncap = nchf.recovery_cap ? nchf.recovery_cap * 2 : 4;
        char **n = realloc(nchf.recovery_sessions, ncap * sizeof(*n));
        if (!n)
            return;
        nchf.recovery_sessions = n;
        nchf.recovery_cap = ncap;
    }
    nchf.recovery_sessions[nchf.recovery_count++] = ogs_strdup(session_id);
}

static bool nchf_session_has_pfcp_identity(const smf_journal_op_t *ops,
        size_t count, const char *session_id)
{
    size_t i;

    for (i = 0; i < count; i++) {
        const smf_journal_op_t *op = &ops[i];
        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (strcmp(op->charging_session_id, session_id))
            continue;
        if (op->pfcp_cp_seid && op->pfcp_up_seid)
            return true;
    }
    return false;
}

static void nchf_complete_recovery_record(const char *session_id)
{
    char id[65];
    smf_journal_op_t rec, base;

    if (!session_id || !session_id[0])
        return;
    smf_nchf_recovery_make_op_id(session_id, SMF_JOP_RECOVERY, 0, id);
    if (!smf_charging_journal_get(id, &rec))
        return;
    if (rec.state == SMF_JOP_STATE_COMPLETED ||
            rec.state == SMF_JOP_STATE_UNRESOLVED)
        return;
    base = rec;
    rec.state = SMF_JOP_STATE_COMPLETED;
    rec.recovery_stage = SMF_JOP_REC_STAGE_COMPLETED;
    rec.recovery_class = SMF_JOP_REC_CLASS_RECOVERED;
    rec.recovery_financial_settled = true;
    rec.recovery_final_usage_frozen = true;
    rec.recovery_pfcp_deleted = true;
    rec.pfcp_pending = 0;
    ogs_cpystrn(rec.outcome_note, "recovery_completed",
            sizeof(rec.outcome_note));
    rec.updated_at = (uint64_t)time(NULL);
    if (nchf_handoff_write_checked(&base, &rec, "recovery-complete") !=
            SMF_JOURNAL_APPEND_OK)
        ogs_error("[nchf] recovery record completion failed session=%s",
                session_id);
}

static void nchf_handoff_resume_terminal(void)
{
    smf_journal_op_t *all;
    size_t count = 0, i;

    all = smf_charging_journal_get_all(&count);
    for (i = 0; all && i < count; i++) {
        smf_journal_op_t *op = &all[i];
        if (op->op_type != SMF_JOP_RELEASE)
            continue;
        if (op->release_handoff_version == SMF_RELEASE_HANDOFF_VERSION) {
            if (op->state == SMF_JOP_STATE_COMPLETED &&
                    op->release_handoff_state ==
                        SMF_RELEASE_HANDOFF_COMMITTED) {
                ogs_warn("[nchf] resuming durable committed handoff local "
                         "finalize op=%s session=%s",
                        op->op_id, op->charging_session_id);
                nchf_handoff_after_durable(op);
                if (smf_nchf_local_finalize_session(
                            op->charging_session_id))
                    nchf_complete_recovery_record(
                            op->charging_session_id);
            } else if (nchf_handoff_needs_unresolved(op) &&
                    !nchf_handoff_recovery_exposed(op)) {
                ogs_warn("[nchf] resuming durable terminal handoff unresolved "
                         "exposure op=%s session=%s state=%u",
                        op->op_id, op->charging_session_id, op->state);
                nchf_handoff_after_durable(op);
            }
            continue;
        }
        if (op->state == SMF_JOP_STATE_RESPONSE_RECEIVED &&
                op->result_code == 2001 &&
                (op->http_status == 200 || op->http_status == 204)) {
            smf_journal_op_t done = *op;

            done.state = SMF_JOP_STATE_COMPLETED;
            done.last_confirmed_seq = op->seq;
            ogs_cpystrn(done.session_state, "closed",
                    sizeof(done.session_state));
            ogs_cpystrn(done.outcome_note, "release_completed",
                    sizeof(done.outcome_note));
            done.updated_at = (uint64_t)time(NULL);
            ogs_warn("[nchf] resuming durable 204 receipt local completion "
                     "op=%s session=%s; no CHF re-request",
                    op->op_id, op->charging_session_id);
            nchf_handoff_finish_transition(op, &done, "resume-completed");
        } else if (op->state == SMF_JOP_STATE_COMPLETED) {
            nchf_handoff_after_durable(op);
            if (smf_nchf_local_finalize_session(op->charging_session_id))
                nchf_complete_recovery_record(op->charging_session_id);
        }
    }
    smf_charging_journal_free_ops(all);
}

static bool nchf_session_unknown_establishment(const smf_journal_op_t *ops,
        size_t count, const char *session_id)
{
    size_t i;

    for (i = 0; i < count; i++) {
        const smf_journal_op_t *op = &ops[i];
        if (op->op_type == SMF_JOP_RECOVERY ||
                op->op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (strcmp(op->charging_session_id, session_id))
            continue;
        if (op->pfcp_establishment_dispatched)
            return true;
    }
    return false;
}

static void nchf_enqueue_recovery_sessions(void)
{
    smf_journal_op_t *ops;
    size_t count = 0, i;

    ops = smf_charging_journal_get_all(&count);
    if (!ops)
        return;
    for (i = 0; i < count; i++) {
        if (ops[i].op_type == SMF_JOP_RECOVERY ||
                ops[i].op_type == SMF_JOP_UR_SEQN_SUMMARY)
            continue;
        if (nchf_session_has_pfcp_identity(ops, count,
                    ops[i].charging_session_id))
            continue; /* coordinated by PFCP recovery module */
        if (nchf_session_unknown_establishment(ops, count,
                    ops[i].charging_session_id))
            continue; /* fail-closed unresolved, handled by recovery */
        nchf_recovery_add(ops[i].charging_session_id);
    }
    smf_charging_journal_free_ops(ops);
}

static void nchf_local_task_run(nchf_local_task_t *task)
{
    bool ok;

    if (!task)
        return;
    nchf_worker_tls = true;
    if (task->kind == NCHF_LOCAL_RECEIPT_COMPLETE) {
        ok = nchf_worker_recovery_complete_receipt(task->op_id, task->note);
        ogs_warn("[nchf] local task ran kind=receipt-complete op=%s result=%d context=worker",
                task->op_id, ok ? 1 : 0);
    } else if (task->kind == NCHF_LOCAL_FINALIZE_SESSION) {
        ok = nchf_worker_local_finalize_session(task->session_id);
        ogs_warn("[nchf] local task ran kind=finalize-session session=%s result=%d context=worker",
                task->session_id, ok ? 1 : 0);
    } else {
        ogs_error("[nchf] unknown local task kind=%d", task->kind);
    }
}

static void *nchf_thread(void *data)
{
    (void)data;

    nchf_worker_tls = true;
    for (;;) {
        nchf_job_t *job = NULL;
        nchf_local_task_t *local_task = NULL;
        char *recovery_session = NULL;

        pthread_mutex_lock(&nchf.lock);
        if (nchf.stop && !nchf.head && nchf.recovery_count == 0 &&
                !nchf.local_head) {
            pthread_mutex_unlock(&nchf.lock);
            break;
        }
        if (nchf.local_head) {
            local_task = nchf.local_head;
            nchf.local_head = local_task->next;
            if (!nchf.local_head)
                nchf.local_tail = NULL;
            pthread_mutex_unlock(&nchf.lock);
        } else if (nchf.recovery_count > 0) {
            recovery_session = nchf.recovery_sessions[0];
            memmove(&nchf.recovery_sessions[0],
                    &nchf.recovery_sessions[1],
                    (nchf.recovery_count - 1) * sizeof(char *));
            nchf.recovery_count--;
            pthread_mutex_unlock(&nchf.lock);
        } else if (nchf.head) {
            job = nchf.head;
            nchf.head = job->next;
            if (!nchf.head)
                nchf.tail = NULL;
            pthread_mutex_unlock(&nchf.lock);
        } else {
            pthread_mutex_unlock(&nchf.lock);
            if (nchf_handoff_process_due())
                continue;
            pthread_mutex_lock(&nchf.lock);
            if (!nchf.stop && !nchf.head && nchf.recovery_count == 0 &&
                    !nchf.local_head) {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_nsec += 100 * 1000 * 1000;
                if (ts.tv_nsec >= 1000000000L) {
                    ts.tv_sec += 1;
                    ts.tv_nsec -= 1000000000L;
                }
                pthread_cond_timedwait(&nchf.cond, &nchf.lock, &ts);
            }
            pthread_mutex_unlock(&nchf.lock);
            continue;
        }

        if (local_task) {
            nchf_local_task_run(local_task);
            ogs_free(local_task);
            continue;
        }
        if (recovery_session) {
            process_recovery_session(recovery_session);
            ogs_free(recovery_session);
            continue;
        }
        if (job) {
            process_job(job);
            nchf_job_free(job);
        }
    }
    return NULL;
}

int smf_nchf_init(void)
{
    memset(&nchf, 0, sizeof(nchf));
    if (!smf_self()->charging.nchf_uri[0] &&
        !smf_self()->charging.nchf_scp_uri[0])
        return 0;

    nchf.enabled = true;
    if (ogs_sbi_self() && ogs_sbi_self()->nf_instance &&
        ogs_sbi_self()->nf_instance->id)
        ogs_cpystrn(nchf.nf_instance_id, ogs_sbi_self()->nf_instance->id,
                sizeof(nchf.nf_instance_id));
    else
        snprintf(nchf.nf_instance_id, sizeof(nchf.nf_instance_id),
                "smf-%08x", (unsigned)time(NULL));

    if (smf_charging_journal_init(smf_self()->charging.journal_dir) != OGS_OK) {
        ogs_error("[nchf] durable charging journal unavailable [%s]",
                smf_self()->charging.journal_dir);
        nchf.enabled = false;
        return OGS_ERROR;
    }

    pthread_mutex_init(&nchf.lock, NULL);
    pthread_cond_init(&nchf.cond, NULL);
    nchf_enqueue_recovery_sessions();
    nchf_handoff_resume_terminal();
    if (pthread_create(&nchf.thread, NULL, nchf_thread, NULL) != 0) {
        ogs_error("[nchf] cannot start the charging worker");
        nchf.enabled = false;
        smf_charging_journal_fini();
        return OGS_ERROR;
    }
    nchf.running = true;
    ogs_info("[nchf] client enabled: uri=%s scp=%s rating_group=%u "
             "initial_grant=%llu timeout=%dms retries=%d journal=%s",
            smf_self()->charging.nchf_uri,
            smf_self()->charging.nchf_scp_uri,
            smf_self()->charging.nchf_rating_group,
            (unsigned long long)smf_self()->charging.nchf_initial_grant,
            smf_self()->charging.nchf_timeout_ms,
            smf_self()->charging.nchf_retries,
            smf_self()->charging.journal_dir);
    return 0;
}

void smf_nchf_final(void)
{
    size_t i;

    if (!nchf.running) {
        if (nchf.enabled)
            smf_charging_journal_fini();
        return;
    }
    pthread_mutex_lock(&nchf.lock);
    nchf.stop = true;
    pthread_cond_broadcast(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);
    pthread_join(nchf.thread, NULL);
    while (handoff_pending) {
        nchf_handoff_pending_t *p = handoff_pending;
        handoff_pending = p->next;
        ogs_free(p);
    }
    while (nchf.local_head) {
        nchf_local_task_t *t = nchf.local_head;
        nchf.local_head = t->next;
        ogs_free(t);
    }
    nchf.local_tail = NULL;
    while (handoff_defers) {
        nchf_handoff_defer_t *d = handoff_defers;
        handoff_defers = d->next;
        ogs_free(d);
    }
    for (i = 0; i < nchf.recovery_count; i++)
        ogs_free(nchf.recovery_sessions[i]);
    ogs_free(nchf.recovery_sessions);
    nchf.recovery_sessions = NULL;
    nchf.recovery_count = nchf.recovery_cap = 0;
    smf_charging_journal_fini();
    pthread_mutex_destroy(&nchf.lock);
    pthread_cond_destroy(&nchf.cond);
    nchf.running = false;
}

bool smf_sess_uses_nchf(smf_sess_t *sess)
{
    int i;

    if (!sess || !nchf.enabled || sess->epc)
        return false;
    if (sess->nchf.evaluated)
        return sess->nchf.selected;

    sess->nchf.evaluated = true;
    if (smf_self()->charging.path == 1) {
        sess->nchf.selected = true;
    } else {
        for (i = 0; i < smf_self()->charging.num_of_nchf_dnn; i++) {
            if (!strcasecmp(smf_self()->charging.nchf_dnn[i],
                        sess->session.name)) {
                sess->nchf.selected = true;
                break;
            }
        }
    }
    if (sess->nchf.selected)
        sess->nchf.active = true;
    return sess->nchf.selected;
}

static void nchf_deliver_failure(nchf_job_t *job)
{
    ogs_diam_gy_message_t *gy;

    if (!job)
        return;
    job->reply_response_received = false;
    job->reply_unknown = true;
    job->reply_status = 0;
    gy = make_gy(job->type, 5012, 0, 0, false);
    if (gy)
        deliver(job, gy, job->ref, job->producer_id,
                job->target_apiroot, job->seq);
}

static void nchf_sess_ur_identity(smf_sess_t *sess, uint32_t *ntype,
        char *nval, size_t nval_size)
{
    if (ntype)
        *ntype = 0;
    if (nval && nval_size)
        nval[0] = '\0';
    if (sess && sess->pfcp_node)
        nchf_format_node_id(&sess->pfcp_node->node_id, ntype, nval,
                nval_size);
}

bool smf_nchf_ur_seqn_seen(smf_sess_t *sess, uint32_t urr_id, uint32_t seqn)
{
    uint32_t ntype = 0;
    char nval[128] = "";
    uint32_t gen = 0;

    if (!sess || !sess->nchf.session_id[0] || !sess->pfcp_node ||
            !sess->smf_n4_seid || !sess->upf_n4_seid)
        return false;
    nchf_sess_ur_identity(sess, &ntype, nval, sizeof(nval));
    gen = sess->pfcp_node->remote_recovery;
    return smf_charging_journal_seqn_seen(sess->nchf.session_id,
            sess->smf_n4_seid, sess->upf_n4_seid, ntype, nval, gen,
            urr_id, seqn);
}

void smf_nchf_note_ur_seqn(smf_sess_t *sess, uint32_t urr_id, uint32_t seqn)
{
    uint32_t ntype = 0;
    char nval[128] = "";
    uint32_t gen = 0;

    if (!sess || !sess->nchf.session_id[0] || !sess->pfcp_node ||
            !sess->smf_n4_seid || !sess->upf_n4_seid)
        return;
    nchf_sess_ur_identity(sess, &ntype, nval, sizeof(nval));
    gen = sess->pfcp_node->remote_recovery;
    (void)smf_charging_journal_note_ur_seqn(sess->nchf.session_id,
            sess->smf_n4_seid, sess->upf_n4_seid, ntype, nval, gen,
            urr_id, seqn);
}

bool smf_nchf_usage_range_bad(smf_sess_t *sess)
{
    if (!sess)
        return false;
    return smf_nchf_volume_range_bad(sess->gy.ul_octets,
            sess->gy.dl_octets, sess->gy.last_report.ul_octets,
            sess->gy.last_report.dl_octets);
}

void smf_nchf_send(smf_sess_t *sess, ogs_pool_id_t xact_id,
        uint32_t cc_request_type)
{
    nchf_job_t *job;
    smf_ue_t *smf_ue;
    uint64_t ul = 0, dl = 0, cur, used = 0;
    bool update_report = false;
    bool counter_regression = false;
    bool range_unsupported = false;

    if (!sess || !nchf.enabled)
        return;

    smf_ue = smf_ue_find_by_id(sess->smf_ue_id);
    if (!smf_ue) {
        ogs_error("[nchf] no UE for session");
        return;
    }

    job = ogs_calloc(1, sizeof(*job));
    if (!job) {
        ogs_error("[nchf] cannot allocate charging job");
        return;
    }
    {
        smf_bearer_t *bearer = smf_default_bearer_in_sess(sess);
        const char *addr = NULL;

        job->pfcp_cp_seid = sess->smf_n4_seid;
        job->pfcp_up_seid = sess->upf_n4_seid;
        if (sess->pfcp_node) {
            addr = ogs_sockaddr_to_string_static(
                    sess->pfcp_node->addr_list);
            if (addr)
                ogs_cpystrn(job->pfcp_node_addr, addr,
                        sizeof(job->pfcp_node_addr));
            job->pfcp_upf_recovery = sess->pfcp_node->remote_recovery;
            job->pfcp_assoc_generation = sess->pfcp_node->remote_recovery;
            nchf_format_node_id(&sess->pfcp_node->node_id,
                    &job->pfcp_node_id_type, job->pfcp_node_id_value,
                    sizeof(job->pfcp_node_id_value));
        }
        nchf_local_node_id(&job->pfcp_cp_node_id_type,
                job->pfcp_cp_node_id_value,
                sizeof(job->pfcp_cp_node_id_value));
        if (bearer) {
            if (bearer->ul_pdr && bearer->ul_pdr->far)
                job->pfcp_ul_far_id = bearer->ul_pdr->far->id;
            if (bearer->dl_pdr && bearer->dl_pdr->far)
                job->pfcp_dl_far_id = bearer->dl_pdr->far->id;
            if (bearer->urr)
                job->pfcp_urr_id = bearer->urr->id;
        }
        job->pfcp_ur_seqn = sess->gy.pfcp_ur_seqn;
        job->pfcp_ur_seqn_valid = sess->gy.pfcp_ur_seqn_valid;
    }
    job->sess_id = sess->id;
    job->xact_id = xact_id;
    job->psi = sess->psi;
    ogs_cpystrn(job->imsi, smf_ue->imsi_bcd, sizeof(job->imsi));
    ogs_cpystrn(job->dnn, sess->session.name, sizeof(job->dnn));
    ogs_cpystrn(job->producer_id, sess->nchf.producer_id,
            sizeof(job->producer_id));
    ogs_cpystrn(job->target_apiroot, sess->nchf.target_apiroot,
            sizeof(job->target_apiroot));
    ogs_cpystrn(job->api_version, "v3", sizeof(job->api_version));

    if (sess->nchf.charging_id == 0)
        sess->nchf.charging_id = (uint32_t)(sess->smf_n4_seid ^
                (sess->smf_n4_seid >> 32));
    if (sess->nchf.charging_id == 0)
        sess->nchf.charging_id = sess->psi + 1;
    job->charging_id = sess->nchf.charging_id;

    if (!sess->nchf.session_id[0])
        nchf_make_session_id(sess, smf_ue->imsi_bcd,
                sess->nchf.session_id);
    ogs_cpystrn(job->charging_session_id, sess->nchf.session_id,
            sizeof(job->charging_session_id));
    nchf_hash_hex(smf_ue->imsi_bcd, job->subscriber_ref);
    nchf_timestamp_text(job->timestamp);

    if (cc_request_type == OGS_DIAM_GY_CC_REQUEST_TYPE_INITIAL_REQUEST) {
        if (sess->nchf.create_sent || sess->nchf.created) {
            ogs_warn("[nchf] Create already sent/created psi=%u", sess->psi);
            ogs_free(job);
            return;
        }
        job->type = SMF_JOP_CREATE;
        job->seq = 0;
        job->used = 0;
        job->requested = smf_self()->charging.nchf_initial_grant;
        job->ul_octets = sess->gy.ul_octets;
        job->dl_octets = sess->gy.dl_octets;
    } else if (cc_request_type == OGS_DIAM_GY_CC_REQUEST_TYPE_UPDATE_REQUEST) {
        if (sess->nchf.update_unresolved) {
            ogs_warn("[nchf] skip Update with unresolved previous outcome "
                     "psi=%u", sess->psi);
            ogs_free(job);
            return;
        }
        if (!sess->nchf.created || sess->nchf.update_pending ||
                sess->nchf.release_pending || sess->nchf.released) {
            ogs_warn("[nchf] skip Update psi=%u created=%d update_pending=%d "
                     "release_pending=%d released=%d", sess->psi,
                    sess->nchf.created, sess->nchf.update_pending,
                    sess->nchf.release_pending, sess->nchf.released);
            ogs_free(job);
            return;
        }
        job->type = SMF_JOP_UPDATE;
        ul = sess->gy.ul_octets;
        dl = sess->gy.dl_octets;
        if (ul > UINT64_MAX - dl || ul > NCHF_MAX_EXACT_INT ||
                dl > NCHF_MAX_EXACT_INT) {
            range_unsupported = true;
        } else {
            cur = ul + dl;
            if (cur >= (sess->gy.last_report.ul_octets +
                        sess->gy.last_report.dl_octets))
                used = cur - (sess->gy.last_report.ul_octets +
                              sess->gy.last_report.dl_octets);
            else {
                used = 0;
                counter_regression = true;
            }
        }
        update_report = true;
        job->ul_octets = ul;
        job->dl_octets = dl;
        job->used = used;
        job->seq = sess->nchf.seq + 1;
        job->requested = 0;
        ogs_cpystrn(job->ref, sess->nchf.ref, sizeof(job->ref));
    } else {
        if (sess->nchf.update_unresolved) {
            ogs_error("[nchf] Release suppressed: prior Update outcome "
                     "unresolved psi=%u", sess->psi);
            ogs_free(job);
            return;
        }
        if (sess->nchf.release_pending || sess->nchf.released) {
            ogs_warn("[nchf] Release already pending/done psi=%u", sess->psi);
            ogs_free(job);
            return;
        }
        if (!sess->nchf.created) {
            ogs_warn("[nchf] skip Release without Create psi=%u", sess->psi);
            ogs_free(job);
            return;
        }
        job->type = SMF_JOP_RELEASE;
        ul = sess->gy.ul_octets;
        dl = sess->gy.dl_octets;
        if (ul > UINT64_MAX - dl || ul > NCHF_MAX_EXACT_INT ||
                dl > NCHF_MAX_EXACT_INT) {
            range_unsupported = true;
        } else {
            cur = ul + dl;
            if (cur >= (sess->gy.last_report.ul_octets +
                        sess->gy.last_report.dl_octets))
                used = cur - (sess->gy.last_report.ul_octets +
                              sess->gy.last_report.dl_octets);
            else {
                used = 0;
                counter_regression = true;
            }
        }
        update_report = true;
        job->ul_octets = ul;
        job->dl_octets = dl;
        job->used = used;
        job->seq = sess->nchf.seq + 1;
        job->requested = 0;
        ogs_cpystrn(job->ref, sess->nchf.ref, sizeof(job->ref));
    }

    if (counter_regression) {
        ogs_error("[nchf] PFCP usage counter regression psi=%u "
                  "cur=%llu last=%llu", sess->psi,
                (unsigned long long)cur,
                (unsigned long long)(sess->gy.last_report.ul_octets +
                    sess->gy.last_report.dl_octets));
        if (sess->nchf.session_id[0])
            (void)smf_charging_recovery_mark_unresolved(
                    sess->pfcp_node, sess->nchf.session_id,
                    SMF_JOP_REC_CLASS_COUNTER_REGRESSION,
                    "pfcp_usage_counter_regression");
        ogs_free(job);
        return;
    }

    if (range_unsupported || used > NCHF_MAX_EXACT_INT ||
            job->requested > NCHF_MAX_EXACT_INT) {
        ogs_error("[nchf] unsupported volume range psi=%u ul=%llu dl=%llu "
                  "used=%llu requested=%llu", sess->psi,
                (unsigned long long)ul, (unsigned long long)dl,
                (unsigned long long)used,
                (unsigned long long)job->requested);
        if (sess->nchf.session_id[0])
            (void)smf_charging_recovery_mark_unresolved(
                    sess->pfcp_node, sess->nchf.session_id,
                    SMF_JOP_REC_CLASS_USAGE_RANGE_UNSUPPORTED,
                    "normal_usage_exceeds_supported_range");
        ogs_free(job);
        return;
    }
    nchf_make_op_id(job->charging_session_id, job->type, job->seq,
            job->op_id);
    job->body = build_body(job);
    if (!job->body) {
        ogs_error("[nchf] cannot build request body psi=%u", sess->psi);
        nchf_deliver_failure(job);
        nchf_job_free(job);
        return;
    }

    nchf_failpoint_type(job->type, "before-journal");
    /* PREPARED must be durable before dispatch or counter reset. */
    if (!nchf_journal_record(job, SMF_JOP_STATE_PREPARED, NULL,
                "prepared")) {
        ogs_error("[nchf] cannot persist PREPARED op=%s", job->op_id);
        nchf_deliver_failure(job);
        nchf_job_free(job);
        return;
    }
    nchf_failpoint_type(job->type, "before-dispatch");

    if (job->type == SMF_JOP_CREATE) {
        sess->nchf.create_sent = true;
        sess->nchf.create_pending = true;
    } else if (job->type == SMF_JOP_UPDATE) {
        sess->nchf.update_pending = true;
        sess->nchf.seq = job->seq;
        if (update_report) {
            sess->nchf.prev_report_valid = true;
            sess->nchf.prev_report_ul = sess->gy.last_report.ul_octets;
            sess->nchf.prev_report_dl = sess->gy.last_report.dl_octets;
            sess->gy.last_report.ul_octets = ul;
            sess->gy.last_report.dl_octets = dl;
        }
    } else {
        sess->nchf.release_pending = true;
        sess->nchf.seq = job->seq;
        if (update_report) {
            sess->gy.last_report.ul_octets = ul;
            sess->gy.last_report.dl_octets = dl;
        }
    }

    pthread_mutex_lock(&nchf.lock);
    if (!nchf.head)
        nchf.head = job;
    else
        nchf.tail->next = job;
    nchf.tail = job;
    pthread_cond_signal(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);

    ogs_info("[nchf] %s queued: psi=%u seq=%u used=%llu requested=%llu op=%s",
            job->type == SMF_JOP_CREATE ? "Create" :
            job->type == SMF_JOP_UPDATE ? "Update" : "Release",
            sess->psi, job->seq, (unsigned long long)used,
            (unsigned long long)job->requested, job->op_id);
}

bool smf_nchf_start_release(smf_sess_t *sess)
{
    if (!sess || !smf_sess_uses_nchf(sess))
        return false;
    if (!sess->nchf.created || sess->nchf.released ||
            sess->nchf.release_pending)
        return false;
    smf_nchf_send(sess, OGS_INVALID_POOL_ID,
            OGS_DIAM_GY_CC_REQUEST_TYPE_TERMINATION_REQUEST);
    return sess->nchf.release_pending;
}

void smf_nchf_adopt(smf_sess_t *sess, const smf_nchf_message_t *msg)
{
    if (!sess || !msg)
        return;
    if (msg->gy_message) {
        bool ok = msg->gy_message->result_code == ER_DIAMETER_SUCCESS &&
            msg->gy_message->cca.result_code == 2001;
        switch (msg->gy_message->cc_request_type) {
        case OGS_DIAM_GY_CC_REQUEST_TYPE_INITIAL_REQUEST:
            sess->nchf.create_pending = false;
            if (ok)
                sess->nchf.created = true;
            else
                sess->nchf.create_sent = false;
            break;
        case OGS_DIAM_GY_CC_REQUEST_TYPE_UPDATE_REQUEST:
            sess->nchf.update_pending = false;
            if (ok) {
                sess->nchf.prev_report_valid = false;
                sess->nchf.update_unresolved = false;
            }
            break;
        case OGS_DIAM_GY_CC_REQUEST_TYPE_TERMINATION_REQUEST:
            sess->nchf.release_pending = false;
            if (ok)
                sess->nchf.released = true;
            break;
        default:
            break;
        }
    }
    if (msg->ref[0])
        ogs_cpystrn(sess->nchf.ref, msg->ref, sizeof(sess->nchf.ref));
    if (msg->producer_id[0])
        ogs_cpystrn(sess->nchf.producer_id, msg->producer_id,
                sizeof(sess->nchf.producer_id));
    if (msg->target_apiroot[0])
        ogs_cpystrn(sess->nchf.target_apiroot, msg->target_apiroot,
                sizeof(sess->nchf.target_apiroot));
    sess->nchf.reply_response_received = msg->response_received;
    sess->nchf.reply_transport_unknown = msg->transport_unknown;
    sess->nchf.reply_known_refusal = msg->known_refusal;
    sess->nchf.reply_resource_closed = msg->resource_closed;
    sess->nchf.reply_unresolved_financial = msg->unresolved_financial;
    sess->nchf.reply_settlement_committed = msg->settlement_committed;
    sess->nchf.reply_release_503_retryable = msg->release_503_retryable;
    ogs_cpystrn(sess->nchf.reply_cause, msg->cause,
            sizeof(sess->nchf.reply_cause));
    sess->nchf.reply_used = msg->used;
    sess->nchf.reply_ul_octets = msg->ul_octets;
    sess->nchf.reply_dl_octets = msg->dl_octets;
    sess->nchf.reply_http_status = msg->http_status;
    if (msg->seq > sess->nchf.seq)
        sess->nchf.seq = msg->seq;
    if (msg->op_id[0] && msg->gy_message &&
            msg->gy_message->result_code == ER_DIAMETER_SUCCESS &&
            msg->gy_message->cca.result_code == 2001 &&
            msg->gy_message->cc_request_type !=
                OGS_DIAM_GY_CC_REQUEST_TYPE_TERMINATION_REQUEST)
        ogs_cpystrn(sess->nchf.pending_op_id, msg->op_id,
                sizeof(sess->nchf.pending_op_id));
    if (msg->gy_message) {
        sess->nchf.last_granted =
            msg->gy_message->cca.granted.cc_total_octets_present ?
                msg->gy_message->cca.granted.cc_total_octets : 0;
        sess->nchf.last_validity = msg->gy_message->cca.validity_time;
        sess->nchf.last_final_unit =
            msg->gy_message->cca.final.cc_final_action_present;
        sess->nchf.last_result_code = msg->gy_message->cca.result_code;
    }
}

void smf_nchf_on_pfcp_result(smf_sess_t *sess, bool success)
{
    smf_journal_op_t op;
    smf_bearer_t *bearer;

    if (!sess || !sess->nchf.pending_op_id[0])
        return;
    if (!smf_charging_journal_get(sess->nchf.pending_op_id, &op)) {
        sess->nchf.pending_op_id[0] = '\0';
        return;
    }
    if (op.state == SMF_JOP_STATE_COMPLETED ||
            op.state == SMF_JOP_STATE_TERMINAL_FAILURE ||
            op.state == SMF_JOP_STATE_RECOVERY_CLEANED) {
        /* Release finality: a late PFCP callback must not reopen a closed
         * or recovery-finalized operation. */
        sess->nchf.pending_op_id[0] = '\0';
        return;
    }
    op.updated_at = (uint64_t)time(NULL);
    if (success) {
        const char *addr = NULL;

        bearer = smf_default_bearer_in_sess(sess);
        if (bearer && bearer->urr)
            op.urr_id = bearer->urr->id;
        if (bearer) {
            if (bearer->ul_pdr && bearer->ul_pdr->far)
                op.pfcp_ul_far_id = bearer->ul_pdr->far->id;
            if (bearer->dl_pdr && bearer->dl_pdr->far)
                op.pfcp_dl_far_id = bearer->dl_pdr->far->id;
        }
        if (sess->smf_n4_seid)
            op.pfcp_cp_seid = sess->smf_n4_seid;
        if (sess->upf_n4_seid)
            op.pfcp_up_seid = sess->upf_n4_seid;
        if (sess->pfcp_node) {
            addr = ogs_sockaddr_to_string_static(
                    sess->pfcp_node->addr_list);
            if (addr)
                ogs_cpystrn(op.pfcp_node_addr, addr,
                        sizeof(op.pfcp_node_addr));
            if (sess->pfcp_node->remote_recovery) {
                op.pfcp_upf_recovery =
                    sess->pfcp_node->remote_recovery;
                op.pfcp_assoc_generation =
                    sess->pfcp_node->remote_recovery;
            }
            nchf_format_node_id(&sess->pfcp_node->node_id,
                    &op.pfcp_node_id_type, op.pfcp_node_id_value,
                    sizeof(op.pfcp_node_id_value));
        }
        nchf_local_node_id(&op.pfcp_cp_node_id_type,
                op.pfcp_cp_node_id_value,
                sizeof(op.pfcp_cp_node_id_value));
        if (op.pfcp_op_id[0] == '\0' && op.charging_session_id[0]) {
            char material[160];
            snprintf(material, sizeof(material), "%s|pfcp",
                    op.charging_session_id);
            nchf_hash_hex(material, op.pfcp_op_id);
        }
        op.state = SMF_JOP_STATE_PFCP_APPLIED;
        op.pfcp_applied = true;
        op.last_confirmed_seq = op.seq;
        ogs_cpystrn(op.outcome_note, success ? "pfcp_applied" :
                "pfcp_failed", sizeof(op.outcome_note));
        (void)smf_charging_journal_append(&op);
        {
            char fp[64];
            snprintf(fp, sizeof(fp), "after-pfcp-applied-%s",
                    op.op_type == SMF_JOP_CREATE ? "create" :
                    op.op_type == SMF_JOP_UPDATE ? "update" : "release");
            nchf_test_failpoint(fp);
        }
        op.state = SMF_JOP_STATE_COMPLETED;
        op.updated_at = (uint64_t)time(NULL);
        ogs_cpystrn(op.outcome_note, "completed",
                sizeof(op.outcome_note));
        (void)smf_charging_journal_append(&op);
    } else {
        op.state = SMF_JOP_STATE_RECOVERY_REQUIRED;
        op.pfcp_applied = false;
        ogs_cpystrn(op.outcome_note, "pfcp_apply_failed",
                sizeof(op.outcome_note));
        (void)smf_charging_journal_append(&op);
    }
    sess->nchf.pending_op_id[0] = '\0';
}

static char *nchf_build_update_body_from_prior(const char *prior_body,
        uint64_t used, uint32_t seq)
{
    cJSON *root, *units, *unit, *requested, *used_arr, *container;
    char ts[40];
    char *out;

    if (!prior_body || !prior_body[0])
        return NULL;
    root = cJSON_Parse(prior_body);
    if (!root)
        return NULL;
    nchf_timestamp_text(ts);
    cJSON_DeleteItemFromObjectCaseSensitive(root, "invocationTimeStamp");
    cJSON_AddStringToObject(root, "invocationTimeStamp", ts);
    cJSON_DeleteItemFromObjectCaseSensitive(root, "invocationSequenceNumber");
    nchf_json_add_u64(root, "invocationSequenceNumber", seq);

    units = cJSON_GetObjectItemCaseSensitive(root, "multipleUnitUsage");
    unit = cJSON_IsArray(units) ? cJSON_GetArrayItem(units, 0) : NULL;
    if (!unit) {
        cJSON_Delete(root);
        return NULL;
    }
    requested = cJSON_GetObjectItemCaseSensitive(unit, "requestedUnit");
    if (!requested) {
        requested = cJSON_CreateObject();
        if (requested)
            cJSON_AddItemToObject(unit, "requestedUnit", requested);
    }
    if (requested) {
        cJSON_DeleteItemFromObjectCaseSensitive(requested, "totalVolume");
        nchf_json_add_u64(requested, "totalVolume", 0);
    }
    cJSON_DeleteItemFromObjectCaseSensitive(unit, "usedUnitContainer");
    used_arr = cJSON_CreateArray();
    container = cJSON_CreateObject();
    if (!used_arr || !container) {
        if (used_arr)
            cJSON_Delete(used_arr);
        if (container)
            cJSON_Delete(container);
        cJSON_Delete(root);
        return NULL;
    }
    nchf_json_add_u64(container, "totalVolume", used);
    nchf_json_add_u64(container, "localSequenceNumber", 1);
    cJSON_AddItemToArray(used_arr, container);
    cJSON_AddItemToObject(unit, "usedUnitContainer", used_arr);

    out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

void smf_nchf_recovery_make_op_id(const char *session_id, uint32_t type,
        uint32_t seq, char out[65])
{
    nchf_make_op_id(session_id, type, seq, out);
}

bool smf_nchf_recovery_meta(const char *session_id,
        smf_nchf_recovery_meta_t *meta)
{
    smf_journal_op_t *all;
    size_t count = 0, i;
    uint64_t best_meta = 0, best_body = 0, best_pfcp = 0;
    uint64_t best_usage = 0;

    if (!session_id || !session_id[0] || !meta)
        return false;
    memset(meta, 0, sizeof(*meta));
    ogs_cpystrn(meta->charging_session_id, session_id,
            sizeof(meta->charging_session_id));
    ogs_cpystrn(meta->api_version, "v3", sizeof(meta->api_version));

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
        if (op->seq > meta->max_seq)
            meta->max_seq = op->seq;
        if (op->updated_at >= best_meta) {
            best_meta = op->updated_at;
            if (op->subscriber_ref[0])
                ogs_cpystrn(meta->subscriber_ref, op->subscriber_ref,
                        sizeof(meta->subscriber_ref));
            if (op->dnn[0])
                ogs_cpystrn(meta->dnn, op->dnn, sizeof(meta->dnn));
            if (op->psi)
                meta->psi = op->psi;
            if (op->charging_id)
                meta->charging_id = op->charging_id;
            if (op->ref[0]) {
                meta->have_resource = true;
                ogs_cpystrn(meta->ref, op->ref, sizeof(meta->ref));
            }
            if (op->producer_id[0])
                ogs_cpystrn(meta->producer_id, op->producer_id,
                        sizeof(meta->producer_id));
            if (op->target_apiroot[0])
                ogs_cpystrn(meta->target_apiroot, op->target_apiroot,
                        sizeof(meta->target_apiroot));
            if (op->api_version[0])
                ogs_cpystrn(meta->api_version, op->api_version,
                        sizeof(meta->api_version));
        }
        if (op->op_type != SMF_JOP_RELEASE && op->request_body[0] &&
                op->updated_at >= best_body) {
            best_body = op->updated_at;
            ogs_cpystrn(meta->prior_body, op->request_body,
                    sizeof(meta->prior_body));
        }
        if ((op->pfcp_cp_seid || op->pfcp_up_seid ||
                op->pfcp_node_addr[0]) && op->updated_at >= best_pfcp) {
            best_pfcp = op->updated_at;
            meta->pfcp_cp_seid = op->pfcp_cp_seid;
            meta->pfcp_up_seid = op->pfcp_up_seid;
            ogs_cpystrn(meta->pfcp_node_addr, op->pfcp_node_addr,
                    sizeof(meta->pfcp_node_addr));
            meta->pfcp_upf_recovery = op->pfcp_upf_recovery;
            meta->pfcp_assoc_generation = op->pfcp_assoc_generation;
            meta->pfcp_node_id_type = op->pfcp_node_id_type;
            ogs_cpystrn(meta->pfcp_node_id_value,
                    op->pfcp_node_id_value,
                    sizeof(meta->pfcp_node_id_value));
            meta->pfcp_cp_node_id_type = op->pfcp_cp_node_id_type;
            ogs_cpystrn(meta->pfcp_cp_node_id_value,
                    op->pfcp_cp_node_id_value,
                    sizeof(meta->pfcp_cp_node_id_value));
            meta->pfcp_ul_far_id = op->pfcp_ul_far_id;
            meta->pfcp_dl_far_id = op->pfcp_dl_far_id;
            if (op->urr_id)
                meta->urr_id = op->urr_id;
        }
        if (op->op_type != SMF_JOP_RELEASE && op->updated_at >= best_usage) {
            best_usage = op->updated_at;
            meta->last_ul_octets = op->ul_octets;
            meta->last_dl_octets = op->dl_octets;
        }
        if (op->op_type == SMF_JOP_RELEASE &&
                (op->state == SMF_JOP_STATE_COMPLETED ||
                 op->state == SMF_JOP_STATE_TERMINAL_FAILURE))
            meta->release_completed = true;
    }
    smf_charging_journal_free_ops(all);
    return true;
}

static void nchf_recovery_op_fill_base(smf_journal_op_t *op,
        const smf_nchf_recovery_meta_t *meta)
{
    memset(op, 0, sizeof(*op));
    op->schema_version = SMF_JOURNAL_SCHEMA_VERSION;
    ogs_cpystrn(op->charging_session_id, meta->charging_session_id,
            sizeof(op->charging_session_id));
    ogs_cpystrn(op->subscriber_ref, meta->subscriber_ref,
            sizeof(op->subscriber_ref));
    op->psi = meta->psi;
    ogs_cpystrn(op->dnn, meta->dnn, sizeof(op->dnn));
    ogs_cpystrn(op->charging_path, "nchf", sizeof(op->charging_path));
    ogs_cpystrn(op->ref, meta->ref, sizeof(op->ref));
    ogs_cpystrn(op->producer_id, meta->producer_id,
            sizeof(op->producer_id));
    ogs_cpystrn(op->target_apiroot, meta->target_apiroot,
            sizeof(op->target_apiroot));
    ogs_cpystrn(op->api_version, meta->api_version[0] ? meta->api_version : "v3",
            sizeof(op->api_version));
    op->charging_id = meta->charging_id;
    op->urr_id = meta->urr_id;
    op->pfcp_cp_seid = meta->pfcp_cp_seid;
    op->pfcp_up_seid = meta->pfcp_up_seid;
    ogs_cpystrn(op->pfcp_node_addr, meta->pfcp_node_addr,
            sizeof(op->pfcp_node_addr));
    op->pfcp_upf_recovery = meta->pfcp_upf_recovery;
    op->pfcp_assoc_generation = meta->pfcp_assoc_generation;
    op->pfcp_node_id_type = meta->pfcp_node_id_type;
    ogs_cpystrn(op->pfcp_node_id_value, meta->pfcp_node_id_value,
            sizeof(op->pfcp_node_id_value));
    op->pfcp_cp_node_id_type = meta->pfcp_cp_node_id_type;
    ogs_cpystrn(op->pfcp_cp_node_id_value, meta->pfcp_cp_node_id_value,
            sizeof(op->pfcp_cp_node_id_value));
    op->pfcp_ul_far_id = meta->pfcp_ul_far_id;
    op->pfcp_dl_far_id = meta->pfcp_dl_far_id;
    op->created_at = (uint64_t)time(NULL);
    op->updated_at = op->created_at;
}

bool smf_nchf_recovery_prepare_update(const char *session_id, uint32_t seq,
        uint64_t used, uint64_t ul_octets, uint64_t dl_octets,
        smf_journal_op_t *out)
{
    smf_nchf_recovery_meta_t meta;
    smf_journal_op_t op;
    char op_id[65];
    char *body;

    if (!session_id || !out)
        return false;
    smf_nchf_recovery_make_op_id(session_id, SMF_JOP_UPDATE, seq, op_id);
    if (smf_charging_journal_get(op_id, out))
        return true;
    if (!smf_nchf_recovery_meta(session_id, &meta) ||
            !meta.have_resource || !meta.prior_body[0])
        return false;
    body = nchf_build_update_body_from_prior(meta.prior_body, used, seq);
    if (!body)
        return false;
    nchf_recovery_op_fill_base(&op, &meta);
    ogs_cpystrn(op.op_id, op_id, sizeof(op.op_id));
    op.op_type = SMF_JOP_UPDATE;
    op.state = SMF_JOP_STATE_PREPARED;
    ogs_cpystrn(op.session_state, "open", sizeof(op.session_state));
    op.seq = seq;
    op.last_confirmed_seq = seq;
    op.used = used;
    op.requested = 0;
    op.ul_octets = ul_octets;
    op.dl_octets = dl_octets;
    ogs_cpystrn(op.outcome_note, "recovery_usage_update",
            sizeof(op.outcome_note));
    ogs_cpystrn(op.request_body, body, sizeof(op.request_body));
    cJSON_free(body);
    if (!smf_charging_journal_append(&op))
        return false;
    *out = op;
    return true;
}

bool smf_nchf_recovery_prepare_release(const char *session_id, uint32_t seq,
        smf_journal_op_t *out)
{
    smf_nchf_recovery_meta_t meta;
    smf_journal_op_t op;
    char op_id[65];
    char *body;

    if (!session_id || !out)
        return false;
    smf_nchf_recovery_make_op_id(session_id, SMF_JOP_RELEASE, seq, op_id);
    if (smf_charging_journal_get(op_id, out))
        return true;
    if (!smf_nchf_recovery_meta(session_id, &meta) ||
            !meta.have_resource)
        return false;
    body = nchf_build_cleanup_release_body(meta.prior_body, seq);
    if (!body)
        body = nchf_build_update_body_from_prior(meta.prior_body, 0, seq);
    if (!body)
        return false;
    nchf_recovery_op_fill_base(&op, &meta);
    ogs_cpystrn(op.op_id, op_id, sizeof(op.op_id));
    op.op_type = SMF_JOP_RELEASE;
    op.state = SMF_JOP_STATE_PREPARED;
    ogs_cpystrn(op.session_state, "closing", sizeof(op.session_state));
    op.seq = seq;
    op.last_confirmed_seq = meta.max_seq;
    op.used = 0;
    op.requested = 0;
    ogs_cpystrn(op.outcome_note, "recovery_cleanup_release",
            sizeof(op.outcome_note));
    ogs_cpystrn(op.request_body, body, sizeof(op.request_body));
    cJSON_free(body);
    if (!smf_charging_journal_append(&op))
        return false;
    *out = op;
    return true;
}

bool smf_nchf_recovery_dispatch(const smf_journal_op_t *op)
{
    nchf_job_t *job;
    char *body;

    if (!op || !nchf.enabled || !op->op_id[0] || !op->request_body[0])
        return false;
    body = nchf_body_strdup(op->request_body);
    if (!body)
        return false;
    job = ogs_calloc(1, sizeof(*job));
    if (!job) {
        cJSON_free(body);
        return false;
    }
    job->sess_id = OGS_INVALID_POOL_ID;
    job->xact_id = OGS_INVALID_POOL_ID;
    job->type = op->op_type;
    job->seq = op->seq;
    job->charging_id = op->charging_id;
    job->psi = (uint8_t)op->psi;
    ogs_cpystrn(job->dnn, op->dnn, sizeof(job->dnn));
    ogs_cpystrn(job->ref, op->ref, sizeof(job->ref));
    ogs_cpystrn(job->producer_id, op->producer_id,
            sizeof(job->producer_id));
    ogs_cpystrn(job->target_apiroot, op->target_apiroot,
            sizeof(job->target_apiroot));
    ogs_cpystrn(job->api_version,
            op->api_version[0] ? op->api_version : "v3",
            sizeof(job->api_version));
    ogs_cpystrn(job->op_id, op->op_id, sizeof(job->op_id));
    ogs_cpystrn(job->charging_session_id, op->charging_session_id,
            sizeof(job->charging_session_id));
    ogs_cpystrn(job->subscriber_ref, op->subscriber_ref,
            sizeof(job->subscriber_ref));
    job->used = op->used;
    job->requested = op->requested;
    job->ul_octets = op->ul_octets;
    job->dl_octets = op->dl_octets;
    job->pfcp_cp_seid = op->pfcp_cp_seid;
    job->pfcp_up_seid = op->pfcp_up_seid;
    ogs_cpystrn(job->pfcp_node_addr, op->pfcp_node_addr,
            sizeof(job->pfcp_node_addr));
    job->pfcp_upf_recovery = op->pfcp_upf_recovery;
    job->pfcp_assoc_generation = op->pfcp_assoc_generation;
    job->pfcp_node_id_type = op->pfcp_node_id_type;
    ogs_cpystrn(job->pfcp_node_id_value, op->pfcp_node_id_value,
            sizeof(job->pfcp_node_id_value));
    job->pfcp_cp_node_id_type = op->pfcp_cp_node_id_type;
    ogs_cpystrn(job->pfcp_cp_node_id_value, op->pfcp_cp_node_id_value,
            sizeof(job->pfcp_cp_node_id_value));
    job->pfcp_ul_far_id = op->pfcp_ul_far_id;
    job->pfcp_dl_far_id = op->pfcp_dl_far_id;
    job->pfcp_urr_id = op->urr_id;
    job->pfcp_ur_seqn = op->pfcp_ur_seqn;
    job->pfcp_ur_seqn_valid = op->pfcp_ur_seqn_valid;
    job->timestamp[0] = '\0';
    job->body = body;
    job->recovery = true;

    pthread_mutex_lock(&nchf.lock);
    if (!nchf.head)
        nchf.head = job;
    else
        nchf.tail->next = job;
    nchf.tail = job;
    pthread_cond_signal(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);
    ogs_info("[nchf] recovery dispatch op=%s type=%u seq=%u",
            job->op_id, job->type, job->seq);
    return true;
}

void smf_nchf_mark_pfcp_establishment(smf_sess_t *sess)
{
    smf_journal_op_t op;

    if (!sess || !sess->nchf.pending_op_id[0])
        return;
    if (!smf_charging_journal_get(sess->nchf.pending_op_id, &op))
        return;
    if (op.pfcp_establishment_dispatched)
        return;
    op.pfcp_establishment_dispatched = true;
    op.updated_at = (uint64_t)time(NULL);
    (void)smf_charging_journal_append(&op);
}

void smf_nchf_detached_cleanup(const char *op_id)
{
    smf_journal_op_t op;

    if (!op_id || !nchf.running)
        return;
    if (!smf_charging_journal_get(op_id, &op))
        return;
    if (op.op_type == SMF_JOP_RELEASE) {
        if (op.release_handoff_version == SMF_RELEASE_HANDOFF_VERSION) {
            if (op.state == SMF_JOP_STATE_HANDOFF_PENDING) {
                ogs_warn("[nchf] detached Release handoff pending "
                         "session=%s op=%s state=%u attempts=%u/%u "
                         "status=%u cause=%s used=%llu",
                        op.charging_session_id, op_id,
                        op.release_handoff_state,
                        op.release_handoff_attempts,
                        op.release_handoff_max_attempts,
                        op.release_handoff_last_status,
                        op.release_handoff_last_cause,
                        (unsigned long long)op.used);
                nchf_handoff_wake();
            } else {
                ogs_warn("[nchf] detached Release handoff final "
                         "session=%s op=%s state=%u handoff=%u "
                         "status=%u cause=%s used=%llu note=%s",
                        op.charging_session_id, op_id, op.state,
                        op.release_handoff_state,
                        op.release_handoff_last_status,
                        op.release_handoff_last_cause,
                        (unsigned long long)op.used, op.outcome_note);
            }
            return;
        }
        if (op.charging_session_id[0]) {
            if (op.state == SMF_JOP_STATE_UNRESOLVED ||
                    ((op.state == SMF_JOP_STATE_TERMINAL_FAILURE ||
                      op.state == SMF_JOP_STATE_OUTCOME_UNKNOWN ||
                      op.state == SMF_JOP_STATE_RECOVERY_REQUIRED) &&
                     (op.used > 0 ||
                      strncmp(op.outcome_note, "release_resource_closed",
                          23) != 0))) {
                const char *note = op.outcome_note[0] ? op.outcome_note :
                    "release_unresolved";
                if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE &&
                        !strncmp(op.outcome_note,
                            "release_resource_closed", 23) &&
                        op.used == 0) {
                    ogs_warn("[nchf] detached Release resource closed zero "
                              "session=%s op=%s",
                            op.charging_session_id, op_id);
                } else {
                    (void)smf_charging_recovery_mark_release_unresolved(
                            NULL, op.charging_session_id, note,
                            op.used, op.ul_octets, op.dl_octets,
                            op.http_status,
                            SMF_JOP_REC_CLASS_MISSING_FINAL_USAGE);
                    ogs_error("[nchf] detached Release outcome unresolved "
                              "session=%s op=%s note=%s",
                            op.charging_session_id, op_id, note);
                }
            } else if (op.state == SMF_JOP_STATE_TERMINAL_FAILURE &&
                    !strncmp(op.outcome_note,
                        "release_resource_closed", 23) &&
                    op.used == 0) {
                ogs_warn("[nchf] detached Release resource closed zero "
                          "session=%s op=%s",
                        op.charging_session_id, op_id);
            }
        }
        return;
    }
    if (!op.charging_session_id[0])
        return;
    pthread_mutex_lock(&nchf.lock);
    nchf_recovery_add(op.charging_session_id);
    pthread_cond_signal(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);
}
