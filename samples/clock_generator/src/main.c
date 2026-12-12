/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Standalone MIDI clock generator sample using Zephyr UART directly.
 *
 * Generates a steady 120.00 BPM timing clock (24 PPQN) using the decoupled
 * midi_clock_gen driver and transmits 0xF8 bytes on MIDI OUT via the standard
 * Zephyr UART API.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <errno.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/midi_clock/midi_clock_gen.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_clock_gen_sample, LOG_LEVEL_INF);

/** @brief MIDI System Real-Time Timing Clock status byte. */
#define MIDI_RT_TIMING_CLOCK	0xF8U

/** @brief Target tempo in scaled BPM (120.00 BPM). */
#define TARGET_TEMPO_SBPM	12000U

/** @brief Buffer length for formatted BPM text. */
#define BPM_STR_BUF_LEN		16U

/** @brief Main loop sleep period in milliseconds. */
#define MAIN_LOOP_SLEEP_MS	5000U

static void clock_pulse_cb(const struct device *clk_dev, void *user_data)
{
	const struct device *uart_dev = (const struct device *)user_data;

	ARG_UNUSED(clk_dev);

	uart_poll_out(uart_dev, MIDI_RT_TIMING_CLOCK);
}

int main(void)
{
	const struct device *clk_dev = DEVICE_DT_GET_ANY(zephyr_midi_clock_gen);
	const struct device *uart_dev = DEVICE_DT_GET(DT_ALIAS(midi_uart));
	char bpm_str[BPM_STR_BUF_LEN];
	int err;

	if (clk_dev == NULL) {
		LOG_ERR("No zephyr,midi-clock-gen device found in devicetree");
		return -ENODEV;
	}

	if (!device_is_ready(clk_dev)) {
		LOG_ERR("MIDI clock generator device %s is not ready",
			clk_dev->name);
		return -ENODEV;
	}

	if (!device_is_ready(uart_dev)) {
		LOG_ERR("MIDI UART device %s is not ready", uart_dev->name);
		return -ENODEV;
	}

	err = midi_clock_gen_register_callback(clk_dev, clock_pulse_cb,
					       (void *)uart_dev);
	if (err != 0) {
		LOG_ERR("Failed to register clock callback: %d", err);
		return err;
	}

	err = midi_clock_gen_start_sbpm(clk_dev, TARGET_TEMPO_SBPM);
	if (err != 0) {
		LOG_ERR("Failed to start MIDI clock generator: %d", err);
		return err;
	}

	(void)midi_clock_sbpm_to_str(midi_clock_gen_get_sbpm(clk_dev),
				     bpm_str, sizeof(bpm_str));
	LOG_INF("MIDI clock generator started at %s BPM (%u PPQN)",
		bpm_str, midi_clock_gen_get_ppqn(clk_dev));

	while (true) {
		k_msleep(MAIN_LOOP_SLEEP_MS);
	}

	return 0;
}
