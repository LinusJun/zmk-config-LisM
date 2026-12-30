#define LV_COLOR_DEPTH 16
#ifndef LV_MEM_SIZE
/* Host-only TLSF uses 64-bit headers, pointers and draw descriptors.
 * Check the receiver's actual 40,000-byte sys_heap separately in ARM tests. */
#if __SIZEOF_POINTER__ > 4
#define LV_MEM_SIZE 65536U
#else
#define LV_MEM_SIZE 40000U
#endif
#endif
#define LV_USE_OS LV_OS_NONE
#define LV_FONT_MONTSERRAT_10 1
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_USE_ASSERT_MALLOC 1
#define LV_CONF_H
#include <stdlib.h>
#define LV_ASSERT_HANDLER abort();
