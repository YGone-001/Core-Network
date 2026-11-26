#ifndef SGWU_GTP_PATH_H
#define SGWU_GTP_PATH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

int sgwu_gtp_init(void);
void sgwu_gtp_final(void);

int sgwu_gtp_open(void);
void sgwu_gtp_close(void);

#ifdef __cplusplus
}
#endif

#endif /* SGWU_GTP_PATH_H */
