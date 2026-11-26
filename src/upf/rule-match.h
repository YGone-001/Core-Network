#ifndef UPF_RULE_MATCH_H
#define UPF_RULE_MATCH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

upf_sess_t *upf_sess_find_by_ue_ip_address(ogs_pkbuf_t *pkbuf);

#ifdef __cplusplus
}
#endif

#endif /* UPF_RULE_MATCH_H */
