#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = pcf_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize PCF");
        return rv;
    }
    ogs_info("PCF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    pcf_terminate();
    ogs_info("PCF terminate...done");
}
