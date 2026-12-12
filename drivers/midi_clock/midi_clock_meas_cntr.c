/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_meas_cntr.c
 * @brief Hardware counter-backed MIDI clock measurement driver.
 *
 * Timestamps incoming clock pulses with a free-running Zephyr hardware
 * counter and computes a block-averaged scaled BPM estimate without
 * depending on any MIDI 1.0 or MIDI 2.0 transport.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#define DT_DRV_COMPAT zephyr_midi_clock_meas

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/drivers/midi_clock/midi_clock_meas.h>
#include <zephyr/logging/log.h>
#include "midi_clock_blockavg.h"

LOG_MODULE_REGISTER(midi_clock_meas_cntr, CONFIG_MIDI_CLOCK_LOG_LEVEL);

struct midi_clock_meas_cntr_config {
	const struct device *counter_dev;
	uint16_t ppqn;
};

struct midi_clock_meas_cntr_data {
	uint32_t last_ts_ticks;
	uint32_t last_tick_timestamp_ticks;
	uint32_t last_interval_ticks;
	uint32_t max_top_ticks;
	uint32_t clock_freq;
	uint16_t scaled_bpm;
	bool valid;
	bool has_first_pulse;
	bool count_up;
	struct midi_clock_blockavg blockavg;
};

static uint32_t midi_clock_meas_now_ticks(const struct device *dev)
{
	const struct midi_clock_meas_cntr_config *cfg = dev->config;
	uint32_t ticks = 0U;
	int err;

	err = counter_get_value(cfg->counter_dev, &ticks);
	if (err != 0) {
		LOG_ERR("counter_get_value failed: %d", err);
		return 0U;
	}

	return ticks;
}

static void midi_clock_meas_top_cb(const struct device *counter_dev,
				   void *user_data)
{
	ARG_UNUSED(counter_dev);
	ARG_UNUSED(user_data);
}

static int midi_clock_meas_cntr_init(const struct device *dev)
{
	const struct midi_clock_meas_cntr_config *cfg = dev->config;
	struct midi_clock_meas_cntr_data *data = dev->data;
	struct counter_top_cfg top_cfg;
	int err;

	data->last_ts_ticks = 0U;
	data->last_tick_timestamp_ticks = 0U;
	data->last_interval_ticks = 0U;
	data->max_top_ticks = 0U;
	data->clock_freq = 0U;
	data->scaled_bpm = MIDI_CLOCK_DEFAULT_SBPM;
	data->valid = false;
	data->has_first_pulse = false;
	data->count_up = false;

	midi_clock_blockavg_init(&data->blockavg);

	if (!device_is_ready(cfg->counter_dev)) {
		LOG_ERR("Measurement counter device not ready");
		return -ENODEV;
	}

	data->clock_freq = counter_get_frequency(cfg->counter_dev);
	if (data->clock_freq == 0U) {
		LOG_ERR("Measurement counter reported zero frequency");
		return -EINVAL;
	}

	data->max_top_ticks = counter_get_max_top_value(cfg->counter_dev);
	if (data->max_top_ticks == 0U) {
		LOG_ERR("Measurement counter reported zero max top value");
		return -EINVAL;
	}

	/*
	 * Query hardware count direction once at init. Some peripherals count
	 * up (for example NXP CTIMER on RW612 and MCXN947), whereas others
	 * count down (for example NXP PIT on K64F, MCXC242, MCXC444, and
	 * MCXE31B).
	 */
	data->count_up = counter_is_counting_up(cfg->counter_dev);

	top_cfg.ticks = data->max_top_ticks;
	top_cfg.callback = midi_clock_meas_top_cb;
	top_cfg.user_data = NULL;
	top_cfg.flags = 0U;

	err = counter_set_top_value(cfg->counter_dev, &top_cfg);
	if (err != 0) {
		LOG_ERR("Failed to set measurement counter top value: %d", err);
		return err;
	}

	err = counter_start(cfg->counter_dev);
	if (err != 0) {
		LOG_ERR("Failed to start measurement counter: %d", err);
		return err;
	}

	data->last_ts_ticks = midi_clock_meas_now_ticks(dev);
	LOG_DBG("MIDI clock measurement ready (ppqn=%u)", cfg->ppqn);

	return 0;
}

