# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MIDI1_HARMONIC)
  zephyr_library_named(midi1_harmonic)
  zephyr_library_sources(harmonic.c note.c)
endif()
