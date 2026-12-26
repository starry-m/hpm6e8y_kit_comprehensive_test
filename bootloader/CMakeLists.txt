# Copyright (c) 2026 HPMicro
# SPDX-License-Identifier: BSD-3-Clause
#
# HPM6E8Y KIT OTA second-stage bootloader (BOOTUSER)
# Built as flash_xip with the project-local linker/boot_flash_xip.ld.
# Flash this image at 0x80000000 (BootROM NOR option + boot header + code).

cmake_minimum_required(VERSION 3.13)

if("${HPM_BUILD_TYPE}" STREQUAL "")
    set(HPM_BUILD_TYPE flash_xip)
endif()

if(NOT DEFINED BOARD)
    set(BOARD hpm6e8y_kit)
endif()
if(NOT DEFINED BOARD_SEARCH_PATH)
    get_filename_component(BOARD_SEARCH_PATH "${CMAKE_CURRENT_LIST_DIR}/../boards" ABSOLUTE)
    set(BOARD_SEARCH_PATH "${BOARD_SEARCH_PATH}" CACHE PATH "Custom board directory")
endif()

get_filename_component(HPM6E8Y_OTA_BOOT_LD "${CMAKE_CURRENT_LIST_DIR}/../linker/boot_flash_xip.ld" ABSOLUTE)
set(CUSTOM_GCC_LINKER_FILE "${HPM6E8Y_OTA_BOOT_LD}")

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(hpm6e8y_kit_ota_bootloader)

get_filename_component(HPM6E8Y_OTA_DIR "${CMAKE_CURRENT_LIST_DIR}/../middleware/hpm_ota" ABSOLUTE)
sdk_inc(${HPM6E8Y_OTA_DIR}/inc)
sdk_inc(${HPM6E8Y_OTA_DIR}/port)

sdk_src(${HPM6E8Y_OTA_DIR}/core/hpm_ota.c)
sdk_src(${HPM6E8Y_OTA_DIR}/core/hpm_appheader.c)
sdk_src(${HPM6E8Y_OTA_DIR}/port/hpm_flash.c)
sdk_src(${HPM6E8Y_OTA_DIR}/port/hpm_hashs.c)
sdk_src(${HPM6E8Y_OTA_DIR}/port/hpm_timer.c)

sdk_app_src(src/main.c)

generate_ide_projects()
