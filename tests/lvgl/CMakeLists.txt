cmake_minimum_required(VERSION 3.20)
project(keyview C)
set(FW ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(PANEL ${FW}/workspace/display-work/boards/shields/prospector_adapter/src)
set(LV /deps/modules/lib/gui/lvgl)
file(GLOB_RECURSE LV_SOURCES ${LV}/src/*.c)
add_library(lvgl STATIC ${LV_SOURCES})
target_include_directories(lvgl PUBLIC ${LV} ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE LV_MEM_SIZE=40000U)
# main.c is a source fixture for the generator. Compile only the generated
# OPERATOR screen, including its real footer and the active role's defaults.
add_executable(keyview ${FW}/verification/r29.c ${FW}/source/src/studio/model.c
  trace_mem.c ${PANEL}/fonts/FG_Medium_20.c ${PANEL}/fonts/DINish_Medium_24.c)
target_include_directories(keyview PRIVATE ${LV}/src ${FW}/source/src ${FW}/verification/fixtures ${PANEL}/layouts/operator)
target_link_libraries(keyview PRIVATE lvgl m)
target_link_options(keyview PRIVATE -Wl,--wrap=lv_malloc_core,--wrap=lv_realloc_core,--wrap=lv_free_core)
