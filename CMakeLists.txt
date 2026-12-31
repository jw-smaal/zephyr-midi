# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(ZEPHYR_BASE)
  zephyr_include_directories(include)
  zephyr_syscall_include_directories(include)

  add_subdirectory(lib/midi_msg)
  add_subdirectory(lib/midi2)
  add_subdirectory(lib/ble_midi)
  add_subdirectory(lib/harmonic)
  add_subdirectory(subsys/bluetooth/services/midi)
  add_subdirectory_ifdef(CONFIG_MIDI subsys/midi)
  add_subdirectory(drivers/midi_clock)
endif()
