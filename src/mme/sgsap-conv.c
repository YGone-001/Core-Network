#include "sgsap-types.h"
#include "sgsap-conv.h"

int mme_name_build(char *buf, 
        uint32_t mme_code, uint16_t mme_gid, ogs_plmn_id_t *plmn_id)
{
    int len;
    char temp[SGSAP_IE_MME_NAME_LEN];
    ogs_assert(buf);
    ogs_assert(plmn_id);

    len = ogs_snprintf(temp, SGSAP_IE_MME_NAME_LEN,
        "mmec%02d.mmegi%04d.mme.epc.mnc%03d.mcc%03d.3gppnetwork.org",
        mme_code, mme_gid, ogs_plmn_id_mnc(plmn_id), ogs_plmn_id_mcc(plmn_id));
    if (len < 0) {
        ogs_assert_if_reached();
    }

    return ogs_fqdn_build(buf, temp, len);
}
