/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_blockavg.c
 * @brief Moving block-average implementation for clock interval measurement.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <stdint.h>
#include "midi_clock_blockavg.h"

void midi_clock_blockavg_init(struct midi_clock_blockavg *blkavg)
{
	uint32_t i;

	for (i = 0U; i < MIDI_CLOCK_BLOCKAVG_SIZE; i++) {
		blkavg->buf[i] = 0U;
	}

	blkavg->sum = 0ULL;
	blkavg->index = 0U;
	blkavg->count = 0U;
}

void midi_clock_blockavg_add(struct midi_clock_blockavg *blkavg,
			     uint32_t sample)
{
	if (blkavg->count < MIDI_CLOCK_BLOCKAVG_SIZE) {
		blkavg->buf[blkavg->count] = sample;
		blkavg->sum += (uint64_t)sample;
		blkavg->count++;
	} else {
		blkavg->sum -= (uint64_t)blkavg->buf[blkavg->index];
		blkavg->buf[blkavg->index] = sample;
		blkavg->sum += (uint64_t)sample;

		blkavg->index++;
		if (blkavg->index >= MIDI_CLOCK_BLOCKAVG_SIZE) {
			blkavg->index = 0U;
		}
	}
}

uint32_t midi_clock_blockavg_average(const struct midi_clock_blockavg *blkavg)
{
	if (blkavg->count == 0U) {
		return 0U;
	}

	return (uint32_t)(blkavg->sum / (uint64_t)blkavg->count);
}

uint32_t midi_clock_blockavg_count(const struct midi_clock_blockavg *blkavg)
{
	return blkavg->count;
}
