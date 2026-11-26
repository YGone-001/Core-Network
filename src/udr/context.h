#ifndef UDR_CONTEXT_H
#define UDR_CONTEXT_H

#include "ogs-app.h"
#include "ogs-dbi.h"
#include "ogs-sbi.h"

#include "udr-sm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int __udr_log_domain;

#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __udr_log_domain

typedef struct udr_context_s {
#ifdef ENABLE_LIC
    //lic configure
    const char *lic_service_ip;
    int lic_service_port;
    const char *ne_type;
    const char *auth_plmn;
    int timeout;
#endif
} udr_context_t;

void udr_context_init(void);
void udr_context_final(void);
udr_context_t *udr_self(void);

int udr_context_parse_config(void);

#ifdef __cplusplus
}
#endif

#endif /* UDR_CONTEXT_H */
