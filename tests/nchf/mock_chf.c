#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <nghttp2/nghttp2.h>

#define MAX_RULES 64
#define MAX_CONNS 64

struct rule {
    char op[16];
    int status;
    unsigned long long grant;
    int final_unit;
    int delay_ms;
    int mode; /* 0 normal, 1 reject body */
    int drop;
    int unit_rc;
    char ctype[64];
    char body[1024];
};

static struct rule rules[MAX_RULES];
static int nrules = 0;
static int rule_used[MAX_RULES];
static FILE *logfp = NULL;
static long timeout_close_ms = 6000;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct conn;

struct resp {
    struct resp *next;
    struct conn *conn;
    int32_t stream_id;
    long long due;
    int submitted;
    int status;
    int has_body;
    int close_after;
    char ctype[64];
    char locate[160];
    uint8_t *body;
    size_t body_len;
    size_t body_off;
};

struct req {
    struct req *next;
    int32_t stream_id;
    char path[512];
    uint8_t *body;
    size_t body_len;
    size_t body_cap;
};

struct conn {
    int fd;
    nghttp2_session *session;
    struct req *reqs;
    struct resp *resps;
    long long drop_until;
};

static struct conn conns[MAX_CONNS];

static void log_line(const char *fmt, ...)
{
    va_list ap;
    if (!logfp) return;
    va_start(ap, fmt);
    vfprintf(logfp, fmt, ap);
    va_end(ap);
    fprintf(logfp, "\n");
    fflush(logfp);
}

static struct rule *pick_rule(const char *op)
{
    int i;
    for (i = 0; i < nrules; i++) {
        if (rule_used[i])
            continue;
        if (!strcmp(rules[i].op, "any") || !strcmp(rules[i].op, op)) {
            rule_used[i] = 1;
            return &rules[i];
        }
    }
    for (i = 0; i < nrules; i++) {
        if (!strcmp(rules[i].op, "default"))
            return &rules[i];
    }
    return nrules ? &rules[nrules - 1] : NULL;
}

static void load_rules(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[2048];
    if (!f) {
        perror("fopen rules");
        exit(1);
    }
    while (fgets(line, sizeof(line), f)) {
        char *tok, *save = NULL;
        struct rule r;
        if (line[0] == '#' || line[0] == '\n') continue;
        memset(&r, 0, sizeof(r));
        strcpy(r.op, "default");
        r.status = -1;
        r.unit_rc = 2001;
        for (tok = strtok_r(line, " \t\r\n", &save); tok;
             tok = strtok_r(NULL, " \t\r\n", &save)) {
            char *eq = strchr(tok, '=');
            char *k, *v;
            if (!eq) continue;
            *eq = 0;
            k = tok; v = eq + 1;
            if (!strcmp(k, "op")) snprintf(r.op, sizeof(r.op), "%s", v);
            else if (!strcmp(k, "status")) r.status = atoi(v);
            else if (!strcmp(k, "grant")) r.grant = strtoull(v, NULL, 10);
            else if (!strcmp(k, "final_unit")) r.final_unit = atoi(v);
            else if (!strcmp(k, "delay_ms")) r.delay_ms = atoi(v);
            else if (!strcmp(k, "mode")) r.mode = !strcmp(v, "reject") ? 1 : 0;
            else if (!strcmp(k, "drop")) r.drop = atoi(v);
            else if (!strcmp(k, "unit_rc")) r.unit_rc = atoi(v);
            else if (!strcmp(k, "ctype")) snprintf(r.ctype, sizeof(r.ctype), "%s", v);
            else if (!strcmp(k, "body")) snprintf(r.body, sizeof(r.body), "%s", v);
            else if (!strcmp(k, "timeout_close_ms")) timeout_close_ms = atol(v);
        }
        if (r.status < 0 && !r.drop && r.mode == 0) continue;
        if (nrules < MAX_RULES) rules[nrules++] = r;
    }
    fclose(f);
}

static ssize_t send_cb(nghttp2_session *session, const uint8_t *data,
        size_t length, int flags, void *user_data)
{
    struct conn *c = user_data;
    ssize_t rv = send(c->fd, data, length, MSG_NOSIGNAL);
    (void)session; (void)flags;
    if (rv < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return NGHTTP2_ERR_WOULDBLOCK;
        return NGHTTP2_ERR_CALLBACK_FAILURE;
    }
    return rv;
}

static ssize_t body_read_cb(nghttp2_session *session, int32_t stream_id,
        uint8_t *buf, size_t length, uint32_t *data_flags,
        nghttp2_data_source *source, void *user_data)
{
    struct resp *r = source->ptr;
    size_t n = r->body_len - r->body_off;
    (void)session; (void)stream_id; (void)user_data;
    if (n > length) n = length;
    if (n > 0) {
        memcpy(buf, r->body + r->body_off, n);
        r->body_off += n;
    }
    if (r->body_off >= r->body_len)
        *data_flags |= NGHTTP2_DATA_FLAG_EOF;
    return (ssize_t)n;
}

