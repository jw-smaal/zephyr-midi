/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Unit tests for the BLE-MIDI 1.0 (RP-052) packet codec.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-15
 */

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/audio/ble_midi.h>
#include <zephyr/ztest.h>

#define TEST_MAX_PACKETS      16U
#define TEST_NOTE_C4          60U
#define TEST_NOTE_E4          64U
#define TEST_NOTE_G4          67U
#define TEST_VEL_DEFAULT      100U
#define TEST_SONG_NUM         5U
#define TEST_TS_BASE          0x0123U
#define TEST_TS_WRAP_BEFORE   0x017EU
#define TEST_TS_WRAP_AFTER    0x0182U

struct rx_capture {
	struct midi_ump packets[TEST_MAX_PACKETS];
	uint16_t timestamps[TEST_MAX_PACKETS];
	uint32_t count;
};

static void test_rx_cb(struct midi_ump ump, uint16_t timestamp_ms, void *user_data)
{
	struct rx_capture *cap = (struct rx_capture *)user_data;

	if (cap->count < TEST_MAX_PACKETS) {
		cap->packets[cap->count] = ump;
		cap->timestamps[cap->count] = timestamp_ms;
		cap->count++;
	}
}

ZTEST(ble_midi, test_rx_single_and_multi_messages)
{
	struct ble_midi_rx rx;
	struct rx_capture cap;
	/* Single Note On @ ts = 0x0123 (high=0x02, low=0x23). */
	const uint8_t pkt1[] = {
		ble_midi_header_byte(TEST_TS_BASE),
		ble_midi_timestamp_byte(TEST_TS_BASE),
		0x90U, TEST_NOTE_C4, TEST_VEL_DEFAULT,
	};
	/* Two messages with timestampLow wrap: 0x017E -> 0x0182. */
	const uint8_t pkt2[] = {
		ble_midi_header_byte(TEST_TS_WRAP_BEFORE),
		ble_midi_timestamp_byte(TEST_TS_WRAP_BEFORE),
		0x90U, TEST_NOTE_E4, TEST_VEL_DEFAULT,
		ble_midi_timestamp_byte(TEST_TS_WRAP_AFTER),
		0x80U, TEST_NOTE_E4, 0x00U,
	};

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);

	zassert_equal(ble_midi_rx_packet(&rx, pkt1, sizeof(pkt1)), 1);
	zassert_equal(cap.count, 1U);
	zassert_equal(UMP_MT(cap.packets[0]), UMP_MT_MIDI1_CHANNEL_VOICE);
	zassert_equal(UMP_MIDI_COMMAND(cap.packets[0]), UMP_MIDI_NOTE_ON);
	zassert_equal(UMP_MIDI1_P1(cap.packets[0]), TEST_NOTE_C4);
	zassert_equal(UMP_MIDI1_P2(cap.packets[0]), TEST_VEL_DEFAULT);
	zassert_equal(cap.timestamps[0], TEST_TS_BASE);

	zassert_equal(ble_midi_rx_packet(&rx, pkt2, sizeof(pkt2)), 2);
	zassert_equal(cap.count, 3U);
	zassert_equal(UMP_MIDI_COMMAND(cap.packets[1]), UMP_MIDI_NOTE_ON);
	zassert_equal(cap.timestamps[1], TEST_TS_WRAP_BEFORE);
	zassert_equal(UMP_MIDI_COMMAND(cap.packets[2]), UMP_MIDI_NOTE_OFF);
	zassert_equal(cap.timestamps[2], TEST_TS_WRAP_AFTER);
}

