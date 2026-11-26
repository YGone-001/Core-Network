#ifndef TEST_FD_PATH_H
#define TEST_FD_PATH_H

#ifdef __cplusplus
extern "C" {
#endif

#include "ogs-diameter-rx.h"

int test_fd_init(void);
void test_fd_final(void);

int test_rx_init(void);
void test_rx_final(void);

int test_cx_init(void);
void test_cx_final(void);

void test_rx_send_aar_audio(uint8_t **rx_sid,
        test_sess_t *sess, int id_type, int qos_type, int flow_type);
void test_rx_send_aar_video(uint8_t **rx_sid, test_sess_t *sess, int id_type);
void test_rx_send_aar_ctrl(uint8_t **rx_sid, test_sess_t *sess, int id_type);
void test_rx_send_str(uint8_t *rx_sid);

void test_cx_send_uar(test_ue_t *test_ue, int id_type);

#ifdef __cplusplus
}
#endif

#endif /* TEST_FD_PATH_H */

