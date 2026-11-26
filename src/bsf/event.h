#ifndef BSF_EVENT_H
#define BSF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bsf_sess_s bsf_sess_t;

typedef struct bsf_event_s {
    ogs_event_t h;
    bsf_sess_t *sess;
} bsf_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(bsf_event_t));

bsf_event_t *bsf_event_new(int id);

const char *bsf_event_get_name(bsf_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* BSF_EVENT_H */
