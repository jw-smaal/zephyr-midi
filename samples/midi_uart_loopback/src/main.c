/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Self-checking MIDI 1.0 UART hardware loopback sample.
 *
 * Requires MIDI OUT connected to MIDI IN (e.g. a MIDI cable between ports or
 * Arduino D1 jumpered to D0 on FRDM-MCXE31B). Exercises SysEx7 framing, TX
 * running status refresh, 14-bit values, System Common status cancellation,
 * Note On velocity-0 conversion, and interleaved System Real-Time preemption
 * over a real 31250-baud UART link.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-05
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/audio/midi.h>
#include <zephyr/audio/midi_msg.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#define LOOPBACK_RX_QUEUE_DEPTH       32U
#define LOOPBACK_RX_TIMEOUT_MS        1000
#define LOOPBACK_BOOT_SETTLE_MS       1000
#define LOOPBACK_INTER_TEST_SETTLE_MS 50
#define LOOPBACK_RS_BURST_COUNT       20U
#define LOOPBACK_RS_NOTE_BASE         48U
#define LOOPBACK_RS_PACE_MS           2
#define LOOPBACK_RS_IDLE_WAIT_MS      350
#define LOOPBACK_RT_PREEMPT_DELAY_MS  1
#define LOOPBACK_TEST_CHANNEL         0U
#define LOOPBACK_TEST_NOTE            60U
#define LOOPBACK_TEST_VELOCITY        100U
#define LOOPBACK_TEST_PITCH_BEND      0x3123U
#define LOOPBACK_TEST_SONG_POS        0x1234U
#define LOOPBACK_SYSEX_SHORT_LEN      4U
#define LOOPBACK_SYSEX_SIX_LEN        6U
#define LOOPBACK_SYSEX_LONG_LEN       13U
#define LOOPBACK_RT_EXPECTED_COUNT    4U

struct loopback_ctx {
	struct k_msgq rx_umps;
	struct midi_ump rx_buf[LOOPBACK_RX_QUEUE_DEPTH];
};

static void loopback_rx_packet_cb(const struct device *dev, const struct midi_ump ump,
				  void *user_data)
{
	struct loopback_ctx *ctx = (struct loopback_ctx *)user_data;

	ARG_UNUSED(dev);
	(void)k_msgq_put(&ctx->rx_umps, &ump, K_NO_WAIT);
}

static const struct midi_ops loopback_midi_ops = {
	.rx_packet_cb = loopback_rx_packet_cb,
};

static int recv_ump(struct loopback_ctx *ctx, struct midi_ump *out)
{
	int ret = k_msgq_get(&ctx->rx_umps, out, K_MSEC(LOOPBACK_RX_TIMEOUT_MS));

	if (ret != 0) {
		printk("  FAIL: timeout waiting for loopback UMP (check MIDI OUT -> IN)\n");
		return -ETIMEDOUT;
	}

	return 0;
}

static uint32_t drain_stale_rx(struct loopback_ctx *ctx)
{
	struct midi_ump discard;
	uint32_t count = 0U;

	while (k_msgq_get(&ctx->rx_umps, &discard, K_NO_WAIT) == 0) {
		count++;
	}

	return count;
}

static int verify_sysex_chunk(const struct midi_ump ump, uint8_t expected_status,
			      const uint8_t *expected_data, size_t expected_len)
{
	uint8_t unpacked[MIDI_MSG_SYSEX7_MAX_BYTES];
	int len;

	if (UMP_MT(ump) != UMP_MT_DATA_64) {
		printk("  FAIL: expected MT=3 SysEx7, got MT=0x%X (w0=0x%08X w1=0x%08X)\n",
		       (unsigned int)UMP_MT(ump), ump.data[0], ump.data[1]);
		return -EIO;
	}

	if (MIDI_MSG_SYSEX7_STATUS(ump) != expected_status) {
		printk("  FAIL: expected SysEx7 status %u, got %u (w0=0x%08X w1=0x%08X)\n",
		       expected_status, (unsigned int)MIDI_MSG_SYSEX7_STATUS(ump), ump.data[0],
		       ump.data[1]);
		return -EIO;
	}

	len = midi_msg_sysex7_unpack(ump, unpacked, sizeof(unpacked));
	if (len != (int)expected_len) {
		printk("  FAIL: expected %u SysEx bytes, got %d\n", (unsigned int)expected_len,
		       len);
		return -EIO;
	}

	if (expected_len > 0U && memcmp(unpacked, expected_data, expected_len) != 0) {
		printk("  FAIL: SysEx7 payload mismatch\n");
		return -EIO;
	}

	return 0;
}

