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
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "context.h"
#include "event.h"
#include "nchf.h"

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
    uint64_t used;
    uint64_t requested;
} nchf_job_t;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    char location[256];
    char producer_id[64];
} http_buf_t;

static struct {
    bool enabled;
    bool running;
    bool stop;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    nchf_job_t *head;
    nchf_job_t *tail;
    char nf_instance_id[64];
} nchf;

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

static bool json_u64(const cJSON *obj, const char *key, uint64_t *out)
{
    cJSON *item;

    if (!obj || !cJSON_IsObject(obj))
        return false;
    item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item))
        return false;
    if (!(item->valuedouble >= 0) ||
        item->valuedouble > (double)NCHF_MAX_EXACT_INT)
        return false;
    *out = (uint64_t)item->valuedouble;
    return true;
}

static uint32_t parse_grant(const char *json, uint64_t *granted,
        uint32_t *validity, bool *final_unit, uint32_t *unit_rc)
{
    cJSON *root;
    cJSON *units, *unit, *granted_obj, *fui;
    uint32_t rc = 5012;

    *granted = 0;
    *validity = 0;
    *final_unit = false;
    *unit_rc = 5012;

    if (!json || !json[0])
        return rc;

    root = cJSON_Parse(json);
    if (!root)
        return rc;

    units = cJSON_GetObjectItemCaseSensitive(root,
            "multipleUnitInformation");
    unit = cJSON_IsArray(units) ? cJSON_GetArrayItem(units, 0) : NULL;
    if (unit) {
        cJSON *item = cJSON_GetObjectItemCaseSensitive(unit, "resultCode");

        if (cJSON_IsNumber(item))
            *unit_rc = (uint32_t)item->valuedouble;
        else
            *unit_rc = 2001;
        item = cJSON_GetObjectItemCaseSensitive(unit, "validityTime");
        if (cJSON_IsNumber(item) && item->valuedouble > 0)
            *validity = (uint32_t)item->valuedouble;
        granted_obj = cJSON_GetObjectItemCaseSensitive(unit, "grantedUnit");
        if (granted_obj)
            (void)json_u64(granted_obj, "totalVolume", granted);
        fui = cJSON_GetObjectItemCaseSensitive(unit, "finalUnitIndication");
        if (fui && cJSON_IsObject(fui))
            *final_unit = true;
        rc = *unit_rc;
    }
    cJSON_Delete(root);
    return rc;
}

