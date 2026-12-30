/* SPDX-License-Identifier: MIT */
#pragma once
#include "keyview.h"
#include "../studio/model.h"
#include <string.h>
#include <stdio.h>
/* Live keycaps. Legends describe the primary action, not generated HID events. */
static void kv_usage(char *dst,uint32_t raw) {
    unsigned k=raw&0xffffu,page=raw>>16 & 255u,mods=raw>>24;
    if (page!=7) {
        const char *media=page==12?(k==0x224?"Bk":k==0x223?"Hm":k==0xe9?"V+":k==0xea?"V-":
             k==0xe2?"Mut":k==0xcd?"Ply":k==0xb5?"Nxt":k==0xb6?"Prv":"Med"):"Sys";
        strcpy(dst,media);return;
    }
    char one[2]={0};
    const char *name=NULL;
    if(k>=4 && k<30)one[0]='A'+k-4;
    else if(k>=30 && k<=39)one[0]="1234567890"[k-30];
    else if(k>=89 && k<=98)one[0]="1234567890"[k-89];
    else if(k>=58 && k<=69){snprintf(dst,5,mods==2?"SF%u":"F%u",k-57);return;}
    else if(k>=104 && k<=115){snprintf(dst,5,"F%u",k-91);return;}
    if(mods==2 && k>=30 && k<=39){one[0]="!@#$%^&*()"[k-30];mods=0;}
    switch(k) {
        case 40:case 88:name="Ent";break; case 41:name="Esc";break;
        case 42:name="Bk";break;case 43:name="Tab";break;case 44:name="Sp";break;
        case 45:name=mods==2?"_":"-";break;case 46:name=mods==2?"+":"=";break;
        case 47:name=mods==2?"{":"[";break;case 48:name=mods==2?"}":"]";break;
        case 49:name=mods==2?"|":"\\";break;case 51:name=mods==2?":":";";break;
        case 52:name=mods==2?"\"":"'";break;case 53:name=mods==2?"~":"\x60";break;
        case 54:name=mods==2?"<":",";break;case 55:case 99:name=mods==2?">":".";break;
        case 56:name=mods==2?"?":"/";break;case 57:name="Cap";break;
        case 70:name="Prt";break;case 73:name="Ins";break;case 74:name="Hm";break;
        case 75:name="PU";break;case 76:name="Del";break;case 77:name="End";break;
        case 78:name="PD";break;case 79:name="Rt";break;case 80:name="Lt";break;
        case 81:name="Dn";break;case 82:name="Up";break;case 83:name="Num";break;
        case 84:name="/";break;case 85:name="*";break;case 86:name="-";break;case 87:name="+";break;
        case 224:case 228:name="Ctl";break;case 225:case 229:name="Sft";break;
        case 226:case 230:name="Alt";break;case 227:case 231:name="Gui";break;
        case 103:name="=";break;case 241:name="Bk";break;
    }
    if(!name)name=one[0]?one:"?";
    if(mods && !(mods==2 && k>=45 && k<=56)){
        const char *prefix=mods==1?"C":mods==2?"S":mods==4?"A":mods==8?"G":"+";
        snprintf(dst,5,"%s%.2s",prefix,name);
    }else strcpy(dst,name);
}
static void kv_name(char *dst,const char *name,uint32_t a,uint32_t b) {
    dst[0]=0;
    if(!strcmp(name,"key_press"))kv_usage(dst,a);
    else if(!strcmp(name,"mod_tap") || !strcmp(name,"layer_tap"))kv_usage(dst,b);
    else if(!strcmp(name,"none") || !strcmp(name,"transparent"))return;
    else if(!strcmp(name,"mouse_key_press"))
        strcpy(dst,a==1?"ML":a==2?"MR":a==4?"MM":a==8?"M4":a==16?"M5":"M");
    else if(!strcmp(name,"to_layer") || !strcmp(name,"momentary_layer") || !strcmp(name,"toggle_layer") || !strcmp(name,"sticky_layer")){
        if(a<8)snprintf(dst,5,"L%u",(unsigned)a);
        else strcpy(dst,"?");
    }else if(!strcmp(name,"sticky_key")) kv_usage(dst,a);
    else if(!strcmp(name,"outputs"))strcpy(dst,a==1?"USB":a==2?"BLE":a==0?"Out":"Off");
    else if(!strcmp(name,"bluetooth")) {
        if(a==3)snprintf(dst,5,"B%u",(unsigned)(b%9)+1);
        else strcpy(dst,a==0?"Clr":a==1?"B+":a==2?"B-":a==4?"All":"Dis");
    }else if(!strcmp(name,"KB_ROUTE")) {
        if(a>=10 && a<=14)snprintf(dst,5,"K%u",(unsigned)a-9);
        else strcpy(dst,a==0?"Rx":a==1?"KB":a==30?"R1":a==31?"R2":"?");
    }else if(!strcmp(name,"lism_macro") || !strcmp(name,"lism_tap"))
        snprintf(dst,5,"%c%u",name[5]=='m'?'M':'T',(unsigned)(a%4)+1);
    else strcpy(dst,!strcmp(name,"sysreset")?"Rst":!strcmp(name,"bootload")?"DFU":
        !strcmp(name,"studio_unlock")?"Key":!strcmp(name,"SCREEN_NEXT")?"Pg":"?");
}
static void kv_describe(struct kv_layout *out,const struct lism_model *m,
                        uint32_t rev,uint32_t state,uint8_t base) {
    if(base>=LISM_MODEL_LAYERS)base=0;
    uint32_t bits=(state|(1u<<base)) & ((1u<<LISM_MODEL_LAYERS)-1);
    int top=LISM_MODEL_LAYERS-1;
    while(top>base && !(bits&(1u<<top)))top--;
    out->active_layer=top;
    out->modules=(!!m->modules[0]) | ((!!m->modules[1])<<1);
    /* ASCII labels are guaranteed by the bundled display font. Keep a
     * stable layer number fallback for non-Latin Studio names. */
    unsigned j=0;
    for(;j<6 && m->layers[top][j];j++){
        char c=m->layers[top][j];if(c<32 || c>126){j=0;break;}
        out->title[j]=(c>='a' && c<='z')?c-32:c;
    }
    out->title[j]=0;
    if(!j)snprintf(out->title,sizeof(out->title),"L%u",(unsigned)top);
    out->via=0;
    memset(out->hold,0,sizeof(out->hold));
    for(unsigned p=0;p<KV_BODY;p++){
        out->names[p][0]=0;
        if(top>=2 && top<=4 && top!=base){
            const struct lism_model_binding *b=&m->bindings[base][p];
            if(b->name<m->names_count && b->name<LISM_MODEL_NAMES && b->param1==(uint32_t)top &&
               !strcmp(m->names[b->name],"layer_tap"))out->via|=UINT64_C(1)<<p;
        }
        for(int layer=top;layer>=base;layer--){
            if(!(bits&(1u<<layer)))continue;
            const struct lism_model_binding *b=&m->bindings[layer][p];
            if(b->name>=m->names_count || b->name>=LISM_MODEL_NAMES)break;
            const char *n=m->names[b->name];
            if(!strcmp(n,"transparent"))continue;
            /* Resolve the same binding as the tap, including transparent
             * fallthrough. Map left and right USB HID modifiers identically. */
            if((p>=10 && p<20) || p>=30){
                if(!strcmp(n,"mod_tap") && b->param1>=0x700e0u && b->param1<=0x700e7u)
                    out->hold[p]=1+(b->param1&3u);
                else if(!strcmp(n,"layer_tap") && b->param1<8)
                    out->hold[p]=5u + b->param1;
            }
            kv_name(out->names[p],n,b->param1,b->param2);break;
        }
    }
    out->revision=rev;out->layers=bits;
}
