/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_meas.h
 * @brief Transport-agnostic MIDI clock measurement driver API.
 *
 * Timestamps incoming timing clock pulses using a free-running Zephyr
 * hardware counter and computes a block-averaged scaled BPM estimate.
 * Decoupled from MIDI 1.0 serial and MIDI 2.0 UMP transports: callers
 * invoke midi_clock_meas_pulse() whenever a clock pulse arrives.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_MEAS_H_
#define ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_MEAS_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief MIDI clock measurement driver API vtable.
 */
__subsystem struct midi_clock_meas_driver_api {
	/** @brief Notify the measurement driver that a clock pulse arrived. */
	void (*pulse)(const struct device *dev);
	/** @brief Get last measured scaled BPM (0 if invalid). */
	uint16_t (*get_sbpm)(const struct device *dev);
	/** @brief Get configured pulses per quarter note (PPQN). */
	uint16_t (*get_ppqn)(const struct device *dev);
	/** @brief Check whether a valid BPM estimate is available. */
	bool (*is_valid)(const struct device *dev);
	/** @brief Get raw counter timestamp of the most recent pulse. */
	uint32_t (*get_last_timestamp)(const struct device *dev);
	/** @brief Get last measured pulse-to-pulse interval in ticks. */
	uint32_t (*get_interval_ticks)(const struct device *dev);
	/** @brief Get underlying counter frequency in Hz. */
	uint32_t (*get_frequency)(const struct device *dev);
	/** @brief Get last measured pulse-to-pulse interval in microseconds. */
	uint32_t (*get_interval_us)(const struct device *dev);
};

/**
 * @brief Notify the measurement driver that an incoming clock pulse arrived.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 */
static inline void midi_clock_meas_pulse(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	api->pulse(dev);
}

/**
 * @brief Get the most recent averaged tempo in scaled BPM.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return Scaled BPM value (for example, 12000 for 120.00 BPM), or 0 if
 *         no valid measurement is available yet.
 */
static inline uint16_t midi_clock_meas_get_sbpm(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->get_sbpm(dev);
}

/**
 * @brief Get the configured pulses per quarter note (PPQN).
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return Pulses per quarter note.
 */
static inline uint16_t midi_clock_meas_get_ppqn(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->get_ppqn(dev);
}

/**
 * @brief Check whether a valid BPM estimate is available.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return true if a valid measurement is available, false otherwise.
 */
static inline bool midi_clock_meas_is_valid(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->is_valid(dev);
}

/**
 * @brief Get the counter timestamp captured on the most recent pulse.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return Raw counter ticks value (counting direction depends on hardware).
 */
static inline uint32_t
midi_clock_meas_get_last_timestamp(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->get_last_timestamp(dev);
}

/**
 * @brief Get the interval between the last two pulses in hardware ticks.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return Elapsed counter ticks.
 */
static inline uint32_t
midi_clock_meas_get_interval_ticks(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->get_interval_ticks(dev);
}

/**
 * @brief Get the underlying counter frequency in Hz.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return Counter frequency in Hz.
 */
static inline uint32_t midi_clock_meas_get_frequency(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->get_frequency(dev);
}

/**
 * @brief Get the interval between the last two pulses in microseconds.
 *
 * @param dev Pointer to the MIDI clock measurement device instance.
 *
 * @return Elapsed duration in microseconds.
 */
static inline uint32_t midi_clock_meas_get_interval_us(const struct device *dev)
{
	const struct midi_clock_meas_driver_api *api =
		(const struct midi_clock_meas_driver_api *)dev->api;

	return api->get_interval_us(dev);
}

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_MEAS_H_ */
