#ifndef AF_EVENT_H
#define AF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct af_sess_s af_sess_t;

typedef enum {
    AF_EVENT_BASE = OGS_MAX_NUM_OF_PROTO_EVENT,

    AF_EVENT_SBI_LOCAL,

    MAX_NUM_OF_AF_EVENT,

} af_event_e;

typedef struct af_event_s {
    ogs_event_t h;
    int local_id;

    ogs_pkbuf_t *pkbuf;

    struct {
        OpenAPI_service_name_e service_name;
        void *data;
        ogs_sbi_request_t *(*build)(af_sess_t *sess, void *data);
    } local;

    af_sess_t *sess;
} af_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(af_event_t));

af_event_t *af_event_new(int id);

const char *af_event_get_name(af_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* AF_EVENT_H */
