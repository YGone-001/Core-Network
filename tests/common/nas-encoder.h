#ifndef TEST_NAS_5GS_ENCODER_H
#define TEST_NAS_5GS_ENCODER_H

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *test_nas_5gmm_encode(ogs_nas_5gs_message_t *message);
ogs_pkbuf_t *test_nas_5gs_plain_encode(ogs_nas_5gs_message_t *message);

ogs_pkbuf_t *test_nas_emm_encode(ogs_nas_eps_message_t *message);
ogs_pkbuf_t *test_nas_eps_plain_encode(ogs_nas_eps_message_t *message);

#ifdef __cplusplus
}
#endif

#endif /* TEST_NAS_5GS_ENCODER_H */