ZTEST(ble_midi, test_rx_running_status_rules)
{
	struct ble_midi_rx rx;
	struct rx_capture cap;
	/*
	 * RP-052 §7 p.3-4:
	 * 1) Full Note On (C4) @ ts 10
	 * 2) Running Status Note On (E4) without new timestamp -> ts 10
	 * 3) System Common Song Select (0xF3, 5) @ ts 12 (does NOT cancel RS)
	 * 4) Running Status Note On (G4) preceded by new timestamp -> ts 15
	 */
	const uint8_t pkt[] = {
		ble_midi_header_byte(10U),
		ble_midi_timestamp_byte(10U),
		0x90U, TEST_NOTE_C4, TEST_VEL_DEFAULT,
		TEST_NOTE_E4, TEST_VEL_DEFAULT,
		ble_midi_timestamp_byte(12U),
		UMP_SYS_SONG_SELECT, TEST_SONG_NUM,
		ble_midi_timestamp_byte(15U),
		TEST_NOTE_G4, TEST_VEL_DEFAULT,
	};
	/* Next packet: running status was cancelled at end of previous packet. */
	const uint8_t bad_next[] = {
		ble_midi_header_byte(20U),
		ble_midi_timestamp_byte(20U),
		TEST_NOTE_C4, TEST_VEL_DEFAULT,
	};

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);

	zassert_equal(ble_midi_rx_packet(&rx, pkt, sizeof(pkt)), 4);
	zassert_equal(cap.count, 4U);

	zassert_equal(UMP_MIDI_COMMAND(cap.packets[0]), UMP_MIDI_NOTE_ON);
	zassert_equal(UMP_MIDI1_P1(cap.packets[0]), TEST_NOTE_C4);
	zassert_equal(cap.timestamps[0], 10U);

	zassert_equal(UMP_MIDI_COMMAND(cap.packets[1]), UMP_MIDI_NOTE_ON);
	zassert_equal(UMP_MIDI1_P1(cap.packets[1]), TEST_NOTE_E4);
	zassert_equal(cap.timestamps[1], 10U);

	zassert_equal(UMP_MT(cap.packets[2]), UMP_MT_SYS_RT_COMMON);
	zassert_equal(UMP_MIDI_STATUS(cap.packets[2]), UMP_SYS_SONG_SELECT);
	zassert_equal(UMP_MIDI1_P1(cap.packets[2]), TEST_SONG_NUM);
	zassert_equal(cap.timestamps[2], 12U);

	zassert_equal(UMP_MIDI_COMMAND(cap.packets[3]), UMP_MIDI_NOTE_ON);
	zassert_equal(UMP_MIDI1_P1(cap.packets[3]), TEST_NOTE_G4);
	zassert_equal(cap.timestamps[3], 15U);

	/* End of BLE packet cancelled running status -> data after ts is invalid. */
	zassert_equal(ble_midi_rx_packet(&rx, bad_next, sizeof(bad_next)), -EINVAL);
}

ZTEST(ble_midi, test_rx_sysex_multi_packet_and_rt)
{
	struct ble_midi_rx rx;
	struct rx_capture cap;
	uint8_t unpacked[UMP_SYSEX7_MAX_BYTES];
	/*
	 * RP-052 §8: 10-byte SysEx split across 3 BLE packets with an
	 * interleaved Timing Clock (0xF8) inside packet 2.
	 */
	const uint8_t pkt1[] = {
		ble_midi_header_byte(100U),
		ble_midi_timestamp_byte(100U),
		MIDI1_SYSEX_START, 0x7EU, 0x01U, 0x02U, 0x03U,
	};
	const uint8_t pkt2[] = {
		ble_midi_header_byte(105U),
		0x04U, 0x05U,
		ble_midi_timestamp_byte(106U),
		UMP_SYS_TIMING_CLOCK,
		0x06U, 0x07U,
	};
	const uint8_t pkt3[] = {
		ble_midi_header_byte(110U),
		0x08U, 0x09U,
		ble_midi_timestamp_byte(112U),
		MIDI1_SYSEX_END,
	};

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);

	zassert_equal(ble_midi_rx_packet(&rx, pkt1, sizeof(pkt1)), 0);
	/* Packet 2 emits SysEx7 START (6 bytes) + Timing Clock (0xF8). */
	zassert_equal(ble_midi_rx_packet(&rx, pkt2, sizeof(pkt2)), 2);
	/* Packet 3 emits SysEx7 END (remaining 4 bytes). */
	zassert_equal(ble_midi_rx_packet(&rx, pkt3, sizeof(pkt3)), 1);

	zassert_equal(cap.count, 3U);

	/*
	 * First emitted: Timing Clock @ 106 ms (arrived while bytes 1..6 were
	 * still buffered in midi1_ump_rx awaiting either a 7th byte or EOX).
	 */
	zassert_equal(UMP_MT(cap.packets[0]), UMP_MT_SYS_RT_COMMON);
	zassert_equal(UMP_MIDI_STATUS(cap.packets[0]), UMP_SYS_TIMING_CLOCK);
	zassert_equal(cap.timestamps[0], 106U);

	/* Second emitted: SysEx7 START with 6 bytes (flushed on 7th byte 0x06). */
	zassert_equal(UMP_MT(cap.packets[1]), UMP_MT_DATA_64);
	zassert_equal(UMP_SYSEX7_STATUS(cap.packets[1]), UMP_SYSEX7_START);
	zassert_equal(midi1_ump_sysex7_unpack(cap.packets[1], unpacked, sizeof(unpacked)), 6);
	zassert_equal(unpacked[0], 0x7EU);
	zassert_equal(unpacked[5], 0x05U);

	/* Third emitted: SysEx7 END with 4 bytes (6, 7, 8, 9) @ 112 ms. */
	zassert_equal(UMP_MT(cap.packets[2]), UMP_MT_DATA_64);
	zassert_equal(UMP_SYSEX7_STATUS(cap.packets[2]), UMP_SYSEX7_END);
	zassert_equal(midi1_ump_sysex7_unpack(cap.packets[2], unpacked, sizeof(unpacked)), 4);
	zassert_equal(unpacked[0], 0x06U);
	zassert_equal(unpacked[3], 0x09U);
	zassert_equal(cap.timestamps[2], 112U);
}

