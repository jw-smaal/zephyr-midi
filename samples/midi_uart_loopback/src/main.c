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
#include <zephyr/audio/midi1_ump.h>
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
#define LOOPBACK_STRESS_SYSEX_LEN     512U
#define LOOPBACK_STRESS_RT_PERIOD_MS  10
#define LOOPBACK_STRESS_RETRY_MS      2
#define LOOPBACK_STRESS_MAX_LAT_US    2500U
#define LOOPBACK_SYSEX_MFG_EDU        0x7DU
#define LOOPBACK_MIDI_DATA_MASK       0x7FU

struct loopback_ctx {
	struct k_msgq rx_umps;
	struct midi_ump rx_buf[LOOPBACK_RX_QUEUE_DEPTH];
	const struct device *midi_dev;
	bool stress_active;
	volatile uint32_t rt_tx_cycle;
	volatile uint32_t rt_sent;
	volatile uint32_t rt_send_errors;
	uint32_t rt_lat_min_us;
	uint32_t rt_lat_max_us;
};

static void loopback_rx_packet_cb(const struct device *dev, const struct midi_ump ump,
				  void *user_data)
{
	struct loopback_ctx *ctx = (struct loopback_ctx *)user_data;

	ARG_UNUSED(dev);

	if (ctx->stress_active && UMP_MT(ump) == UMP_MT_SYS_RT_COMMON &&
	    UMP_MIDI_STATUS(ump) == UMP_SYS_TIMING_CLOCK) {
		uint32_t elapsed_cyc = k_cycle_get_32() - ctx->rt_tx_cycle;
		uint32_t elapsed_us = k_cyc_to_us_near32(elapsed_cyc);

		if (elapsed_us < ctx->rt_lat_min_us) {
			ctx->rt_lat_min_us = elapsed_us;
		}
		if (elapsed_us > ctx->rt_lat_max_us) {
			ctx->rt_lat_max_us = elapsed_us;
		}
	}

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
	uint8_t unpacked[UMP_SYSEX7_MAX_BYTES];
	int len;

	if (UMP_MT(ump) != UMP_MT_DATA_64) {
		printk("  FAIL: expected MT=3 SysEx7, got MT=0x%X (w0=0x%08X w1=0x%08X)\n",
		       (unsigned int)UMP_MT(ump), ump.data[0], ump.data[1]);
		return -EIO;
	}

	if (UMP_SYSEX7_STATUS(ump) != expected_status) {
		printk("  FAIL: expected SysEx7 status %u, got %u (w0=0x%08X w1=0x%08X)\n",
		       expected_status, (unsigned int)UMP_SYSEX7_STATUS(ump), ump.data[0],
		       ump.data[1]);
		return -EIO;
	}

	len = midi1_ump_sysex7_unpack(ump, unpacked, sizeof(unpacked));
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
	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_COMPLETE, sizeof(short_data), short_data);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send short SysEx failed (%d)\n", ret);
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, UMP_SYSEX7_COMPLETE, short_data, sizeof(short_data));
	if (ret < 0) {
		return ret;
	}

	/* Exact 6-byte SysEx -> single COMPLETE(6), no empty END packet. */
	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_COMPLETE, sizeof(six_data), six_data);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send 6-byte SysEx failed (%d)\n", ret);
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, UMP_SYSEX7_COMPLETE, six_data, sizeof(six_data));
	if (ret < 0) {
		return ret;
	}

	/* 13-byte SysEx -> START(6), CONTINUE(6), END(1). */
	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_START, UMP_SYSEX7_MAX_BYTES,
				  &long_data[0]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send SysEx START failed (%d)\n", ret);
		return ret;
	}
	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_CONTINUE, UMP_SYSEX7_MAX_BYTES,
				  &long_data[6]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send SysEx CONTINUE failed (%d)\n", ret);
		return ret;
	}
	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_END, 1U, &long_data[12]);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		printk("  FAIL: midi_send SysEx END failed (%d)\n", ret);
		return ret;
	}

	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, UMP_SYSEX7_START, &long_data[0],
				 UMP_SYSEX7_MAX_BYTES);
	if (ret < 0) {
		return ret;
	}

	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, UMP_SYSEX7_CONTINUE, &long_data[6],
				 UMP_SYSEX7_MAX_BYTES);
	if (ret < 0) {
		return ret;
	}

	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	ret = verify_sysex_chunk(rx, UMP_SYSEX7_END, &long_data[12], 1U);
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
	tx = ump_midi1_pitch_bend(0U, LOOPBACK_TEST_CHANNEL, LOOPBACK_TEST_PITCH_BEND);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	decoded = ump_midi1_14bit_decode((uint8_t)UMP_MIDI1_P1(rx), (uint8_t)UMP_MIDI1_P2(rx));
	if (UMP_MIDI_COMMAND(rx) != UMP_MIDI_PITCH_BEND || decoded != LOOPBACK_TEST_PITCH_BEND) {
		printk("  FAIL: Pitch Bend mismatch (got 0x%04X)\n", decoded);
		return -EIO;
	}

	/* Song Position Pointer (System Common cancels running status). */
	tx = ump_sys_song_position(0U, LOOPBACK_TEST_SONG_POS);
	ret = midi_send(dev, tx);
	if (ret < 0) {
		return ret;
	}
	ret = recv_ump(ctx, &rx);
	if (ret < 0) {
		return ret;
	}
	decoded = ump_midi1_14bit_decode((uint8_t)UMP_MIDI1_P1(rx), (uint8_t)UMP_MIDI1_P2(rx));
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
	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_START, UMP_SYSEX7_MAX_BYTES,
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

	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_CONTINUE, UMP_SYSEX7_MAX_BYTES,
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

	tx = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_END, 1U, &sysex_data[12]);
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
			uint8_t chunk[UMP_SYSEX7_MAX_BYTES];
			int chunk_len;

			if (sysex_stage == 0U) {
				expected_status = UMP_SYSEX7_START;
			} else if (sysex_stage == 1U) {
				expected_status = UMP_SYSEX7_CONTINUE;
			} else if (sysex_stage == 2U) {
				expected_status = UMP_SYSEX7_END;
			} else {
				printk("  FAIL: unexpected extra SysEx7 packet\n");
				return -EIO;
			}

			if (UMP_SYSEX7_STATUS(rx) != expected_status) {
				printk("  FAIL: SysEx7 stage %u status mismatch\n", sysex_stage);
				return -EIO;
			}

			chunk_len = midi1_ump_sysex7_unpack(rx, chunk, sizeof(chunk));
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

