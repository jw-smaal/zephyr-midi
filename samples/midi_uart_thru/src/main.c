/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Minimal MIDI 1.0 UART thru sample application.
 *
 * Demonstrates ROM-resident callback registration with ``user_data``,
 * UMP-based transmission via ``midi_send()``, and blocking ``K_FOREVER``
 * reception via ``midi_process()``.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-05
 */

#include <errno.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_uart_thru, LOG_LEVEL_INF);

struct thru_ctx {
	uint32_t rx_count;
	uint32_t tx_error_count;
};

static void thru_rx_packet_cb(const struct device *dev, const struct midi_ump ump, void *user_data)
{
	struct thru_ctx *ctx = (struct thru_ctx *)user_data;
	int ret;

	ctx->rx_count++;
	ret = midi_send(dev, ump);
	if (ret < 0) {
		ctx->tx_error_count++;
		LOG_WRN("Failed to forward UMP (MT=0x%X): %d", UMP_MT(ump), ret);
	}
}

static const struct midi_ops thru_midi_ops = {
	.rx_packet_cb = thru_rx_packet_cb,
};

int main(void)
{
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
	struct thru_ctx ctx = {0};
	int ret;

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("MIDI UART device %s is not ready", midi_dev->name);
		return -ENODEV;
	}

	ret = midi_set_ops(midi_dev, &thru_midi_ops, &ctx);
	if (ret < 0) {
		LOG_ERR("Failed to register MIDI callbacks: %d", ret);
		return ret;
	}

	LOG_INF("MIDI UART thru ready on %s", midi_dev->name);

	if (IS_ENABLED(CONFIG_MIDI_UART_RX_THREAD)) {
		while (true) {
			k_sleep(K_FOREVER);
		}
	} else {
		while (true) {
			(void)midi_process(midi_dev, K_FOREVER);
		}
	}

	return 0;
}
