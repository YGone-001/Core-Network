#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = bsf_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize BSF");
        return rv;
    }
    ogs_info("BSF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    bsf_terminate();
    ogs_info("BSF terminate...done");
}
