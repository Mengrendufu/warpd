# warpd - layered SST build
#
#   sm_hsm  ─┐
#   sm_sst  ─┼─→ bsp ──→ warpd (application)
#
# 3rd_party/ is upstream and stays unmodified; the layering lives here.
# Object libraries are used deliberately: the layers reference each other's
# symbols (sm_hsm calls SM_onAssert from bsp, bsp calls SST_Kernel_* from
# sm_sst), which a static-library link line would have to resolve in order.

cmake_minimum_required(VERSION 3.20)
project(warpd C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)   # -std=c11, matching the upstream Makefile

add_compile_options(-Wall -Wextra -Werror)

set(WARPD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# Configuration supplied by this project rather than by the upstream libraries.
#   sst_config.h   required by sst_port.h, so every TU that includes <sst.h>
#   sm_port.h      required by sm_hsm.c
add_library(sst_config INTERFACE)
target_include_directories(sst_config INTERFACE ${WARPD_ROOT}/application)

# ports/sm_port.h is the sm_hsm port for an SST environment: it needs both
# sm_hsm.h and sst_helpers.h, so this interface also exposes the SST headers.
add_library(port_headers INTERFACE)
target_include_directories(port_headers INTERFACE
	${WARPD_ROOT}/ports
	${WARPD_ROOT}/3rd_party/sm_sst/include
)

# --- 3rd_party: upstream, unmodified --------------------------------------

add_library(sm_hsm OBJECT
	${WARPD_ROOT}/3rd_party/sm_hsm/src/sm_hsm.c
)
target_include_directories(sm_hsm PUBLIC
	${WARPD_ROOT}/3rd_party/sm_hsm/include
)
target_link_libraries(sm_hsm PRIVATE port_headers)

add_library(sm_sst OBJECT
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_defer.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_equeue.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_evt.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_evt_attrs.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_kernel.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_mpool.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_pubsub.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_pubsub_attrs.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_task.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_task_attrs.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_time_evt.c
	${WARPD_ROOT}/3rd_party/sm_sst/src/sst_time_evt_attrs.c
	${WARPD_ROOT}/3rd_party/sm_sst/ports/win32/sst_port.c
)
target_include_directories(sm_sst PUBLIC
	${WARPD_ROOT}/3rd_party/sm_sst/include
	${WARPD_ROOT}/3rd_party/sm_sst/ports/win32
)
target_link_libraries(sm_sst PUBLIC sst_config)

# --- bsp ------------------------------------------------------------------

add_library(bsp OBJECT
	${WARPD_ROOT}/bsp/bsp.c
	${WARPD_ROOT}/bsp/bsp_keys_win32.c
	${WARPD_ROOT}/bsp/bsp_keys_pump.c
	${WARPD_ROOT}/bsp/bsp_mouse_win32.c
)
target_include_directories(bsp PUBLIC ${WARPD_ROOT}/bsp)
target_link_libraries(bsp PUBLIC sm_sst sm_hsm port_headers)

# --- application ----------------------------------------------------------

add_executable(warpd
	${WARPD_ROOT}/application/main.c
	${WARPD_ROOT}/application/blinky/blinky.c
	${WARPD_ROOT}/application/control_broker/control_broker.c
	${WARPD_ROOT}/application/control_broker/cb_mouse.c
	${WARPD_ROOT}/application/draw/draw_win32.c
)
target_include_directories(warpd PRIVATE
	${WARPD_ROOT}/application
	${WARPD_ROOT}/application/blinky
	${WARPD_ROOT}/application/control_broker
	${WARPD_ROOT}/application/draw
)
target_link_libraries(warpd PRIVATE sst_config port_headers bsp sm_sst sm_hsm)

# Started from a hotkey, so it must not flash a console window. Windows wants
# WinMain from a GUI binary, but the entry point is main(): keep the console CRT
# startup and only switch the subsystem.
set_target_properties(warpd PROPERTIES WIN32_EXECUTABLE TRUE)
if (MINGW)
	target_link_options(warpd PRIVATE -Wl,-e,mainCRTStartup)
endif ()
target_sources(warpd PRIVATE
	$<TARGET_OBJECTS:sm_hsm>
	$<TARGET_OBJECTS:sm_sst>
	$<TARGET_OBJECTS:bsp>
)
