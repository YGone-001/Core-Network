#include "ngap-path.h"

void ngap_send_to_n2sm(smf_sess_t *sess,
        ogs_sbi_stream_t *stream, int type, ogs_pkbuf_t *pkbuf)
{
    int rv;
    smf_event_t *e = NULL;

    ogs_assert(sess);
    ogs_assert(pkbuf);

    e = smf_event_new(SMF_EVT_NGAP_MESSAGE);
    ogs_assert(e);
    e->sess_id = sess->id;
    e->pkbuf = pkbuf;
    e->ngap.type = type;

    if (stream) {
        ogs_pool_id_t stream_id = ogs_sbi_id_from_stream(stream);
        ogs_assert(stream_id >= OGS_MIN_POOL_ID &&
                stream_id <= OGS_MAX_POOL_ID);
        e->h.sbi.data = OGS_UINT_TO_POINTER(stream_id);;
    }

    rv = ogs_queue_push(ogs_app()->queue, e);
    if (rv != OGS_OK) {
        ogs_error("ogs_queue_push() failed:%d", (int)rv);
        ogs_pkbuf_free(e->pkbuf);
        ogs_event_free(e);
    }
}
