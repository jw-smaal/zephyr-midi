/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_msg.c
 * @brief Transport-independent MIDI UMP SysEx7 helpers and callback dispatcher.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-05
 */

#include <errno.h>
#include <string.h>

#include <zephyr/audio/midi_msg.h>

#define MIDI_MSG_UMP_MT_SHIFT    28U
#define MIDI_MSG_UMP_GROUP_SHIFT 24U
#define MIDI_MSG_BYTE_SHIFT_8    8U
#define MIDI_MSG_BYTE_SHIFT_16   16U
#define MIDI_MSG_BYTE_SHIFT_24   24U

static bool is_valid_realtime_status(uint8_t status)
{
	if (status == UMP_SYS_TIMING_CLOCK || status == UMP_SYS_START ||
	    status == UMP_SYS_CONTINUE || status == UMP_SYS_STOP ||
	    status == UMP_SYS_ACTIVE_SENSING || status == UMP_SYS_RESET) {
		return true;
	}

	return false;
}

static bool is_valid_sysex7_status(uint8_t status)
{
	if (status == MIDI_MSG_SYSEX7_COMPLETE || status == MIDI_MSG_SYSEX7_START ||
	    status == MIDI_MSG_SYSEX7_CONTINUE || status == MIDI_MSG_SYSEX7_END) {
		return true;
	}

	return false;
}

static void invoke_unhandled(const struct midi_msg_callbacks *cbs, const struct midi_ump ump,
			     void *user_data)
{
	if (cbs->unhandled_ump != NULL) {
		cbs->unhandled_ump(ump, user_data);
	}
}

struct midi_ump midi_msg_sysex7_pack(uint8_t group, uint8_t status, uint8_t count,
				     const uint8_t *payload)
{
	struct midi_ump ump;

	memset(&ump, 0, sizeof(ump));

	if (count > MIDI_MSG_SYSEX7_MAX_BYTES) {
		count = MIDI_MSG_SYSEX7_MAX_BYTES;
	}

	if (payload == NULL) {
		count = 0U;
	}

	ump.data[0] = ((uint32_t)UMP_MT_DATA_64 << MIDI_MSG_UMP_MT_SHIFT) |
		      ((uint32_t)(group & MIDI_MSG_GROUP_MASK) << MIDI_MSG_UMP_GROUP_SHIFT) |
		      ((uint32_t)(status & MIDI_MSG_NIBBLE_MASK) << MIDI_MSG_SYSEX7_STATUS_SHIFT) |
		      ((uint32_t)(count & MIDI_MSG_NIBBLE_MASK) << MIDI_MSG_SYSEX7_COUNT_SHIFT);

	if (count >= 1U) {
		ump.data[0] |= (uint32_t)(payload[0] & MIDI_MSG_DATA_MASK) << MIDI_MSG_BYTE_SHIFT_8;
	}
	if (count >= 2U) {
		ump.data[0] |= (uint32_t)(payload[1] & MIDI_MSG_DATA_MASK);
	}
	if (count >= 3U) {
		ump.data[1] |= (uint32_t)(payload[2] & MIDI_MSG_DATA_MASK)
			       << MIDI_MSG_BYTE_SHIFT_24;
	}
	if (count >= 4U) {
		ump.data[1] |= (uint32_t)(payload[3] & MIDI_MSG_DATA_MASK)
			       << MIDI_MSG_BYTE_SHIFT_16;
	}
	if (count >= 5U) {
		ump.data[1] |= (uint32_t)(payload[4] & MIDI_MSG_DATA_MASK) << MIDI_MSG_BYTE_SHIFT_8;
	}
	if (count >= 6U) {
		ump.data[1] |= (uint32_t)(payload[5] & MIDI_MSG_DATA_MASK);
	}

	return ump;
}

int midi_msg_sysex7_unpack(const struct midi_ump ump, uint8_t *buf, size_t buf_size)
{
	uint8_t status;
	uint8_t count;

	if (UMP_MT(ump) != UMP_MT_DATA_64) {
		return -EINVAL;
	}

	status = (uint8_t)MIDI_MSG_SYSEX7_STATUS(ump);
	if (!is_valid_sysex7_status(status)) {
		return -EINVAL;
	}

	count = (uint8_t)MIDI_MSG_SYSEX7_NUM_BYTES(ump);
	if (count > MIDI_MSG_SYSEX7_MAX_BYTES) {
		return -EINVAL;
	}

	if (count == 0U) {
		return 0;
	}

	if (buf == NULL) {
		return -EINVAL;
	}

	if (buf_size < count) {
		return -ENOBUFS;
	}

	if (count >= 1U) {
		buf[0] = (uint8_t)((ump.data[0] >> MIDI_MSG_BYTE_SHIFT_8) & MIDI_MSG_DATA_MASK);
	}
	if (count >= 2U) {
		buf[1] = (uint8_t)(ump.data[0] & MIDI_MSG_DATA_MASK);
	}
	if (count >= 3U) {
		buf[2] = (uint8_t)((ump.data[1] >> MIDI_MSG_BYTE_SHIFT_24) & MIDI_MSG_DATA_MASK);
	}
	if (count >= 4U) {
		buf[3] = (uint8_t)((ump.data[1] >> MIDI_MSG_BYTE_SHIFT_16) & MIDI_MSG_DATA_MASK);
	}
	if (count >= 5U) {
		buf[4] = (uint8_t)((ump.data[1] >> MIDI_MSG_BYTE_SHIFT_8) & MIDI_MSG_DATA_MASK);
	}
	if (count >= 6U) {
		buf[5] = (uint8_t)(ump.data[1] & MIDI_MSG_DATA_MASK);
	}

	return (int)count;
}