static struct req *find_req(struct conn *c, int32_t sid, int create)
{
    struct req *r;
    for (r = c->reqs; r; r = r->next)
        if (r->stream_id == sid) return r;
    if (!create) return NULL;
    r = calloc(1, sizeof(*r));
    r->stream_id = sid;
    r->next = c->reqs;
    c->reqs = r;
    return r;
}

static void free_req(struct conn *c, struct req *r)
{
    struct req **pp = &c->reqs;
    if (!r) return;
    while (*pp) {
        if (*pp == r) { *pp = r->next; free(r->body); free(r); return; }
        pp = &(*pp)->next;
    }
}

static const char *op_for_path(const char *path)
{
    if (!strncmp(path, "/nchf-convergedcharging/v3/chargingdata", 39)) {
        size_t n = strlen(path);
        if (n == 39)
            return "create";
        if (n > 8 && !strcmp(path + n - 8, "/release"))
            return "release";
        return "update";
    }
    return "update";
}

static void strip_json_value(const char *body, const char *key, char *out, size_t outsz)
{
    const char *p = body ? strstr(body, key) : NULL;
    size_t i = 0;
    out[0] = 0;
    if (!p) return;
    p += strlen(key);
    while (*p == ' ' || *p == ':' || *p == '=') p++;
    while (*p && *p != ',' && *p != '}' && *p != ' ' && i + 1 < outsz)
        out[i++] = *p++;
    out[i] = 0;
}

static int submit_response(struct conn *c, struct resp *resp)
{
    nghttp2_nv nva[8];
    size_t nv = 0;
    char st[16];
    nghttp2_data_provider prd;
    int rv;

    snprintf(st, sizeof(st), "%d", resp->status);
    nva[nv++] = (nghttp2_nv){(uint8_t *)":status", (uint8_t *)st,
        sizeof(":status") - 1, strlen(st), NGHTTP2_NV_FLAG_NONE};
    if (resp->has_body) {
        const char *ctype = resp->ctype[0] ? resp->ctype :
            "application/json";
        nva[nv++] = (nghttp2_nv){(uint8_t *)"content-type",
            (uint8_t *)ctype, sizeof("content-type") - 1,
            strlen(ctype), NGHTTP2_NV_FLAG_NONE};
    }
    nva[nv++] = (nghttp2_nv){(uint8_t *)"3gpp-sbi-producer-id",
        (uint8_t *)"chf-mock-1", sizeof("3gpp-sbi-producer-id") - 1,
        sizeof("chf-mock-1") - 1, NGHTTP2_NV_FLAG_NONE};
    if (resp->locate[0]) {
        nva[nv++] = (nghttp2_nv){(uint8_t *)"location",
            (uint8_t *)resp->locate, sizeof("location") - 1,
            strlen(resp->locate), NGHTTP2_NV_FLAG_NONE};
    }
    if (resp->has_body) {
        prd.source.ptr = resp;
        prd.read_callback = body_read_cb;
        rv = nghttp2_submit_response(c->session, resp->stream_id,
                nva, nv, &prd);
    } else {
        rv = nghttp2_submit_response(c->session, resp->stream_id,
                nva, nv, NULL);
    }
    if (rv != 0) {
        log_line("SUBMIT_ERR stream=%d rv=%d", resp->stream_id, rv);
        return -1;
    }
    resp->submitted = 1;
    return 0;
}

