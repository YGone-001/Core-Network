#ifndef PCF_EVENT_H
#define PCF_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pcf_ue_am_s pcf_ue_am_t;
typedef struct pcf_ue_sm_s pcf_ue_sm_t;
typedef struct pcf_sess_s pcf_sess_t;
typedef struct pcf_app_s pcf_app_t;

typedef struct pcf_event_s {
    ogs_event_t h;

    ogs_pool_id_t pcf_ue_am_id;
    ogs_pool_id_t pcf_ue_sm_id;
    ogs_pool_id_t sess_id;
    pcf_app_t *app;
} pcf_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(pcf_event_t));

pcf_event_t *pcf_event_new(int id);

const char *pcf_event_get_name(pcf_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* PCF_EVENT_H */