static uint8_t stress_expected_byte(size_t offset)
{
	if (offset == 0U) {
		return LOOPBACK_SYSEX_MFG_EDU;
	}

	return (uint8_t)(offset & LOOPBACK_MIDI_DATA_MASK);
}

static void stress_rt_timer_cb(struct k_timer *timer)
{
	struct loopback_ctx *ctx = (struct loopback_ctx *)k_timer_user_data_get(timer);
	const struct midi_ump clock_ump = UMP_SYS_RT_COMMON(0U, UMP_SYS_TIMING_CLOCK, 0U, 0U);
	int ret;

	ctx->rt_tx_cycle = k_cycle_get_32();
	ret = midi_send(ctx->midi_dev, clock_ump);
	if (ret == 0) {
		ctx->rt_sent++;
	} else {
		ctx->rt_send_errors++;
	}
}

static int process_stress_ump(const struct midi_ump ump, size_t *rx_offset, uint32_t *rt_rx,
			      bool *got_end)
{
	uint8_t mt = (uint8_t)UMP_MT(ump);

	if (mt == UMP_MT_SYS_RT_COMMON && UMP_MIDI_STATUS(ump) == UMP_SYS_TIMING_CLOCK) {
		(*rt_rx)++;
		return 0;
	}

	if (mt == UMP_MT_DATA_64) {
		uint8_t expected_status;
		uint8_t chunk[UMP_SYSEX7_MAX_BYTES];
		int chunk_len;

		if (*rx_offset == 0U) {
			expected_status = UMP_SYSEX7_START;
		} else if ((*rx_offset + UMP_SYSEX7_MAX_BYTES) < LOOPBACK_STRESS_SYSEX_LEN) {
			expected_status = UMP_SYSEX7_CONTINUE;
		} else {
			expected_status = UMP_SYSEX7_END;
		}

		if (UMP_SYSEX7_STATUS(ump) != expected_status) {
			printk("  FAIL: stress SysEx7 status mismatch at offset %u (got %u, "
			       "expected %u)\n",
			       (unsigned int)*rx_offset, (unsigned int)UMP_SYSEX7_STATUS(ump),
			       expected_status);
			return -EIO;
		}

		chunk_len = midi1_ump_sysex7_unpack(ump, chunk, sizeof(chunk));
		if (chunk_len < 0 || (*rx_offset + (size_t)chunk_len) > LOOPBACK_STRESS_SYSEX_LEN) {
			printk("  FAIL: invalid stress SysEx7 chunk len %d at offset %u\n",
			       chunk_len, (unsigned int)*rx_offset);
			return -EIO;
		}

		for (int i = 0; i < chunk_len; i++) {
			uint8_t expected = stress_expected_byte(*rx_offset + (size_t)i);

			if (chunk[i] != expected) {
				printk("  FAIL: stress payload mismatch at byte %u (got 0x%02X, "
				       "expected 0x%02X)\n",
				       (unsigned int)(*rx_offset + (size_t)i), chunk[i],
				       expected);
				return -EIO;
			}
		}

		*rx_offset += (size_t)chunk_len;
		if (expected_status == UMP_SYSEX7_END) {
			*got_end = true;
		}
		return 0;
	}

	printk("  FAIL: unexpected UMP during stress (MT=0x%X w0=0x%08X)\n", mt, ump.data[0]);
	return -EIO;
}

