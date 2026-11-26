#ifndef PCRF_EVENT_H
#define PCRF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PCRF_EVT_BASE = OGS_MAX_NUM_OF_PROTO_EVENT,

    PCRF_EVT_TOP,
} pcrf_event_e;

typedef struct pcrf_event_s {
    int id;
    int timer_id;

    struct {
        void *document;
    } dbi;
} pcrf_event_t;

void pcrf_event_init(void);
void pcrf_event_term(void);
void pcrf_event_final(void);

pcrf_event_t *pcrf_event_new(pcrf_event_e id);
void pcrf_event_free(pcrf_event_t *e);

const char *pcrf_event_get_name(pcrf_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* PCRF_EVENT_H */
