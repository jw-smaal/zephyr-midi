/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief MIDI clock generator sample using the MIDI UART driver.
 *
 * Generates a 120.00 BPM MIDI timing clock (24 PPQN) and transmits timing
 * clock packets on MIDI OUT through the ``zephyr,midi-uart`` driver.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <errno.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/drivers/midi_clock/midi_clock_gen.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_clock_gen_sample, LOG_LEVEL_INF);

/** @brief UMP group used for transmitted timing clock packets. */
#define CLOCK_UMP_GROUP		0U

/** @brief Target tempo in scaled BPM (120.00 BPM). */
#define TARGET_TEMPO_SBPM	12000U

/** @brief Buffer length for formatted BPM text. */
#define BPM_STR_BUF_LEN		16U

/** @brief Main loop sleep period in milliseconds. */
#define MAIN_LOOP_SLEEP_MS	5000U

static void clock_pulse_cb(const struct device *clk_dev, void *user_data)
{
	const struct device *midi_dev = (const struct device *)user_data;
	struct midi_ump clk_ump;

	ARG_UNUSED(clk_dev);

	clk_ump = UMP_SYS_RT_COMMON(CLOCK_UMP_GROUP, UMP_SYS_TIMING_CLOCK, 0U, 0U);
	(void)midi_send(midi_dev, clk_ump);
}

int main(void)
{
	const struct device *clk_dev = DEVICE_DT_GET_ANY(zephyr_midi_clock_gen);
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
	char bpm_str[BPM_STR_BUF_LEN];
	int err;

	if (clk_dev == NULL) {
		LOG_ERR("No zephyr,midi-clock-gen device found in devicetree");
		return -ENODEV;
	}

	if (!device_is_ready(clk_dev)) {
		LOG_ERR("MIDI clock generator device %s is not ready", clk_dev->name);
		return -ENODEV;
	}

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("MIDI UART device %s is not ready", midi_dev->name);
		return -ENODEV;
	}

	err = midi_clock_gen_register_callback(clk_dev, clock_pulse_cb, (void *)midi_dev);
	if (err != 0) {
		LOG_ERR("Failed to register clock callback: %d", err);
		return err;
	}

	err = midi_clock_gen_start_sbpm(clk_dev, TARGET_TEMPO_SBPM);
	if (err != 0) {
		LOG_ERR("Failed to start MIDI clock generator: %d", err);
		return err;
	}

	(void)midi_clock_sbpm_to_str(midi_clock_gen_get_sbpm(clk_dev), bpm_str, sizeof(bpm_str));
	LOG_INF("MIDI clock generator started at %s BPM (%u PPQN)", bpm_str,
		midi_clock_gen_get_ppqn(clk_dev));

	while (true) {
		k_msleep(MAIN_LOOP_SLEEP_MS);
	}

	return 0;
}
