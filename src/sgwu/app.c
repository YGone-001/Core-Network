#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = sgwu_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize SGW-U");
        return rv;
    }
    ogs_info("SGW-U initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    sgwu_terminate();
    ogs_info("SGW-U terminate...done");
}
