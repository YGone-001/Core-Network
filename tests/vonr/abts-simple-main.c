#include <stdlib.h>
#include "test-app.h"
#include "af/init.h"

abts_suite *test_simple(abts_suite *suite);

static void terminate(void)
{
    ogs_msleep(50);
    if (!getenv("NCHF_EXTERNAL_NFS")) {
        test_child_terminate();
        app_terminate();
    }
    test_5gc_final();
    ogs_app_terminate();
}

static void initialize(const char *const argv[])
{
    int rv;

    rv = ogs_app_initialize(NULL, NULL, argv);
    ogs_assert(rv == OGS_OK);
    test_5gc_init();

    if (!getenv("NCHF_EXTERNAL_NFS")) {
        rv = app_initialize(argv);
        ogs_assert(rv == OGS_OK);
    }

    rv = af_initialize();
    ogs_assert(rv == OGS_OK);
}

int main(int argc, const char *const argv[])
{
    abts_suite *suite = NULL;

    atexit(terminate);
    test_app_run(argc, argv, "vonr.yaml", initialize);

    suite = test_simple(suite);

    return abts_report(suite);
}