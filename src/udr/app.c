#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = udr_initialize();
    if (rv != OGS_OK) {
        ogs_warn("Failed to initialize UDR");
        return rv;
    }
    ogs_info("UDR initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    udr_terminate();
    ogs_info("UDR terminate...done");
}
