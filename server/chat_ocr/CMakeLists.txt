# Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

add_library(cxxime-chat-context STATIC window.cc capture.cc module.cc worker.cc)
target_include_directories(cxxime-chat-context PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(cxxime-chat-context PUBLIC cxxime-engine cxxime-shared d3d11 dwmapi windowsapp)
target_link_libraries(cxxime-server PRIVATE cxxime-chat-context)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    return()
endif()

if(CXXIME_BUILD_TESTS)
    add_executable(cxxime-chat-tests tests/tests.cc text.cc)
    target_include_directories(cxxime-chat-tests PRIVATE "${CMAKE_SOURCE_DIR}/engine/src")
    target_link_libraries(cxxime-chat-tests PRIVATE cxxime-chat-context nlohmann_json)
    add_test(NAME chat-ocr COMMAND cxxime-chat-tests)
endif()

# The server loads this module by absolute path only after opt-in. Neither the TSF/IMM
# modules nor the server has a startup dependency on OpenVINO or an NPU driver.
set(ov_dir "${CMAKE_SOURCE_DIR}/third_party/openvino")
set(ocr_dir "${CMAKE_SOURCE_DIR}/models/chat-ocr")
if(NOT EXISTS "${ov_dir}/lib/openvino.lib")
    message(STATUS "Building without the optional Intel NPU OCR module (fetch_deps.py --group chat-ocr)")
    return()
endif()

set(ocr_output "${CMAKE_BINARY_DIR}/server")
if(CMAKE_CONFIGURATION_TYPES)
    string(APPEND ocr_output "/$<CONFIG>")
endif()
string(APPEND ocr_output "/chat-ocr")
add_library(cxxime-chat-ocr MODULE npu.cc text.cc)
target_include_directories(cxxime-chat-ocr SYSTEM PRIVATE "${ov_dir}/include")
target_link_libraries(cxxime-chat-ocr PRIVATE "${ov_dir}/lib/openvino.lib")
set_target_properties(cxxime-chat-ocr PROPERTIES
    OUTPUT_NAME "zhiyi-chat-ocr"
    # OpenVINO's C++ ABI, including its allocator and iterator layout, is that of a Release DLL.
    MSVC_RUNTIME_LIBRARY MultiThreadedDLL
    LIBRARY_OUTPUT_DIRECTORY "${ocr_output}"
)
target_compile_definitions(cxxime-chat-ocr PRIVATE _ITERATOR_DEBUG_LEVEL=0)
cxxime_add_version_resource(cxxime-chat-ocr "知意输入法 Intel NPU 聊天识别" "zhiyi-chat-ocr.dll" VFT_DLL)

set(ocr_files "${ocr_dir}/det.onnx" "${ocr_dir}/rec.onnx" "${ocr_dir}/keys.txt")
# OpenVINO discovers both frontends beside the first openvino.dll loaded in the process.
foreach(lib openvino openvino_onnx_frontend openvino_ir_frontend openvino_intel_npu_plugin tbb12)
    list(APPEND ocr_files "${ov_dir}/bin/${lib}.dll")
endforeach()
add_custom_target(cxxime-chat-ocr-files
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ocr_files} "${ocr_output}"
    DEPENDS cxxime-chat-ocr ${ocr_files}
    VERBATIM
)
add_dependencies(cxxime-server cxxime-chat-ocr-files)

# Manual, with the same DLLs and model as the server. CI only runs cxxime-chat-tests.
if(CXXIME_BUILD_TESTS)
    add_executable(cxxime-chat-eval EXCLUDE_FROM_ALL tests/evaluate.cc)
    target_link_libraries(cxxime-chat-eval PRIVATE cxxime-chat-context gdi32)
    set_target_properties(cxxime-chat-eval PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/server")
    add_dependencies(cxxime-chat-eval cxxime-server)
    if(NOT CXXIME_PRODUCTION_BUILD)
        add_executable(cxxime-chat-session EXCLUDE_FROM_ALL tests/session.cc)
        target_link_libraries(cxxime-chat-session PRIVATE cxxime-chat-context cxxime-ipc gdi32)
        set_target_properties(cxxime-chat-session PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/server")
        add_dependencies(cxxime-chat-session cxxime-chat-eval)
    endif()
    if(EXISTS "${CMAKE_SOURCE_DIR}/models/ngram/zh.ngram")
        add_custom_command(TARGET cxxime-chat-eval POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:cxxime-chat-eval>/ngram"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/models/ngram/zh.ngram"
                    "$<TARGET_FILE_DIR:cxxime-chat-eval>/ngram"
            VERBATIM
        )
    endif()
endif()
