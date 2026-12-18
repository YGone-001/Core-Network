#include "test-config-private.h"
#include "test-common.h"

static void run(int argc, const char *const argv[],
        const char *name, void (*init)(const char * const argv[]))
{
    int rv;
    bool user_config;

    /* '-f sample-XXXX.conf -e error' is always added */
    const char *argv_out[argc+5], *new_argv[argc+5];
    int argc_out;

    char conf_file[OGS_MAX_FILEPATH_LEN];
    
    user_config = false;
    for (argc_out = 0; argc_out < argc; argc_out++) {
        if (strcmp("-c", argv[argc_out]) == 0) {
            user_config = true; 
        }
        argv_out[argc_out] = argv[argc_out];
    }
    argv_out[argc_out] = NULL;

    if (!user_config) {
        /* buildroot/configs/XXX-conf.yaml */
        ogs_snprintf(conf_file, sizeof conf_file, "%s%s",
            MESON_BUILD_ROOT OGS_DIR_SEPARATOR_S
            "configs" OGS_DIR_SEPARATOR_S, name);
        argv_out[argc_out++] = "-c";
        argv_out[argc_out++] = conf_file;
        argv_out[argc_out] = NULL;
    }

    rv = abts_main(argc_out, argv_out, new_argv);
    ogs_assert(rv == OGS_OK);

    (*init)(new_argv);
}

void test_app_run(int argc, const char *const argv[],
        const char *name, void (*init)(const char * const argv[]))
{
    int rv;

    run(argc, argv, name, init);

    rv = ogs_app_parse_local_conf("test");
    ogs_assert(rv == OGS_OK);

    test_context_init();

    rv = test_context_parse_config();
    ogs_assert(rv == OGS_OK);
}

#define MAX_CHILD_PROCESS               32
#define OGS_ARG_MAX                     256

typedef struct {
    thread_data_t thread_data;
    int slot;
    const char *commandLine[OGS_ARG_MAX];
    char command[OGS_MAX_FILEPATH_LEN];
} child_thread_arg_t;

static ogs_proc_t process[MAX_CHILD_PROCESS];
static int process_num = 0;

static void child_main(void *data)
{
    child_thread_arg_t *arg = data;
    thread_data_t *thread_data = &arg->thread_data;
    ogs_proc_t *current = NULL;
    FILE *out = NULL;
    char buf[OGS_HUGE_LEN];
    char tail[4096];
    char command[OGS_MAX_FILEPATH_LEN];
    size_t tail_len = 0;
    int ret = 0, out_return_code = 0;

    current = &process[arg->slot];
    tail[0] = '\0';
    ogs_cpystrn(command, arg->command, sizeof(command));

    // get name and index of NF into the process.
    current->nf_name = ogs_strdup(thread_data->nf_name);
    current->index = thread_data->index;

    ret = ogs_proc_create(arg->commandLine,
            ogs_proc_option_combined_stdout_stderr|
            ogs_proc_option_inherit_environment,
            current);
    if (ret != 0) {
        ogs_error("[test-child] NF=%s[%d] spawn failed ret=%d command=%s",
                thread_data->nf_name, thread_data->index, ret, command);
    }
    ogs_assert(ret == 0);
    out = ogs_proc_stdout(current);
    ogs_assert(out);

    ogs_free(arg);

    while(fgets(buf, OGS_HUGE_LEN, out)) {
        size_t n = strlen(buf);
        printf("%s", buf);
        fflush(stdout);
        if (n >= sizeof(tail) - 1) {
            memcpy(tail, buf + n - (sizeof(tail) - 1),
                    sizeof(tail) - 1);
            tail_len = sizeof(tail) - 1;
            tail[tail_len] = '\0';
        } else if (n > 0) {
            if (tail_len + n > sizeof(tail) - 1) {
                size_t drop = tail_len + n - (sizeof(tail) - 1);
                memmove(tail, tail + drop, tail_len - drop);
                tail_len -= drop;
            }
            memcpy(tail + tail_len, buf, n);
            tail_len += n;
            tail[tail_len] = '\0';
        }
    }

    ret = ogs_proc_join(current, &out_return_code);
    if (ret != 0 || out_return_code != 0) {
        ogs_error("[test-child] NF=%s[%d] exit=%d join_ret=%d command=%s",
                current->nf_name, current->index, out_return_code, ret,
                command);
        if (tail_len)
            ogs_error("[test-child] NF=%s[%d] output_tail=%s",
                    current->nf_name, current->index, tail);
    }
    ogs_assert(ret == 0);
    ogs_assert(out_return_code == 0);

    ret = ogs_proc_destroy(current);
    ogs_assert(ret == 0);
}

ogs_thread_t *test_child_create(const char *name, int index, const char *const argv[])
{
    ogs_thread_t *child = NULL;
    child_thread_arg_t *arg = NULL;

    int i = 0, slot;

    if (process_num >= MAX_CHILD_PROCESS) {
        ogs_fatal("Process limit reached");
        ogs_assert_if_reached();
    }

    slot = process_num++;
    arg = ogs_calloc(1, sizeof(*arg));
    ogs_assert(arg);

    while(argv[i] && i < 32) {
        arg->commandLine[i] = argv[i];
        i++;
    }
    arg->commandLine[i] = NULL;

    /* buildroot/src/mme/mmed */
    ogs_snprintf(arg->command, sizeof(arg->command), "%s%s%s%sd",
            MESON_BUILD_ROOT OGS_DIR_SEPARATOR_S "src" OGS_DIR_SEPARATOR_S,
            name, OGS_DIR_SEPARATOR_S, name);
    arg->commandLine[0] = arg->command;

    arg->slot = slot;
    arg->thread_data.commandLine = arg->commandLine;
    arg->thread_data.nf_name = name;
    arg->thread_data.index = index;

    child = ogs_thread_create(child_main, arg);

    ogs_msleep(50);

    return child;
}

void test_child_terminate(void)
{
    int i;
    ogs_proc_t *current = NULL;

    for (i = 0; i < process_num; i++) {
        current = &process[i];

        if (current->stdin_file != 0 &&  current->child != 0) {
            ogs_proc_terminate(current);
        }
    }

    /*
     * Give the child NFs a bounded grace period to exit, then make sure no
     * test process can outlive teardown.  A stuck/blocked NF used to keep the
     * child_main thread alive past ogs_thread_destroy()'s deadline and leak
     * an orphan process.
     */
    ogs_msleep(300);
    for (i = 0; i < process_num; i++) {
        current = &process[i];

        if (current->stdin_file != 0 && current->child != 0) {
            ogs_proc_kill(current);
        }
    }
}

void test_child_terminate_with_name(char *name, int index)
{
    int i;
    ogs_proc_t *current = NULL;
    for (i = 0; i < process_num; i++) {
        current = &process[i];

        if (!strcmp(current->nf_name, name) &&
                current->index == index &&
                current->stdin_file != 0 &&
                current->child != 0) {
                ogs_proc_terminate(current);
                break;
            }
    }
}
