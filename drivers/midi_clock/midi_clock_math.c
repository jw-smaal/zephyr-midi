/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_math.c
 * @brief Fixed-point tempo, PPQN, and hardware tick conversion helpers.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <errno.h>
#include <stdio.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>

uint32_t midi_clock_sbpm_to_qn_us(uint16_t sbpm)
{
	uint64_t numer;
	uint64_t res;

	if (sbpm == 0U) {
		return 0U;
	}

	numer = (uint64_t)MIDI_CLOCK_US_PER_SECOND *
		(uint64_t)MIDI_CLOCK_SECONDS_PER_MIN *
		(uint64_t)MIDI_CLOCK_BPM_SCALE;
	res = (numer + ((uint64_t)sbpm / 2ULL)) / (uint64_t)sbpm;

	return (uint32_t)res;
}

uint32_t midi_clock_sbpm_to_pulse_us(uint16_t sbpm, uint16_t ppqn)
{
	uint64_t numer;
	uint64_t denom;
	uint64_t res;

	if ((sbpm == 0U) || (ppqn == 0U)) {
		return 0U;
	}

	numer = (uint64_t)MIDI_CLOCK_US_PER_SECOND *
		(uint64_t)MIDI_CLOCK_SECONDS_PER_MIN *
		(uint64_t)MIDI_CLOCK_BPM_SCALE;
	denom = (uint64_t)sbpm * (uint64_t)ppqn;
	res = (numer + (denom / 2ULL)) / denom;

	return (uint32_t)res;
}

uint32_t midi_clock_sbpm_to_ticks(uint16_t sbpm, uint16_t ppqn,
				  uint32_t clock_hz)
{
	uint64_t numer;
	uint64_t denom;
	uint64_t ticks;

	if ((sbpm == 0U) || (ppqn == 0U) || (clock_hz == 0U)) {
		return 0U;
	}

	numer = (uint64_t)clock_hz *
		(uint64_t)MIDI_CLOCK_SECONDS_PER_MIN *
		(uint64_t)MIDI_CLOCK_BPM_SCALE;
	denom = (uint64_t)sbpm * (uint64_t)ppqn;
	ticks = (numer + (denom / 2ULL)) / denom;

	return (uint32_t)ticks;
}

uint16_t midi_clock_qn_us_to_sbpm(uint32_t qn_interval_us)
{
	uint64_t numer;
	uint64_t res;

	if (qn_interval_us == 0U) {
		return 0U;
	}

	numer = (uint64_t)MIDI_CLOCK_US_PER_SECOND *
		(uint64_t)MIDI_CLOCK_SECONDS_PER_MIN *
		(uint64_t)MIDI_CLOCK_BPM_SCALE;
	res = (numer + ((uint64_t)qn_interval_us / 2ULL)) /
	      (uint64_t)qn_interval_us;

	return (uint16_t)res;
}

uint16_t midi_clock_pulse_us_to_sbpm(uint32_t pulse_interval_us, uint16_t ppqn)
{
	uint64_t numer;
	uint64_t denom;
	uint64_t res;

	if ((pulse_interval_us == 0U) || (ppqn == 0U)) {
		return 0U;
	}

	numer = (uint64_t)MIDI_CLOCK_US_PER_SECOND *
		(uint64_t)MIDI_CLOCK_SECONDS_PER_MIN *
		(uint64_t)MIDI_CLOCK_BPM_SCALE;
	denom = (uint64_t)pulse_interval_us * (uint64_t)ppqn;
	res = (numer + (denom / 2ULL)) / denom;

	return (uint16_t)res;
}

int midi_clock_sbpm_to_str(uint16_t sbpm, char *buf, size_t len)
{
	uint32_t whole;
	uint32_t frac;

	if ((buf == NULL) || (len == 0U)) {
		return -EINVAL;
	}

	whole = (uint32_t)sbpm / MIDI_CLOCK_BPM_SCALE;
	frac = (uint32_t)sbpm % MIDI_CLOCK_BPM_SCALE;

	return snprintf(buf, len, "%03u.%02u", whole, frac);
}
