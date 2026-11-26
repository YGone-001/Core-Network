#ifndef UDM_EVENT_H
#define UDM_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct udm_ue_s udm_ue_t;
typedef struct udm_sess_s udm_sess_t;

typedef struct udm_event_s {
    ogs_event_t h;

    ogs_pool_id_t udm_ue_id;
    ogs_pool_id_t sess_id;
} udm_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(udm_event_t));

udm_event_t *udm_event_new(int id);

const char *udm_event_get_name(udm_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* UDM_EVENT_H */
