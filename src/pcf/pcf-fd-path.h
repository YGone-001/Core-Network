#ifndef PCF_FD_PATH_H
#define PCF_FD_PATH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

int pcf_fd_init(void);
void pcf_fd_final(void);

int pcf_rx_init(void);
void pcf_rx_final(void);

int pcf_rx_send_rar(uint8_t *rx_sid);
int pcf_rx_send_asr(uint8_t *rx_sid, uint32_t abort_cause);

#ifdef __cplusplus
}
#endif

#endif /* PCF_FD_PATH_H */
