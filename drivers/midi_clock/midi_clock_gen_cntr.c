/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_clock_gen_cntr.c
 * @brief Hardware counter-backed MIDI clock generator driver.
 *
 * Uses a Zephyr counter device (for example, NXP PIT, CTIMER, or LPTMR)
 * to generate periodic clock pulses and deliver them via a user-registered
 * callback without depending on any MIDI 1.0 or MIDI 2.0 transport.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#define DT_DRV_COMPAT zephyr_midi_clock_gen

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/drivers/midi_clock/midi_clock_gen.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_clock_gen_cntr, CONFIG_MIDI_CLOCK_LOG_LEVEL);

struct midi_clock_gen_cntr_config {
	const struct device *counter_dev;
	uint16_t ppqn;
};

struct midi_clock_gen_cntr_data {
	uint32_t interval_us;
	uint32_t interval_ticks;
	uint16_t sbpm;
	bool running;
	bool count_up;
	midi_clock_gen_callback_t callback;
	void *user_data;
};

static void midi_clock_gen_cntr_isr(const struct device *counter_dev,
				    void *user_data)
{
	const struct device *dev = (const struct device *)user_data;
	struct midi_clock_gen_cntr_data *data = dev->data;

	ARG_UNUSED(counter_dev);

	if (!data->running) {
		return;
	}

	if (data->callback != NULL) {
		data->callback(dev, data->user_data);
	}
}

static uint32_t midi_clock_gen_cntr_get_frequency(const struct device *dev)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;

	return counter_get_frequency(cfg->counter_dev);
}

static int midi_clock_gen_cntr_register_callback(
	const struct device *dev, midi_clock_gen_callback_t callback,
	void *user_data)
{
	struct midi_clock_gen_cntr_data *data = dev->data;

	data->callback = callback;
	data->user_data = user_data;

	return 0;
}

static int midi_clock_gen_cntr_start_ticks(const struct device *dev,
					   uint32_t ticks)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;
	struct midi_clock_gen_cntr_data *data = dev->data;
	struct counter_top_cfg top_cfg;
	int err;

	if (ticks == 0U) {
		return -EINVAL;
	}

	data->interval_ticks = ticks;
	data->interval_us = counter_ticks_to_us(cfg->counter_dev, ticks);
	data->sbpm = midi_clock_pulse_us_to_sbpm(data->interval_us, cfg->ppqn);
	data->running = true;

	top_cfg.callback = midi_clock_gen_cntr_isr;
	top_cfg.user_data = (void *)dev;
	top_cfg.ticks = ticks;
	top_cfg.flags = 0U;

	err = counter_set_top_value(cfg->counter_dev, &top_cfg);
	if (err != 0) {
		data->running = false;
		LOG_ERR("Failed to set counter top value: %d", err);
		return err;
	}

	err = counter_start(cfg->counter_dev);
	if (err != 0) {
		data->running = false;
		LOG_ERR("Failed to start counter: %d", err);
		return err;
	}

	return 0;
}

static int midi_clock_gen_cntr_update_ticks(const struct device *dev,
					    uint32_t new_ticks)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;
	struct midi_clock_gen_cntr_data *data = dev->data;
	struct counter_top_cfg top_cfg;
	int err;

	if (new_ticks == 0U) {
		return -EINVAL;
	}

	top_cfg.callback = midi_clock_gen_cntr_isr;
	top_cfg.user_data = (void *)dev;
	top_cfg.ticks = new_ticks;
	top_cfg.flags = COUNTER_TOP_CFG_DONT_RESET;

	err = counter_set_top_value(cfg->counter_dev, &top_cfg);
	if (err != 0) {
		LOG_ERR("Failed to update counter top value: %d", err);
		return err;
	}

	data->interval_ticks = new_ticks;
	data->interval_us = counter_ticks_to_us(cfg->counter_dev, new_ticks);
	data->sbpm = midi_clock_pulse_us_to_sbpm(data->interval_us, cfg->ppqn);

	return 0;
}

static int midi_clock_gen_cntr_start_us(const struct device *dev,
					uint32_t interval_us)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;
	uint32_t ticks;

	if (interval_us == 0U) {
		return -EINVAL;
	}

	ticks = counter_us_to_ticks(cfg->counter_dev, interval_us);
	if (ticks == 0U) {
		return -EINVAL;
	}

	return midi_clock_gen_cntr_start_ticks(dev, ticks);
}

