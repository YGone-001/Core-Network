#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = udm_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize UDM");
        return rv;
    }
    ogs_info("UDM initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    udm_terminate();
    ogs_info("UDM terminate...done");
}
