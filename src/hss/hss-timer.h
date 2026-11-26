#ifndef HSS_TIMER_H
#define HSS_TIMER_H

#ifdef __cplusplus
extern "C" {
#endif

/* forward declaration */
typedef enum {
    HSS_TIMER_BASE = 0,

    HSS_TIMER_DBI_POLL_CHANGE_STREAM,

    MAX_NUM_OF_HSS_TIMER,

} hss_timer_e;

const char *hss_timer_get_name(hss_timer_e id);

void hss_timer_dbi_poll_change_stream(void *data);

#ifdef __cplusplus
}
#endif

#endif /* HSS_TIMER_H */
