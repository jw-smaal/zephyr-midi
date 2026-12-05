/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi1_ump.h
 * @brief MIDI 1.0 UMP support.
 *
 * Provides a transport-independent stateful parser (MIDI 1.0 wire bytes to
 * ``struct midi_ump``) and encoder (``struct midi_ump`` to MIDI 1.0 wire
 * bytes), together with inline helpers built directly on Zephyr's
 * ``<zephyr/audio/midi.h>`` definitions.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-05
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_MIDI_MIDI1_UMP_H_
#define ZEPHYR_INCLUDE_DRIVERS_MIDI_MIDI1_UMP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup midi1_ump MIDI 1.0 UMP Support
 * @ingroup midi_ump
 * @{
 */

/** @brief Bit 7 mask identifying a MIDI 1.0 status byte. */
#define MIDI1_STATUS_BIT    0x80U
/** @brief 7-bit mask for MIDI 1.0 data bytes. */
#define MIDI1_DATA_MASK     0x7FU
/** @brief Low-nibble mask for MIDI 1.0 channel numbers (0 to 15). */
#define MIDI1_CHANNEL_MASK  0x0FU
/** @brief High-nibble mask for MIDI 1.0 channel voice commands. */
#define MIDI1_COMMAND_MASK  0xF0U
/** @brief Bit shift for the command nibble in a MIDI 1.0 status byte. */
#define MIDI1_COMMAND_SHIFT 4U
/** @brief Low-nibble mask for UMP group numbers (0 to 15). */
#define MIDI1_GROUP_MASK    0x0FU

/** @brief Lowest System Common status byte (0xF0). */
#define MIDI1_SYS_COMMON_MIN 0xF0U
/** @brief System Exclusive start byte (SOX). */
#define MIDI1_SYSEX_START    0xF0U
/** @brief System Exclusive end byte (EOX). */
#define MIDI1_SYSEX_END      0xF7U
/** @brief Lowest System Real-Time status byte (0xF8). */
#define MIDI1_REALTIME_MIN   0xF8U

/** @brief Bit mask for 14-bit MIDI 1.0 values (Pitch Bend, Song Position). */
#define MIDI1_DATA_14BIT_MASK   0x3FFFU
/** @brief Bit shift separating 7-bit LSB and MSB in 14-bit MIDI values. */
#define MIDI1_DATA_14BIT_SHIFT  7U
/** @brief Centre value for 14-bit MIDI Pitch Bend. */
#define MIDI1_PITCH_BEND_CENTER 0x2000U
/** @brief Maximum value for 14-bit MIDI Pitch Bend. */
#define MIDI1_PITCH_BEND_MAX    0x3FFFU

/** @brief Maximum number of payload bytes carried in one UMP SysEx7 packet. */
#define MIDI1_SYSEX7_MAX_BYTES 6U
/**
 * @brief Maximum number of MIDI 1.0 wire bytes produced from a single UMP.
 *
 * A complete 6-byte SysEx7 packet expands to SOX (0xF0), 6 data bytes, and
 * EOX (0xF7), totalling 8 bytes.
 */
#define MIDI1_UMP_TX_MAX_BYTES 8U

/**
 * @name UMP SysEx7 (MT=3) status field values
 * @see ump112: 7.5.1 System Exclusive 7-Bit Messages
 * @{
 */
/** @brief Complete SysEx7 message in one 64-bit UMP packet. */
#define MIDI1_UMP_SYSEX7_COMPLETE 0x00U
/** @brief First packet of a multi-packet SysEx7 message. */
#define MIDI1_UMP_SYSEX7_START    0x01U
/** @brief Intermediate packet of a multi-packet SysEx7 message. */
#define MIDI1_UMP_SYSEX7_CONTINUE 0x02U
/** @brief Final packet of a multi-packet SysEx7 message. */
#define MIDI1_UMP_SYSEX7_END      0x03U
/** @} */

/**
 * @brief Extract the SysEx7 status nibble from a 64-bit Data UMP (MT=3).
 *
 * @param ump Universal MIDI Packet with ``UMP_MT(ump) == UMP_MT_DATA_64``.
 * @return Status code (``MIDI1_UMP_SYSEX7_*``).
 */
#define MIDI1_UMP_SYSEX7_STATUS(ump) (((ump).data[0] >> 20U) & 0x0FU)

/**
 * @brief Extract the payload byte count from a 64-bit Data UMP (MT=3).
 *
 * @param ump Universal MIDI Packet with ``UMP_MT(ump) == UMP_MT_DATA_64``.
 * @return Number of valid payload bytes (0 to 6).
 */
#define MIDI1_UMP_SYSEX7_NUM_BYTES(ump) (((ump).data[0] >> 16U) & 0x0FU)

/**
 * @brief Decode a 14-bit MIDI value from 7-bit LSB and MSB bytes.
 *
 * @param lsb Least significant 7-bit data byte.
 * @param msb Most significant 7-bit data byte.
 * @return Combined 14-bit value (0 to 16383).
 */
static inline uint16_t midi1_ump_14bit_decode(uint8_t lsb, uint8_t msb)
{
	return (uint16_t)(((uint16_t)(msb & MIDI1_DATA_MASK) << MIDI1_DATA_14BIT_SHIFT) |
			  (uint16_t)(lsb & MIDI1_DATA_MASK));
}

/**
 * @brief Build a MIDI 1.0 Note On UMP (MT=2).
 *
 * @param group    UMP group (0 to 15).
 * @param channel  MIDI channel (0 to 15).
 * @param key      MIDI note number (0 to 127).
 * @param velocity Note velocity (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_note_on(uint8_t group, uint8_t channel, uint8_t key,
						uint8_t velocity)
{
	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_NOTE_ON, channel, key, velocity);
}

/**
 * @brief Build a MIDI 1.0 Note Off UMP (MT=2).
 *
 * @param group    UMP group (0 to 15).
 * @param channel  MIDI channel (0 to 15).
 * @param key      MIDI note number (0 to 127).
 * @param velocity Release velocity (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_note_off(uint8_t group, uint8_t channel, uint8_t key,
						 uint8_t velocity)
{
	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_NOTE_OFF, channel, key, velocity);
}

/**
 * @brief Build a MIDI 1.0 Polyphonic Key Pressure (Aftertouch) UMP (MT=2).
 *
 * @param group    UMP group (0 to 15).
 * @param channel  MIDI channel (0 to 15).
 * @param key      MIDI note number (0 to 127).
 * @param pressure Pressure value (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_poly_aftertouch(uint8_t group, uint8_t channel, uint8_t key,
							uint8_t pressure)
{
	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_AFTERTOUCH, channel, key, pressure);
}

/**
 * @brief Build a MIDI 1.0 Control Change UMP (MT=2).
 *
 * @param group      UMP group (0 to 15).
 * @param channel    MIDI channel (0 to 15).
 * @param controller Controller number (0 to 127).
 * @param value      Controller value (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_control_change(uint8_t group, uint8_t channel,
						       uint8_t controller, uint8_t value)
{
	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_CONTROL_CHANGE, channel, controller, value);
}

/**
 * @brief Build a MIDI 1.0 Program Change UMP (MT=2).
 *
 * @param group   UMP group (0 to 15).
 * @param channel MIDI channel (0 to 15).
 * @param program Program number (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_program_change(uint8_t group, uint8_t channel,
						       uint8_t program)
{
	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_PROGRAM_CHANGE, channel, program, 0U);
}

/**
 * @brief Build a MIDI 1.0 Channel Pressure (Aftertouch) UMP (MT=2).
 *
 * @param group    UMP group (0 to 15).
 * @param channel  MIDI channel (0 to 15).
 * @param pressure Pressure value (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_channel_aftertouch(uint8_t group, uint8_t channel,
							   uint8_t pressure)
{
	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_CHAN_AFTERTOUCH, channel, pressure, 0U);
}

/**
 * @brief Build a MIDI 1.0 Pitch Bend UMP (MT=2).
 *
 * @param group   UMP group (0 to 15).
 * @param channel MIDI channel (0 to 15).
 * @param value   14-bit pitch bend value (0 to 16383, centre 8192).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_pitch_bend(uint8_t group, uint8_t channel, uint16_t value)
{
	uint8_t lsb = (uint8_t)(value & MIDI1_DATA_MASK);
	uint8_t msb = (uint8_t)((value >> MIDI1_DATA_14BIT_SHIFT) & MIDI1_DATA_MASK);

	return UMP_MIDI1_CHANNEL_VOICE(group, UMP_MIDI_PITCH_BEND, channel, lsb, msb);
}

/**
 * @brief Build a MIDI Time Code Quarter Frame UMP (MT=1).
 *
 * @param group UMP group (0 to 15).
 * @param data  7-bit MTC payload byte.
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_mtc_quarter_frame(uint8_t group, uint8_t data)
{
	return UMP_SYS_RT_COMMON(group, UMP_SYS_MIDI_TIME_CODE, data, 0U);
}

/**
 * @brief Build a Song Position Pointer UMP (MT=1).
 *
 * @param group    UMP group (0 to 15).
 * @param position 14-bit MIDI beat position (0 to 16383).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_song_position(uint8_t group, uint16_t position)
{
	uint8_t lsb = (uint8_t)(position & MIDI1_DATA_MASK);
	uint8_t msb = (uint8_t)((position >> MIDI1_DATA_14BIT_SHIFT) & MIDI1_DATA_MASK);

	return UMP_SYS_RT_COMMON(group, UMP_SYS_SONG_POSITION, lsb, msb);
}

/**
 * @brief Build a Song Select UMP (MT=1).
 *
 * @param group UMP group (0 to 15).
 * @param song  Song number (0 to 127).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_song_select(uint8_t group, uint8_t song)
{
	return UMP_SYS_RT_COMMON(group, UMP_SYS_SONG_SELECT, song, 0U);
}

/**
 * @brief Build a Tune Request UMP (MT=1).
 *
 * @param group UMP group (0 to 15).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_tune_request(uint8_t group)
{
	return UMP_SYS_RT_COMMON(group, UMP_SYS_TUNE_REQUEST, 0U, 0U);
}

/**
 * @brief Build a System Real-Time UMP (MT=1).
 *
 * @param group  UMP group (0 to 15).
 * @param status Real-time status byte (``UMP_SYS_TIMING_CLOCK``, etc.).
 * @return Encoded Universal MIDI Packet.
 */
static inline struct midi_ump midi1_ump_realtime(uint8_t group, uint8_t status)
{
	return UMP_SYS_RT_COMMON(group, status, 0U, 0U);
}

/**
 * @brief Pack up to 6 SysEx payload bytes into a 64-bit Data UMP (MT=3).
 *
 * @param group   UMP group (0 to 15).
 * @param status  SysEx7 framing status (``MIDI1_UMP_SYSEX7_*``).
 * @param count   Number of payload bytes to pack (0 to 6; values above 6 are
 *                clamped to 6).
 * @param payload Pointer to payload bytes (may be NULL when ``count == 0``).
 * @return Encoded 64-bit Universal MIDI Packet.
 */
struct midi_ump midi1_ump_sysex7_pack(uint8_t group, uint8_t status, uint8_t count,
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
int midi1_ump_sysex7_unpack(const struct midi_ump ump, uint8_t *buf, size_t buf_size);

/**
 * @brief Stateful MIDI 1.0 byte-stream receiver (wire bytes to UMP).
 */
struct midi1_ump_rx {
	/** @brief UMP group number (0 to 15) stamped onto emitted packets. */
	uint8_t group;
	/** @brief Convert Note On with velocity 0 to Note Off when true. */
	bool convert_note_on_vel0;
	/** @brief Active running status byte (channel voice or pending common). */
	uint8_t running_status;
	/** @brief Accumulated data bytes for the message in progress. */
	uint8_t data_bytes[2];
	/** @brief Count of accumulated data bytes for the message in progress. */
	uint8_t data_len;
	/** @brief Total data bytes required to complete the active message. */
	uint8_t expected_len;
	/** @brief True whilst receiving bytes between 0xF0 and 0xF7. */
	bool in_sysex;
	/** @brief True once a SysEx7 START packet has been emitted. */
	bool sysex_started;
	/** @brief Accumulation buffer for up to 6 SysEx payload bytes. */
	uint8_t sysex_buf[MIDI1_SYSEX7_MAX_BYTES];
	/** @brief Number of valid bytes stored in ``sysex_buf``. */
	uint8_t sysex_count;
};

/**
 * @brief Configuration for the MIDI 1.0 UMP transmit encoder.
 */
struct midi1_ump_tx_config {
	/** @brief Enable MIDI 1.0 transmit running status when true. */
	bool use_running_status;
	/**
	 * @brief Maximum consecutive messages transmitted under one status byte
	 *        before re-inserting status (0 disables count-based refresh).
	 */
	uint8_t running_status_repeat;
	/**
	 * @brief Maximum elapsed time in milliseconds before re-inserting
	 *        running status (0 disables time-based refresh).
	 */
	uint32_t running_status_timeout_ms;
};

/**
 * @brief Stateful MIDI 1.0 byte-stream transmitter (UMP to wire bytes).
 */
struct midi1_ump_tx {
	/** @brief Running status configuration parameters. */
	struct midi1_ump_tx_config cfg;
	/** @brief Last transmitted channel voice status byte (0 if none). */
	uint8_t running_status;
	/** @brief Number of messages sent since ``running_status`` was emitted. */
	uint8_t running_status_count;
	/** @brief Timestamp (ms) when ``running_status`` was last emitted. */
	uint32_t last_status_ms;
	/** @brief True between a SysEx7 START packet and its matching END. */
	bool in_sysex;
};

/**
 * @brief Initialise a MIDI 1.0 RX-to-UMP parser instance.
 *
 * @param rx                   Parser instance to initialise.
 * @param group                UMP group number (0 to 15).
 * @param convert_note_on_vel0 If true, Note On with velocity 0 emits Note Off.
 * @return 0 on success, or ``-EINVAL`` if ``rx`` is NULL.
 */
int midi1_ump_rx_init(struct midi1_ump_rx *rx, uint8_t group, bool convert_note_on_vel0);

/**
 * @brief Reset parser runtime state whilst preserving configuration.
 *
 * @param rx Parser instance to reset.
 */
void midi1_ump_rx_reset(struct midi1_ump_rx *rx);

/**
 * @brief Feed one MIDI 1.0 wire byte into the RX parser.
 *
 * Handles running status, System Common status cancellation, interleaved
 * System Real-Time messages, and SysEx7 (MT=3) framing. An unterminated SysEx
 * interrupted by a non-real-time status byte is aborted without emitting a
 * terminating SysEx7 packet.
 *
 * @param rx   Parser instance.
 * @param byte Incoming MIDI 1.0 byte.
 * @param out  Destination packet written when return value is 1.
 * @return 1 if a complete UMP was produced in ``out``, 0 if more bytes are
 *         needed (or the byte was ignored), or ``-EINVAL`` on NULL arguments.
 */
int midi1_ump_rx_byte(struct midi1_ump_rx *rx, uint8_t byte, struct midi_ump *out);

/**
 * @brief Initialise a MIDI 1.0 UMP-to-TX encoder instance.
 *
 * @param tx  Encoder instance to initialise.
 * @param cfg Optional running status configuration; NULL disables running status.
 * @return 0 on success, or ``-EINVAL`` if ``tx`` is NULL.
 */
int midi1_ump_tx_init(struct midi1_ump_tx *tx, const struct midi1_ump_tx_config *cfg);

/**
 * @brief Reset encoder runtime state whilst preserving configuration.
 *
 * @param tx Encoder instance to reset.
 */
void midi1_ump_tx_reset(struct midi1_ump_tx *tx);

/**
 * @brief Encode one UMP packet into MIDI 1.0 wire bytes.
 *
 * Supports UMP Message Types 1 (System Common / Real-Time), 2 (MIDI 1.0
 * Channel Voice), and 3 (64-bit Data / SysEx7).
 *
 * @param tx          Encoder instance.
 * @param ump         Universal MIDI Packet to encode.
 * @param now_ms      Current monotonic timestamp in milliseconds.
 * @param buf         Destination byte buffer (at least ``MIDI1_UMP_TX_MAX_BYTES``
 *                    for arbitrary packets).
 * @param buf_size    Capacity of ``buf`` in bytes.
 * @param is_realtime Optional output flag set to true for System Real-Time
 *                    bytes (0xF8 to 0xFF) and false otherwise.
 * @return Number of bytes written to ``buf`` (0 to 8) on success, or negative
 *         errno on failure:
 *         ``-EINVAL`` for NULL arguments or malformed UMP fields,
 *         ``-ENOBUFS`` if ``buf_size`` is too small,
 *         ``-ENOTSUP`` for unsupported UMP message types.
 */
int midi1_ump_tx_encode(struct midi1_ump_tx *tx, const struct midi_ump ump, uint32_t now_ms,
			uint8_t *buf, size_t buf_size, bool *is_realtime);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_MIDI_MIDI1_UMP_H_ */
