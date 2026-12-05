cmake_minimum_required(VERSION 3.16)
project(xover_host C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /WX)
else()
    add_compile_options(-Wall -Wextra -Wconversion -Werror)
endif()

option(ENABLE_SANITIZERS "Enable Address and Undefined Behavior Sanitizers" OFF)
if(ENABLE_SANITIZERS AND NOT MSVC)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

set(CJSON_DIR ${CMAKE_CURRENT_LIST_DIR}/../firmware/third_party/cjson)
add_library(cjson STATIC ${CJSON_DIR}/cJSON.c)
target_include_directories(cjson SYSTEM PUBLIC ${CJSON_DIR})
if(MSVC)
    target_compile_options(cjson PRIVATE /W3)
else()
    target_compile_options(cjson PRIVATE -w)
endif()

add_library(dspblocks STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/dspblocks.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/dsp_sos_rt.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/blocks_rt.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/dsp_s7_ramp.c
)
target_include_directories(dspblocks PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/include
)
target_include_directories(dspblocks PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/internal
)

add_library(dspblocks_eval SHARED
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/dspblocks.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/dsp_sos_rt.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/blocks_rt.c
)
set_target_properties(dspblocks_eval PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
target_include_directories(dspblocks_eval PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/include
)
if(NOT MSVC)
    target_link_libraries(dspblocks_eval PRIVATE m)
endif()

add_library(dspchain STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/dspchain_build.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/dspchain_design.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/dspchain_rt.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/dspengine_rt.c
)
target_include_directories(dspchain PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/include
)
target_include_directories(dspchain PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/internal
)
target_link_libraries(dspchain PUBLIC dspblocks)

enable_testing()

add_executable(test_sos
    tests/test_sos.c
)
target_link_libraries(test_sos PRIVATE dspblocks)

if(NOT MSVC)
    target_link_libraries(test_sos PRIVATE m)
endif()

add_test(NAME test_sos COMMAND test_sos)

add_executable(test_design
    tests/test_design.c
)
target_include_directories(test_design PRIVATE
    tests
)
target_link_libraries(test_design PRIVATE dspblocks)

if(NOT MSVC)
    target_link_libraries(test_design PRIVATE m)
endif()

add_test(NAME test_design COMMAND test_design)

add_executable(test_eval
    tests/test_eval.c
)
target_include_directories(test_eval PRIVATE
    tests
)
target_link_libraries(test_eval PRIVATE dspblocks)

if(NOT MSVC)
    target_link_libraries(test_eval PRIVATE m)
endif()

add_test(NAME test_eval COMMAND test_eval)

add_executable(test_blocks tests/test_blocks.c)
target_include_directories(test_blocks PRIVATE tests)
target_link_libraries(test_blocks PRIVATE dspblocks)
if(NOT MSVC)
    target_link_libraries(test_blocks PRIVATE m)
endif()
add_test(NAME test_blocks COMMAND test_blocks)
add_executable(test_eval_analytic tests/test_eval_analytic.c)
target_include_directories(test_eval_analytic PRIVATE tests)
target_link_libraries(test_eval_analytic PRIVATE dspblocks)
if(NOT MSVC)
    target_link_libraries(test_eval_analytic PRIVATE m)
endif()
add_test(NAME test_eval_analytic COMMAND test_eval_analytic)

add_executable(test_f32 tests/test_f32.c)
target_link_libraries(test_f32 PRIVATE dspblocks)
if(NOT MSVC)
    target_link_libraries(test_f32 PRIVATE m)
endif()
add_test(NAME test_f32 COMMAND test_f32)

add_library(tdm_pack STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/tdmout/tdm_pack.c
)
target_include_directories(tdm_pack PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/tdmout/include
)
add_executable(test_tdm_pack tests/test_tdm_pack.c)
target_link_libraries(test_tdm_pack PRIVATE tdm_pack)
add_test(NAME test_tdm_pack COMMAND test_tdm_pack)

add_library(loopback_check STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main/loopback_check.c
)
target_include_directories(loopback_check PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
)
add_executable(test_loopback_check tests/test_loopback_check.c)
target_link_libraries(test_loopback_check PRIVATE loopback_check)
add_test(NAME test_loopback_check COMMAND test_loopback_check)
add_library(dspfeed STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspfeed/dspfeed_rt.c
)
target_include_directories(dspfeed PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspfeed/include
)
target_link_libraries(dspfeed PUBLIC dspchain tdm_pack)

add_executable(test_sos_response tests/test_sos_response.c)
target_link_libraries(test_sos_response PRIVATE dspblocks)
if(NOT MSVC)
    target_link_libraries(test_sos_response PRIVATE m)
endif()
add_test(NAME test_sos_response COMMAND test_sos_response)

add_executable(test_s7_ramp tests/test_s7_ramp.c)
target_include_directories(test_s7_ramp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/internal
)
target_link_libraries(test_s7_ramp PRIVATE dspblocks)
if(NOT MSVC)
    target_link_libraries(test_s7_ramp PRIVATE m)
endif()
add_test(NAME test_s7_ramp COMMAND test_s7_ramp)

# pthread.h and C11 atomics are not available with MSVC; the ring test is built on Linux/CI only.
if(NOT MSVC)
    find_package(Threads REQUIRED)
    add_library(audiosrc_ring STATIC
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/audiosrc_ring.c
    )
    target_include_directories(audiosrc_ring PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/internal
    )
    add_executable(test_spsc_ring tests/test_spsc_ring.c)
    target_link_libraries(test_spsc_ring PRIVATE audiosrc_ring Threads::Threads)
    add_test(NAME test_spsc_ring COMMAND test_spsc_ring)
endif()

add_library(pcm5122_regs STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/pcm5122/pcm5122_regs.c
)
target_include_directories(pcm5122_regs PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/pcm5122/internal
)

add_executable(test_pcm5122_regs tests/test_pcm5122_regs.c)
target_include_directories(test_pcm5122_regs PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
)
target_link_libraries(test_pcm5122_regs PRIVATE pcm5122_regs)
add_test(NAME test_pcm5122_regs COMMAND test_pcm5122_regs)

add_executable(test_board_pins tests/test_board_pins.c)
target_include_directories(test_board_pins PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
)
add_test(NAME test_board_pins COMMAND test_board_pins)

add_library(pcm5122_ctl STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/pcm5122/pcm5122_ctl.c
)
target_include_directories(pcm5122_ctl PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/pcm5122/internal
)
target_link_libraries(pcm5122_ctl PUBLIC pcm5122_regs)

add_executable(test_pcm5122_ctl tests/test_pcm5122_ctl.c)
target_include_directories(test_pcm5122_ctl PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
)
target_link_libraries(test_pcm5122_ctl PRIVATE pcm5122_ctl)
add_test(NAME test_pcm5122_ctl COMMAND test_pcm5122_ctl)

add_library(bringup_tone STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main/bringup_tone.c
)
target_include_directories(bringup_tone PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
)
if(NOT MSVC)
    target_link_libraries(bringup_tone PRIVATE m)
endif()

add_executable(test_bringup_tone tests/test_bringup_tone.c)
target_include_directories(test_bringup_tone PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
)
target_link_libraries(test_bringup_tone PRIVATE bringup_tone)
if(NOT MSVC)
    target_link_libraries(test_bringup_tone PRIVATE m)
endif()
add_test(NAME test_bringup_tone COMMAND test_bringup_tone)

add_library(bringup_tone2 STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main/bringup_tone2.c
)
target_include_directories(bringup_tone2 PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/tdmout/include
)
target_link_libraries(bringup_tone2 PUBLIC bringup_tone tdm_pack)
if(NOT MSVC)
    target_link_libraries(bringup_tone2 PRIVATE m)
endif()

add_executable(test_bringup_tone2 tests/test_bringup_tone2.c)
target_link_libraries(test_bringup_tone2 PRIVATE bringup_tone2)
if(NOT MSVC)
    target_link_libraries(test_bringup_tone2 PRIVATE m)
endif()
add_test(NAME test_bringup_tone2 COMMAND test_bringup_tone2)

add_library(bringup_passthru STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main/bringup_passthru.c
)
target_include_directories(bringup_passthru PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/main
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/tdmout/include
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/internal
)
target_link_libraries(bringup_passthru PUBLIC tdm_pack)
if(NOT MSVC)
    target_link_libraries(bringup_passthru PRIVATE m)
endif()

add_executable(test_bringup_passthru tests/test_bringup_passthru.c)
target_link_libraries(test_bringup_passthru PRIVATE bringup_passthru)
if(NOT MSVC)
    target_link_libraries(test_bringup_passthru PRIVATE m)
endif()
add_test(NAME test_bringup_passthru COMMAND test_bringup_passthru)


add_library(wavdec STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/wavdec/wavdec.c
)
target_include_directories(wavdec PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/wavdec/include
)

add_executable(test_wavdec tests/test_wavdec.c)
target_link_libraries(test_wavdec PRIVATE wavdec)
add_test(NAME test_wavdec COMMAND test_wavdec)

# T42: pure header-only converter, no ESP-IDF headers.
add_executable(test_pcm1808_convert tests/test_pcm1808_convert.c)
target_include_directories(test_pcm1808_convert PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/internal
)
add_test(NAME test_pcm1808_convert COMMAND test_pcm1808_convert)

add_executable(test_dspchain_build tests/test_dspchain_build.c)
target_link_libraries(test_dspchain_build PRIVATE dspchain)
if(NOT MSVC)
    target_link_libraries(test_dspchain_build PRIVATE m)
endif()
add_test(NAME test_dspchain_build COMMAND test_dspchain_build)

add_executable(test_dspchain_design tests/test_dspchain_design.c)
target_link_libraries(test_dspchain_design PRIVATE dspchain)
if(NOT MSVC)
    target_link_libraries(test_dspchain_design PRIVATE m)
endif()
add_test(NAME test_dspchain_design COMMAND test_dspchain_design)


add_executable(test_dspchain_proc tests/test_dspchain_proc.c)
target_link_libraries(test_dspchain_proc PRIVATE dspchain)
if(NOT MSVC)
    target_link_libraries(test_dspchain_proc PRIVATE m)
endif()
add_test(NAME test_dspchain_proc COMMAND test_dspchain_proc)

add_executable(test_dspengine tests/test_dspengine.c)
target_include_directories(test_dspengine PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspblocks/internal
)
target_link_libraries(test_dspengine PRIVATE dspchain)
if(NOT MSVC)
    target_link_libraries(test_dspengine PRIVATE m)
endif()
add_test(NAME test_dspengine COMMAND test_dspengine)

# V2-10a USB speaker sample helpers (pure C, ADR 0031).
add_library(xousb_pure STATIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xousb/usbpcm.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xousb/cfgdisk.c)
target_include_directories(xousb_pure PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xousb/include)
if(NOT MSVC)
    target_link_libraries(xousb_pure PUBLIC m)
endif()
add_executable(test_usbpcm tests/test_usbpcm.c)
target_link_libraries(test_usbpcm PRIVATE xousb_pure)
add_test(NAME test_usbpcm COMMAND test_usbpcm)
# V2-10b USB config drive: the FAT12 volume (ADR 0039).
add_executable(test_cfgdisk tests/test_cfgdisk.c)
target_link_libraries(test_cfgdisk PRIVATE xousb_pure)
add_test(NAME test_cfgdisk COMMAND test_cfgdisk)

add_executable(test_dspengine_volume tests/test_dspengine_volume.c)
target_link_libraries(test_dspengine_volume PRIVATE dspchain)
if(NOT MSVC)
    target_link_libraries(test_dspengine_volume PRIVATE m)
endif()
add_test(NAME test_dspengine_volume COMMAND test_dspengine_volume)

if(NOT MSVC)
    add_executable(test_dspfeed tests/test_dspfeed.c)
    target_link_libraries(test_dspfeed PRIVATE dspfeed dspchain dspblocks m)
    add_test(NAME test_dspfeed COMMAND test_dspfeed)
endif()

# CFG-PARSE: JSON configuration parser (ADR 0020), fixtures from configs/.
add_library(dspchain_cfg STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/dspchain_cfg.c
)
target_link_libraries(dspchain_cfg PUBLIC dspchain cjson)
if(NOT MSVC)
    target_link_libraries(dspchain_cfg PUBLIC m)
endif()
file(GLOB CFG_VALID_FILES ${CMAKE_CURRENT_LIST_DIR}/../configs/*.json)
list(FILTER CFG_VALID_FILES EXCLUDE REGEX "schema\.json$")
file(GLOB CFG_INVALID_FILES ${CMAKE_CURRENT_LIST_DIR}/../configs/invalid/*.json)
set(CFG_FIXTURES_H "/* generated by host/CMakeLists.txt */\n")
string(APPEND CFG_FIXTURES_H "static const char *const CFG_VALID[] = {\n")
foreach(f ${CFG_VALID_FILES})
    string(APPEND CFG_FIXTURES_H "    \"${f}\",\n")
endforeach()
string(APPEND CFG_FIXTURES_H "};\nstatic const char *const CFG_INVALID[] = {\n")
foreach(f ${CFG_INVALID_FILES})
    string(APPEND CFG_FIXTURES_H "    \"${f}\",\n")
endforeach()
string(APPEND CFG_FIXTURES_H "};\n")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/generated/cfg_fixtures.h "${CFG_FIXTURES_H}")
add_executable(test_dspchain_cfg tests/test_dspchain_cfg.c)
target_include_directories(test_dspchain_cfg PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(test_dspchain_cfg PRIVATE dspchain_cfg)
add_test(NAME test_dspchain_cfg COMMAND test_dspchain_cfg)

# PROT-DSP (ADR 0021): protection detectors, thermal stages, limiter, link-min.
add_library(dspprot STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspprot/dspprot_build.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspprot/dspprot_rt.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspprot/dspprot_static.c
)
target_include_directories(dspprot PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspprot/include
)
target_include_directories(dspprot PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspprot
)
target_link_libraries(dspprot PUBLIC dspchain)
if(NOT MSVC)
    target_link_libraries(dspprot PRIVATE m)
endif()

add_executable(test_dspprot tests/test_dspprot.c)
target_compile_definitions(test_dspprot PRIVATE
    DSPPROT_VECTORS_PATH="${CMAKE_CURRENT_LIST_DIR}/../tools/protection_dsp_vectors.json"
)
target_link_libraries(test_dspprot PRIVATE dspprot cjson)
if(NOT MSVC)
    target_link_libraries(test_dspprot PRIVATE m)
endif()
add_test(NAME test_dspprot COMMAND test_dspprot)

# V1-01 PROT-STATIC: peak-gain cap and static bound (ADR 0017).
add_executable(test_dspprot_static tests/test_dspprot_static.c)
target_compile_definitions(test_dspprot_static PRIVATE
    CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
)
target_include_directories(test_dspprot_static PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(test_dspprot_static PRIVATE dspprot dspchain_cfg)
if(NOT MSVC)
    target_link_libraries(test_dspprot_static PRIVATE m)
endif()
add_test(NAME test_dspprot_static COMMAND test_dspprot_static)

# PROT-DSP: device JSON protection block to dspprot_cfg_t (ADR 0021).
add_library(dspprot_cfg STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspprot/dspprot_cfg.c
)
target_link_libraries(dspprot_cfg PUBLIC dspprot dspchain_cfg cjson)
target_include_directories(dspprot_cfg PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/dspchain/include
)
add_executable(test_dspprot_cfg tests/test_dspprot_cfg.c)
target_compile_definitions(test_dspprot_cfg PRIVATE
    CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
)
target_link_libraries(test_dspprot_cfg PRIVATE dspprot_cfg)
if(NOT MSVC)
    target_link_libraries(test_dspprot_cfg PRIVATE m)
endif()
add_test(NAME test_dspprot_cfg COMMAND test_dspprot_cfg)

# PROT-STORE: admin window state machine, protected-block record and P1 lock (ADR 0022).
add_library(adminwin STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/adminwin/admin_window.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/adminwin/prov_gesture.c
)
target_include_directories(adminwin PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/adminwin/include
)
add_executable(test_admin_window tests/test_admin_window.c)
target_link_libraries(test_admin_window PRIVATE adminwin)
add_test(NAME test_admin_window COMMAND test_admin_window)

# V2-01 PROV-GESTURE: provisioning button gesture (ADR 0027).
add_executable(test_prov_gesture tests/test_prov_gesture.c)
target_link_libraries(test_prov_gesture PRIVATE adminwin)
add_test(NAME test_prov_gesture COMMAND test_prov_gesture)

# V1-07 TOKEN: upload token hex format and bearer check (ADR 0023 D9).
add_library(xosec STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xosec/xosec.c
)
target_include_directories(xosec PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xosec/include
)
target_link_libraries(xosec PUBLIC adminwin)
add_executable(test_token_auth tests/test_token_auth.c)
target_link_libraries(test_token_auth PRIVATE xosec)
add_test(NAME test_token_auth COMMAND test_token_auth)
add_library(xocfg_store STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocfg/cfgstore.c
)
target_include_directories(xocfg_store PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocfg/include
)
add_executable(test_config_slot tests/test_config_slot.c)
target_link_libraries(test_config_slot PRIVATE xocfg_store)
add_test(NAME test_config_slot COMMAND test_config_slot)

add_library(protstore STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/protstore/prot_block.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/protstore/prot_store.c
)
target_include_directories(protstore PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/protstore/include
)
target_link_libraries(protstore PUBLIC dspchain cjson)
if(NOT MSVC)
    target_link_libraries(protstore PUBLIC m)
endif()
add_executable(test_prot_store tests/test_prot_store.c)
target_link_libraries(test_prot_store PRIVATE protstore)
add_test(NAME test_prot_store COMMAND test_prot_store)
add_executable(test_prot_lock tests/test_prot_lock.c)
target_include_directories(test_prot_lock PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(test_prot_lock PRIVATE protstore dspchain_cfg)
add_test(NAME test_prot_lock COMMAND test_prot_lock)

# V1-09 HTTP-REQ: pure route, bounds and error-map helpers of xoweb.
add_library(xoweb_req STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoweb/xoweb_req.c
)
target_include_directories(xoweb_req PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoweb/include
)
add_executable(test_request_bounds tests/test_request_bounds.c)
target_link_libraries(test_request_bounds PRIVATE xoweb_req)
add_test(NAME test_request_bounds COMMAND test_request_bounds)
add_executable(test_admin_gate tests/test_admin_gate.c)
target_link_libraries(test_admin_gate PRIVATE xoweb_req)
add_test(NAME test_admin_gate COMMAND test_admin_gate)
add_executable(test_route_userap tests/test_route_userap.c)
target_link_libraries(test_route_userap PRIVATE xoweb_req xoapp_pure)
add_test(NAME test_route_userap COMMAND test_route_userap)
# V2-12 WIFI-WEB: PUT /api/wifi body check (ADR 0033).
add_library(xoweb_wifi STATIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoweb/xoweb_wifi.c)
target_include_directories(xoweb_wifi PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoweb/include)
target_link_libraries(xoweb_wifi PUBLIC cjson)
add_executable(test_xoweb_wifi tests/test_xoweb_wifi.c)
target_link_libraries(test_xoweb_wifi PRIVATE xoweb_wifi)
add_test(NAME test_xoweb_wifi COMMAND test_xoweb_wifi)

# V1-25 ADMIN-UI: web/admin.html static checks (size, no storage, no external resources).
add_executable(test_admin_html tests/test_admin_html.c)
target_compile_definitions(test_admin_html PRIVATE
    WEB_DIR="${CMAKE_CURRENT_LIST_DIR}/../web"
)
add_test(NAME test_admin_html COMMAND test_admin_html)

# V1-08: USB console line parser (ADR 0023 D10), pure C.
add_library(xocons_parse STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocons/xocons_parse.c
)
target_include_directories(xocons_parse PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocons/include
)
add_executable(test_xocons_parse tests/test_xocons_parse.c)
target_link_libraries(test_xocons_parse PRIVATE xocons_parse)
add_test(NAME test_xocons_parse COMMAND test_xocons_parse)
# V2-02 BLE-PROV: provisioning boot mode logic (ADR 0027), pure C.
add_library(xoprov_logic STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoprov/xoprov_logic.c
)
target_include_directories(xoprov_logic PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoprov/include
)
add_executable(test_xoprov tests/test_xoprov.c)
target_link_libraries(test_xoprov PRIVATE xoprov_logic)
target_compile_definitions(test_xoprov PRIVATE
    XOPROV_IDF_SRC="${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoprov/xoprov_idf.c"
    XOCONS_IDF_SRC="${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocons/xocons_idf.c")
add_test(NAME test_xoprov COMMAND test_xoprov)
# APP-SM (ADR 0023 D6): application state machine and transaction gate.
add_library(xoapp_pure STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoapp/appsm.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoapp/xomute.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoapp/xosrc.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoapp/xouser.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoapp/xoeq.c
)
target_include_directories(xoapp_pure PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoapp/include
)
target_link_libraries(xoapp_pure PUBLIC dspchain cjson usereq)
add_executable(test_xoeq tests/test_xoeq.c)
target_link_libraries(test_xoeq PRIVATE xoapp_pure)
add_test(NAME test_xoeq COMMAND test_xoeq)
add_executable(test_xouser tests/test_xouser.c)
target_link_libraries(test_xouser PRIVATE xoapp_pure)
add_test(NAME test_xouser COMMAND test_xouser)
# V2-07e USER-EQ-PAGE: the EQ page sends only what xoeq_parse accepts (ranges, presets, body size).
add_executable(test_index_eq tests/test_index_eq.c)
target_link_libraries(test_index_eq PRIVATE xoapp_pure)
target_compile_definitions(test_index_eq PRIVATE
    WEB_DIR="${CMAKE_CURRENT_LIST_DIR}/../web"
)
add_test(NAME test_index_eq COMMAND test_index_eq)
# V2-06 USER-AP: hand-over state machine of the single soft-AP, passphrase and SSID rules (pure).
add_library(userap_plan STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xouserap/userap_plan.c
)
target_include_directories(userap_plan PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xouserap/include
)
add_executable(test_userap_plan tests/test_userap_plan.c)
target_include_directories(test_userap_plan PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/adminwin/include
)
target_link_libraries(test_userap_plan PRIVATE userap_plan adminwin)
add_test(NAME test_userap_plan COMMAND test_userap_plan)
# V2-13 setup network (ADR 0034): pure triggers, DNS answer and scan list.
add_library(portal_plan STATIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xouserap/portal_plan.c)
target_include_directories(portal_plan PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xouserap/include)
add_executable(test_portal_plan tests/test_portal_plan.c)
target_link_libraries(test_portal_plan PRIVATE portal_plan)
add_test(NAME test_portal_plan COMMAND test_portal_plan)
add_executable(test_xosrc tests/test_xosrc.c)
target_link_libraries(test_xosrc PRIVATE xoapp_pure)
add_test(NAME test_xosrc COMMAND test_xosrc)
add_executable(test_xomute tests/test_xomute.c)
target_link_libraries(test_xomute PRIVATE xoapp_pure)
add_test(NAME test_xomute COMMAND test_xomute)
add_executable(test_app_state_machine tests/test_app_state_machine.c)
target_link_libraries(test_app_state_machine PRIVATE xoapp_pure)
add_test(NAME test_app_state_machine COMMAND test_app_state_machine)
# AUDIT: bounded 64-entry event log, pure ring logic (ADR 0023 D12).
add_library(xoaudit STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoaudit/xoaudit.c
)
target_include_directories(xoaudit PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xoaudit/include
)
add_executable(test_xoaudit tests/test_xoaudit.c)
target_link_libraries(test_xoaudit PRIVATE xoaudit)
add_test(NAME test_xoaudit COMMAND test_xoaudit)

# V1-12 CFG-VALIDATE: one validation facade (ADR 0023 D5/D6).
add_library(xocfg STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocfg/xocfg_validate.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocfg/xocfg_build.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocfg/xocfg_resp.c
)
target_include_directories(xocfg PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/xocfg/include
)
target_link_libraries(xocfg PUBLIC dspprot_cfg protstore cjson)
if(NOT MSVC)
    target_link_libraries(xocfg PUBLIC m)
endif()
add_executable(test_xocfg_validate tests/test_xocfg_validate.c)
target_compile_definitions(test_xocfg_validate PRIVATE
    CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
)
target_include_directories(test_xocfg_validate PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(test_xocfg_validate PRIVATE xocfg)
add_test(NAME test_xocfg_validate COMMAND test_xocfg_validate)

add_executable(test_xocfg_build tests/test_xocfg_build.c)
target_compile_definitions(test_xocfg_build PRIVATE
    CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
)
target_link_libraries(test_xocfg_build PRIVATE xocfg)
add_test(NAME test_xocfg_build COMMAND test_xocfg_build)

add_executable(test_xocfg_resp tests/test_xocfg_resp.c)
target_compile_definitions(test_xocfg_resp PRIVATE
    CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
)
target_link_libraries(test_xocfg_resp PRIVATE xocfg)
add_test(NAME test_xocfg_resp COMMAND test_xocfg_resp)

# V1-31 LOOPBACK-DSP: tone generator, meter and the host model of the fixture (ADR 0024 amendment).
if(NOT MSVC)
    add_library(audiosrc_tone STATIC
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/audiosrc_tone.c
    )
    target_include_directories(audiosrc_tone PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/include
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/audiosrc/internal
    )
    target_link_libraries(audiosrc_tone PUBLIC m)

    add_library(lbdsp_meter STATIC
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/main/loopback_dsp_meter.c
    )
    target_include_directories(lbdsp_meter PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/main)
    target_link_libraries(lbdsp_meter PUBLIC m)

    add_library(lbusb_meter STATIC
        ${CMAKE_CURRENT_LIST_DIR}/../firmware/main/lbusb_meter.c
    )
    target_include_directories(lbusb_meter PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../firmware/main)

    add_executable(test_lbusb_meter tests/test_lbusb_meter.c)
    target_link_libraries(test_lbusb_meter PRIVATE lbusb_meter)
    add_test(NAME test_lbusb_meter COMMAND test_lbusb_meter)

    add_executable(test_audiosrc_tone tests/test_audiosrc_tone.c)
    target_link_libraries(test_audiosrc_tone PRIVATE audiosrc_tone m)
    add_test(NAME test_audiosrc_tone COMMAND test_audiosrc_tone)

    add_executable(test_loopback_dsp_meter tests/test_loopback_dsp_meter.c)
    target_link_libraries(test_loopback_dsp_meter PRIVATE lbdsp_meter m)
    add_test(NAME test_loopback_dsp_meter COMMAND test_loopback_dsp_meter)

    add_executable(test_loopback_dsp_model tests/test_loopback_dsp_model.c)
    target_compile_definitions(test_loopback_dsp_model PRIVATE
        CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
    )
    target_link_libraries(test_loopback_dsp_model PRIVATE audiosrc_tone lbdsp_meter xocfg dspfeed dspprot dspchain m)
    add_test(NAME test_loopback_dsp_model COMMAND test_loopback_dsp_model)

    # V1-32 ENGINE-PRIME (ADR 0026): S7 ramp with the protection lookahead primed.
    add_executable(test_dspengine_prime tests/test_dspengine_prime.c)
    target_compile_definitions(test_dspengine_prime PRIVATE
        CONFIGS_DIR="${CMAKE_CURRENT_LIST_DIR}/../configs"
    )
    target_link_libraries(test_dspengine_prime PRIVATE audiosrc_tone xocfg dspfeed dspprot dspchain m)
    add_test(NAME test_dspengine_prime COMMAND test_dspengine_prime)
endif()

add_library(usereq STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/usereq/usereq.c
)
target_include_directories(usereq PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/usereq/include
)
target_link_libraries(usereq PUBLIC dspprot dspchain dspblocks)
if(NOT MSVC)
    target_link_libraries(usereq PUBLIC m)
endif()
add_executable(test_usereq tests/test_usereq.c)
target_link_libraries(test_usereq PRIVATE usereq)
add_test(NAME test_usereq COMMAND test_usereq)

add_executable(test_dspengine_eq tests/test_dspengine_eq.c)
target_link_libraries(test_dspengine_eq PRIVATE dspchain)
if(NOT MSVC)
    target_link_libraries(test_dspengine_eq PRIVATE m)
endif()
add_test(NAME test_dspengine_eq COMMAND test_dspengine_eq)
