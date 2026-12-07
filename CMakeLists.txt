cmake_minimum_required(VERSION 3.28)
project(TARS LANGUAGES C CXX)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(X11 REQUIRED)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF)
set(GGML_NATIVE OFF CACHE BOOL "")
set(LLAMA_BUILD_COMMON ON CACHE BOOL "")
set(LLAMA_BUILD_SERVER ON CACHE BOOL "")
set(LLAMA_BUILD_TOOLS ON CACHE BOOL "")
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "")
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "")
set(LLAMA_BUILD_UI OFF CACHE BOOL "")
set(LLAMA_USE_PREBUILT_UI OFF CACHE BOOL "")
set(LLAMA_CURL OFF CACHE BOOL "")
FetchContent_Declare(llama_cpp
    URL https://codeload.github.com/ggml-org/llama.cpp/tar.gz/fd27b2034905f8dadd8bd6d2cc44595f4929d391
    URL_HASH SHA256=96776d488056fffdb103949dd69150b2f78c939ec632c29f66fa70263cc9da1c
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(llama_cpp)

add_executable(tars src/main.cpp src/interface.cpp src/model.cpp src/shortcut.cpp)
target_compile_features(tars PRIVATE cxx_std_17)
target_compile_options(tars PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tars PRIVATE Qt6::Widgets Qt6::Network X11::X11)
qt_add_resources(tars "visuals"
    PREFIX "/"
    FILES assets/tars-mascot.png
)
qt_add_resources(tars "waiting_audio"
    PREFIX "/"
    FILES assets/waiting-fr.f32le assets/waiting-en.f32le
)
add_dependencies(tars llama-server)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Utilisez un dossier de compilation séparé, par exemple build/.")
endif()
file(MAKE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/models")
file(CREATE_LINK "${CMAKE_CURRENT_SOURCE_DIR}/models" "${CMAKE_CURRENT_BINARY_DIR}/models" SYMBOLIC)

install(TARGETS tars RUNTIME DESTINATION .)
install(PROGRAMS "$<TARGET_FILE:llama-server>" DESTINATION bin)
install(PROGRAMS packaging/install.sh DESTINATION .)
install(FILES assets/tars-mascot.png LICENSE DESTINATION .)
install(FILES "${llama_cpp_SOURCE_DIR}/LICENSE" DESTINATION . RENAME LICENSE.llama.cpp)

set(CPACK_GENERATOR TGZ)
set(CPACK_PACKAGE_FILE_NAME "TARS-Linux-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)
