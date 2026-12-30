#pragma once
#include <stdatomic.h>
typedef atomic_int atomic_t;
#define atomic_get(x) atomic_load(x)
#define atomic_set(x,v) atomic_store(x,v)
