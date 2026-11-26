#ifndef SCP_EVENT_H
#define SCP_EVENT_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct scp_sess_s scp_sess_t;
typedef struct ogs_sbi_nf_instance_s ogs_sbi_nf_instance_t;

typedef struct scp_event_s {
    ogs_event_t h;
} scp_event_t;

OGS_STATIC_ASSERT(OGS_EVENT_SIZE >= sizeof(scp_event_t));

scp_event_t *scp_event_new(int id);

const char *scp_event_get_name(scp_event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* SCP_EVENT_H */
