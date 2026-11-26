#if !defined(OGS_DIAMETER_INSIDE) && !defined(OGS_DIAMETER_COMPILATION)
#error "This header cannot be included directly."
#endif

#ifndef OGS_DIAM_S6B_MESSAGE_H
#define OGS_DIAM_S6B_MESSAGE_H

#ifdef __cplusplus
extern "C" {
#endif

#define OGS_DIAM_S6B_APPLICATION_ID 16777272

extern struct dict_object *ogs_diam_s6b_application;

extern struct dict_object *ogs_diam_s6b_mip6_feature_vector;

typedef struct ogs_diam_s6b_message_s {
#define OGS_DIAM_S6B_CMD_AUTHENTICATION_AUTHORIZATION               1
#define OGS_DIAM_S6B_CMD_SESSION_TERMINATION                        2
    uint16_t            cmd_code;
    uint32_t            result_code;
    uint32_t            *err;
    uint32_t            *exp_err;
} ogs_diam_s6b_message_t;

int ogs_diam_s6b_init(void);

#ifdef __cplusplus
}
#endif

#endif /* OGS_DIAM_OGS_DIAM_S6B_MESSAGE_H */
