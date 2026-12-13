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
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/drivers/midi_clock/midi_clock_meas.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include "midi_clock_blockavg.h"

LOG_MODULE_REGISTER(midi_clock_meas_cntr, CONFIG_MIDI_CLOCK_LOG_LEVEL);

/** @brief Highest even power-of-four bit for 64-bit integer square root. */
#define ISQRT64_TOP_BIT		(1ULL << 62)

/** @brief Bit shift per iteration for integer square root (2 bits per step). */
#define ISQRT64_BIT_SHIFT	2U

struct midi_clock_jitter_accum {
	uint32_t sample_count;
	uint32_t origin_us;
	uint32_t min_us;
	uint32_t max_us;
	uint32_t prev_interval_us;
	uint32_t max_adj_diff_us;
	int64_t sum_diff;
	uint64_t sum_diff_sq;
};

struct midi_clock_meas_cntr_config {
	const struct device *counter_dev;
	uint16_t ppqn;
};

struct midi_clock_meas_cntr_data {
	struct k_spinlock lock;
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
	struct midi_clock_jitter_accum jitter;
};

static uint32_t midi_clock_isqrt64(uint64_t val)
{
	uint64_t rem = val;
	uint64_t bit = ISQRT64_TOP_BIT;
	uint64_t res = 0ULL;

	while (bit > rem) {
		bit >>= ISQRT64_BIT_SHIFT;
	}

	while (bit != 0ULL) {
		if (rem >= (res + bit)) {
			rem -= res + bit;
			res = (res >> 1) + bit;
		} else {
			res >>= 1;
		}
		bit >>= ISQRT64_BIT_SHIFT;
	}

	return (uint32_t)res;
}

static void midi_clock_jitter_accum_reset(struct midi_clock_jitter_accum *acc)
{
	memset(acc, 0, sizeof(*acc));
}

static void midi_clock_jitter_accum_add(struct midi_clock_jitter_accum *acc,
					uint32_t interval_us)
{
	int64_t diff;
	uint32_t adj_diff_us;

	if (acc->sample_count == 0U) {
		acc->origin_us = interval_us;
		acc->min_us = interval_us;
		acc->max_us = interval_us;
		acc->prev_interval_us = interval_us;
		acc->max_adj_diff_us = 0U;
		acc->sum_diff = 0LL;
		acc->sum_diff_sq = 0ULL;
		acc->sample_count = 1U;
		return;
	}

	if (interval_us < acc->min_us) {
		acc->min_us = interval_us;
	}

	if (interval_us > acc->max_us) {
		acc->max_us = interval_us;
	}

	if (interval_us >= acc->prev_interval_us) {
		adj_diff_us = interval_us - acc->prev_interval_us;
	} else {
		adj_diff_us = acc->prev_interval_us - interval_us;
	}

	if (adj_diff_us > acc->max_adj_diff_us) {
		acc->max_adj_diff_us = adj_diff_us;
	}

	acc->prev_interval_us = interval_us;

	diff = (int64_t)interval_us - (int64_t)acc->origin_us;
	acc->sum_diff += diff;
	acc->sum_diff_sq += (uint64_t)(diff * diff);
	acc->sample_count++;
}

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
	midi_clock_jitter_accum_reset(&data->jitter);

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
	k_spinlock_key_t key;
	uint32_t now_ticks;
	uint32_t interval_ticks;
	uint32_t interval_us;
	uint32_t avg_ticks;
	uint32_t avg_interval_us;

	now_ticks = midi_clock_meas_now_ticks(dev);

	key = k_spin_lock(&data->lock);
	data->last_tick_timestamp_ticks = now_ticks;

	if (!data->has_first_pulse) {
		data->last_ts_ticks = now_ticks;
		data->has_first_pulse = true;
		k_spin_unlock(&data->lock, key);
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
		k_spin_unlock(&data->lock, key);
		return;
	}

	data->last_interval_ticks = interval_ticks;
	interval_us = counter_ticks_to_us(cfg->counter_dev, interval_ticks);
	midi_clock_jitter_accum_add(&data->jitter, interval_us);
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

	k_spin_unlock(&data->lock, key);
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

static int midi_clock_meas_cntr_get_stats(const struct device *dev,
					  struct midi_clock_meas_stats *stats)
{
	struct midi_clock_meas_cntr_data *data = dev->data;
	struct midi_clock_jitter_accum snap;
	k_spinlock_key_t key;
	uint64_t n;
	uint64_t abs_sum_d;
	uint64_t mean_sq_term;
	uint64_t var_us2;
	int64_t mean_signed;

	if (stats == NULL) {
		return -EINVAL;
	}

	key = k_spin_lock(&data->lock);
	snap = data->jitter;
	k_spin_unlock(&data->lock, key);

	memset(stats, 0, sizeof(*stats));

	if (snap.sample_count == 0U) {
		return 0;
	}

	n = (uint64_t)snap.sample_count;
	stats->sample_count = snap.sample_count;
	stats->min_interval_us = snap.min_us;
	stats->max_interval_us = snap.max_us;
	stats->peak_to_peak_us = snap.max_us - snap.min_us;
	stats->max_adj_diff_us = snap.max_adj_diff_us;

	mean_signed = (int64_t)snap.origin_us + (snap.sum_diff / (int64_t)n);
	if (mean_signed > 0LL) {
		stats->mean_interval_us = (uint32_t)mean_signed;
	} else {
		stats->mean_interval_us = 0U;
	}

	if (snap.sum_diff < 0LL) {
		abs_sum_d = (uint64_t)(-snap.sum_diff);
	} else {
		abs_sum_d = (uint64_t)snap.sum_diff;
	}

	mean_sq_term = ((abs_sum_d / n) * abs_sum_d) +
		       (((abs_sum_d % n) * abs_sum_d) / n);
	if (snap.sum_diff_sq > mean_sq_term) {
		var_us2 = (snap.sum_diff_sq - mean_sq_term) / n;
	} else {
		var_us2 = 0ULL;
	}

	stats->rms_jitter_us = midi_clock_isqrt64(var_us2);

	return 0;
}

static void midi_clock_meas_cntr_reset_stats(const struct device *dev)
{
	struct midi_clock_meas_cntr_data *data = dev->data;
	k_spinlock_key_t key;

	key = k_spin_lock(&data->lock);
	midi_clock_jitter_accum_reset(&data->jitter);
	k_spin_unlock(&data->lock, key);
}

static void midi_clock_meas_cntr_reset(const struct device *dev)
{
	struct midi_clock_meas_cntr_data *data = dev->data;
	k_spinlock_key_t key;

	key = k_spin_lock(&data->lock);
	data->last_interval_ticks = 0U;
	data->valid = false;
	data->has_first_pulse = false;
	midi_clock_blockavg_init(&data->blockavg);
	midi_clock_jitter_accum_reset(&data->jitter);
	k_spin_unlock(&data->lock, key);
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
	.get_stats = midi_clock_meas_cntr_get_stats,
	.reset_stats = midi_clock_meas_cntr_reset_stats,
	.reset = midi_clock_meas_cntr_reset,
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
