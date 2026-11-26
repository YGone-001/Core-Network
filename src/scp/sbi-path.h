#ifndef SCP_SBI_PATH_H
#define SCP_SBI_PATH_H

#include "context.h"

#ifdef __cplusplus
extern "C" {
#endif

int scp_sbi_open(void);
void scp_sbi_close(void);

#ifdef __cplusplus
}
#endif

#endif /* SCP_SBI_PATH_H */
