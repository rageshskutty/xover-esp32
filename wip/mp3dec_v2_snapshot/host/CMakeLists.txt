# host/CMakeLists_snippet.txt - paste into host/CMakeLists.txt
add_library(mp3dec STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/mp3dec/mp3dec.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/mp3dec/mp3dec_tables.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/mp3dec/mp3dec_huff.c
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/mp3dec/mp3dec_requant.c)
target_include_directories(mp3dec PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/mp3dec/include
    ${CMAKE_CURRENT_LIST_DIR}/../firmware/components/mp3dec)
target_compile_features(mp3dec PUBLIC c_std_11)
target_compile_definitions(mp3dec PUBLIC MP3DEC_TESTING)

add_executable(test_mp3dec ${CMAKE_CURRENT_LIST_DIR}/tests/test_mp3dec.c)
target_link_libraries(test_mp3dec PRIVATE mp3dec m)
target_compile_definitions(test_mp3dec PRIVATE
    MP3DEC_TESTING
    MP3DEC_GOLDEN_DIR="${CMAKE_CURRENT_LIST_DIR}/tests/golden")
add_test(NAME test_mp3dec COMMAND test_mp3dec)