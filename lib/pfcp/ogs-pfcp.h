#ifndef OGS_PFCP_H
#define OGS_PFCP_H

#include "pfcp/pfcp-config.h"

#include "gtp/ogs-gtp.h"

#define OGS_PFCP_UDP_PORT               8805

#define OGS_MAX_NUM_OF_PDR              16
#define OGS_MAX_NUM_OF_FAR              16
#define OGS_MAX_NUM_OF_URR              16
#define OGS_MAX_NUM_OF_QER              4
#define OGS_MAX_NUM_OF_BAR              1

#define OGS_PFCP_INSIDE

#include "pfcp/message.h"
#include "pfcp/types.h"
#include "pfcp/conv.h"
#include "pfcp/context.h"
#include "pfcp/rule-match.h"
#include "pfcp/build.h"
#include "pfcp/path.h"
#include "pfcp/xact.h"
#include "pfcp/handler.h"
#include "pfcp/util.h"

#ifdef __cplusplus
extern "C" {
#endif

#undef OGS_PFCP_INSIDE

extern int __ogs_pfcp_domain;

#undef OGS_LOG_DOMAIN
#define OGS_LOG_DOMAIN __ogs_pfcp_domain

#ifdef __cplusplus
}
#endif

#endif /* OGS_PFCP_H */
