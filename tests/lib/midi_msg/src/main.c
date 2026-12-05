/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Standalone unit tests for MIDI UMP message builders and dispatcher.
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
#include <zephyr/ztest.h>

#define TEST_GROUP        4U
#define TEST_CHANNEL      7U
#define TEST_NOTE         60U
#define TEST_VELOCITY     112U
#define TEST_CONTROLLER   74U
#define TEST_CC_VALUE     96U
#define TEST_PROGRAM      42U
#define TEST_PRESSURE     88U
#define TEST_SONG_POS     0x1234U
#define TEST_SONG_SELECT  19U
#define TEST_MTC_DATA     0x3AU
#define TEST_PITCH_CUSTOM 0x3123U

struct test_capture {
	uint32_t note_on_count;
	uint32_t note_off_count;
	uint32_t poly_at_count;
	uint32_t cc_count;
	uint32_t pc_count;
	uint32_t chan_at_count;
	uint32_t pitch_bend_count;
	uint32_t mtc_count;
	uint32_t song_pos_count;
	uint32_t song_sel_count;
	uint32_t tune_req_count;
	uint32_t rt_count;
	uint32_t sysex_count;
	uint32_t unhandled_count;

	uint8_t last_group;
	uint8_t last_channel;
	uint8_t last_p1;
	uint8_t last_p2;
	uint16_t last_u16;
	uint8_t last_status;
	uint8_t last_sysex[MIDI_MSG_SYSEX7_MAX_BYTES];
	size_t last_sysex_len;
	struct midi_ump last_unhandled;
};

static void on_note_on(uint8_t group, uint8_t ch, uint8_t note, uint8_t vel, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->note_on_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_p1 = note;
	cap->last_p2 = vel;
}

static void on_note_off(uint8_t group, uint8_t ch, uint8_t note, uint8_t vel, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->note_off_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_p1 = note;
	cap->last_p2 = vel;
}

static void on_poly_at(uint8_t group, uint8_t ch, uint8_t note, uint8_t pressure, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->poly_at_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_p1 = note;
	cap->last_p2 = pressure;
}

static void on_cc(uint8_t group, uint8_t ch, uint8_t controller, uint8_t value, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->cc_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_p1 = controller;
	cap->last_p2 = value;
}

static void on_pc(uint8_t group, uint8_t ch, uint8_t program, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->pc_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_p1 = program;
}

static void on_chan_at(uint8_t group, uint8_t ch, uint8_t pressure, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->chan_at_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_p1 = pressure;
}

static void on_pitch_bend(uint8_t group, uint8_t ch, uint16_t value, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->pitch_bend_count++;
	cap->last_group = group;
	cap->last_channel = ch;
	cap->last_u16 = value;
}

static void on_mtc(uint8_t group, uint8_t data, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->mtc_count++;
	cap->last_group = group;
	cap->last_p1 = data;
}

static void on_song_pos(uint8_t group, uint16_t position, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->song_pos_count++;
	cap->last_group = group;
	cap->last_u16 = position;
}

static void on_song_sel(uint8_t group, uint8_t song, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->song_sel_count++;
	cap->last_group = group;
	cap->last_p1 = song;
}

static void on_tune_req(uint8_t group, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->tune_req_count++;
	cap->last_group = group;
}

static void on_realtime(uint8_t group, uint8_t status, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->rt_count++;
	cap->last_group = group;
	cap->last_status = status;
}

static void on_sysex7(uint8_t group, uint8_t status, const uint8_t *data, size_t len,
		      void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->sysex_count++;
	cap->last_group = group;
	cap->last_status = status;
	cap->last_sysex_len = len;
	if (len > 0U && len <= sizeof(cap->last_sysex)) {
		memcpy(cap->last_sysex, data, len);
	}
}

static void on_unhandled(const struct midi_ump ump, void *user_data)
{
	struct test_capture *cap = (struct test_capture *)user_data;

	cap->unhandled_count++;
	cap->last_unhandled = ump;
}

