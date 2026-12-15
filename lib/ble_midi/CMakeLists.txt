# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_BLE_MIDI_CODEC)
  zephyr_library()
  zephyr_library_sources(ble_midi.c)
endif()
