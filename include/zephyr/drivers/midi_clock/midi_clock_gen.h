/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_gen.h
 * @brief Transport-agnostic MIDI clock generator driver API.
 *
 * Generates periodic timing pulses backed by a Zephyr hardware counter device.
 * Pulses are delivered via a user-registered callback so the driver has no
 * dependency on MIDI 1.0 serial, MIDI 2.0 UMP, or USB transports.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_GEN_H_
#define ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_GEN_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Callback invoked on each generated clock pulse.
 *
 * @note This callback executes in hardware counter interrupt context.
 *       Keep processing minimal or defer heavier work to a workqueue/thread.
 *
 * @param dev       Pointer to the MIDI clock generator device instance.
 * @param user_data User context pointer supplied at registration time.
 */
typedef void (*midi_clock_gen_callback_t)(const struct device *dev,
					  void *user_data);

/**
 * @brief MIDI clock generator driver API vtable.
 */
__subsystem struct midi_clock_gen_driver_api {
	/** @brief Query underlying counter clock frequency in Hz. */
	uint32_t (*get_frequency)(const struct device *dev);
	/** @brief Start generating pulses at a microsecond pulse interval. */
	int (*start_us)(const struct device *dev, uint32_t interval_us);
	/** @brief Start generating pulses at a hardware tick interval. */
	int (*start_ticks)(const struct device *dev, uint32_t ticks);
	/** @brief Update the pulse interval in ticks while running. */
	int (*update_ticks)(const struct device *dev, uint32_t new_ticks);
	/** @brief Start generating pulses at a scaled BPM tempo. */
	int (*start_sbpm)(const struct device *dev, uint16_t sbpm);
	/** @brief Stop clock generation. */
	int (*stop)(const struct device *dev);
	/** @brief Get configured scaled BPM. */
	uint16_t (*get_sbpm)(const struct device *dev);
	/** @brief Get configured pulses per quarter note (PPQN). */
	uint16_t (*get_ppqn)(const struct device *dev);
	/** @brief Get current pulse interval in microseconds. */
	uint32_t (*get_interval_us)(const struct device *dev);
	/** @brief Get current pulse interval in hardware ticks. */
	uint32_t (*get_interval_ticks)(const struct device *dev);
	/** @brief Query whether the clock generator is currently running. */
	bool (*is_running)(const struct device *dev);
	/** @brief Register or clear the pulse callback. */
	int (*register_callback)(const struct device *dev,
				 midi_clock_gen_callback_t callback,
				 void *user_data);
};

/**
 * @brief Get the underlying counter frequency in Hz.
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return Counter frequency in Hz.
 */
static inline uint32_t midi_clock_gen_get_frequency(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->get_frequency(dev);
}

/**
 * @brief Start periodic clock generation using a pulse interval in microseconds.
 *
 * @param dev         Pointer to the MIDI clock generator device instance.
 * @param interval_us Pulse period in microseconds (must be greater than 0).
 *
 * @return 0 on success, or a negative errno code on failure.
 */
static inline int midi_clock_gen_start_us(const struct device *dev,
					  uint32_t interval_us)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->start_us(dev, interval_us);
}

/**
 * @brief Start periodic clock generation using hardware counter ticks.
 *
 * @param dev   Pointer to the MIDI clock generator device instance.
 * @param ticks Pulse period in counter ticks (must be greater than 0).
 *
 * @return 0 on success, or a negative errno code on failure.
 */
static inline int midi_clock_gen_start_ticks(const struct device *dev,
					     uint32_t ticks)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->start_ticks(dev, ticks);
}

/**
 * @brief Update the pulse interval in ticks without resetting the counter.
 *
 * @note Support depends on the underlying counter driver supporting
 *       COUNTER_TOP_CFG_DONT_RESET.
 *
 * @param dev       Pointer to the MIDI clock generator device instance.
 * @param new_ticks New pulse period in counter ticks.
 *
 * @return 0 on success, or a negative errno code on failure.
 */
static inline int midi_clock_gen_update_ticks(const struct device *dev,
					      uint32_t new_ticks)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->update_ticks(dev, new_ticks);
}

/**
 * @brief Start periodic clock generation at the requested scaled BPM.
 *
 * @param dev  Pointer to the MIDI clock generator device instance.
 * @param sbpm Scaled BPM (for example, 12000 for 120.00 BPM).
 *
 * @return 0 on success, or a negative errno code on failure.
 */
static inline int midi_clock_gen_start_sbpm(const struct device *dev,
					    uint16_t sbpm)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->start_sbpm(dev, sbpm);
}

/**
 * @brief Stop clock generation.
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return 0 on success, or a negative errno code on failure.
 */
static inline int midi_clock_gen_stop(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->stop(dev);
}

/**
 * @brief Get the current tempo in scaled BPM.
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return Scaled BPM value (for example, 12000 for 120.00 BPM).
 */
static inline uint16_t midi_clock_gen_get_sbpm(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->get_sbpm(dev);
}

/**
 * @brief Get the configured pulses per quarter note (PPQN).
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return Pulses per quarter note.
 */
static inline uint16_t midi_clock_gen_get_ppqn(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->get_ppqn(dev);
}

/**
 * @brief Get the current pulse interval in microseconds.
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return Pulse interval in microseconds.
 */
static inline uint32_t midi_clock_gen_get_interval_us(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->get_interval_us(dev);
}

/**
 * @brief Get the current pulse interval in hardware ticks.
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return Pulse interval in hardware counter ticks.
 */
static inline uint32_t
midi_clock_gen_get_interval_ticks(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->get_interval_ticks(dev);
}

/**
 * @brief Check whether the clock generator is currently running.
 *
 * @param dev Pointer to the MIDI clock generator device instance.
 *
 * @return true if running, false otherwise.
 */
static inline bool midi_clock_gen_is_running(const struct device *dev)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->is_running(dev);
}

/**
 * @brief Register a callback invoked on each generated clock pulse.
 *
 * Passing NULL for @p callback disables callback invocation.
 *
 * @param dev       Pointer to the MIDI clock generator device instance.
 * @param callback  Callback function, or NULL to unregister.
 * @param user_data Opaque user context pointer passed to @p callback.
 *
 * @return 0 on success, or a negative errno code on failure.
 */
static inline int
midi_clock_gen_register_callback(const struct device *dev,
				 midi_clock_gen_callback_t callback,
				 void *user_data)
{
	const struct midi_clock_gen_driver_api *api =
		(const struct midi_clock_gen_driver_api *)dev->api;

	return api->register_callback(dev, callback, user_data);
}

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_GEN_H_ */
