#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = upf_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize UPF");
        return rv;
    }
    ogs_info("UPF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    upf_terminate();
    ogs_info("UPF terminate...done");
}
