#ifndef SEPP_EVENT_H
#define SEPP_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sepp_node_s sepp_node_t;

typedef struct sepp_event_s {
    ogs_event_t h;
    sepp_node_t *sepp_node;
} sepp_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(sepp_event_t));

sepp_event_t *sepp_event_new(int id);

const char *sepp_event_get_name(sepp_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* SEPP_EVENT_H */
