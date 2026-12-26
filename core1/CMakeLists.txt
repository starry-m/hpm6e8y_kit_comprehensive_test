# Copyright (c) 2026 HPMicro
# SPDX-License-Identifier: BSD-3-Clause
#
# Core1: FreeRTOS + CherryECAT master (ENET0 RTL8211E RGMII)
# Built as sec_core_img; the generated C array goes to ../src/sec_core_img.c

cmake_minimum_required(VERSION 3.13)

set(HPM_BUILD_TYPE "sec_core_img")
set(SEC_CORE_IMG_C_ARRAY_OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/../src/sec_core_img.c)

set(CONFIG_FREERTOS 1)
set(CONFIG_CHERRYSH 1)
set(CONFIG_CHERRYSH_INTERFACE "uart")
set(CONFIG_CHERRYECAT 1)
set(CONFIG_CHERRYECAT_OSAL "freertos")
set(CONFIG_ENET_PHY 1)
set(APP_USE_ENET_PORT_COUNT 1)

find_package(hpm-sdk REQUIRED HINTS $ENV{HPM_SDK_BASE})

project(hpm6e8y_kit_comprehensive_core1)

sdk_compile_definitions(-DCONFIG_FREERTOS=1)
sdk_compile_definitions(-DUSE_NONVECTOR_MODE=1)
sdk_compile_definitions(-DDISABLE_IRQ_PREEMPTIVE=1)
sdk_compile_definitions(-D__freertos_irq_stack_top=_stack)
# Core1 shares UART0 (COM42) with Core0 for CherrySH shell and CherryECAT logs
sdk_compile_definitions(-DBOARD_CONSOLE_UART_BASE=HPM_UART0)
sdk_compile_definitions(-DBOARD_CONSOLE_UART_CLK_NAME=clock_uart0)
sdk_compile_definitions(-DBOARD_CONSOLE_UART_IRQ=IRQn_UART0)
sdk_compile_definitions(-DBOARD_CONSOLE_UART_TX_DMA_REQ=HPM_DMA_SRC_UART0_TX)
sdk_compile_definitions(-DBOARD_CONSOLE_UART_RX_DMA_REQ=HPM_DMA_SRC_UART0_RX)
sdk_compile_options("-O2")

sdk_inc(inc)
sdk_inc(src)
sdk_inc(${CMAKE_CURRENT_SOURCE_DIR}/../src)
sdk_app_src(src/main_core1.c)

if(NOT DEFINED CHERRYECAT_PATH)
    if(DEFINED ENV{CHERRYECAT_PATH})
        get_filename_component(CHERRYECAT_PATH "$ENV{CHERRYECAT_PATH}" ABSOLUTE)
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../CherryECAT/CMakeLists.txt")
        get_filename_component(CHERRYECAT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../../CherryECAT" ABSOLUTE)
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../CherryECAT/CMakeLists.txt")
        get_filename_component(CHERRYECAT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../CherryECAT" ABSOLUTE)
    else()
        message(FATAL_ERROR "CherryECAT not found. Clone https://github.com/cherry-embedded/CherryECAT and pass -DCHERRYECAT_PATH=<path> or set env CHERRYECAT_PATH")
    endif()
endif()
if(NOT EXISTS "${CHERRYECAT_PATH}/CMakeLists.txt")
    message(FATAL_ERROR "Invalid CHERRYECAT_PATH: ${CHERRYECAT_PATH}")
endif()
message(STATUS "CherryECAT: ${CHERRYECAT_PATH}")
add_subdirectory("${CHERRYECAT_PATH}" cherryecat)

generate_ide_projects()
