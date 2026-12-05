# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MIDI_MSG)
  zephyr_library_named(midi_msg)
  zephyr_library_sources(midi_msg.c)
endif()
