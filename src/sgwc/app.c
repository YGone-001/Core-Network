#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = sgwc_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize SGW-C");
        return rv;
    }
    ogs_info("SGW-C initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    sgwc_terminate();
    ogs_info("SGW-C terminate...done");
}
