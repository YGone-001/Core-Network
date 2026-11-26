#ifndef AUSF_EVENT_H
#define AUSF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ausf_ue_s ausf_ue_t;

typedef struct ausf_event_s {
    ogs_event_t h;

    ogs_pool_id_t ausf_ue_id;
} ausf_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(ausf_event_t));

ausf_event_t *ausf_event_new(int id);

const char *ausf_event_get_name(ausf_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* AUSF_EVENT_H */
