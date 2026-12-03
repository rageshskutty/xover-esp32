cmake_minimum_required(VERSION 3.16)

set(FW_COMPONENTS "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components")
set(EXTRA_COMPONENT_DIRS
    "${FW_COMPONENTS}/cjson"
    "${FW_COMPONENTS}/dspblocks"
    "${FW_COMPONENTS}/dspchain"
    "${FW_COMPONENTS}/dspprot"
    "${FW_COMPONENTS}/dspfeed"
    "${FW_COMPONENTS}/tdmout"
    "${FW_COMPONENTS}/audiosrc")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(chain_bench)
