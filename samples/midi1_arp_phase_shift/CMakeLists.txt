# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(BOARD frdm_mcxc242)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(midi1_arp_phase_shift)

target_sources(app PRIVATE
    src/main.c
    src/arp.c
    src/tempo.c
    src/display_mgr.c
    src/encoder_mgr.c
)