static int run_test_sysex7(const struct device *dev, struct loopback_ctx *ctx)
{
	const uint8_t short_data[LOOPBACK_SYSEX_SHORT_LEN] = {0x7EU, 0x7FU, 0x06U, 0x01U};
	const uint8_t six_data[LOOPBACK_SYSEX_SIX_LEN] = {0x7EU, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U};
	const uint8_t long_data[LOOPBACK_SYSEX_LONG_LEN] = {
		0x7DU, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U,
		0x07U, 0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU,
	};
	struct midi_ump tx;
	struct midi_ump rx;
	int ret;

	printk("[TEST 1] SysEx7 framing (4B COMPLETE, 6B COMPLETE, 13B START/CONTINUE/END)...\n");

	/* 4-byte SysEx -> COMPLETE(4). */
	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_COMPLETE, sizeof(short_data), short_data);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send short SysEx failed (%d)\n", ret);
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, MIDI_MSG_SYSEX7_COMPLETE, short_data, sizeof(short_data));
	if (ret < 0) {
		return ret;
	}

	/* Exact 6-byte SysEx -> single COMPLETE(6), no empty END packet. */
	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_COMPLETE, sizeof(six_data), six_data);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send 6-byte SysEx failed (%d)\n", ret);
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, MIDI_MSG_SYSEX7_COMPLETE, six_data, sizeof(six_data));
	if (ret < 0) {
		return ret;
	}

	/* 13-byte SysEx -> START(6), CONTINUE(6), END(1). */
	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_START, MIDI_MSG_SYSEX7_MAX_BYTES,
				  &long_data[0]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send SysEx START failed (%d)\n", ret);
		return ret;
	}
	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_CONTINUE, MIDI_MSG_SYSEX7_MAX_BYTES,
				  &long_data[6]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send SysEx CONTINUE failed (%d)\n", ret);
		return ret;
	}
	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_END, 1U, &long_data[12]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send SysEx END failed (%d)\n", ret);
		return ret;
	}

	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, MIDI_MSG_SYSEX7_START, &long_data[0],
				 MIDI_MSG_SYSEX7_MAX_BYTES);
	if (ret < 0) {
		return ret;
	}

	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, MIDI_MSG_SYSEX7_CONTINUE, &long_data[6],
				 MIDI_MSG_SYSEX7_MAX_BYTES);
	if (ret < 0) {
		return ret;
	}

	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, MIDI_MSG_SYSEX7_END, &long_data[12], 1U);
	if (ret < 0) {
		return ret;
	}

	printk("  PASS\n");
	return 0;
}

