#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    rv = nrf_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize NRF");
        return rv;
    }
    ogs_info("NRF initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    nrf_terminate();
    ogs_info("NRF terminate...done");
}
