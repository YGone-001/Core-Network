#ifndef TEST_SGSAP_BUILD_H
#define TEST_SGSAP_BUILD_H

#ifdef __cplusplus
extern "C" {
#endif

ogs_pkbuf_t *test_sgsap_location_update_accept(int i);
ogs_pkbuf_t *test_sgsap_location_update_reject(int i);
ogs_pkbuf_t *test_sgsap_imsi_detach_ack(int i);
ogs_pkbuf_t *test_sgsap_paging_request(int i);
ogs_pkbuf_t *test_sgsap_reset_indication(int i);
ogs_pkbuf_t *test_sgsap_release_request(int i);
ogs_pkbuf_t *test_sgsap_downlink_unitdata(int i);
ogs_pkbuf_t *test_sgsap_mm_information_request(int i);

#ifdef __cplusplus
}
#endif

#endif /* TEST_SGSAP_BUILD_H */
