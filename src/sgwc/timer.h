#ifndef SGWC_TIMER_H
#define SGWC_TIMER_H

#include "ogs-core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    SGWC_TIMER_BASE = 0,

    SGWC_TIMER_PFCP_ASSOCIATION,
    SGWC_TIMER_PFCP_NO_HEARTBEAT,

    MAX_NUM_OF_SGWC_TIMER,

} sgwc_timer_e;

const char *sgwc_timer_get_name(sgwc_timer_e id);

void sgwc_timer_pfcp_association(void *data);
void sgwc_timer_pfcp_no_heartbeat(void *data);

#ifdef __cplusplus
}
#endif

#endif /* SGWC_TIMER_H */
