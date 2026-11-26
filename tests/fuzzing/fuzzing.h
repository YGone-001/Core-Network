#include "ogs-core.h"
#include "core/abts.h"

static int initialized = 0;

void initialize(void) {

    ogs_pkbuf_config_t config;

    ogs_core_initialize();

    ogs_pkbuf_default_init(&config);
    ogs_pkbuf_default_create(&config);

    initialized = 1;
}