static int run_test_running_status_and_common(const struct device *dev, struct loopback_ctx *ctx)
{
	struct midi_ump tx;
	struct midi_ump rx;
	uint16_t decoded;
	int ret;

	printk("[TEST 2] Running status (repeat=15 & 300ms timeout), 14-bit, Common, vel0...\n");

	/* 20 consecutive Note Ons exercise repeat=15 refresh on message 16. */
	for (uint8_t i = 0U; i < LOOPBACK_RS_BURST_COUNT; i++) {
		uint8_t note = (uint8_t)(LOOPBACK_RS_NOTE_BASE + i);

		tx = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, LOOPBACK_TEST_CHANNEL, note,
					     LOOPBACK_TEST_VELOCITY);
		ret = midi_send(dev, tx);
		if (ret < 0) {
			printk("  FAIL: midi_send burst[%u] failed (%d)\n", i, ret);
			return ret;
		}
		k_msleep(LOOPBACK_RS_PACE_MS);
	}

	for (uint8_t i = 0U; i < LOOPBACK_RS_BURST_COUNT; i++) {
		uint8_t expected_note = (uint8_t)(LOOPBACK_RS_NOTE_BASE + i);

		ret = recv_ump(ctx, &rx);
		if (ret < 0) {
			return ret;
		}
		if (UMP_MT(rx) != UMP_MT_MIDI1_CHANNEL_VOICE ||
		    UMP_MIDI_COMMAND(rx) != UMP_MIDI_NOTE_ON ||
		    UMP_MIDI_CHANNEL(rx) != LOOPBACK_TEST_CHANNEL ||
		    UMP_MIDI1_P1(rx) != expected_note ||
		    UMP_MIDI1_P2(rx) != LOOPBACK_TEST_VELOCITY) {
			printk("  FAIL: burst[%u] mismatch (w0=0x%08X cmd=0x%X ch=%u note=%u "
			       "vel=%u)\n",
			       i, rx.data[0], (unsigned int)UMP_MIDI_COMMAND(rx),
			       (unsigned int)UMP_MIDI_CHANNEL(rx), (unsigned int)UMP_MIDI1_P1(rx),
			       (unsigned int)UMP_MIDI1_P2(rx));
			return -EIO;
		}
	}

	/* Pause > 300 ms to trigger timeout-based TX running status refresh. */
	k_msleep(LOOPBACK_RS_IDLE_WAIT_MS);
	tx = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, LOOPBACK_TEST_CHANNEL,
				     LOOPBACK_TEST_NOTE, LOOPBACK_TEST_VELOCITY);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send post-timeout Note On failed (%d)\n", ret);
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	if (UMP_MIDI_COMMAND(rx) != UMP_MIDI_NOTE_ON || UMP_MIDI1_P1(rx) != LOOPBACK_TEST_NOTE) {
		printk("  FAIL: post-timeout Note On mismatch\n");
		return -EIO;
	}

	/* 14-bit Pitch Bend. */
	tx = midi_msg_pitch_bend(0U, LOOPBACK_TEST_CHANNEL, LOOPBACK_TEST_PITCH_BEND);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	decoded = midi_msg_14bit_decode((uint8_t)UMP_MIDI1_P1(rx), (uint8_t)UMP_MIDI1_P2(rx));
	if (UMP_MIDI_COMMAND(rx) != UMP_MIDI_PITCH_BEND || decoded != LOOPBACK_TEST_PITCH_BEND) {
		printk("  FAIL: Pitch Bend mismatch (got 0x%04X)\n", decoded);
		return -EIO;
	}

	/* Song Position Pointer (System Common cancels running status). */
	tx = midi_msg_song_position(0U, LOOPBACK_TEST_SONG_POS);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	decoded = midi_msg_14bit_decode((uint8_t)UMP_MIDI1_P1(rx), (uint8_t)UMP_MIDI1_P2(rx));
	if (UMP_MT(rx) != UMP_MT_SYS_RT_COMMON || UMP_MIDI_STATUS(rx) != UMP_SYS_SONG_POSITION ||
	    decoded != LOOPBACK_TEST_SONG_POS) {
		printk("  FAIL: Song Position mismatch (got 0x%04X)\n", decoded);
		return -EIO;
	}

	/* Note On with velocity 0 converts to Note Off on RX. */
	tx = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, LOOPBACK_TEST_CHANNEL,
				     LOOPBACK_TEST_NOTE, 0U);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	if (UMP_MIDI_COMMAND(rx) != UMP_MIDI_NOTE_OFF || UMP_MIDI1_P1(rx) != LOOPBACK_TEST_NOTE ||
	    UMP_MIDI1_P2(rx) != 0U) {
		printk("  FAIL: vel=0 Note On did not convert to Note Off (cmd=0x%X)\n",
		       (unsigned int)UMP_MIDI_COMMAND(rx));
		return -EIO;
	}

	printk("  PASS\n");
	return 0;
}

