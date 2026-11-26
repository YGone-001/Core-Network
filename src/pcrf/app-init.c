#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = pcrf_initialize();
    if (rv != OGS_OK) {
        ogs_warn("Failed to initialize PCRF");
        return rv;
    }
    ogs_info("PCRF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    pcrf_terminate();
    ogs_info("PCRF terminate...done");
}
