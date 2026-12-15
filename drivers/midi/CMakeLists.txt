# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MIDI)
  zephyr_library()
  zephyr_library_sources_ifdef(CONFIG_MIDI_UART midi_uart.c)
  zephyr_library_sources_ifdef(CONFIG_MIDI_BLE midi_ble.c)
endif()
