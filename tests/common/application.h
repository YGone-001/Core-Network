#if !defined(OGS_TEST_INSIDE) && !defined(OGS_TEST_COMPILATION)
#error "This header cannot be included directly."
#endif

#ifndef TEST_COMMON_APPLICATION_H
#define TEST_COMMON_APPLICATION_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
        const char **commandLine;
        const char *nf_name;
        int index;
        pid_t child;
} thread_data_t;

void test_app_run(int argc, const char *const argv[],
        const char *name, void (*init)(const char * const argv[]));
void test_child_terminate(void);
void test_child_terminate_with_name(char *name, int index);
ogs_thread_t *test_child_create(const char *name, int index, const char *const argv[]);

#ifdef __cplusplus
}
#endif

#endif /* TEST_COMMON_APPLICATION_H */
