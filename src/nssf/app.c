#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = nssf_initialize();
    if (rv != OGS_OK) {
        ogs_warn("Failed to initialize NSSF");
        return rv;
    }
    ogs_info("NSSF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    nssf_terminate();
    ogs_info("NSSF terminate...done");
}
