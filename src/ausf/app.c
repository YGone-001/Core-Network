#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = ausf_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize AUSF");
        return rv;
    }
    ogs_info("AUSF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    ausf_terminate();
    ogs_info("AUSF terminate...done");
}