static void midi_clock_meas_cntr_pulse(const struct device *dev)
{
	const struct midi_clock_meas_cntr_config *cfg = dev->config;
	struct midi_clock_meas_cntr_data *data = dev->data;
	uint32_t now_ticks;
	uint32_t interval_ticks;
	uint32_t avg_ticks;
	uint32_t avg_interval_us;

	now_ticks = midi_clock_meas_now_ticks(dev);
	data->last_tick_timestamp_ticks = now_ticks;

	if (!data->has_first_pulse) {
		data->last_ts_ticks = now_ticks;
		data->has_first_pulse = true;
		return;
	}

	/*
	 * Compute elapsed ticks across wraparound according to hardware count
	 * direction: up-counters (e.g. CTIMER) wrap from max_top_ticks to 0,
	 * whereas down-counters (e.g. NXP PIT) wrap from 0 to max_top_ticks.
	 */
	if (data->count_up) {
		if (now_ticks >= data->last_ts_ticks) {
			interval_ticks = now_ticks - data->last_ts_ticks;
		} else {
			interval_ticks = (data->max_top_ticks -
					  data->last_ts_ticks) +
					 now_ticks + 1U;
		}
	} else {
		if (data->last_ts_ticks >= now_ticks) {
			interval_ticks = data->last_ts_ticks - now_ticks;
		} else {
			interval_ticks = data->last_ts_ticks +
					 (data->max_top_ticks - now_ticks) + 1U;
		}
	}

	data->last_ts_ticks = now_ticks;

	if (interval_ticks == 0U) {
		return;
	}

	data->last_interval_ticks = interval_ticks;
	midi_clock_blockavg_add(&data->blockavg, interval_ticks);

	if (midi_clock_blockavg_count(&data->blockavg) ==
	    MIDI_CLOCK_BLOCKAVG_SIZE) {
		avg_ticks = midi_clock_blockavg_average(&data->blockavg);
		avg_interval_us = counter_ticks_to_us(cfg->counter_dev,
						      avg_ticks);
		if (avg_interval_us > 0U) {
			data->scaled_bpm = midi_clock_pulse_us_to_sbpm(
				avg_interval_us, cfg->ppqn);
			data->valid = true;
		} else {
			data->valid = false;
		}
	}
}

static uint16_t midi_clock_meas_cntr_get_sbpm(const struct device *dev)
{
	const struct midi_clock_meas_cntr_data *data = dev->data;

	if (data->valid) {
		return data->scaled_bpm;
	}

	return 0U;
}

static uint16_t midi_clock_meas_cntr_get_ppqn(const struct device *dev)
{
	const struct midi_clock_meas_cntr_config *cfg = dev->config;

	return cfg->ppqn;
}

static bool midi_clock_meas_cntr_is_valid(const struct device *dev)
{
	const struct midi_clock_meas_cntr_data *data = dev->data;

	return data->valid;
}

static uint32_t
midi_clock_meas_cntr_get_last_timestamp(const struct device *dev)
{
	const struct midi_clock_meas_cntr_data *data = dev->data;

	return data->last_tick_timestamp_ticks;
}

static uint32_t
midi_clock_meas_cntr_get_interval_ticks(const struct device *dev)
{
	const struct midi_clock_meas_cntr_data *data = dev->data;

	return data->last_interval_ticks;
}

static uint32_t midi_clock_meas_cntr_get_frequency(const struct device *dev)
{
	const struct midi_clock_meas_cntr_data *data = dev->data;

	return data->clock_freq;
}

static uint32_t midi_clock_meas_cntr_get_interval_us(const struct device *dev)
{
	const struct midi_clock_meas_cntr_config *cfg = dev->config;
	const struct midi_clock_meas_cntr_data *data = dev->data;

	return counter_ticks_to_us(cfg->counter_dev, data->last_interval_ticks);
}

static DEVICE_API(midi_clock_meas, midi_clock_meas_cntr_api) = {
	.pulse = midi_clock_meas_cntr_pulse,
	.get_sbpm = midi_clock_meas_cntr_get_sbpm,
	.get_ppqn = midi_clock_meas_cntr_get_ppqn,
	.is_valid = midi_clock_meas_cntr_is_valid,
	.get_last_timestamp = midi_clock_meas_cntr_get_last_timestamp,
	.get_interval_ticks = midi_clock_meas_cntr_get_interval_ticks,
	.get_frequency = midi_clock_meas_cntr_get_frequency,
	.get_interval_us = midi_clock_meas_cntr_get_interval_us,
};

#define MIDI_CLOCK_MEAS_CNTR_DEFINE(inst)                                      \
	static struct midi_clock_meas_cntr_data                                \
		midi_clock_meas_cntr_data_##inst;                              \
	static const struct midi_clock_meas_cntr_config                        \
		midi_clock_meas_cntr_config_##inst = {                         \
			.counter_dev = DEVICE_DT_GET(                          \
				DT_INST_PROP(inst, counter)),                  \
			.ppqn = DT_INST_PROP(inst, ppqn),                      \
		};                                                             \
	DEVICE_DT_INST_DEFINE(inst, midi_clock_meas_cntr_init, NULL,           \
			      &midi_clock_meas_cntr_data_##inst,               \
			      &midi_clock_meas_cntr_config_##inst,             \
			      POST_KERNEL,                                     \
			      CONFIG_MIDI_CLOCK_MEAS_INIT_PRIORITY,            \
			      &midi_clock_meas_cntr_api);

DT_INST_FOREACH_STATUS_OKAY(MIDI_CLOCK_MEAS_CNTR_DEFINE)
