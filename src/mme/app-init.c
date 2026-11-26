#include "ogs-sctp.h"
#include "ogs-app.h"

int app_initialize(const char *const argv[])
{
    int rv;

    ogs_sctp_init(ogs_app()->usrsctp.udp_port);
    rv = mme_initialize();
    if (rv != OGS_OK) {
        ogs_error("Failed to initialize MME");
        return rv;
    }
    ogs_info("MME initialize...done");

    return OGS_OK;
}

void app_terminate(void)
{
    mme_terminate();
    ogs_sctp_final();
    ogs_info("MME terminate...done");
}

