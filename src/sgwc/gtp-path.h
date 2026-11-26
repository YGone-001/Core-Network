#ifndef SGWC_GTP_PATH_H
#define SGWC_GTP_PATH_H

#include "s11-build.h"

#ifdef __cplusplus
extern "C" {
#endif

int sgwc_gtp_open(void);
void sgwc_gtp_close(void);

int sgwc_gtp_send_create_session_response(
    sgwc_sess_t *sess, ogs_gtp_xact_t *xact);

int sgwc_gtp_send_downlink_data_notification(
    uint8_t cause_value, sgwc_bearer_t *bearer);

#ifdef __cplusplus
}
#endif

#endif /* SGWC_GTP_PATH_H */
