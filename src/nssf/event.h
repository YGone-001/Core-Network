#ifndef NSSF_EVENT_H
#define NSSF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nssf_ue_s nssf_ue_t;

typedef struct nssf_event_s {
    ogs_event_t h;
} nssf_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(nssf_event_t));

nssf_event_t *nssf_event_new(int id);

const char *nssf_event_get_name(nssf_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* NSSF_EVENT_H */
