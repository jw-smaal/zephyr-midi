/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_blockavg.h
 * @brief Internal moving block-average helper for clock interval measurement.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#ifndef ZEPHYR_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_BLOCKAVG_H_
#define ZEPHYR_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_BLOCKAVG_H_

#include <stdint.h>

/** @brief Number of samples retained in the moving block average window. */
#define MIDI_CLOCK_BLOCKAVG_SIZE	CONFIG_MIDI_CLOCK_MEAS_BLOCKAVG_SIZE

/**
 * @brief Moving block-average state container.
 */
struct midi_clock_blockavg {
	/** @brief Circular sample buffer. */
	uint32_t buf[MIDI_CLOCK_BLOCKAVG_SIZE];
	/** @brief Running sum of buffered samples. */
	uint64_t sum;
	/** @brief Write index of the oldest entry once full. */
	uint32_t index;
	/** @brief Number of valid samples currently stored. */
	uint32_t count;
};

/**
 * @brief Initialise a block-average instance.
 *
 * @param blkavg Pointer to the block-average state structure.
 */
void midi_clock_blockavg_init(struct midi_clock_blockavg *blkavg);

/**
 * @brief Add a new sample to the moving window.
 *
 * @param blkavg Pointer to the block-average state structure.
 * @param sample New interval sample to record.
 */
void midi_clock_blockavg_add(struct midi_clock_blockavg *blkavg,
			     uint32_t sample);

/**
 * @brief Compute the current integer average of buffered samples.
 *
 * @param blkavg Pointer to the block-average state structure.
 *
 * @return Mean of stored samples, or 0 if no samples have been added.
 */
uint32_t midi_clock_blockavg_average(const struct midi_clock_blockavg *blkavg);

/**
 * @brief Get the number of samples currently stored in the window.
 *
 * @param blkavg Pointer to the block-average state structure.
 *
 * @return Current sample count (0 to MIDI_CLOCK_BLOCKAVG_SIZE).
 */
uint32_t midi_clock_blockavg_count(const struct midi_clock_blockavg *blkavg);

#endif /* ZEPHYR_DRIVERS_MIDI_CLOCK_MIDI_CLOCK_BLOCKAVG_H_ */
