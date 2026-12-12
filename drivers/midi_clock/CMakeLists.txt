# Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MIDI_CLOCK)
  zephyr_library()
  zephyr_library_sources(midi_clock_math.c)
  zephyr_library_sources_ifdef(CONFIG_MIDI_CLOCK_GEN midi_clock_gen_cntr.c)
  zephyr_library_sources_ifdef(CONFIG_MIDI_CLOCK_MEAS
    midi_clock_meas_cntr.c
    midi_clock_blockavg.c
  )
endif()
