#ifndef HSS_S6A_PATH_H
#define HSS_S6A_PATH_H

#include "hss-context.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HSS Sends Cancel Location Request to MME */
void hss_s6a_send_clr(char *imsi_bcd, char *mme_host, char *mme_realm, 
    uint32_t cancellation_type);

/* HSS Sends Insert Subscriber Data Request to MME */
int hss_s6a_send_idr(char *imsi_bcd, uint32_t idr_flags, uint32_t subdata_mask);

#ifdef __cplusplus
}
#endif

#endif /* HSS_S6A_PATH_H */
