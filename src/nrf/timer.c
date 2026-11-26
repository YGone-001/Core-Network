#include "context.h"

const char *nrf_timer_get_name(int timer_id)
{
    switch (timer_id) {
    case OGS_TIMER_NF_INSTANCE_REGISTRATION_INTERVAL:
        return OGS_TIMER_NAME_NF_INSTANCE_REGISTRATION_INTERVAL;
    case OGS_TIMER_NF_INSTANCE_HEARTBEAT_INTERVAL:
        return OGS_TIMER_NAME_NF_INSTANCE_HEARTBEAT_INTERVAL;
    case OGS_TIMER_NF_INSTANCE_NO_HEARTBEAT:
        return OGS_TIMER_NAME_NF_INSTANCE_NO_HEARTBEAT;
    case OGS_TIMER_NF_INSTANCE_VALIDITY:
        return OGS_TIMER_NAME_NF_INSTANCE_VALIDITY;
    case OGS_TIMER_SUBSCRIPTION_VALIDITY:
        return OGS_TIMER_NAME_SUBSCRIPTION_VALIDITY;
    case OGS_TIMER_SBI_CLIENT_WAIT:
        return OGS_TIMER_NAME_SBI_CLIENT_WAIT;
    case NRF_TIMER_NF_INSTANCE_NO_HEARTBEAT:
        return "NRF_TIMER_NF_INSTANCE_NO_HEARTBEAT";
    case NRF_TIMER_SUBSCRIPTION_VALIDITY:
        return "NRF_TIMER_SUBSCRIPTION_VALIDITY";
    default: 
       break;
    }

    ogs_error("Unknown Timer[%d]", timer_id);
    return "UNKNOWN_TIMER";
}

static void timer_send_event(int timer_id, void *data)
{
    int rv;
    nrf_event_t *e = NULL;
    ogs_assert(data);

    switch (timer_id) {
    case NRF_TIMER_NF_INSTANCE_NO_HEARTBEAT:
        e = nrf_event_new(OGS_EVENT_SBI_TIMER);
        e->h.timer_id = timer_id;
        e->nf_instance = data;
        break;
    case NRF_TIMER_SUBSCRIPTION_VALIDITY:
        e = nrf_event_new(OGS_EVENT_SBI_TIMER);
        e->h.timer_id = timer_id;
        e->subscription_data = data;
        break;
    default:
        ogs_fatal("Unknown timer id[%d]", timer_id);
        ogs_assert_if_reached();
        break;
    }

    rv = ogs_queue_push(ogs_app()->queue, e);
    if (rv != OGS_OK) {
        ogs_error("ogs_queue_push() failed:%d", (int)rv);
        ogs_event_free(e);
    }
}

void nrf_timer_nf_instance_no_heartbeat(void *data)
{
    timer_send_event(NRF_TIMER_NF_INSTANCE_NO_HEARTBEAT, data);
}

void nrf_timer_subscription_validity(void *data)
{
    timer_send_event(NRF_TIMER_SUBSCRIPTION_VALIDITY, data);
}