static int dispatch_channel_voice(const struct midi_msg_callbacks *cbs, const struct midi_ump ump,
				  void *user_data)
{
	uint8_t group = (uint8_t)UMP_GROUP(ump);
	uint8_t cmd = (uint8_t)UMP_MIDI_COMMAND(ump);
	uint8_t ch = (uint8_t)UMP_MIDI_CHANNEL(ump);
	uint8_t p1 = (uint8_t)UMP_MIDI1_P1(ump);
	uint8_t p2 = (uint8_t)UMP_MIDI1_P2(ump);

	if (cmd == UMP_MIDI_NOTE_ON) {
		if (cbs->note_on != NULL) {
			cbs->note_on(group, ch, p1, p2, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (cmd == UMP_MIDI_NOTE_OFF) {
		if (cbs->note_off != NULL) {
			cbs->note_off(group, ch, p1, p2, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (cmd == UMP_MIDI_AFTERTOUCH) {
		if (cbs->poly_aftertouch != NULL) {
			cbs->poly_aftertouch(group, ch, p1, p2, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (cmd == UMP_MIDI_CONTROL_CHANGE) {
		if (cbs->control_change != NULL) {
			cbs->control_change(group, ch, p1, p2, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (cmd == UMP_MIDI_PROGRAM_CHANGE) {
		if (cbs->program_change != NULL) {
			cbs->program_change(group, ch, p1, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (cmd == UMP_MIDI_CHAN_AFTERTOUCH) {
		if (cbs->channel_aftertouch != NULL) {
			cbs->channel_aftertouch(group, ch, p1, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (cmd == UMP_MIDI_PITCH_BEND) {
		if (cbs->pitch_bend != NULL) {
			cbs->pitch_bend(group, ch, midi_msg_14bit_decode(p1, p2), user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	return -EINVAL;
}

static int dispatch_sys_rt_common(const struct midi_msg_callbacks *cbs, const struct midi_ump ump,
				  void *user_data)
{
	uint8_t group = (uint8_t)UMP_GROUP(ump);
	uint8_t status = (uint8_t)UMP_MIDI_STATUS(ump);
	uint8_t p1 = (uint8_t)UMP_MIDI1_P1(ump);
	uint8_t p2 = (uint8_t)UMP_MIDI1_P2(ump);

	if (is_valid_realtime_status(status)) {
		if (cbs->realtime != NULL) {
			cbs->realtime(group, status, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (status == UMP_SYS_MIDI_TIME_CODE) {
		if (cbs->mtc_quarter_frame != NULL) {
			cbs->mtc_quarter_frame(group, p1, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (status == UMP_SYS_SONG_POSITION) {
		if (cbs->song_position != NULL) {
			cbs->song_position(group, midi_msg_14bit_decode(p1, p2), user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (status == UMP_SYS_SONG_SELECT) {
		if (cbs->song_select != NULL) {
			cbs->song_select(group, p1, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	if (status == UMP_SYS_TUNE_REQUEST) {
		if (cbs->tune_request != NULL) {
			cbs->tune_request(group, user_data);
		} else {
			invoke_unhandled(cbs, ump, user_data);
		}
		return 0;
	}

	return -EINVAL;
}

static int dispatch_data_64(const struct midi_msg_callbacks *cbs, const struct midi_ump ump,
			    void *user_data)
{
	uint8_t group = (uint8_t)UMP_GROUP(ump);
	uint8_t status = (uint8_t)MIDI_MSG_SYSEX7_STATUS(ump);
	uint8_t payload[MIDI_MSG_SYSEX7_MAX_BYTES];
	int len;

	if (!is_valid_sysex7_status(status)) {
		invoke_unhandled(cbs, ump, user_data);
		return 0;
	}

	len = midi_msg_sysex7_unpack(ump, payload, sizeof(payload));
	if (len < 0) {
		return len;
	}

	if (cbs->sysex7 != NULL) {
		cbs->sysex7(group, status, payload, (size_t)len, user_data);
	} else {
		invoke_unhandled(cbs, ump, user_data);
	}

	return 0;
}

int midi_msg_dispatch(const struct midi_msg_callbacks *cbs, const struct midi_ump ump,
		      void *user_data)
{
	uint8_t mt;

	if (cbs == NULL) {
		return -EINVAL;
	}

	mt = (uint8_t)UMP_MT(ump);

	if (mt == UMP_MT_MIDI1_CHANNEL_VOICE) {
		return dispatch_channel_voice(cbs, ump, user_data);
	}

	if (mt == UMP_MT_SYS_RT_COMMON) {
		return dispatch_sys_rt_common(cbs, ump, user_data);
	}

	if (mt == UMP_MT_DATA_64) {
		return dispatch_data_64(cbs, ump, user_data);
	}

	invoke_unhandled(cbs, ump, user_data);
	return 0;
}
