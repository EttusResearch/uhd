#
# Copyright 2025 Ettus Research, a National Instruments Company
#
# SPDX-License-Identifier: GPL-3.0-or-later
#

########################################################################
# This file included, use CMake directory variables
########################################################################
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/devices/adrv903x/public/include")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/devices/adrv903x/private/include")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/common")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/common/adi_error")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/common/adi_hal")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/common/adi_logging")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/platforms")
file(GLOB Adrv903xPublicSourceFiles ${CMAKE_CURRENT_SOURCE_DIR}/devices/adrv903x/public/src/*.c)
file(GLOB Adrv903xPrivateSourceFiles ${CMAKE_CURRENT_SOURCE_DIR}/devices/adrv903x/private/src/*.c)
file(GLOB Adrv903xPrivateBfSourceFiles ${CMAKE_CURRENT_SOURCE_DIR}/devices/adrv903x/private/bf/*.c)

set(Adrv903xSourceFiles
    ${Adrv903xPublicSourceFiles}
    ${Adrv903xPrivateSourceFiles}
    ${Adrv903xPrivateBfSourceFiles}
    ${CMAKE_CURRENT_SOURCE_DIR}/common/adi_error/adi_common_error.c
    ${CMAKE_CURRENT_SOURCE_DIR}/common/adi_hal/adi_common_hal.c
    ${CMAKE_CURRENT_SOURCE_DIR}/common/adi_logging/adi_common_log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/platforms/adi_library.c
    ${CMAKE_CURRENT_SOURCE_DIR}/platforms/adi_platform.c
    ${CMAKE_CURRENT_SOURCE_DIR}/platforms/common/tls.c
)

if(MSVC)
    set_source_files_properties(
        ${Adrv903xSourceFiles}
        PROPERTIES COMPILE_FLAGS "/wd4244 /wd4267"
    )
    set_property(SOURCE ${Adrv903xSourceFiles}
        APPEND PROPERTY COMPILE_OPTIONS
        "/FI${UHD_SOURCE_DIR}/lib/include/uhdlib/utils/msvc_disable_conversion_warnings.hpp"
    )
endif()

LIBUHD_APPEND_SOURCES(
    ${Adrv903xSourceFiles}
)
