#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = scp_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize SCP");
        return rv;
    }
    ogs_info("SCP initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    scp_terminate();
    ogs_info("SCP terminate...done");
}
