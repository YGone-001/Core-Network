#ifndef UPF_TIMER_H
#define UPF_TIMER_H

#include "ogs-core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    UPF_TIMER_BASE = 0,

    UPF_TIMER_ASSOCIATION,
    UPF_TIMER_NO_HEARTBEAT,

    MAX_NUM_OF_UPF_TIMER,

} upf_timer_e;

const char *upf_timer_get_name(upf_timer_e id);

void upf_timer_association(void *data);
void upf_timer_no_heartbeat(void *data);

#ifdef __cplusplus
}
#endif

#endif /* UPF_TIMER_H */
