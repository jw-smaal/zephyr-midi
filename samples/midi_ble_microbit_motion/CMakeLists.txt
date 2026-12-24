# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0
set(BOARD bbc_microbit_v2)

# Battery-optimised overlay (disables UART/logging and trims BLE radio power).
# Pass -DEXTRA_CONF_FILE="" on the west build command line to re-enable serial logs.
if(NOT DEFINED EXTRA_CONF_FILE)
  set(EXTRA_CONF_FILE battery.conf)
endif()

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(midi_ble_microbit_motion)

target_sources(app PRIVATE src/main.c)