static int run_test_interleaved_realtime(const struct device *dev, struct loopback_ctx *ctx)
{
	const uint8_t sysex_data[LOOPBACK_SYSEX_LONG_LEN] = {
		0x7DU, 0x10U, 0x11U, 0x12U, 0x13U, 0x14U, 0x15U,
		0x16U, 0x17U, 0x18U, 0x19U, 0x1AU, 0x1BU,
	};
	const struct midi_ump clock_ump = UMP_SYS_RT_COMMON(0U, UMP_SYS_TIMING_CLOCK, 0U, 0U);
	uint8_t reassembled[LOOPBACK_SYSEX_LONG_LEN];
	size_t reassembled_len = 0U;
	uint8_t sysex_stage = 0U;
	uint32_t rt_count = 0U;
	bool got_note_on = false;
	bool got_note_off = false;
	struct midi_ump tx;
	struct midi_ump rx;
	int ret;

	printk("[TEST 3] Interleaved System Real-Time (0xF8) during SysEx & Note On/Off...\n");

	/* Inject Timing Clocks mid-SysEx and mid-Note-On via priority RT path. */
	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_START, MIDI_MSG_SYSEX7_MAX_BYTES,
				  &sysex_data[0]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	k_msleep(LOOPBACK_RT_PREEMPT_DELAY_MS);
	ret = midi_send(dev, clock_ump);
	if (ret < 0) {
		return ret;
	}

	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_CONTINUE, MIDI_MSG_SYSEX7_MAX_BYTES,
				  &sysex_data[6]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	k_msleep(LOOPBACK_RT_PREEMPT_DELAY_MS);
	ret = midi_send(dev, clock_ump);
	if (ret < 0) {
		return ret;
	}

	tx = midi_msg_sysex7_pack(0U, MIDI_MSG_SYSEX7_END, 1U, &sysex_data[12]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	ret = midi_send(dev, clock_ump);
	if (ret < 0) {
		return ret;
	}

	tx = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, LOOPBACK_TEST_CHANNEL,
				     LOOPBACK_TEST_NOTE, LOOPBACK_TEST_VELOCITY);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	k_msleep(LOOPBACK_RT_PREEMPT_DELAY_MS);
	ret = midi_send(dev, clock_ump);
	if (ret < 0) {
		return ret;
	}

	tx = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_OFF, LOOPBACK_TEST_CHANNEL,
				     LOOPBACK_TEST_NOTE, 0U);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}

	/* Expect 4 Timing Clocks + 3 SysEx7 packets + 1 Note On + 1 Note Off = 9 UMPs. */
	for (uint32_t i = 0U; i < 9U; i++) {
		uint8_t mt;

		ret = recv_ump(ctx, &rx);
		if (ret < 0) {
			return ret;
		}

		mt = (uint8_t)UMP_MT(rx);
		if (mt == UMP_MT_SYS_RT_COMMON && UMP_MIDI_STATUS(rx) == UMP_SYS_TIMING_CLOCK) {
			rt_count++;
		} else if (mt == UMP_MT_DATA_64) {
			uint8_t expected_status;
			uint8_t chunk[MIDI_MSG_SYSEX7_MAX_BYTES];
			int chunk_len;

			if (sysex_stage == 0U) {
				expected_status = MIDI_MSG_SYSEX7_START;
			} else if (sysex_stage == 1U) {
				expected_status = MIDI_MSG_SYSEX7_CONTINUE;
			} else if (sysex_stage == 2U) {
				expected_status = MIDI_MSG_SYSEX7_END;
			} else {
				printk("  FAIL: unexpected extra SysEx7 packet\n");
				return -EIO;
			}

			if (MIDI_MSG_SYSEX7_STATUS(rx) != expected_status) {
				printk("  FAIL: SysEx7 stage %u status mismatch\n", sysex_stage);
				return -EIO;
			}

			chunk_len = midi_msg_sysex7_unpack(rx, chunk, sizeof(chunk));
			if (chunk_len < 0 ||
			    (reassembled_len + (size_t)chunk_len) > sizeof(reassembled)) {
				printk("  FAIL: invalid SysEx7 chunk length (%d)\n", chunk_len);
				return -EIO;
			}

			memcpy(&reassembled[reassembled_len], chunk, (size_t)chunk_len);
			reassembled_len += (size_t)chunk_len;
			sysex_stage++;
		} else if (mt == UMP_MT_MIDI1_CHANNEL_VOICE) {
			uint8_t cmd = (uint8_t)UMP_MIDI_COMMAND(rx);

			if (cmd == UMP_MIDI_NOTE_ON && UMP_MIDI1_P1(rx) == LOOPBACK_TEST_NOTE &&
			    UMP_MIDI1_P2(rx) == LOOPBACK_TEST_VELOCITY) {
				got_note_on = true;
			} else if (cmd == UMP_MIDI_NOTE_OFF &&
				   UMP_MIDI1_P1(rx) == LOOPBACK_TEST_NOTE && got_note_on) {
				got_note_off = true;
			} else {
				printk("  FAIL: unexpected channel voice (w0=0x%08X cmd=0x%X "
				       "ch=%u)\n",
				       rx.data[0], cmd, (unsigned int)UMP_MIDI_CHANNEL(rx));
				return -EIO;
			}
		} else {
			printk("  FAIL: unexpected UMP MT=0x%X (w0=0x%08X w1=0x%08X)\n", mt,
			       rx.data[0], rx.data[1]);
			return -EIO;
		}
	}

	if (rt_count != LOOPBACK_RT_EXPECTED_COUNT) {
		printk("  FAIL: expected %u Timing Clocks, got %u\n", LOOPBACK_RT_EXPECTED_COUNT,
		       rt_count);
		return -EIO;
	}

	if (sysex_stage != 3U || reassembled_len != sizeof(sysex_data) ||
	    memcmp(reassembled, sysex_data, sizeof(sysex_data)) != 0) {
		printk("  FAIL: interleaved SysEx7 reassembly mismatch\n");
		return -EIO;
	}

	if (!got_note_on || !got_note_off) {
		printk("  FAIL: missing Note On/Off after interleaved clocks\n");
		return -EIO;
	}

	printk("  PASS\n");
	return 0;
}

