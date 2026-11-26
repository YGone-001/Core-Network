#ifndef UDR_EVENT_H
#define UDR_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct udr_event_s {
    ogs_event_t h;
} udr_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(udr_event_t));

udr_event_t *udr_event_new(int id);

const char *udr_event_get_name(udr_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* UDR_EVENT_H */