static void schedule_response(struct conn *c, int32_t sid, const char *path,
        const char *body)
{
    const char *op = op_for_path(path);
    struct rule *r = pick_rule(op);
    struct resp *resp;
    char rbody[2048];
    char seq[64];
    int status;
    int has_body;
    char ref[40];

    if (!r) {
        log_line("RESP op=%s no_rule", op);
        return;
    }
    status = r->status;
    log_line("REQ op=%s path=%s body=%s", op, path, body ? body : "");
    if (r->drop) {
        log_line("RESP op=%s drop=1", op);
        if (!c->drop_until)
            c->drop_until = now_ms() + timeout_close_ms;
        free_req(c, find_req(c, sid, 0));
        return;
    }

    strip_json_value(body, "\"invocationSequenceNumber\"", seq, sizeof(seq));
    if (!seq[0]) strcpy(seq, "0");
    snprintf(ref, sizeof(ref), "0123456789abcdef0123456789abcdef");

    has_body = 1;
    if (r->body[0]) {
        snprintf(rbody, sizeof(rbody), "%s", r->body);
    } else if (r->mode == 1) {
        snprintf(rbody, sizeof(rbody),
            "{\"title\":\"Charging Request Refused\",\"status\":%d,"
            "\"detail\":\"mock_rejected\"}", status);
    } else if (status == 204) {
        has_body = 0;
        rbody[0] = 0;
    } else {
        char units[1024];
        size_t off = 0;
        off += snprintf(units + off, sizeof(units) - off,
            "{\"ratingGroup\":1001,\"resultCode\":%d", r->unit_rc);
        if (r->grant > 0)
            off += snprintf(units + off, sizeof(units) - off,
                ",\"grantedUnit\":{\"totalVolume\":%llu}", r->grant);
        if (r->final_unit)
            off += snprintf(units + off, sizeof(units) - off,
                ",\"finalUnitIndication\":{\"finalUnitAction\":\"TERMINATE\"}");
        off += snprintf(units + off, sizeof(units) - off,
            ",\"validityTime\":300}");
        snprintf(rbody, sizeof(rbody),
            "{\"invocationTimeStamp\":\"2026-12-17T00:00:00Z\","
            "\"invocationSequenceNumber\":%s,"
            "\"multipleUnitInformation\":[%s]}",
            seq, units);
    }

    resp = calloc(1, sizeof(*resp));
    resp->conn = c;
    resp->stream_id = sid;
    resp->due = now_ms() + r->delay_ms;
    resp->status = status;
    resp->has_body = has_body;
    if (has_body && r->ctype[0])
        snprintf(resp->ctype, sizeof(resp->ctype), "%s", r->ctype);
    resp->body = has_body ? (uint8_t *)strdup(rbody) : NULL;
    resp->body_len = has_body ? strlen(rbody) : 0;
    resp->close_after = !strcmp(op, "release");
    if (!strcmp(op, "create"))
        snprintf(resp->locate, sizeof(resp->locate),
            "/nchf-convergedcharging/v3/chargingdata/%s", ref);
    resp->next = c->resps;
    c->resps = resp;
    log_line("RESP op=%s status=%d grant=%llu final_unit=%d delay_ms=%d mode=%d body=%s loc=%s",
            op, status, r->grant, r->final_unit, r->delay_ms, r->mode,
            has_body ? rbody : "", resp->locate);
    free_req(c, find_req(c, sid, 0));
    if (r->delay_ms == 0)
        submit_response(c, resp);
}

static int on_header_cb(nghttp2_session *session, const nghttp2_frame *frame,
        const uint8_t *name, size_t namelen, const uint8_t *value,
        size_t valuelen, uint8_t flags, void *user_data)
{
    struct conn *c = user_data;
    struct req *r;
    (void)session; (void)flags;
    if (frame->hd.type != NGHTTP2_HEADERS) return 0;
    r = find_req(c, frame->hd.stream_id, 1);
    if (namelen == 5 && !memcmp(name, ":path", 5)) {
        size_t n = valuelen < sizeof(r->path) - 1 ? valuelen : sizeof(r->path) - 1;
        memcpy(r->path, value, n);
        r->path[n] = 0;
    }
    return 0;
}

static int on_data_chunk_cb(nghttp2_session *session, uint8_t flags,
        int32_t sid, const uint8_t *data, size_t len, void *user_data)
{
    struct conn *c = user_data;
    struct req *r = find_req(c, sid, 1);
    (void)session; (void)flags;
    if (r->body_len + len + 1 > r->body_cap) {
        size_t cap = r->body_cap ? r->body_cap : 512;
        while (cap < r->body_len + len + 1) cap *= 2;
        r->body = realloc(r->body, cap);
        r->body_cap = cap;
    }
    memcpy(r->body + r->body_len, data, len);
    r->body_len += len;
    r->body[r->body_len] = 0;
    return 0;
}

static int on_frame_recv_cb(nghttp2_session *session, const nghttp2_frame *frame,
        void *user_data)
{
    struct conn *c = user_data;
    int32_t sid = frame->hd.stream_id;
    if (sid <= 0) return 0;
    if ((frame->hd.type == NGHTTP2_HEADERS ||
            frame->hd.type == NGHTTP2_DATA) &&
            (frame->hd.flags & NGHTTP2_FLAG_END_STREAM)) {
        struct req *r = find_req(c, sid, 0);
        char path[512] = "";
        char *body = NULL;
        if (r) {
            snprintf(path, sizeof(path), "%s", r->path);
            if (r->body) body = strdup((char *)r->body);
        }
        schedule_response(c, sid, path, body ? body : "");
        free(body);
    }
    return 0;
}

static void conn_remove(struct conn *c)
{
    struct req *r;
    struct resp *p;
    if (c->fd >= 0) close(c->fd);
    if (c->session) nghttp2_session_del(c->session);
    for (r = c->reqs; r;) {
        struct req *n = r->next;
        free(r->body); free(r); r = n;
    }
    for (p = c->resps; p;) {
        struct resp *n = p->next;
        free(p->body); free(p); p = n;
    }
    memset(c, 0, sizeof(*c));
    c->fd = -1;
}

