#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = hss_initialize();
    if (rv != OGS_OK) {
        ogs_warn("Failed to initialize HSS");
        return rv;
    }
    ogs_info("HSS initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    hss_terminate();
    ogs_info("HSS terminate...done");
}
