/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_math.h
 * @brief Fixed-point tempo, PPQN, and hardware tick conversion helpers.
 *
 * Provides integer arithmetic conversions between scaled beats per minute
 * (SBPM, where 120.00 BPM is represented as 12000), pulse intervals in
 * microseconds, and hardware counter ticks. Does not depend on MIDI 1.0
 * or MIDI 2.0 protocol definitions.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_MATH_H_
#define ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_MATH_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Fixed-point scale factor for BPM (1.00 BPM equals 100). */
#define MIDI_CLOCK_BPM_SCALE		100U

/** @brief Number of seconds per minute. */
#define MIDI_CLOCK_SECONDS_PER_MIN	60U

/** @brief Number of microseconds per second. */
#define MIDI_CLOCK_US_PER_SECOND	1000000U

/** @brief Standard MIDI timing clock resolution in pulses per quarter note. */
#define MIDI_CLOCK_PPQN_DEFAULT		24U

/** @brief Default tempo in scaled BPM (120.00 BPM). */
#define MIDI_CLOCK_DEFAULT_SBPM		12000U

/**
 * @brief Convert scaled BPM to a quarter-note interval in microseconds.
 *
 * @param sbpm Scaled BPM value (for example, 12000 for 120.00 BPM).
 *
 * @return Quarter-note interval in microseconds, or 0 if @p sbpm is 0.
 */
uint32_t midi_clock_sbpm_to_qn_us(uint16_t sbpm);

/**
 * @brief Convert scaled BPM to a single pulse interval in microseconds.
 *
 * @param sbpm Scaled BPM value (for example, 12000 for 120.00 BPM).
 * @param ppqn Pulses per quarter note (for example, 24).
 *
 * @return Pulse interval in microseconds, or 0 if @p sbpm or @p ppqn is 0.
 */
uint32_t midi_clock_sbpm_to_pulse_us(uint16_t sbpm, uint16_t ppqn);

/**
 * @brief Convert scaled BPM to a single pulse interval in hardware ticks.
 *
 * Uses 64-bit rounded division to avoid overflow on high-frequency counters
 * and avoid floating-point arithmetic on microcontrollers without an FPU.
 *
 * @param sbpm     Scaled BPM value (for example, 12000 for 120.00 BPM).
 * @param ppqn     Pulses per quarter note (for example, 24).
 * @param clock_hz Hardware counter frequency in Hz.
 *
 * @return Pulse interval in counter ticks, or 0 if any parameter is 0.
 */
uint32_t midi_clock_sbpm_to_ticks(uint16_t sbpm, uint16_t ppqn,
				  uint32_t clock_hz);

/**
 * @brief Convert a quarter-note interval in microseconds to scaled BPM.
 *
 * @param qn_interval_us Quarter-note duration in microseconds.
 *
 * @return Scaled BPM value, or 0 if @p qn_interval_us is 0.
 */
uint16_t midi_clock_qn_us_to_sbpm(uint32_t qn_interval_us);

/**
 * @brief Convert a pulse interval in microseconds to scaled BPM.
 *
 * @param pulse_interval_us Single pulse duration in microseconds.
 * @param ppqn              Pulses per quarter note (for example, 24).
 *
 * @return Scaled BPM value, or 0 if @p pulse_interval_us or @p ppqn is 0.
 */
uint16_t midi_clock_pulse_us_to_sbpm(uint32_t pulse_interval_us, uint16_t ppqn);

/**
 * @brief Format a scaled BPM value as a decimal string (e.g. "120.00").
 *
 * @param sbpm Scaled BPM value (for example, 12000 for 120.00 BPM).
 * @param buf  Destination character buffer.
 * @param len  Size of @p buf in bytes.
 *
 * @return Number of characters written as returned by snprintf(), or a
 *         negative error code if @p buf is NULL or @p len is 0.
 */
int midi_clock_sbpm_to_str(uint16_t sbpm, char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_MATH_H_ */