static const struct midi_msg_callbacks full_cbs = {
	.note_on = on_note_on,
	.note_off = on_note_off,
	.poly_aftertouch = on_poly_at,
	.control_change = on_cc,
	.program_change = on_pc,
	.channel_aftertouch = on_chan_at,
	.pitch_bend = on_pitch_bend,
	.mtc_quarter_frame = on_mtc,
	.song_position = on_song_pos,
	.song_select = on_song_sel,
	.tune_request = on_tune_req,
	.realtime = on_realtime,
	.sysex7 = on_sysex7,
	.unhandled_ump = on_unhandled,
};

ZTEST(midi_msg, test_channel_voice_dispatch)
{
	struct test_capture cap;
	struct midi_ump ump;

	memset(&cap, 0, sizeof(cap));

	ump = UMP_MIDI1_CHANNEL_VOICE(TEST_GROUP, UMP_MIDI_NOTE_ON, TEST_CHANNEL, TEST_NOTE,
				      TEST_VELOCITY);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.note_on_count, 1U);
	zassert_equal(cap.last_group, TEST_GROUP);
	zassert_equal(cap.last_channel, TEST_CHANNEL);
	zassert_equal(cap.last_p1, TEST_NOTE);
	zassert_equal(cap.last_p2, TEST_VELOCITY);

	ump = UMP_MIDI1_CHANNEL_VOICE(TEST_GROUP, UMP_MIDI_NOTE_OFF, TEST_CHANNEL, TEST_NOTE,
				      0x20U);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.note_off_count, 1U);
	zassert_equal(cap.last_p1, TEST_NOTE);
	zassert_equal(cap.last_p2, 0x20U);

	ump = UMP_MIDI1_CHANNEL_VOICE(TEST_GROUP, UMP_MIDI_AFTERTOUCH, TEST_CHANNEL, TEST_NOTE,
				      TEST_PRESSURE);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.poly_at_count, 1U);
	zassert_equal(cap.last_p1, TEST_NOTE);
	zassert_equal(cap.last_p2, TEST_PRESSURE);

	ump = UMP_MIDI1_CHANNEL_VOICE(TEST_GROUP, UMP_MIDI_CONTROL_CHANGE, TEST_CHANNEL,
				      TEST_CONTROLLER, TEST_CC_VALUE);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.cc_count, 1U);
	zassert_equal(cap.last_p1, TEST_CONTROLLER);
	zassert_equal(cap.last_p2, TEST_CC_VALUE);

	ump = UMP_MIDI1_CHANNEL_VOICE(TEST_GROUP, UMP_MIDI_PROGRAM_CHANGE, TEST_CHANNEL,
				      TEST_PROGRAM, 0U);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.pc_count, 1U);
	zassert_equal(cap.last_p1, TEST_PROGRAM);

	ump = UMP_MIDI1_CHANNEL_VOICE(TEST_GROUP, UMP_MIDI_CHAN_AFTERTOUCH, TEST_CHANNEL,
				      TEST_PRESSURE, 0U);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.chan_at_count, 1U);
	zassert_equal(cap.last_p1, TEST_PRESSURE);

	ump = midi_msg_pitch_bend(TEST_GROUP, TEST_CHANNEL, MIDI_MSG_PITCH_BEND_CENTER);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.pitch_bend_count, 1U);
	zassert_equal(cap.last_u16, MIDI_MSG_PITCH_BEND_CENTER);

	ump = midi_msg_pitch_bend(TEST_GROUP, TEST_CHANNEL, TEST_PITCH_CUSTOM);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.pitch_bend_count, 2U);
	zassert_equal(cap.last_u16, TEST_PITCH_CUSTOM);
	zassert_equal(cap.unhandled_count, 0U);
}

