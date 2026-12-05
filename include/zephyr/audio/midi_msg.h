/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_msg.h
 * @brief Transport-independent MIDI UMP 14-bit, SysEx7, and dispatcher helpers.
 *
 * Provides 14-bit MIDI value helpers (Pitch Bend and Song Position Pointer),
 * SysEx7 (MT=3) packing and unpacking helpers, and a stateless callback
 * dispatcher built directly on ``<zephyr/audio/midi.h>``.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-05
 */

#ifndef ZEPHYR_INCLUDE_AUDIO_MIDI_MSG_H_
#define ZEPHYR_INCLUDE_AUDIO_MIDI_MSG_H_

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup midi_msg MIDI UMP Message Helpers and Dispatcher
 * @ingroup midi_ump
 * @since 4.5
 * @version 0.1.0
 * @{
 */

/** @brief 7-bit mask for MIDI 1.0 data bytes. */
#define MIDI_MSG_DATA_MASK         0x7FU
/** @brief 4-bit mask for UMP group and nibble fields. */
#define MIDI_MSG_GROUP_MASK        0x0FU
/** @brief 4-bit nibble mask for UMP header fields. */
#define MIDI_MSG_NIBBLE_MASK       0x0FU
/** @brief Bit mask for 14-bit MIDI 1.0 values (Pitch Bend, Song Position). */
#define MIDI_MSG_14BIT_MASK        0x3FFFU
/** @brief Bit shift separating 7-bit LSB and MSB in 14-bit MIDI values. */
#define MIDI_MSG_14BIT_SHIFT       7U
/** @brief Centre value for 14-bit MIDI Pitch Bend. */
#define MIDI_MSG_PITCH_BEND_CENTER 0x2000U
/** @brief Maximum value for 14-bit MIDI Pitch Bend. */
#define MIDI_MSG_PITCH_BEND_MAX    0x3FFFU
/** @brief Lowest System Real-Time status byte (0xF8). */
#define MIDI_MSG_REALTIME_MIN      0xF8U
/** @brief Maximum number of payload bytes carried in one UMP SysEx7 packet. */
#define MIDI_MSG_SYSEX7_MAX_BYTES  6U

/**
 * @name UMP SysEx7 (MT=3) status field values
 * @see ump112: 7.5.1 System Exclusive 7-Bit Messages
 * @{
 */
/** @brief Complete SysEx7 message in one 64-bit UMP packet. */
#define MIDI_MSG_SYSEX7_COMPLETE 0x00U
/** @brief First packet of a multi-packet SysEx7 message. */
#define MIDI_MSG_SYSEX7_START    0x01U
/** @brief Intermediate packet of a multi-packet SysEx7 message. */
#define MIDI_MSG_SYSEX7_CONTINUE 0x02U
/** @brief Final packet of a multi-packet SysEx7 message. */
#define MIDI_MSG_SYSEX7_END      0x03U
/** @} */

/** @brief Bit shift for the SysEx7 status nibble in UMP word 0. */
#define MIDI_MSG_SYSEX7_STATUS_SHIFT 20U
/** @brief Bit shift for the SysEx7 payload byte count in UMP word 0. */
#define MIDI_MSG_SYSEX7_COUNT_SHIFT  16U

/**
 * @brief Extract the SysEx7 status nibble from a 64-bit Data UMP (MT=3).
 *
 * @param ump Universal MIDI Packet with ``UMP_MT(ump) == UMP_MT_DATA_64``.
 * @return Status code (``MIDI_MSG_SYSEX7_*``).
 */
#define MIDI_MSG_SYSEX7_STATUS(ump)                                                                \
	(((ump).data[0] >> MIDI_MSG_SYSEX7_STATUS_SHIFT) & MIDI_MSG_NIBBLE_MASK)

/**
 * @brief Extract the payload byte count from a 64-bit Data UMP (MT=3).
 *
 * @param ump Universal MIDI Packet with ``UMP_MT(ump) == UMP_MT_DATA_64``.
 * @return Number of valid payload bytes (0 to 6).
 */
#define MIDI_MSG_SYSEX7_NUM_BYTES(ump)                                                             \
	(((ump).data[0] >> MIDI_MSG_SYSEX7_COUNT_SHIFT) & MIDI_MSG_NIBBLE_MASK)

/**
 * @brief Decode a 14-bit MIDI value from 7-bit LSB and MSB bytes.
 *
 * @param lsb Least significant 7-bit data byte.
 * @param msb Most significant 7-bit data byte.
 * @return Combined 14-bit value (0 to 16383).
 */
static inline uint16_t midi_msg_14bit_decode(uint8_t lsb, uint8_t msb)
{
	return (uint16_t)(((uint16_t)(msb & MIDI_MSG_DATA_MASK) << MIDI_MSG_14BIT_SHIFT) |
			  (uint16_t)(lsb & MIDI_MSG_DATA_MASK));
}

/**
 * @brief Build a MIDI 1.0 Pitch Bend UMP (MT=2) from a 14-bit value.
 *
 * Splits the 14-bit value into 7-bit LSB (p1) and MSB (p2) bytes.
 *
 * @param group   UMP group (0 to 15).
 * @param channel MIDI channel (0 to 15).
 * @param value   14-bit pitch bend value (0 to 16383, centre 8192).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi_msg_pitch_bend(uint8_t group, uint8_t channel, uint16_t value)
{
	uint8_t lsb = (uint8_t)(value & MIDI_MSG_DATA_MASK);
	uint8_t msb = (uint8_t)((value >> MIDI_MSG_14BIT_SHIFT) & MIDI_MSG_DATA_MASK);

	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_PITCH_BEND, channel, lsb, msb);
}

/**
 * @brief Build a Song Position Pointer UMP (MT=1) from a 14-bit value.
 *
 * Splits the 14-bit beat position into 7-bit LSB (p1) and MSB (p2) bytes.
 *
 * @param group    UMP group (0 to 15).
 * @param position 14-bit MIDI beat position (0 to 16383).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi_msg_song_position(uint8_t group, uint16_t position)
{
	uint8_t lsb = (uint8_t)(position & MIDI_MSG_DATA_MASK);
	uint8_t msb = (uint8_t)((position >> MIDI_MSG_14BIT_SHIFT) & MIDI_MSG_DATA_MASK);

	return UMP_SYS_RT_COMMON(group, UMP_SYS_SONG_POSITION, lsb, msb);
}

/**
 * @brief ROM-resident callback table for midi_msg_dispatch().
 *
 * Every function pointer is optional. If the specific callback for a valid
 * MIDI message is NULL, midi_msg_dispatch() falls back to ``unhandled_ump``
 * when set, or silently ignores the packet otherwise.
 */
struct midi_msg_callbacks {
	/**
	 * @brief MIDI 1.0 Note On callback.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param channel   MIDI channel (0 to 15).
	 * @param note      MIDI note number (0 to 127).
	 * @param velocity  Note velocity (0 to 127).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*note_on)(uint8_t group, uint8_t channel, uint8_t note, uint8_t velocity,
			void *user_data);

	/**
	 * @brief MIDI 1.0 Note Off callback.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param channel   MIDI channel (0 to 15).
	 * @param note      MIDI note number (0 to 127).
	 * @param velocity  Release velocity (0 to 127).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*note_off)(uint8_t group, uint8_t channel, uint8_t note, uint8_t velocity,
			 void *user_data);

	/**
	 * @brief MIDI 1.0 Polyphonic Key Pressure (Aftertouch) callback.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param channel   MIDI channel (0 to 15).
	 * @param note      MIDI note number (0 to 127).
	 * @param pressure  Key pressure (0 to 127).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*poly_aftertouch)(uint8_t group, uint8_t channel, uint8_t note, uint8_t pressure,
				void *user_data);

	/**
	 * @brief MIDI 1.0 Control Change callback.
	 *
	 * @param group      UMP group (0 to 15).
	 * @param channel    MIDI channel (0 to 15).
	 * @param controller Controller number (0 to 127).
	 * @param value      Controller value (0 to 127).
	 * @param user_data  Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*control_change)(uint8_t group, uint8_t channel, uint8_t controller, uint8_t value,
			       void *user_data);

	/**
	 * @brief MIDI 1.0 Program Change callback.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param channel   MIDI channel (0 to 15).
	 * @param program   Program number (0 to 127).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*program_change)(uint8_t group, uint8_t channel, uint8_t program, void *user_data);

	/**
	 * @brief MIDI 1.0 Channel Pressure (Aftertouch) callback.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param channel   MIDI channel (0 to 15).
	 * @param pressure  Channel pressure (0 to 127).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*channel_aftertouch)(uint8_t group, uint8_t channel, uint8_t pressure,
				   void *user_data);

	/**
	 * @brief MIDI 1.0 Pitch Bend callback.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param channel   MIDI channel (0 to 15).
	 * @param value     14-bit pitch bend value (0 to 16383, centre 8192).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*pitch_bend)(uint8_t group, uint8_t channel, uint16_t value, void *user_data);

	/**
	 * @brief MIDI Time Code Quarter Frame callback (0xF1).
	 *
	 * @param group     UMP group (0 to 15).
	 * @param data      7-bit MTC data byte.
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*mtc_quarter_frame)(uint8_t group, uint8_t data, void *user_data);

	/**
	 * @brief Song Position Pointer callback (0xF2).
	 *
	 * @param group     UMP group (0 to 15).
	 * @param position  14-bit MIDI beat position (0 to 16383).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*song_position)(uint8_t group, uint16_t position, void *user_data);

	/**
	 * @brief Song Select callback (0xF3).
	 *
	 * @param group     UMP group (0 to 15).
	 * @param song      Song number (0 to 127).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*song_select)(uint8_t group, uint8_t song, void *user_data);

	/**
	 * @brief Tune Request callback (0xF6).
	 *
	 * @param group     UMP group (0 to 15).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*tune_request)(uint8_t group, void *user_data);

	/**
	 * @brief System Real-Time callback (0xF8, 0xFA, 0xFB, 0xFC, 0xFE, 0xFF).
	 *
	 * @param group     UMP group (0 to 15).
	 * @param status    Real-time status byte (``UMP_SYS_*``).
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*realtime)(uint8_t group, uint8_t status, void *user_data);

	/**
	 * @brief SysEx7 (MT=3) chunk callback.
	 *
	 * Invoked with each unpacked 0-to-6-byte SysEx7 packet. Callers requiring
	 * multi-packet reassembly can accumulate bytes according to ``status``.
	 *
	 * @param group     UMP group (0 to 15).
	 * @param status    SysEx7 framing status (``MIDI_MSG_SYSEX7_*``).
	 * @param data      Pointer to unpacked 7-bit payload bytes (0 to 6 bytes).
	 * @param len       Number of valid bytes in ``data``.
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*sysex7)(uint8_t group, uint8_t status, const uint8_t *data, size_t len,
		       void *user_data);

	/**
	 * @brief Fallback callback for packets not consumed by a typed callback.
	 *
	 * Receives unsupported message types (such as ``UMP_MT_UMP_STREAM`` or
	 * ``UMP_MT_MIDI2_CHANNEL_VOICE``) as well as valid MIDI 1.0 packets whose
	 * corresponding typed callback in this table is NULL.
	 *
	 * @param ump       Received Universal MIDI Packet.
	 * @param user_data Opaque pointer passed to midi_msg_dispatch().
	 */
	void (*unhandled_ump)(const struct midi_ump ump, void *user_data);
};

/**
 * @brief Pack up to 6 SysEx payload bytes into a 64-bit Data UMP (MT=3).
 *
 * @param group   UMP group (0 to 15).
 * @param status  SysEx7 framing status (``MIDI_MSG_SYSEX7_*``).
 * @param count   Number of payload bytes to pack (0 to 6; values above 6 are
 *                clamped to 6).
 * @param payload Pointer to payload bytes (may be NULL when ``count == 0``).
 * @return Encoded 64-bit Universal MIDI Packet.
 */
struct midi_ump midi_msg_sysex7_pack(uint8_t group, uint8_t status, uint8_t count,
				     const uint8_t *payload);

/**
 * @brief Unpack payload bytes from a 64-bit SysEx7 Data UMP (MT=3).
 *
 * @param ump      Universal MIDI Packet with ``UMP_MT(ump) == UMP_MT_DATA_64``.
 * @param buf      Destination buffer for payload bytes.
 * @param buf_size Capacity of ``buf`` in bytes.
 * @return Number of unpacked bytes (0 to 6), or negative errno on error:
 *         ``-EINVAL`` if ``ump`` is not a valid SysEx7 packet or ``buf`` is NULL,
 *         ``-ENOBUFS`` if ``buf_size`` is smaller than the packet byte count.
 */
int midi_msg_sysex7_unpack(const struct midi_ump ump, uint8_t *buf, size_t buf_size);

/**
 * @brief Dispatch a Universal MIDI Packet to typed application callbacks.
 *
 * Decodes MIDI 1.0 Channel Voice (MT=2), System Common and Real-Time (MT=1),
 * and SysEx7 (MT=3) packets and invokes the corresponding callback in ``cbs``.
 * Packets whose typed callback is NULL, as well as other UMP message types
 * (e.g. ``UMP_MT_UMP_STREAM`` or ``UMP_MT_MIDI2_CHANNEL_VOICE``), are routed
 * to ``cbs->unhandled_ump`` when non-NULL.
 *
 * This function is stateless and re-entrant, and may be called from any MIDI
 * transport (USB MIDI 2.0, Network MIDI 2.0, or UART MIDI).
 *
 * @param cbs       Pointer to callback table (may reside in ROM).
 * @param ump       Universal MIDI Packet to dispatch.
 * @param user_data Opaque pointer forwarded to the invoked callback.
 * @return 0 on success, or ``-EINVAL`` if ``cbs`` is NULL or if ``ump``
 *         contains malformed fields for its message type.
 */
int midi_msg_dispatch(const struct midi_msg_callbacks *cbs, const struct midi_ump ump,
		      void *user_data);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_AUDIO_MIDI_MSG_H_ */
