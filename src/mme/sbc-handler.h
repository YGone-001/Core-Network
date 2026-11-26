#ifndef SBC_HANDLER_H
#define SBC_HANDLER_H

#include "sbc-message.h"

/* SBc-AP handles */

#ifdef __cplusplus
extern "C" {
#endif

void sbc_handle_write_replace_warning_request(sbc_pws_data_t *sbc_pws);
void sbc_handle_stop_warning_request(sbc_pws_data_t *sbc_pws);

#ifdef __cplusplus
}
#endif

#endif /* SBC_HANDLER_H */