static char *build_body(const nchf_job_t *job)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *units, *unit, *requested, *used, *nf, *pdu_chg, *pdu_info;
    char *json;

    if (!root)
        return NULL;

    cJSON_AddStringToObject(root, "invocationTimeStamp", job->timestamp);
    cJSON_AddNumberToObject(root, "invocationSequenceNumber",
            (double)job->seq);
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
    cJSON_AddNumberToObject(unit, "ratingGroup",
            (double)smf_self()->charging.nchf_rating_group);
    requested = cJSON_CreateObject();
    if (requested) {
        cJSON_AddNumberToObject(requested, "totalVolume",
                (double)job->requested);
        cJSON_AddItemToObject(unit, "requestedUnit", requested);
    }
    if (job->used > 0) {
        used = cJSON_CreateArray();
        if (used) {
            cJSON *container = cJSON_CreateObject();

            if (container) {
                cJSON_AddNumberToObject(container, "totalVolume",
                        (double)job->used);
                cJSON_AddNumberToObject(container, "localSequenceNumber", 1);
                cJSON_AddItemToArray(used, container);
            }
            cJSON_AddItemToObject(unit, "usedUnitContainer", used);
        }
    }
    cJSON_AddItemToArray(units, unit);
    cJSON_AddItemToObject(root, "multipleUnitUsage", units);

    pdu_chg = cJSON_CreateObject();
    cJSON_AddNumberToObject(pdu_chg, "chargingId",
            (double)job->charging_id);
    pdu_info = cJSON_CreateObject();
    if (pdu_info) {
        cJSON_AddNumberToObject(pdu_info, "pduSessionID", (double)job->psi);
        cJSON_AddStringToObject(pdu_info, "dnnId", job->dnn);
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

static void process_job(nchf_job_t *job)
{
    char url[768];
    char *body = NULL;
    http_buf_t resp;
    long status = 0;
    int attempt, retries = smf_self()->charging.nchf_retries;
    bool ok = false, uses_scp = smf_nchf_uses_scp();
    uint64_t granted = 0;
    uint32_t validity = 0, unit_rc = 5012;
    bool final_unit = false;
    char ref[128], producer[64], apiroot[256];
    const char *base = uses_scp ? smf_self()->charging.nchf_scp_uri :
        smf_self()->charging.nchf_uri;
    const char *headers[4];
    int num_headers;
    ogs_diam_gy_message_t *gy;

    if (retries < 0)
        retries = 0;
    ogs_cpystrn(ref, job->ref, sizeof(ref));
    ogs_cpystrn(producer, job->producer_id, sizeof(producer));
    ogs_cpystrn(apiroot, job->target_apiroot, sizeof(apiroot));

    if (!base[0]) {
        gy = make_gy(job->type, 5012, 0, 0, false);
        if (gy) deliver(job, gy, ref, producer, apiroot, job->seq);
        return;
    }

    if (job->type == 1) {
        snprintf(url, sizeof(url), "%s/nchf-convergedcharging/v3/chargingdata",
                base);
        num_headers = 0;
        if (uses_scp) {
            headers[num_headers++] =
                "3gpp-Sbi-Discovery-target-nf-type: CHF";
            headers[num_headers++] =
                "3gpp-Sbi-Discovery-service-names: nchf-convergedcharging";
        }
    } else {
        if (!job->ref[0]) {
            ogs_error("[nchf] %s without ChargingDataRef",
                    job->type == 2 ? "Update" : "Release");
            gy = make_gy(job->type, 5012, 0, 0, false);
            if (gy) deliver(job, gy, NULL, producer, apiroot, job->seq);
            return;
        }
        if (uses_scp && !apiroot[0])
            (void)discover_chf_apiroot(apiroot, sizeof(apiroot));
        if (job->type == 2)
            snprintf(url, sizeof(url),
                    "%s/nchf-convergedcharging/v3/chargingdata/%s",
                    base, job->ref);
        else
            snprintf(url, sizeof(url),
                    "%s/nchf-convergedcharging/v3/chargingdata/%s/release",
                    base, job->ref);
        num_headers = 0;
        if (uses_scp) {
            static char apiroot_hdr[300];
            static char producer_hdr[100];

            if (!apiroot[0]) {
                ogs_error("[nchf] no bound target-apiRoot for %s",
                        job->type == 2 ? "Update" : "Release");
                gy = make_gy(job->type, 5012, 0, 0, false);
                if (gy) deliver(job, gy, ref, producer, apiroot, job->seq);
                return;
            }
            snprintf(apiroot_hdr, sizeof(apiroot_hdr),
                    "3gpp-Sbi-Target-apiRoot: %s", apiroot);
            headers[num_headers++] = apiroot_hdr;
            if (producer[0]) {
                snprintf(producer_hdr, sizeof(producer_hdr),
                        "3gpp-Sbi-Producer-Id: %s", producer);
                headers[num_headers++] = producer_hdr;
            }
        }
    }

    body = build_body(job);
    if (!body) {
        gy = make_gy(job->type, 5012, 0, 0, false);
        if (gy) deliver(job, gy, ref, producer, apiroot, job->seq);
        return;
    }

    for (attempt = 0; attempt <= retries && !ok; attempt++) {
        int rc = http_call("POST", url, body, headers, num_headers,
                smf_self()->charging.nchf_timeout_ms, &status, &resp);
        if (rc != 0) {
            ogs_warn("[nchf] %s attempt %d: transport failure",
                    job->type == 1 ? "Create" :
                    job->type == 2 ? "Update" : "Release", attempt + 1);
            continue;
        }
        if (job->type == 3 && (status == 204 || status == 410)) {
            /* A repeated Release of an already released resource is success. */
            ok = true;
            unit_rc = 2001;
        } else if (job->type == 1 && (status == 201 || status == 403)) {
            if (status == 201 && resp.location[0]) {
                const char *slash = strrchr(resp.location, '/');

                if (slash && slash[1])
                    ogs_cpystrn(ref, slash + 1, sizeof(ref));
            }
            if (resp.producer_id[0])
                ogs_cpystrn(producer, resp.producer_id, sizeof(producer));
            unit_rc = parse_grant(resp.data, &granted, &validity,
                    &final_unit, &unit_rc);
            ok = true;
        } else if (job->type == 2 && status == 200) {
            if (resp.producer_id[0])
                ogs_cpystrn(producer, resp.producer_id, sizeof(producer));
            unit_rc = parse_grant(resp.data, &granted, &validity,
                    &final_unit, &unit_rc);
            ok = true;
        } else if (status == 400 || status == 403 || status == 404 ||
                   status == 410) {
            /* Deterministic refusal: do not retry. */
            parse_grant(resp.data, &granted, &validity, &final_unit,
                    &unit_rc);
            ok = true;
        } else {
            ogs_warn("[nchf] %s HTTP %ld", job->type == 1 ? "Create" :
                    job->type == 2 ? "Update" : "Release", status);
        }
        if (resp.data) {
            free(resp.data);
            resp.data = NULL;
        }
    }

    if (ok && uses_scp && !apiroot[0])
        (void)discover_chf_apiroot(apiroot, sizeof(apiroot));

    if (!ok) {
        ogs_error("[nchf] %s failed after %d attempt(s)",
                job->type == 1 ? "Create" :
                job->type == 2 ? "Update" : "Release", retries + 1);
        unit_rc = 5012;
        granted = 0;
        final_unit = false;
    }

    gy = make_gy(job->type, unit_rc == 2001 ? 2001 : 5012,
            granted, validity, final_unit);
    if (gy)
        deliver(job, gy, job->type == 1 ? ref : job->ref,
                producer, apiroot, job->seq);
    cJSON_free(body);
}

static void *nchf_thread(void *data)
{
    (void)data;

    for (;;) {
        nchf_job_t *job;

        pthread_mutex_lock(&nchf.lock);
        while (!nchf.stop && !nchf.head)
            pthread_cond_wait(&nchf.cond, &nchf.lock);
        if (nchf.stop && !nchf.head) {
            pthread_mutex_unlock(&nchf.lock);
            break;
        }
        job = nchf.head;
        nchf.head = job->next;
        if (!nchf.head)
            nchf.tail = NULL;
        pthread_mutex_unlock(&nchf.lock);

        process_job(job);
        ogs_free(job);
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

    pthread_mutex_init(&nchf.lock, NULL);
    pthread_cond_init(&nchf.cond, NULL);
    if (pthread_create(&nchf.thread, NULL, nchf_thread, NULL) != 0) {
        ogs_error("[nchf] cannot start the charging worker");
        nchf.enabled = false;
        return OGS_ERROR;
    }
    nchf.running = true;
    ogs_info("[nchf] client enabled: uri=%s scp=%s rating_group=%u "
             "initial_grant=%llu timeout=%dms retries=%d",
            smf_self()->charging.nchf_uri,
            smf_self()->charging.nchf_scp_uri,
            smf_self()->charging.nchf_rating_group,
            (unsigned long long)smf_self()->charging.nchf_initial_grant,
            smf_self()->charging.nchf_timeout_ms,
            smf_self()->charging.nchf_retries);
    return 0;
}

void smf_nchf_final(void)
{
    if (!nchf.running)
        return;
    pthread_mutex_lock(&nchf.lock);
    nchf.stop = true;
    pthread_cond_broadcast(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);
    pthread_join(nchf.thread, NULL);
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
            if (!strcmp(smf_self()->charging.nchf_dnn[i],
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

void smf_nchf_send(smf_sess_t *sess, ogs_pool_id_t xact_id,
        uint32_t cc_request_type)
{
    nchf_job_t *job;
    smf_ue_t *smf_ue;
    uint64_t ul, dl, cur, used = 0;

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
    job->sess_id = sess->id;
    job->xact_id = xact_id;
    job->type = cc_request_type;
    job->psi = sess->psi;
    ogs_cpystrn(job->imsi, smf_ue->imsi_bcd, sizeof(job->imsi));
    ogs_cpystrn(job->dnn, sess->session.name, sizeof(job->dnn));
    ogs_cpystrn(job->producer_id, sess->nchf.producer_id,
            sizeof(job->producer_id));
    ogs_cpystrn(job->target_apiroot, sess->nchf.target_apiroot,
            sizeof(job->target_apiroot));

    if (sess->nchf.charging_id == 0)
        sess->nchf.charging_id = (uint32_t)(sess->smf_n4_seid ^
                (sess->smf_n4_seid >> 32));
    if (sess->nchf.charging_id == 0)
        sess->nchf.charging_id = sess->psi + 1;
    job->charging_id = sess->nchf.charging_id;

    {
        time_t now = time(NULL);
        struct tm tm;

        gmtime_r(&now, &tm);
        strftime(job->timestamp, sizeof(job->timestamp),
                "%Y-%m-%dT%H:%M:%SZ", &tm);
    }

    if (cc_request_type == OGS_DIAM_GY_CC_REQUEST_TYPE_INITIAL_REQUEST) {
        if (sess->nchf.create_sent || sess->nchf.created) {
            ogs_warn("[nchf] Create already sent/created psi=%u", sess->psi);
            ogs_free(job);
            return;
        }
        job->seq = 0;
        job->used = 0;
        job->requested = smf_self()->charging.nchf_initial_grant;
        sess->nchf.create_sent = true;
        sess->nchf.create_pending = true;
    } else if (cc_request_type == OGS_DIAM_GY_CC_REQUEST_TYPE_UPDATE_REQUEST) {
        if (!sess->nchf.created || sess->nchf.update_pending ||
                sess->nchf.release_pending || sess->nchf.released) {
            ogs_warn("[nchf] skip Update psi=%u created=%d update_pending=%d "
                     "release_pending=%d released=%d", sess->psi,
                    sess->nchf.created, sess->nchf.update_pending,
                    sess->nchf.release_pending, sess->nchf.released);
            ogs_free(job);
            return;
        }
        sess->nchf.update_pending = true;
        ul = sess->gy.ul_octets;
        dl = sess->gy.dl_octets;
        cur = ul + dl;
        if (cur >= (sess->gy.last_report.ul_octets +
                    sess->gy.last_report.dl_octets))
            used = cur - (sess->gy.last_report.ul_octets +
                          sess->gy.last_report.dl_octets);
        else
            used = 0;
        sess->gy.last_report.ul_octets = ul;
        sess->gy.last_report.dl_octets = dl;
        job->used = used;
        job->seq = ++sess->nchf.seq;
        job->requested = 0;
        ogs_cpystrn(job->ref, sess->nchf.ref, sizeof(job->ref));
    } else {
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
        sess->nchf.release_pending = true;
        ul = sess->gy.ul_octets;
        dl = sess->gy.dl_octets;
        cur = ul + dl;
        if (cur >= (sess->gy.last_report.ul_octets +
                    sess->gy.last_report.dl_octets))
            used = cur - (sess->gy.last_report.ul_octets +
                          sess->gy.last_report.dl_octets);
        else
            used = 0;
        sess->gy.last_report.ul_octets = ul;
        sess->gy.last_report.dl_octets = dl;
        job->used = used;
        job->seq = ++sess->nchf.seq;
        job->requested = 0;
        ogs_cpystrn(job->ref, sess->nchf.ref, sizeof(job->ref));
    }

    pthread_mutex_lock(&nchf.lock);
    if (!nchf.head)
        nchf.head = job;
    else
        nchf.tail->next = job;
    nchf.tail = job;
    pthread_cond_signal(&nchf.cond);
    pthread_mutex_unlock(&nchf.lock);

    ogs_info("[nchf] %s queued: psi=%u seq=%u used=%llu requested=%llu",
            cc_request_type == 1 ? "Create" :
            cc_request_type == 2 ? "Update" : "Release",
            sess->psi, job->seq, (unsigned long long)used,
            (unsigned long long)job->requested);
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
    if (msg->seq > sess->nchf.seq)
        sess->nchf.seq = msg->seq;
}
