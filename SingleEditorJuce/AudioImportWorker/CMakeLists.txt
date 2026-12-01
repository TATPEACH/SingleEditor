cmake_minimum_required(VERSION 3.24)
project(SEAudioDecode LANGUAGES C)
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "The distributed vgmstream r2083 FFmpeg runtime requires a Win32 MSVC build.")
endif()
set(SINGLE_EDITOR_VGMSTREAM_SDK "" CACHE PATH "vgmstream r2083 source root with ext_includes and ext_libs")
if(NOT SINGLE_EDITOR_VGMSTREAM_SDK)
    include(FetchContent)
    FetchContent_Declare(vgm_headers
        URL https://codeload.github.com/vgmstream/vgmstream/tar.gz/57df2e179d929532094f4e4dd42ce5395514622b
        URL_HASH SHA256=c0c3477a655ff56f31b44f24a5be1fcc687a8abaf36829a4853c789dc14f8d6e
        SOURCE_SUBDIR _headers_only)
    FetchContent_MakeAvailable(vgm_headers)
    set(SINGLE_EDITOR_VGMSTREAM_SDK "${vgm_headers_SOURCE_DIR}")
endif()
add_executable(SEAudioDecode AudioImport.c)
set_target_properties(SEAudioDecode PROPERTIES C_STANDARD 11 MSVC_RUNTIME_LIBRARY MultiThreaded)
target_include_directories(SEAudioDecode PRIVATE "${SINGLE_EDITOR_VGMSTREAM_SDK}/ext_includes/ffmpeg")
target_compile_definitions(SEAudioDecode PRIVATE _CRT_SECURE_NO_WARNINGS)
foreach(dll avformat-vgmstream-59 avcodec-vgmstream-59 avutil-vgmstream-57 swresample-vgmstream-4)
    set(def "${SINGLE_EDITOR_VGMSTREAM_SDK}/ext_libs/${dll}.def")
    set(lib "${CMAKE_CURRENT_BINARY_DIR}/${dll}.lib")
    add_custom_command(OUTPUT "${lib}" COMMAND "${CMAKE_AR}" /nologo /machine:x86
        "/def:${def}" "/name:${dll}.dll" "/out:${lib}" DEPENDS "${def}" VERBATIM)
    target_sources(SEAudioDecode PRIVATE "${lib}")
    target_link_libraries(SEAudioDecode PRIVATE "${lib}")
    add_custom_command(TARGET SEAudioDecode POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${SINGLE_EDITOR_VGMSTREAM_SDK}/ext_libs/${dll}.dll" "$<TARGET_FILE_DIR:SEAudioDecode>" VERBATIM)
endforeach()
