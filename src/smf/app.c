#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = smf_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize SMF");
        return rv;
    }
    ogs_info("SMF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    smf_terminate();
    ogs_info("SMF terminate...done");
}
