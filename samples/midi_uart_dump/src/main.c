/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Minimal MIDI 1.0 UART raw message dump sample application.
 *
 * Prints every received MIDI 1.0 message as hexadecimal bytes on the console,
 * filtering out System Real-Time messages (0xF8 to 0xFF).
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-05
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/drivers/midi/midi1_ump.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

struct dump_ctx {
	uint32_t msg_count;
	struct midi1_ump_tx fmt_tx;
};

static bool is_realtime_ump(const struct midi_ump ump)
{
	if (UMP_MT(ump) == UMP_MT_SYS_RT_COMMON && UMP_MIDI_STATUS(ump) >= MIDI1_REALTIME_MIN) {
		return true;
	}

	return false;
}

static void dump_rx_packet_cb(const struct device *dev, const struct midi_ump ump, void *user_data)
{
	struct dump_ctx *ctx = (struct dump_ctx *)user_data;
	uint8_t wire[MIDI1_UMP_TX_MAX_BYTES];
	bool is_rt = false;
	int len;

	ARG_UNUSED(dev);

	if (is_realtime_ump(ump)) {
		return;
	}

	len = midi1_ump_tx_encode(&ctx->fmt_tx, ump, 0U, wire, sizeof(wire), &is_rt);
	if (len <= 0) {
		return;
	}

	ctx->msg_count++;
	printk("MIDI RX [%04u] (%dB):", ctx->msg_count, len);
	for (int i = 0; i < len; i++) {
		printk(" %02X", wire[i]);
	}
	printk("\n");
}

static const struct midi_ops dump_midi_ops = {
	.rx_packet_cb = dump_rx_packet_cb,
};

int main(void)
{
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
	struct dump_ctx ctx;
	int ret;

	ctx.msg_count = 0U;
	midi1_ump_tx_init(&ctx.fmt_tx, NULL);

	if (!device_is_ready(midi_dev)) {
		printk("MIDI UART device %s is not ready\n", midi_dev->name);
		return -ENODEV;
	}

	ret = midi_set_ops(midi_dev, &dump_midi_ops, &ctx);
	if (ret < 0) {
		printk("Failed to register MIDI callbacks: %d\n", ret);
		return ret;
	}

	printk("MIDI UART raw dump ready on %s (real-time filtered)\n", midi_dev->name);

	while (true) {
		(void)midi_process(midi_dev, K_FOREVER);
	}

	return 0;
}
