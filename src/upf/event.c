#include "event.h"
#include "context.h"

#if defined(HAVE_KQUEUE)
/*
 * kqueue does not support TUN/TAP character device
 * So, PGW should use select action in I/O multiplexing
 */
extern const ogs_pollset_actions_t ogs_select_actions;

extern ogs_pollset_actions_t ogs_pollset_actions;
extern bool ogs_pollset_actions_initialized;

static void pollset_action_setup(void)
{
    ogs_pollset_actions = ogs_select_actions;
    ogs_pollset_actions_initialized = true;
}
#endif

static OGS_POOL(pool, upf_event_t);

void upf_event_init(void)
{
    ogs_pool_init(&pool, ogs_app()->pool.event);

#if defined(HAVE_KQUEUE)
    ogs_assert(ogs_app()->pollset);
    ogs_pollset_destroy(ogs_app()->pollset);

    pollset_action_setup();

    ogs_app()->pollset = ogs_pollset_create(ogs_app()->pool.socket);
    ogs_assert(ogs_app()->pollset);
#endif
}

void upf_event_term(void)
{
    ogs_queue_term(ogs_app()->queue);
    ogs_pollset_notify(ogs_app()->pollset);
}

void upf_event_final(void)
{
    ogs_pool_final(&pool);
}

upf_event_t *upf_event_new(upf_event_e id)
{
    upf_event_t *e = NULL;

    ogs_pool_alloc(&pool, &e);
    ogs_assert(e);
    memset(e, 0, sizeof(*e));

    e->id = id;

    return e;
}

void upf_event_free(upf_event_t *e)
{
    ogs_assert(e);
    ogs_pool_free(&pool, e);
}

const char *upf_event_get_name(upf_event_t *e)
{
    if (e == NULL)
        return OGS_FSM_NAME_INIT_SIG;

    switch (e->id) {
    case OGS_FSM_ENTRY_SIG: 
        return OGS_FSM_NAME_ENTRY_SIG;
    case OGS_FSM_EXIT_SIG: 
        return OGS_FSM_NAME_EXIT_SIG;

    case UPF_EVT_N4_MESSAGE:
        return "UPF_EVT_N4_MESSAGE";
    case UPF_EVT_N4_TIMER:
        return "UPF_EVT_N4_TIMER";
    case UPF_EVT_N4_NO_HEARTBEAT:
        return "UPF_EVT_N4_NO_HEARTBEAT";

    default: 
       break;
    }

    return "UNKNOWN_EVENT";
}