ZTEST(ble_midi, test_tx_encode_and_roundtrip)
{
	struct ble_midi_tx tx;
	struct ble_midi_rx rx;
	struct rx_capture cap;
	uint8_t out[BLE_MIDI_TX_MAX_PACKET_LEN];
	int len;

	const struct midi_ump note_on =
		UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 2U, TEST_NOTE_C4, TEST_VEL_DEFAULT);
	const struct midi_ump clock = UMP_SYS_RT_COMMON(0U, UMP_SYS_TIMING_CLOCK, 0U, 0U);
	const uint8_t sx_start_data[] = {0x7EU, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U};
	const uint8_t sx_cont_data[] = {0x06U, 0x07U, 0x08U, 0x09U, 0x0AU, 0x0BU};
	const uint8_t sx_end_data[] = {0x0CU, 0x0DU};
	const struct midi_ump sx_start =
		midi1_ump_sysex7_pack(0U, UMP_SYSEX7_START, sizeof(sx_start_data), sx_start_data);
	const struct midi_ump sx_cont =
		midi1_ump_sysex7_pack(0U, UMP_SYSEX7_CONTINUE, sizeof(sx_cont_data), sx_cont_data);
	const struct midi_ump sx_end =
		midi1_ump_sysex7_pack(0U, UMP_SYSEX7_END, sizeof(sx_end_data), sx_end_data);

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_tx_init(&tx), 0);
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);

	/* Channel Voice round-trip. */
	len = ble_midi_tx_encode(&tx, note_on, 500U, out, sizeof(out));
	zassert_equal(len, 5);
	zassert_equal(ble_midi_rx_packet(&rx, out, (size_t)len), 1);
	zassert_equal(cap.packets[0].data[0], note_on.data[0]);
	zassert_equal(cap.timestamps[0], 500U);

	/* Multi-packet SysEx7 with interleaved System Real-Time. */
	len = ble_midi_tx_encode(&tx, sx_start, 600U, out, sizeof(out));
	zassert_equal(len, 9);
	zassert_equal(out[2], MIDI1_SYSEX_START);
	/* 6 payload bytes buffered until 7th byte or EOX arrives. */
	zassert_equal(ble_midi_rx_packet(&rx, out, (size_t)len), 0);

	len = ble_midi_tx_encode(&tx, clock, 605U, out, sizeof(out));
	zassert_equal(len, 3);
	zassert_equal(ble_midi_rx_packet(&rx, out, (size_t)len), 1);

	len = ble_midi_tx_encode(&tx, sx_cont, 610U, out, sizeof(out));
	zassert_equal(len, 7);
	/* Continuation packet must NOT have a timestamp byte at out[1]. */
	zassert_equal(out[1], 0x06U);
	/* Byte 7 flushes sx_start; bytes 7..12 stay buffered. */
	zassert_equal(ble_midi_rx_packet(&rx, out, (size_t)len), 1);

	len = ble_midi_tx_encode(&tx, sx_end, 615U, out, sizeof(out));
	zassert_equal(len, 5);
	zassert_equal(out[len - 1], MIDI1_SYSEX_END);
	/* Byte 13 flushes sx_cont; EOX flushes sx_end. */
	zassert_equal(ble_midi_rx_packet(&rx, out, (size_t)len), 2);

	zassert_equal(cap.count, 5U);
	zassert_equal(cap.packets[1].data[0], clock.data[0]);
	zassert_equal(cap.packets[2].data[0], sx_start.data[0]);
	zassert_equal(cap.packets[2].data[1], sx_start.data[1]);
	zassert_equal(cap.packets[3].data[0], sx_cont.data[0]);
	zassert_equal(cap.packets[3].data[1], sx_cont.data[1]);
	zassert_equal(cap.packets[4].data[0], sx_end.data[0]);
	zassert_equal(cap.packets[4].data[1], sx_end.data[1]);
}