static int run_test_overrun_stats(const struct device *dev)
{
	struct midi_stats stats;
	int ret;

	printk("[TEST 4] Buffer overrun counters...\n");

	ret = midi_get_stats(dev, &stats);
	if (ret < 0) {
		printk("  FAIL: midi_get_stats failed (%d)\n", ret);
		return ret;
	}

	if (stats.rx_overruns != 0U || stats.tx_overruns != 0U || stats.tx_rt_overruns != 0U) {
		printk("  FAIL: overruns detected (rx=%u tx=%u tx_rt=%u)\n", stats.rx_overruns,
		       stats.tx_overruns, stats.tx_rt_overruns);
		return -EIO;
	}

	printk("  PASS (rx=%u tx=%u tx_rt=%u)\n", stats.rx_overruns, stats.tx_overruns,
	       stats.tx_rt_overruns);
	return 0;
}

int main(void)
{
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
	struct loopback_ctx ctx;
	int failed = 0;
	int ret;

	if (!device_is_ready(midi_dev)) {
		printk("MIDI UART device %s is not ready\n", midi_dev->name);
		return -ENODEV;
	}

	k_msgq_init(&ctx.rx_umps, (char *)ctx.rx_buf, sizeof(struct midi_ump),
		    LOOPBACK_RX_QUEUE_DEPTH);

	ret = midi_set_ops(midi_dev, &loopback_midi_ops, &ctx);
	if (ret < 0) {
		printk("Failed to register MIDI callbacks: %d\n", ret);
		return ret;
	}

	printk("\nMIDI UART hardware loopback test on %s\n", midi_dev->name);
	printk("Connect MIDI OUT -> MIDI IN (Arduino D1 -> D0 on FRDM-MCXE31B)\n\n");

	uint32_t drained;

	k_msleep(LOOPBACK_BOOT_SETTLE_MS);
	drained = drain_stale_rx(&ctx);
	if (drained > 0U) {
		printk("Drained %u stale boot packet(s) before starting\n", drained);
	}
	(void)midi_reset_stats(midi_dev);

	if (run_test_sysex7(midi_dev, &ctx) != 0) {
		failed++;
		k_msleep(LOOPBACK_INTER_TEST_SETTLE_MS);
		(void)drain_stale_rx(&ctx);
	}
	if (run_test_running_status_and_common(midi_dev, &ctx) != 0) {
		failed++;
		k_msleep(LOOPBACK_INTER_TEST_SETTLE_MS);
		(void)drain_stale_rx(&ctx);
	}
	if (run_test_interleaved_realtime(midi_dev, &ctx) != 0) {
		failed++;
		k_msleep(LOOPBACK_INTER_TEST_SETTLE_MS);
		(void)drain_stale_rx(&ctx);
	}
	if (run_test_overrun_stats(midi_dev) != 0) {
		failed++;
	}

	printk("\nLOOPBACK SUMMARY: ");
	if (failed == 0) {
		printk("ALL 4 TESTS PASSED\n");
	} else {
		printk("%d TEST(S) FAILED\n", failed);
	}

	(void)midi_set_ops(midi_dev, NULL, NULL);

	while (true) {
		k_sleep(K_FOREVER);
	}

	return 0;
}
