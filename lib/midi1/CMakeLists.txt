# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MIDI1_UMP)
  zephyr_library()
  zephyr_library_sources(midi1_ump.c)
endif()