static void conn_flush(struct conn *c)
{
    nghttp2_session_send(c->session);
}

int main(int argc, char **argv)
{
    const char *cfg = argc > 1 ? argv[1] : "/tmp/mock_chf.rules";
    const char *logp = argc > 2 ? argv[2] : "/tmp/mock_chf.log";
    int port = argc > 3 ? atoi(argv[3]) : 7777;
    int lfd, i;
    struct sockaddr_in sin;
    int on = 1;

    signal(SIGPIPE, SIG_IGN);
    load_rules(cfg);
    logfp = fopen(logp, "a");
    if (!logfp) { perror("log"); return 1; }
    for (i = 0; i < MAX_CONNS; i++) conns[i].fd = -1;
    lfd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sin.sin_port = htons(port);
    if (bind(lfd, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
        perror("bind"); return 1;
    }
    listen(lfd, 16);
    fcntl(lfd, F_SETFL, O_NONBLOCK);
    log_line("MOCK_START port=%d rules=%d", port, nrules);

    for (;;) {
        struct pollfd pfds[MAX_CONNS + 1];
        int map[MAX_CONNS + 1];
        int n = 0;
        long long now;
        int timeout = 50;

        pfds[n].fd = lfd; pfds[n].events = POLLIN; map[n] = -1; n++;
        for (i = 0; i < MAX_CONNS; i++) {
            if (conns[i].fd >= 0) {
                pfds[n].fd = conns[i].fd;
                pfds[n].events = POLLIN;
                map[n] = i; n++;
            }
        }
        poll(pfds, n, timeout);
        if (pfds[0].revents & POLLIN) {
            for (;;) {
                int cfd = accept(lfd, NULL, NULL);
                if (cfd < 0) break;
                fcntl(cfd, F_SETFL, O_NONBLOCK);
                for (i = 0; i < MAX_CONNS; i++) {
                    if (conns[i].fd < 0) {
                        nghttp2_session_callbacks *cb;
                        conns[i].fd = cfd;
                        conns[i].drop_until = 0;
                        nghttp2_session_callbacks_new(&cb);
                        nghttp2_session_callbacks_set_send_callback(cb, send_cb);
                        nghttp2_session_callbacks_set_on_header_callback(cb, on_header_cb);
                        nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cb, on_data_chunk_cb);
                        nghttp2_session_callbacks_set_on_frame_recv_callback(cb, on_frame_recv_cb);
                        nghttp2_session_server_new(&conns[i].session, cb, &conns[i]);
                        nghttp2_session_callbacks_del(cb);
                        {
                            nghttp2_settings_entry iv[1] =
                                {{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 64}};
                            nghttp2_submit_settings(conns[i].session,
                                NGHTTP2_FLAG_NONE, iv, 1);
                        }
                        conn_flush(&conns[i]);
                        break;
                    }
                }
                if (i == MAX_CONNS) close(cfd);
            }
        }
        for (int k = 1; k < n; k++) {
            struct conn *c;
            if (!pfds[k].revents) continue;
            if (map[k] < 0) continue;
            c = &conns[map[k]];
            if (c->fd < 0) continue;
            if (pfds[k].revents & (POLLIN | POLLHUP | POLLERR)) {
                uint8_t buf[16384];
                ssize_t rv = recv(c->fd, buf, sizeof(buf), 0);
                if (rv <= 0) {
                    if (rv == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                        conn_remove(c);
                        continue;
                    }
                } else {
                    ssize_t rc = nghttp2_session_mem_recv(c->session, buf, rv);
                    if (rc < 0) {
                        log_line("MEM_RECV_ERR %zd", rc);
                        conn_remove(c);
                        continue;
                    }
                    conn_flush(c);
                }
            }
        }
        now = now_ms();
        for (i = 0; i < MAX_CONNS; i++) {
            struct conn *c = &conns[i];
            struct resp *r, *prev = NULL;
            if (c->fd < 0) continue;
            for (r = c->resps; r; ) {
                struct resp *next = r->next;
                if (!r->submitted && now >= r->due) {
                    if (submit_response(c, r) == 0)
                        conn_flush(c);
                }
                if (r->submitted && r->close_after && now >= r->due + 50) {
                    /* remove resp link from list first */
                    if (prev) prev->next = next; else c->resps = next;
                    free(r->body); free(r);
                    conn_remove(c);
                    break;
                }
                prev = r;
                r = next;
            }
            if (c->fd >= 0 && c->drop_until && now >= c->drop_until) {
                log_line("DROP_CLOSE");
                conn_remove(c);
            }
        }
    }
    return 0;
}