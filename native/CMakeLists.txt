cmake_minimum_required(VERSION 3.20)
project(DirectXTexNetNative CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
# GCC 16: the downloaded sal.h clashes with GCC's OpenMP header unless PAL_STDCPP_COMPAT is set (found on the PC build, 2026-12-21)
add_compile_definitions(PAL_STDCPP_COMPAT)

# DXTEX_DIR: DirectXTex source tree; dependencies (DirectXMath, DirectX-Headers, sal.h, zlib, libpng, libjpeg-turbo, libtiff)
# installed as static PIC libraries in CMAKE_PREFIX_PATH (see build_deps.sh).
set(DXTEX_DIR "" CACHE PATH "DirectXTex source")
set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
set(BUILD_DX11 OFF CACHE BOOL "" FORCE)
set(BUILD_DX12 OFF CACHE BOOL "" FORCE)
set(BC_USE_OPENMP ON CACHE BOOL "" FORCE)
add_subdirectory(${DXTEX_DIR} dxtex EXCLUDE_FROM_ALL)

set(ZLIB_USE_STATIC_LIBS ON)
find_package(ZLIB REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
# libtiff's CMake package links CMath::CMath, which only its own FindCMath creates
if(NOT TARGET CMath::CMath)
  add_library(CMath::CMath INTERFACE IMPORTED)
  set_target_properties(CMath::CMath PROPERTIES INTERFACE_LINK_LIBRARIES m)
endif()
find_package(TIFF REQUIRED)
find_package(OpenMP REQUIRED)

add_library(DirectXTexNetNative SHARED dxtn_shim.cpp dxtn_wic.cpp)
target_include_directories(DirectXTexNetNative PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(DirectXTexNetNative PRIVATE DirectXTex TIFF::TIFF PNG::PNG JPEG::JPEG ZLIB::ZLIB)
# self-contained: static C++ runtime and OpenMP, export only dxtn_*
target_link_options(DirectXTexNetNative PRIVATE -Wl,--as-needed -static-libstdc++ -static-libgcc
  -Wl,--exclude-libs,ALL -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map -Wl,-z,defs)
# OpenMP runtime: libgomp.so.1 stays a runtime dependency (distro libgomp.a is usually not PIC: TLS relocations).
# RPATH $ORIGIN lets a libgomp.so.1 shipped beside this library be used where the system has none.
set_target_properties(DirectXTexNetNative PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
option(DXTN_STATIC_GOMP "Try to link libgomp.a (only if your toolchain's libgomp.a is PIC)" OFF)
if(DXTN_STATIC_GOMP AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=libgomp.a OUTPUT_VARIABLE GOMP_A OUTPUT_STRIP_TRAILING_WHITESPACE)
  target_link_libraries(DirectXTexNetNative PRIVATE "${GOMP_A}")
endif()
