#include "nbsf-build.h"

ogs_sbi_request_t *af_nbsf_management_build_discover(
        af_sess_t *sess, void *data)
{
    ogs_sbi_message_t message;
    ogs_sbi_request_t *request = NULL;

    ogs_assert(sess);

    memset(&message, 0, sizeof(message));
    message.h.method = (char *)OGS_SBI_HTTP_METHOD_GET;
    message.h.service.name =
        OpenAPI_service_name_ToString(OpenAPI_service_name_nbsf_management);
    message.h.api.version = (char *)OGS_SBI_API_V1;
    message.h.resource.component[0] =
        (char *)OGS_SBI_RESOURCE_NAME_PCF_BINDINGS;

    message.param.ipv4addr = sess->ipv4addr;
    message.param.ipv6prefix = sess->ipv6prefix;

    request = ogs_sbi_build_request(&message);
    ogs_expect(request);
    
    return request;
}
