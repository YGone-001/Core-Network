/*
 * Copyright (C) 2026 by YGone
 *
 * This file is part of Open5GS.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "ocs-context.h"
#include "ocs-fd-path.h"

static struct session_handler *ocs_gy_reg = NULL;
static struct disp_hdl *hdl_gy_fb = NULL;
static struct disp_hdl *hdl_gy_ccr = NULL;

struct sess_state {
    int placeholder;
};

static void ocs_gy_state_cleanup(struct sess_state *sess_data,
        os0_t sid, void *opaque)
{
    /* No per-session state to clean up in Phase 3 stub */
}

static int ocs_gy_fb_cb(struct msg **msg, struct avp *avp,
        struct session *sess, void *opaque, enum disp_action *act)
{
    ogs_warn("Unexpected Gy message received!");
    return ENOTSUP;
}

static int ocs_gy_ccr_cb(struct msg **msg, struct avp *avp,
        struct session *session, void *opaque, enum disp_action *act)
{
    int ret;
    struct msg *ans = NULL;
    struct avp *avp_hdr = NULL;
    union avp_value val;

    ogs_assert(msg);

    ogs_info("[Gy] CCR received (server-side stub)");

    /* Create answer header */
    ret = fd_msg_new_answer_from_req(fd_g_config->cnf_dict, msg, 0);
    ogs_assert(ret == 0);
    ans = *msg;

    /* Set the Auth-Application-Id AVP */
    ret = fd_msg_avp_new(ogs_diam_auth_application_id, 0, &avp_hdr);
    ogs_assert(ret == 0);
    val.i32 = OGS_DIAM_GY_APPLICATION_ID;
    ret = fd_msg_avp_setvalue(avp_hdr, &val);
    ogs_assert(ret == 0);
    ret = fd_msg_avp_add(ans, MSG_BRW_LAST_CHILD, avp_hdr);
    ogs_assert(ret == 0);

    /* Set Result-Code to DIAMETER_UNABLE_TO_COMPLY (stub) */
    ret = fd_msg_rescode_set(ans,
            (char *)"DIAMETER_UNABLE_TO_COMPLY", NULL, NULL, 1);
    ogs_assert(ret == 0);

    /* Send the answer */
    ret = fd_msg_send(msg, NULL, NULL);
    ogs_assert(ret == 0);

    ogs_info("[Gy] CCA sent (stub: DIAMETER_UNABLE_TO_COMPLY)");

    return 0;
}

int ocs_gy_init(void)
{
    int ret;
    struct disp_when data;

    /* Install objects definitions for this application */
    ret = ogs_diam_gy_init();
    ogs_assert(ret == 0);

    /* Create handler for sessions */
    ret = fd_sess_handler_create(&ocs_gy_reg, ocs_gy_state_cleanup, NULL, NULL);
    ogs_assert(ret == 0);

    memset(&data, 0, sizeof(data));
    data.app = ogs_diam_gy_application;

    ret = fd_disp_register(ocs_gy_fb_cb, DISP_HOW_APPID, &data, NULL,
                &hdl_gy_fb);
    ogs_assert(ret == 0);

    data.command = ogs_diam_gy_cmd_ccr;
    ret = fd_disp_register(ocs_gy_ccr_cb, DISP_HOW_CC, &data, NULL,
                &hdl_gy_ccr);
    ogs_assert(ret == 0);

    /* Advertise the support for the application in the peer */
    ret = fd_disp_app_support(ogs_diam_gy_application, ogs_diam_vendor, 1, 0);
    ogs_assert(ret == 0);

    return OGS_OK;
}

void ocs_gy_final(void)
{
    int ret;

    ret = fd_sess_handler_destroy(&ocs_gy_reg, NULL);
    ogs_assert(ret == 0);

    if (hdl_gy_fb)
        (void) fd_disp_unregister(&hdl_gy_fb, NULL);
    if (hdl_gy_ccr)
        (void) fd_disp_unregister(&hdl_gy_ccr, NULL);
}

int ocs_fd_init(void)
{
    int rv;

    rv = ogs_diam_init(FD_MODE_SERVER,
                ocs_self()->diam_conf_path, ocs_self()->diam_config);
    ogs_assert(rv == 0);

    rv = ocs_gy_init();
    ogs_assert(rv == OGS_OK);

    rv = ogs_diam_start();
    ogs_assert(rv == 0);

    return OGS_OK;
}

void ocs_fd_final(void)
{
    ocs_gy_final();

    ogs_diam_final();
}
