# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MIDI2_MIDI1_UMP AND NOT EXISTS "${ZEPHYR_BASE}/lib/midi2/midi1_ump.c")
  zephyr_library_named(midi2_midi1_ump)
  zephyr_library_sources(midi1_ump.c)
endif()
