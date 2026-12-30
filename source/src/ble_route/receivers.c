/* SPDX-License-Identifier: MIT */
#include "receivers.h"
#include <string.h>
#include <errno.h>
static bool valid_address(const uint8_t *address) {
    unsigned any=0;
    for(unsigned i=1;i<LISM_RECEIVER_ADDR_LEN;i++)any|=address[i];
    return address[0]<=1 && any;
}
bool lism_receiver_bank_valid(const struct lism_receiver_bank *bank) {
    if(bank->version!=1 || bank->count>LISM_RECEIVER_COUNT ||
       (bank->count?bank->selected>=bank->count:bank->selected!=0))return false;
    for(unsigned i=0;i<bank->count;i++) {
        if(!valid_address(bank->address[i]))return false;
        for(unsigned j=0;j<i;j++)if(!memcmp(bank->address[i],bank->address[j],LISM_RECEIVER_ADDR_LEN))return false;
    }
    return true;
}
int lism_receiver_find(const struct lism_receiver_bank *bank,const void *address) {
    if(!lism_receiver_bank_valid(bank) || !address)return -EINVAL;
    for(unsigned i=0;i<bank->count;i++)
        if(!memcmp(bank->address[i],address,LISM_RECEIVER_ADDR_LEN))return i;
    return -ENOENT;
}
int lism_receiver_add(struct lism_receiver_bank *bank,const void *address) {
    int i=lism_receiver_find(bank,address);
    if(i>=0)return i;
    if(i!=-ENOENT || !valid_address(address))return -EINVAL;
    if(bank->count==LISM_RECEIVER_COUNT)return -ENOSPC;
    i=bank->count++;memcpy(bank->address[i],address,LISM_RECEIVER_ADDR_LEN);return i;
}
int lism_receiver_select(struct lism_receiver_bank *bank,const void *address) {
    int i=lism_receiver_find(bank,address);
    if(i>=0)bank->selected=i;
    return i;
}