ZTEST(ble_midi, test_malformed_and_edge_cases)
{
	struct ble_midi_rx rx;
	struct ble_midi_tx tx;
	struct rx_capture cap;
	uint8_t small_buf[2];
	const uint8_t bad_header_bit7[] = {0x00U, 0x80U, 0xF8U};
	const uint8_t bad_header_bit6[] = {0xC0U, 0x80U, 0xF8U};
	const uint8_t dangling_ts[] = {0x80U, 0x80U};
	const uint8_t orphan_cont[] = {0x80U, 0x01U, 0x02U};
	const struct midi_ump note_on =
		UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, TEST_NOTE_C4, TEST_VEL_DEFAULT);

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_rx_init(NULL, 0U, true, test_rx_cb, &cap), -EINVAL);
	zassert_equal(ble_midi_tx_init(NULL), -EINVAL);
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);
	zassert_equal(ble_midi_tx_init(&tx), 0);

	zassert_equal(ble_midi_rx_packet(&rx, bad_header_bit7, sizeof(bad_header_bit7)), -EINVAL);
	zassert_equal(ble_midi_rx_packet(&rx, bad_header_bit6, sizeof(bad_header_bit6)), -EINVAL);
	zassert_equal(ble_midi_rx_packet(&rx, dangling_ts, sizeof(dangling_ts)), -EINVAL);
	zassert_equal(ble_midi_rx_packet(&rx, orphan_cont, sizeof(orphan_cont)), -EINVAL);
	zassert_equal(ble_midi_rx_packet(&rx, bad_header_bit7, 1U), -EINVAL);

	zassert_equal(ble_midi_tx_encode(&tx, note_on, 0U, small_buf, sizeof(small_buf)),
		      -ENOBUFS);
}

ZTEST(ble_midi, test_tx_coalescing_and_wrap_limit)
{
	struct ble_midi_tx tx;
	struct ble_midi_rx rx;
	struct ble_midi_tx_pkt pkt;
	struct rx_capture cap;
	uint8_t buf[64];

	const struct midi_ump n1 =
		UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, TEST_NOTE_C4, TEST_VEL_DEFAULT);
	const struct midi_ump n2 =
		UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, TEST_NOTE_E4, TEST_VEL_DEFAULT);
	const struct midi_ump n3 =
		UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, TEST_NOTE_G4, TEST_VEL_DEFAULT);

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_tx_init(&tx), 0);
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);

	ble_midi_tx_pkt_begin(&pkt, buf, sizeof(buf));
	/* 1st message @ 0x017E -> 5 bytes. */
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, n1, TEST_TS_WRAP_BEFORE), 5);
	/* 2nd message @ 0x0182 (1st wrap allowed) -> 4 bytes (no duplicate header). */
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, n2, TEST_TS_WRAP_AFTER), 4);
	/* 3rd message @ 0x0202 (2nd wrap -> must return -EAGAIN without modifying pkt). */
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, n3, 0x0202U), -EAGAIN);
	zassert_equal(pkt.len, 9U);

	/* Round-trip the coalesced 2-message packet through RX. */
	zassert_equal(ble_midi_rx_packet(&rx, pkt.buf, pkt.len), 2);
	zassert_equal(cap.count, 2U);
	zassert_equal(cap.packets[0].data[0], n1.data[0]);
	zassert_equal(cap.timestamps[0], TEST_TS_WRAP_BEFORE);
	zassert_equal(cap.packets[1].data[0], n2.data[0]);
	zassert_equal(cap.timestamps[1], TEST_TS_WRAP_AFTER);

	/* Now flush into a new packet and append n3. */
	ble_midi_tx_pkt_begin(&pkt, buf, sizeof(buf));
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, n3, 0x0202U), 5);
	zassert_equal(ble_midi_rx_packet(&rx, pkt.buf, pkt.len), 1);
	zassert_equal(cap.packets[2].data[0], n3.data[0]);
	zassert_equal(cap.timestamps[2], 0x0202U);
}

