#ifndef SGWU_TIMER_H
#define SGWU_TIMER_H

#include "ogs-core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    SGWU_TIMER_BASE = 0,

    SGWU_TIMER_ASSOCIATION,
    SGWU_TIMER_NO_HEARTBEAT,

    MAX_NUM_OF_SGWU_TIMER,

} sgwu_timer_e;

const char *sgwu_timer_get_name(sgwu_timer_e id);

void sgwu_timer_association(void *data);
void sgwu_timer_no_heartbeat(void *data);

#ifdef __cplusplus
}
#endif

#endif /* SGWU_TIMER_H */
