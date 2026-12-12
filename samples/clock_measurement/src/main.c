/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Standalone MIDI clock measurement sample using Zephyr UART directly.
 *
 * Receives incoming 0xF8 timing clock bytes on MIDI IN via interrupt-driven
 * UART, timestamps each pulse with the decoupled midi_clock_meas driver, and
 * logs the measured tempo when it changes.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/drivers/midi_clock/midi_clock_meas.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_clock_meas_sample, LOG_LEVEL_INF);

/** @brief MIDI System Real-Time Timing Clock status byte. */
#define MIDI_RT_TIMING_CLOCK	0xF8U

/** @brief Temporary UART RX FIFO read buffer size in bytes. */
#define UART_RX_BUF_LEN		16U

/** @brief Buffer length for formatted BPM text. */
#define BPM_STR_BUF_LEN		16U

/** @brief Polling interval for tempo logging in milliseconds. */
#define TEMPO_POLL_INTERVAL_MS	250U

static void midi_uart_rx_isr(const struct device *uart_dev, void *user_data)
{
	const struct device *meas_dev = (const struct device *)user_data;
	uint8_t rx_buf[UART_RX_BUF_LEN];
	int rx_len;
	int i;

	uart_irq_update(uart_dev);

	while (uart_irq_rx_ready(uart_dev) > 0) {
		rx_len = uart_fifo_read(uart_dev, rx_buf, sizeof(rx_buf));
		if (rx_len <= 0) {
			break;
		}

		for (i = 0; i < rx_len; i++) {
			if (rx_buf[i] == MIDI_RT_TIMING_CLOCK) {
				midi_clock_meas_pulse(meas_dev);
			}
		}
	}
}

int main(void)
{
	const struct device *meas_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_meas);
	const struct device *uart_dev = DEVICE_DT_GET(DT_ALIAS(midi_uart));
	char bpm_str[BPM_STR_BUF_LEN];
	uint16_t last_sbpm = 0U;
	int err;

	if (meas_dev == NULL) {
		LOG_ERR("No zephyr,midi-clock-meas device found in devicetree");
		return -ENODEV;
	}

	if (!device_is_ready(meas_dev)) {
		LOG_ERR("MIDI clock measurement device %s is not ready",
			meas_dev->name);
		return -ENODEV;
	}

	if (!device_is_ready(uart_dev)) {
		LOG_ERR("MIDI UART device %s is not ready", uart_dev->name);
		return -ENODEV;
	}

	err = uart_irq_callback_user_data_set(uart_dev, midi_uart_rx_isr,
					      (void *)meas_dev);
	if (err != 0) {
		LOG_ERR("Failed to set UART RX callback: %d", err);
		return err;
	}

	uart_irq_rx_enable(uart_dev);
	LOG_INF("Listening for incoming MIDI clock pulses (%u PPQN)",
		midi_clock_meas_get_ppqn(meas_dev));

	while (true) {
		if (midi_clock_meas_is_valid(meas_dev)) {
			uint16_t current_sbpm =
				midi_clock_meas_get_sbpm(meas_dev);

			if (current_sbpm != last_sbpm) {
				(void)midi_clock_sbpm_to_str(
					current_sbpm, bpm_str,
					sizeof(bpm_str));
				LOG_INF("Measured incoming clock: %s BPM",
					bpm_str);
				last_sbpm = current_sbpm;
			}
		}

		k_msleep(TEMPO_POLL_INTERVAL_MS);
	}

	return 0;
}
