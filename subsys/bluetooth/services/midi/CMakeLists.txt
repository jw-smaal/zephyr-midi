# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_BT_MIDI)
  zephyr_library()
  zephyr_library_sources(midi.c)
  zephyr_library_sources_ifdef(CONFIG_BT_MIDI_RX_PLAYOUT midi_playout.c)
endif()
