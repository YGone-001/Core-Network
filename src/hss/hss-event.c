#include "hss-event.h"
#include "ogs-app.h"

static OGS_POOL(pool, hss_event_t);

void hss_event_init(void)
{
    ogs_pool_init(&pool, ogs_app()->pool.event);
}

void hss_event_term(void)
{
    ogs_queue_term(ogs_app()->queue);
    ogs_pollset_notify(ogs_app()->pollset);
}

void hss_event_final(void)
{
    ogs_pool_final(&pool);
}

hss_event_t *hss_event_new(hss_event_e id)
{
    hss_event_t *e = NULL;

    ogs_pool_alloc(&pool, &e);
    ogs_assert(e);
    memset(e, 0, sizeof(*e));

    e->id = id;

    return e;
}

void hss_event_free(hss_event_t *e)
{
    ogs_assert(e);
    ogs_pool_free(&pool, e);
}

const char *hss_event_get_name(hss_event_t *e)
{
    if (e == NULL)
        return OGS_FSM_NAME_INIT_SIG;

    switch (e->id) {
    case OGS_FSM_ENTRY_SIG:
        return OGS_FSM_NAME_ENTRY_SIG;
    case OGS_FSM_EXIT_SIG:
        return OGS_FSM_NAME_EXIT_SIG;

    case HSS_EVENT_DBI_POLL_TIMER:
        return "HSS_EVENT_DBI_POLL_TIMER";
    case HSS_EVENT_DBI_MESSAGE:
        return "HSS_EVENT_DBI_MESSAGE";

    default:
       break;
    }

    return "UNKNOWN_EVENT";
}
