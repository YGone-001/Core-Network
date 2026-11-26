#include "ogs-diameter-s6b.h"

#define CHECK_dict_search( _type, _criteria, _what, _result )    \
    CHECK_FCT(  fd_dict_search( fd_g_config->cnf_dict, (_type), (_criteria), (_what), (_result), ENOENT) );

struct dict_object *ogs_diam_s6b_application = NULL;

struct dict_object *ogs_diam_s6b_mip6_feature_vector = NULL;

int ogs_diam_s6b_init(void)
{
    application_id_t id = OGS_DIAM_S6B_APPLICATION_ID;

    CHECK_dict_search(DICT_APPLICATION, APPLICATION_BY_ID,
            (void *)&id, &ogs_diam_s6b_application);

    CHECK_dict_search(DICT_AVP, AVP_BY_NAME_ALL_VENDORS,
            "MIP6-Feature-Vector", &ogs_diam_s6b_mip6_feature_vector);

    return 0;
}