ZTEST(midi_msg, test_system_common_and_realtime_dispatch)
{
	struct test_capture cap;
	struct midi_ump ump;
	const uint8_t expected_rt[] = {
		UMP_SYS_TIMING_CLOCK, UMP_SYS_START,          UMP_SYS_CONTINUE,
		UMP_SYS_STOP,         UMP_SYS_ACTIVE_SENSING, UMP_SYS_RESET,
	};

	memset(&cap, 0, sizeof(cap));

	ump = UMP_SYS_RT_COMMON(TEST_GROUP, UMP_SYS_MIDI_TIME_CODE, TEST_MTC_DATA, 0U);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.mtc_count, 1U);
	zassert_equal(cap.last_group, TEST_GROUP);
	zassert_equal(cap.last_p1, TEST_MTC_DATA);

	ump = midi_msg_song_position(TEST_GROUP, TEST_SONG_POS);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.song_pos_count, 1U);
	zassert_equal(cap.last_u16, TEST_SONG_POS);

	ump = UMP_SYS_RT_COMMON(TEST_GROUP, UMP_SYS_SONG_SELECT, TEST_SONG_SELECT, 0U);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.song_sel_count, 1U);
	zassert_equal(cap.last_p1, TEST_SONG_SELECT);

	ump = UMP_SYS_RT_COMMON(TEST_GROUP, UMP_SYS_TUNE_REQUEST, 0U, 0U);
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.tune_req_count, 1U);

	for (size_t i = 0U; i < ARRAY_SIZE(expected_rt); i++) {
		ump = UMP_SYS_RT_COMMON(TEST_GROUP, expected_rt[i], 0U, 0U);
		zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
		zassert_equal(cap.rt_count, (uint32_t)(i + 1U));
		zassert_equal(cap.last_group, TEST_GROUP);
		zassert_equal(cap.last_status, expected_rt[i]);
	}

	zassert_equal(cap.unhandled_count, 0U);
}

ZTEST(midi_msg, test_sysex7_pack_unpack_and_dispatch)
{
	struct test_capture cap;
	const uint8_t payload[6] = {0x7EU, 0x7FU, 0x06U, 0x01U, 0x02U, 0x03U};
	uint8_t out[MIDI_MSG_SYSEX7_MAX_BYTES];
	struct midi_ump ump;

	memset(&cap, 0, sizeof(cap));

	/* Empty payload with NULL pointer packs as count 0. */
	ump = midi_msg_sysex7_pack(TEST_GROUP, MIDI_MSG_SYSEX7_COMPLETE, 4U, NULL);
	zassert_equal(MIDI_MSG_SYSEX7_NUM_BYTES(ump), 0U);
	zassert_equal(midi_msg_sysex7_unpack(ump, NULL, 0U), 0);

	/* Count above 6 is clamped to 6. */
	ump = midi_msg_sysex7_pack(TEST_GROUP, MIDI_MSG_SYSEX7_COMPLETE, 9U, payload);
	zassert_equal(MIDI_MSG_SYSEX7_NUM_BYTES(ump), MIDI_MSG_SYSEX7_MAX_BYTES);
	zassert_equal(midi_msg_sysex7_unpack(ump, out, sizeof(out)), 6);
	zassert_mem_equal(out, payload, sizeof(payload));

	/* Unpack error paths. */
	zassert_equal(midi_msg_sysex7_unpack(ump, NULL, sizeof(out)), -EINVAL);
	zassert_equal(midi_msg_sysex7_unpack(ump, out, 3U), -ENOBUFS);
	{
		struct midi_ump note = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, 60U, 100U);

		zassert_equal(midi_msg_sysex7_unpack(note, out, sizeof(out)), -EINVAL);
	}

	/* Dispatch SysEx7 packet. */
	zassert_equal(midi_msg_dispatch(&full_cbs, ump, &cap), 0);
	zassert_equal(cap.sysex_count, 1U);
	zassert_equal(cap.last_group, TEST_GROUP);
	zassert_equal(cap.last_status, MIDI_MSG_SYSEX7_COMPLETE);
	zassert_equal(cap.last_sysex_len, 6U);
	zassert_mem_equal(cap.last_sysex, payload, sizeof(payload));
}

