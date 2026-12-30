#pragma once
#include <stddef.h>
typedef int (*settings_read_cb)(void*,void*,size_t);
#define SETTINGS_STATIC_HANDLER_DEFINE(name,key,g,s,c,e) static int (*handler)(const char *,size_t,settings_read_cb,void*)=s
static int settings_save_one(const char *path,const void *data,size_t n);
