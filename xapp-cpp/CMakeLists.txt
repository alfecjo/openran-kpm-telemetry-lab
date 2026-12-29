cmake_minimum_required(VERSION 3.16)
project(xapp_throughput_monitor LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(FLEXRIC_DIR "$ENV{HOME}/openran-lab/flexric")
set(FLEXRIC_BUILD_DIR "${FLEXRIC_DIR}/build")

find_package(CURL REQUIRED)
find_package(Threads REQUIRED)

file(STRINGS "${FLEXRIC_BUILD_DIR}/CMakeCache.txt" E2AP_LINE REGEX "^E2AP_VERSION:STRING=")
string(REPLACE "E2AP_VERSION:STRING=" "" E2AP_VER "${E2AP_LINE}")

file(STRINGS "${FLEXRIC_BUILD_DIR}/CMakeCache.txt" KPM_LINE REGEX "^KPM_VERSION:STRING=")
string(REPLACE "KPM_VERSION:STRING=" "" KPM_VER "${KPM_LINE}")

add_executable(xapp_throughput_monitor
  src/main.cpp
  src/json_utils.cpp
  src/network_workers.cpp
  src/kpm_telemetry.cpp
  src/e2_ric_engine.cpp
)

target_include_directories(xapp_throughput_monitor PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${FLEXRIC_DIR}/src
  ${FLEXRIC_DIR}/src/xApp
  ${FLEXRIC_DIR}/src/util
)

if(E2AP_VER)
  target_compile_definitions(xapp_throughput_monitor PRIVATE ${E2AP_VER})
endif()
if(KPM_VER)
  target_compile_definitions(xapp_throughput_monitor PRIVATE ${KPM_VER})
endif()

target_link_libraries(xapp_throughput_monitor PRIVATE
  ${FLEXRIC_BUILD_DIR}/src/xApp/libe42_xapp.a
  ${FLEXRIC_BUILD_DIR}/examples/xApp/c/monitor/RRC_MESSAGES/libasn1_nr_rrc.a
  CURL::libcurl
  Threads::Threads
  sctp
  dl
)

