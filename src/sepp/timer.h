#ifndef SEPP_TIMER_H
#define SEPP_TIMER_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    SEPP_TIMER_BASE = OGS_MAX_NUM_OF_PROTO_TIMER,

    SEPP_TIMER_PEER_ESTABLISH,

    MAX_NUM_OF_SEPP_TIMER,

} sepp_timer_e;

const char *sepp_timer_get_name(int timer_id);

void sepp_timer_peer_establish(void *data);

#ifdef __cplusplus
}
#endif

#endif /* SEPP_TIMER_H */