ZTEST(ble_midi, test_tx_coalesce_sysex_and_mtu_split)
{
	struct ble_midi_tx tx;
	struct ble_midi_rx rx;
	struct ble_midi_tx_pkt pkt;
	struct rx_capture cap;
	uint8_t buf[64];

	const uint8_t d1[] = {0x7EU, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U};
	const uint8_t d2[] = {0x06U, 0x07U, 0x08U, 0x09U, 0x0AU, 0x0BU};
	const uint8_t d3[] = {0x0CU, 0x0DU, 0x0EU};
	const struct midi_ump s1 = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_START, sizeof(d1), d1);
	const struct midi_ump s2 = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_CONTINUE, sizeof(d2), d2);
	const struct midi_ump s3 = midi1_ump_sysex7_pack(0U, UMP_SYSEX7_END, sizeof(d3), d3);

	memset(&cap, 0, sizeof(cap));
	zassert_equal(ble_midi_tx_init(&tx), 0);
	zassert_equal(ble_midi_rx_init(&rx, 0U, true, test_rx_cb, &cap), 0);

	/* Large MTU (64B): all 3 SysEx7 chunks coalesce into ONE BLE-MIDI packet! */
	ble_midi_tx_pkt_begin(&pkt, buf, sizeof(buf));
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s1, 100U), 9);
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s2, 100U), 6);
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s3, 101U), 5);
	/* Total: hdr(1)+ts(1)+F0(1)+15 data+ts(1)+F7(1) = 20 bytes. */
	zassert_equal(pkt.len, 20U);

	zassert_equal(ble_midi_rx_packet(&rx, pkt.buf, pkt.len), 3);
	zassert_equal(cap.count, 3U);
	zassert_equal(cap.packets[0].data[0], s1.data[0]);
	zassert_equal(cap.packets[0].data[1], s1.data[1]);
	zassert_equal(cap.packets[1].data[0], s2.data[0]);
	zassert_equal(cap.packets[1].data[1], s2.data[1]);
	zassert_equal(cap.packets[2].data[0], s3.data[0]);
	zassert_equal(cap.packets[2].data[1], s3.data[1]);

	/* Tight MTU (16B): s1(9B)+s2(6B)=15B fits, s3(5B) returns -ENOBUFS -> splits cleanly. */
	memset(&cap, 0, sizeof(cap));
	ble_midi_tx_pkt_begin(&pkt, buf, 16U);
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s1, 200U), 9);
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s2, 200U), 6);
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s3, 201U), -ENOBUFS);
	zassert_equal(ble_midi_rx_packet(&rx, pkt.buf, pkt.len), 1);

	ble_midi_tx_pkt_begin(&pkt, buf, 16U);
	zassert_equal(ble_midi_tx_pkt_append(&tx, &pkt, s3, 201U), 6);
	zassert_equal(ble_midi_rx_packet(&rx, pkt.buf, pkt.len), 2);
	zassert_equal(cap.count, 3U);
}

ZTEST_SUITE(ble_midi, NULL, NULL, NULL, NULL, NULL);
