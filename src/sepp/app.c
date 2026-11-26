#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = sepp_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize SEPP");
        return rv;
    }
    ogs_info("SEPP initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    sepp_terminate();
    ogs_info("SEPP terminate...done");
}
