/* SPDX-License-Identifier: MIT */
#include "config.h"
#include <errno.h>
#include <string.h>
#include <zmk/studio/rpc.h>
#include <zephyr/sys/byteorder.h>

extern bool lism_stream_allowed(void);
extern bool lism_stream_call(const zmk_studio_CustomCall *,zmk_studio_CustomCall *);
static zmk_studio_Response custom_response(const struct zmk_rpc_subsystem *sub,const zmk_studio_Request *req) {
    ARG_UNUSED(sub);
    zmk_studio_Response response=zmk_studio_Response_init_zero;
    response.which_type=zmk_studio_Response_request_response_tag;
    response.type.request_response.which_subsystem=zmk_studio_RequestResponse_custom_tag;
    zmk_studio_CustomResponse *out=&response.type.request_response.subsystem.custom;
    const zmk_studio_CustomRequest *in=&req->subsystem.custom;
    if(in->which_request_type==zmk_studio_CustomRequest_list_custom_subsystems_tag) {
        out->which_response_type=zmk_studio_CustomResponse_list_custom_subsystems_tag;
        out->response_type.list_custom_subsystems.subsystems_count=1;
        zmk_studio_CustomInfo *info=&out->response_type.list_custom_subsystems.subsystems[0];
        info->index=1;strcpy(info->identifier,"linus__lism_v1");
        if(lism_stream_allowed()){
            out->response_type.list_custom_subsystems.subsystems_count=2;
            info=&out->response_type.list_custom_subsystems.subsystems[1];
            info->index=2;strcpy(info->identifier,"zmk__input_stream");
        }
        return response;
    }
    if(in->which_request_type==zmk_studio_CustomRequest_call_tag && in->request_type.call.subsystem_index==2){
        out->which_response_type=zmk_studio_CustomResponse_call_tag;
        if(!lism_stream_call(&in->request_type.call,&out->response_type.call))
            return ZMK_RPC_SIMPLE_ERR(RPC_NOT_FOUND);
        return response;
    }
    if(in->which_request_type!=zmk_studio_CustomRequest_call_tag || in->request_type.call.subsystem_index!=1)
        return ZMK_RPC_SIMPLE_ERR(RPC_NOT_FOUND);
    out->which_response_type=zmk_studio_CustomResponse_call_tag;
    zmk_studio_CustomCall *call=&out->response_type.call;
    call->subsystem_index=1;
    const uint8_t *data=in->request_type.call.payload.bytes;
    size_t length=in->request_type.call.payload.size,extra=0;
    int rc=0;
    if(length<20 || data[1]!=1 || data[2] || data[3])rc=-EINVAL;
    else if(data[0]!=0)rc=lism_studio_command(data[0],sys_get_le32(data+4),sys_get_le32(data+8),sys_get_le32(data+12),
        sys_get_le32(data+16),data+20,length-20,call->payload.bytes+32,&extra);
    struct lism_studio_status state;lism_studio_get_status(&state);
    sys_put_le32((uint32_t)rc,call->payload.bytes);
    const uint32_t values[]={state.boot_id,state.active_revision,state.persisted_revision,state.snapshot_generation,
                             state.flags,state.role,state.model_size};
    for(unsigned i=0;i<ARRAY_SIZE(values);i++)sys_put_le32(values[i],call->payload.bytes+4*(i+1));
    call->payload.size=32+extra;return response;
}
STRUCT_SECTION_ITERABLE(zmk_rpc_subsystem, custom_subsystem)={
    .func=custom_response,.subsystem_choice=zmk_studio_Request_custom_tag,
};
