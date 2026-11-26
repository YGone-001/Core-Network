#include "test-app.h"
#include "af/init.h"

abts_suite *test_qos_flow(abts_suite *suite);
abts_suite *test_session(abts_suite *suite);
abts_suite *test_simple(abts_suite *suite);
abts_suite *test_af(abts_suite *suite);
abts_suite *test_video(abts_suite *suite);

const struct testlist {
    abts_suite *(*func)(abts_suite *suite);
} alltests[] = {
    {test_qos_flow},
    {test_session},
    {test_simple},
    {test_af},
    {test_video},
    {NULL},
};

static void terminate(void)
{
    ogs_msleep(50);

    af_terminate();

    test_child_terminate();
    app_terminate();

    test_5gc_final();
    ogs_app_terminate();
}

static void initialize(const char *const argv[])
{
    int rv;

    rv = ogs_app_initialize(NULL, NULL, argv);
    ogs_assert(rv == OGS_OK);
    test_5gc_init();

    rv = app_initialize(argv);
    ogs_assert(rv == OGS_OK);

    rv = af_initialize();
    ogs_assert(rv == OGS_OK);
}

int main(int argc, const char *const argv[])
{
    int i;
    abts_suite *suite = NULL;

    atexit(terminate);
    test_app_run(argc, argv, "vonr.yaml", initialize);

    for (i = 0; alltests[i].func; i++)
        suite = alltests[i].func(suite);

    return abts_report(suite);
}
