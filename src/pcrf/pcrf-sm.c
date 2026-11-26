#include "pcrf-sm.h"
#include "pcrf-context.h"
#include "pcrf-event.h"

void pcrf_state_initial(ogs_fsm_t *s, pcrf_event_t *e)
{
    pcrf_sm_debug(e);

    ogs_assert(s);
}

void pcrf_state_final(ogs_fsm_t *s, pcrf_event_t *e)
{
    pcrf_sm_debug(e);

    ogs_assert(s);
}

void pcrf_state_operational(ogs_fsm_t *s, pcrf_event_t *e)
{
    pcrf_sm_debug(e);

    ogs_assert(s);

    switch (e->id) {
    case OGS_FSM_ENTRY_SIG:
        break;

    case OGS_FSM_EXIT_SIG:
        break;

    default:
        ogs_error("No handler for event %s", pcrf_event_get_name(e));
        break;
    }
}
