cmake_minimum_required(VERSION 3.13)
project(qo100-ft8-beacon VERSION 1.4.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
pkg_check_modules(HACKRF REQUIRED IMPORTED_TARGET libhackrf)
find_package(Threads REQUIRED)

set(CORE
  src/Ft8Encoder.cpp src/Ft4Encoder.cpp src/CwEncoder.cpp src/RttyEncoder.cpp
  src/JttyEncoder.cpp src/IqUsb.cpp src/ModeBurst.cpp src/Spectrogram.cpp src/TxWatchdog.cpp)

add_executable(qo100-ft8-beacon
  ${CORE} src/Beacon.cpp src/HackRfTx.cpp src/PreviewWorker.cpp src/Spectrum3D.cpp src/main.cpp)
target_include_directories(qo100-ft8-beacon PRIVATE src)
target_link_libraries(qo100-ft8-beacon PRIVATE PkgConfig::GTK3 PkgConfig::HACKRF Threads::Threads ${CMAKE_DL_LIBS})

add_executable(qo100-ft8-selftest ${CORE} tests/SelfTest.cpp)
target_include_directories(qo100-ft8-selftest PRIVATE src)
target_link_libraries(qo100-ft8-selftest PRIVATE Threads::Threads)