static int midi_clock_gen_cntr_stop(const struct device *dev)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;
	struct midi_clock_gen_cntr_data *data = dev->data;

	data->running = false;

	return counter_stop(cfg->counter_dev);
}

static int midi_clock_gen_cntr_start_sbpm(const struct device *dev,
					  uint16_t sbpm)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;
	struct midi_clock_gen_cntr_data *data = dev->data;
	uint32_t freq;
	uint32_t ticks;
	int err;

	if (sbpm == 0U) {
		return -EINVAL;
	}

	(void)midi_clock_gen_cntr_stop(dev);

	freq = counter_get_frequency(cfg->counter_dev);
	ticks = midi_clock_sbpm_to_ticks(sbpm, cfg->ppqn, freq);
	if (ticks == 0U) {
		return -EINVAL;
	}

	err = midi_clock_gen_cntr_start_ticks(dev, ticks);
	if (err == 0) {
		data->sbpm = sbpm;
	}

	return err;
}

static uint16_t midi_clock_gen_cntr_get_sbpm(const struct device *dev)
{
	const struct midi_clock_gen_cntr_data *data = dev->data;

	return data->sbpm;
}

static uint16_t midi_clock_gen_cntr_get_ppqn(const struct device *dev)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;

	return cfg->ppqn;
}

static uint32_t midi_clock_gen_cntr_get_interval_us(const struct device *dev)
{
	const struct midi_clock_gen_cntr_data *data = dev->data;

	return data->interval_us;
}

static uint32_t midi_clock_gen_cntr_get_interval_ticks(const struct device *dev)
{
	const struct midi_clock_gen_cntr_data *data = dev->data;

	return data->interval_ticks;
}

static bool midi_clock_gen_cntr_is_running(const struct device *dev)
{
	const struct midi_clock_gen_cntr_data *data = dev->data;

	return data->running;
}

static int midi_clock_gen_cntr_init(const struct device *dev)
{
	const struct midi_clock_gen_cntr_config *cfg = dev->config;
	struct midi_clock_gen_cntr_data *data = dev->data;

	data->interval_us = 0U;
	data->interval_ticks = 0U;
	data->sbpm = MIDI_CLOCK_DEFAULT_SBPM;
	data->running = false;
	data->callback = NULL;
	data->user_data = NULL;

	if (!device_is_ready(cfg->counter_dev)) {
		LOG_ERR("Counter device not ready");
		return -ENODEV;
	}

	data->count_up = counter_is_counting_up(cfg->counter_dev);
	LOG_DBG("MIDI clock generator ready (ppqn=%u)", cfg->ppqn);

	return 0;
}

static DEVICE_API(midi_clock_gen, midi_clock_gen_cntr_api) = {
	.get_frequency = midi_clock_gen_cntr_get_frequency,
	.start_us = midi_clock_gen_cntr_start_us,
	.start_ticks = midi_clock_gen_cntr_start_ticks,
	.update_ticks = midi_clock_gen_cntr_update_ticks,
	.start_sbpm = midi_clock_gen_cntr_start_sbpm,
	.stop = midi_clock_gen_cntr_stop,
	.get_sbpm = midi_clock_gen_cntr_get_sbpm,
	.get_ppqn = midi_clock_gen_cntr_get_ppqn,
	.get_interval_us = midi_clock_gen_cntr_get_interval_us,
	.get_interval_ticks = midi_clock_gen_cntr_get_interval_ticks,
	.is_running = midi_clock_gen_cntr_is_running,
	.register_callback = midi_clock_gen_cntr_register_callback,
};

#define MIDI_CLOCK_GEN_CNTR_DEFINE(inst)                                       \
	static struct midi_clock_gen_cntr_data                                 \
		midi_clock_gen_cntr_data_##inst;                               \
	static const struct midi_clock_gen_cntr_config                         \
		midi_clock_gen_cntr_config_##inst = {                          \
			.counter_dev = DEVICE_DT_GET(                          \
				DT_INST_PROP(inst, counter)),                  \
			.ppqn = DT_INST_PROP(inst, ppqn),                      \
		};                                                             \
	DEVICE_DT_INST_DEFINE(inst, midi_clock_gen_cntr_init, NULL,            \
			      &midi_clock_gen_cntr_data_##inst,                \
			      &midi_clock_gen_cntr_config_##inst, POST_KERNEL, \
			      CONFIG_MIDI_CLOCK_GEN_INIT_PRIORITY,             \
			      &midi_clock_gen_cntr_api);

DT_INST_FOREACH_STATUS_OKAY(MIDI_CLOCK_GEN_CNTR_DEFINE)
