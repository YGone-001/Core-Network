#include "context.h"

const char *sgwu_timer_get_name(sgwu_timer_e id)
{
    switch (id) {
    case SGWU_TIMER_ASSOCIATION:
        return "SGWU_TIMER_ASSOCIATION";
    case SGWU_TIMER_NO_HEARTBEAT:
        return "SGWU_TIMER_NO_HEARTBEAT";
    default: 
       break;
    }

    return "UNKNOWN_TIMER";
}

static void timer_send_event(int timer_id, void *data)
{
    int rv;
    sgwu_event_t *e = NULL;
    ogs_assert(data);

    e = sgwu_event_new(SGWU_EVT_SXA_TIMER);
    e->timer_id = timer_id;
    e->pfcp_node = data;

    rv = ogs_queue_push(ogs_app()->queue, e);
    if (rv != OGS_OK) {
        ogs_error("ogs_queue_push() failed:%d", (int)rv);
        sgwu_event_free(e);
    }
}

void sgwu_timer_association(void *data)
{
    timer_send_event(SGWU_TIMER_ASSOCIATION, data);
}

void sgwu_timer_no_heartbeat(void *data)
{
    timer_send_event(SGWU_TIMER_NO_HEARTBEAT, data);
}
