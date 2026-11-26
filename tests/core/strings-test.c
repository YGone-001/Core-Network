#include "ogs-core.h"
#include "core/abts.h"

static void test_slprintf(abts_case *tc, void *data)
{
    char str[8];
    char *last = str + 8;
    char *buffer = str;

    buffer = ogs_slprintf(buffer, last, "1234");
    ABTS_TRUE(tc, strcmp(str, "1234") == 0);
    buffer = ogs_slprintf(buffer, last, "56");
    ABTS_TRUE(tc, strcmp(str, "123456") == 0);
    buffer = ogs_slprintf(buffer, last, "7");
    ABTS_TRUE(tc, strcmp(str, "1234567") == 0);
    buffer = ogs_slprintf(buffer, last, "8");
    ABTS_TRUE(tc, strcmp(str, "1234567") == 0);
    buffer = ogs_slprintf(buffer, last, "9");
    ABTS_TRUE(tc, strcmp(str, "1234567") == 0);
    buffer = ogs_slprintf(buffer, last, "10");
    ABTS_TRUE(tc, strcmp(str, "1234567") == 0);
}

abts_suite *test_strings(abts_suite *suite)
{
    suite = ADD_SUITE(suite)

    abts_run_test(suite, test_slprintf, NULL);

    return suite;
}
