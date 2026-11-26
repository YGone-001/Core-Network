#include "pcrf-event.h"
#include "ogs-app.h"

static OGS_POOL(pool, pcrf_event_t);

void pcrf_event_init(void)
{
    ogs_pool_init(&pool, ogs_app()->pool.event);
}

void pcrf_event_term(void)
{
    ogs_queue_term(ogs_app()->queue);
    ogs_pollset_notify(ogs_app()->pollset);
}

void pcrf_event_final(void)
{
    ogs_pool_final(&pool);
}

pcrf_event_t *pcrf_event_new(pcrf_event_e id)
{
    pcrf_event_t *e = NULL;

    ogs_pool_alloc(&pool, &e);
    ogs_assert(e);
    memset(e, 0, sizeof(*e));

    e->id = id;

    return e;
}

void pcrf_event_free(pcrf_event_t *e)
{
    ogs_assert(e);
    ogs_pool_free(&pool, e);
}

const char *pcrf_event_get_name(pcrf_event_t *e)
{
    if (e == NULL)
        return OGS_FSM_NAME_INIT_SIG;

    switch (e->id) {
    case OGS_FSM_ENTRY_SIG:
        return OGS_FSM_NAME_ENTRY_SIG;
    case OGS_FSM_EXIT_SIG:
        return OGS_FSM_NAME_EXIT_SIG;

    default:
       break;
    }

    return "UNKNOWN_EVENT";
}