static int drain_stress_rx_nonblock(struct loopback_ctx *ctx, size_t *rx_offset, uint32_t *rt_rx,
				    bool *got_end)
{
	struct midi_ump rx;

	while (k_msgq_get(&ctx->rx_umps, &rx, K_NO_WAIT) == 0) {
		int ret = process_stress_ump(rx, rx_offset, rt_rx, got_end);

		if (ret < 0) {
			return ret;
		}
	}

	return 0;
}

static int run_test_stress_sysex_and_rt(const struct device *dev, struct loopback_ctx *ctx)
{
	struct k_timer rt_timer;
	struct midi_stats stats;
	size_t tx_offset = 0U;
	size_t rx_offset = 0U;
	uint32_t rt_rx = 0U;
	uint32_t tx_retries = 0U;
	bool got_end = false;
	int ret = 0;

	printk("[TEST 5] %uB SysEx saturation + ISR 0xF8 preemption & latency...\n",
	       LOOPBACK_STRESS_SYSEX_LEN);

	(void)midi_reset_stats(dev);
	ctx->rt_sent = 0U;
	ctx->rt_send_errors = 0U;
	ctx->rt_lat_min_us = UINT32_MAX;
	ctx->rt_lat_max_us = 0U;
	ctx->stress_active = true;

	k_timer_init(&rt_timer, stress_rt_timer_cb, NULL);
	k_timer_user_data_set(&rt_timer, ctx);
	k_timer_start(&rt_timer, K_MSEC(LOOPBACK_STRESS_RT_PERIOD_MS),
		      K_MSEC(LOOPBACK_STRESS_RT_PERIOD_MS));

	while (tx_offset < LOOPBACK_STRESS_SYSEX_LEN) {
		uint8_t chunk[UMP_SYSEX7_MAX_BYTES];
		size_t remaining = LOOPBACK_STRESS_SYSEX_LEN - tx_offset;
		size_t chunk_len;
		uint8_t status;
		struct midi_ump tx;

		if (remaining > UMP_SYSEX7_MAX_BYTES) {
			chunk_len = UMP_SYSEX7_MAX_BYTES;
		} else {
			chunk_len = remaining;
		}

		if (tx_offset == 0U) {
			status = UMP_SYSEX7_START;
		} else if (remaining > UMP_SYSEX7_MAX_BYTES) {
			status = UMP_SYSEX7_CONTINUE;
		} else {
			status = UMP_SYSEX7_END;
		}

		for (size_t i = 0U; i < chunk_len; i++) {
			chunk[i] = stress_expected_byte(tx_offset + i);
		}

		tx = midi1_ump_sysex7_pack(0U, status, chunk_len, chunk);

		while (true) {
			ret = midi_send(dev, tx);
			if (ret == 0) {
				break;
			}
			if (ret != -ENOBUFS) {
				printk("  FAIL: midi_send stress chunk failed (%d)\n", ret);
				goto cleanup;
			}
			tx_retries++;
			ret = drain_stress_rx_nonblock(ctx, &rx_offset, &rt_rx, &got_end);
			if (ret < 0) {
				goto cleanup;
			}
			k_msleep(LOOPBACK_STRESS_RETRY_MS);
		}

		tx_offset += chunk_len;
		ret = drain_stress_rx_nonblock(ctx, &rx_offset, &rt_rx, &got_end);
		if (ret < 0) {
			goto cleanup;
		}
	}

	k_timer_stop(&rt_timer);

	while (!got_end || rt_rx < ctx->rt_sent) {
		struct midi_ump rx;

		ret = recv_ump(ctx, &rx);
		if (ret < 0) {
			goto cleanup;
		}
		ret = process_stress_ump(rx, &rx_offset, &rt_rx, &got_end);
		if (ret < 0) {
			goto cleanup;
		}
	}

	ctx->stress_active = false;

	if (rx_offset != LOOPBACK_STRESS_SYSEX_LEN) {
		printk("  FAIL: received %u/%u SysEx bytes\n", (unsigned int)rx_offset,
		       LOOPBACK_STRESS_SYSEX_LEN);
		return -EIO;
	}

	if (ctx->rt_send_errors != 0U || ctx->rt_sent == 0U || rt_rx != ctx->rt_sent) {
		printk("  FAIL: RT clocks sent=%u rx=%u errors=%u\n", ctx->rt_sent, rt_rx,
		       ctx->rt_send_errors);
		return -EIO;
	}

	if (ctx->rt_lat_max_us > LOOPBACK_STRESS_MAX_LAT_US) {
		printk("  FAIL: RT latency %uus exceeded limit %uus\n", ctx->rt_lat_max_us,
		       LOOPBACK_STRESS_MAX_LAT_US);
		return -EIO;
	}

	ret = midi_get_stats(dev, &stats);
	if (ret < 0) {
		printk("  FAIL: midi_get_stats failed (%d)\n", ret);
		return ret;
	}

	if (stats.rx_overruns != 0U || stats.tx_rt_overruns != 0U ||
	    stats.tx_overruns != tx_retries) {
		printk("  FAIL: unexpected overruns (rx=%u tx=%u retries=%u tx_rt=%u)\n",
		       stats.rx_overruns, stats.tx_overruns, tx_retries, stats.tx_rt_overruns);
		return -EIO;
	}

	printk("  PASS (sysex=%uB, rt=%u, lat=%u..%uus, tx_retries=%u)\n",
	       (unsigned int)rx_offset, rt_rx, ctx->rt_lat_min_us, ctx->rt_lat_max_us,
	       tx_retries);
	return 0;

cleanup:
	k_timer_stop(&rt_timer);
	ctx->stress_active = false;
	return ret;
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

	memset(&ctx, 0, sizeof(ctx));
	ctx.midi_dev = midi_dev;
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
	if (run_test_stress_sysex_and_rt(midi_dev, &ctx) != 0) {
		failed++;
		k_msleep(LOOPBACK_INTER_TEST_SETTLE_MS);
		(void)drain_stale_rx(&ctx);
	}

	printk("\nLOOPBACK SUMMARY: ");
	if (failed == 0) {
		printk("ALL 5 TESTS PASSED\n");
	} else {
		printk("%d TEST(S) FAILED\n", failed);
	}

	(void)midi_set_ops(midi_dev, NULL, NULL);

	while (true) {
		k_sleep(K_FOREVER);
	}

	return 0;
}