ZTEST(midi_msg, test_unhandled_fallback_and_sparse_callbacks)
{
	static const struct midi_msg_callbacks sparse_cbs = {
		.note_on = on_note_on,
		.unhandled_ump = on_unhandled,
	};
	static const struct midi_msg_callbacks empty_cbs = {0};
	struct test_capture cap;
	struct midi_ump ump;
	struct midi_ump stream_ump = {.data = {(uint32_t)UMP_MT_UMP_STREAM << 28U, 0U, 0U, 0U}};
	struct midi_ump midi2_ump = {
		.data = {(uint32_t)UMP_MT_MIDI2_CHANNEL_VOICE << 28U, 0U, 0U, 0U}};
	struct midi_ump other_data64 = {
		.data = {((uint32_t)UMP_MT_DATA_64 << 28U) | (0x0AU << 20U), 0U, 0U, 0U}};

	memset(&cap, 0, sizeof(cap));

	/* Registered callback handles Note On. */
	ump = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 1U, 60U, 100U);
	zassert_equal(midi_msg_dispatch(&sparse_cbs, ump, &cap), 0);
	zassert_equal(cap.note_on_count, 1U);
	zassert_equal(cap.unhandled_count, 0U);

	/* Unregistered Note Off falls back to unhandled_ump. */
	ump = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_OFF, 1U, 60U, 0U);
	zassert_equal(midi_msg_dispatch(&sparse_cbs, ump, &cap), 0);
	zassert_equal(cap.unhandled_count, 1U);
	zassert_equal(UMP_MIDI_COMMAND(cap.last_unhandled), UMP_MIDI_NOTE_OFF);

	/* UMP Stream, MIDI 2.0, and non-SysEx7 MT=3 route to unhandled_ump. */
	zassert_equal(midi_msg_dispatch(&sparse_cbs, stream_ump, &cap), 0);
	zassert_equal(cap.unhandled_count, 2U);
	zassert_equal(UMP_MT(cap.last_unhandled), UMP_MT_UMP_STREAM);

	zassert_equal(midi_msg_dispatch(&sparse_cbs, midi2_ump, &cap), 0);
	zassert_equal(cap.unhandled_count, 3U);
	zassert_equal(UMP_MT(cap.last_unhandled), UMP_MT_MIDI2_CHANNEL_VOICE);

	zassert_equal(midi_msg_dispatch(&sparse_cbs, other_data64, &cap), 0);
	zassert_equal(cap.unhandled_count, 4U);
	zassert_equal(UMP_MT(cap.last_unhandled), UMP_MT_DATA_64);

	/* Empty callback table ignores valid packets without error. */
	ump = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, 60U, 100U);
	zassert_equal(midi_msg_dispatch(&empty_cbs, ump, NULL), 0);
	zassert_equal(midi_msg_dispatch(&empty_cbs, stream_ump, NULL), 0);
}

ZTEST(midi_msg, test_dispatch_invalid_inputs)
{
	struct test_capture cap;
	struct midi_ump note_on = UMP_MIDI1_CHANNEL_VOICE(0U, UMP_MIDI_NOTE_ON, 0U, 60U, 100U);
	struct midi_ump bad_cv = {
		.data = {((uint32_t)UMP_MT_MIDI1_CHANNEL_VOICE << 28U) | (0x05U << 20U), 0U, 0U,
			 0U}};
	struct midi_ump bad_sys = {
		.data = {((uint32_t)UMP_MT_SYS_RT_COMMON << 28U) | (0xF9U << 16U), 0U, 0U, 0U}};
	struct midi_ump bad_sysex_len = {
		.data = {((uint32_t)UMP_MT_DATA_64 << 28U) | (0x07U << 16U), 0U, 0U, 0U}};

	memset(&cap, 0, sizeof(cap));

	zassert_equal(midi_msg_dispatch(NULL, note_on, &cap), -EINVAL);
	zassert_equal(midi_msg_dispatch(&full_cbs, bad_cv, &cap), -EINVAL);
	zassert_equal(midi_msg_dispatch(&full_cbs, bad_sys, &cap), -EINVAL);
	zassert_equal(midi_msg_dispatch(&full_cbs, bad_sysex_len, &cap), -EINVAL);
	zassert_equal(cap.unhandled_count, 0U);
}

ZTEST_SUITE(midi_msg, NULL, NULL, NULL, NULL, NULL);
