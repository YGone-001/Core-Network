#ifndef SGSAP_CONV_H
#define SGSAP_CONV_H

#include "ogs-proto.h"

#ifdef __cplusplus
extern "C" {
#endif

int mme_name_build(char *buf, 
        uint32_t mme_code, uint16_t mme_gid, ogs_plmn_id_t *plmn_id);

#ifdef __cplusplus
}
#endif

#endif /* SGSAP_CONV_H */
