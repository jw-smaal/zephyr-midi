/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi1_ump.h
 * @brief MIDI 1.0 UMP serial byte-stream translation support.
 *
 * Provides a transport-independent stateful parser (MIDI 1.0 wire bytes to
 * ``struct midi_ump``) and encoder (``struct midi_ump`` to MIDI 1.0 wire
 * bytes), reusing message constructors and SysEx7 helpers from
 * ``<zephyr/audio/midi_msg.h>``.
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
#include <zephyr/audio/midi_msg.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup midi1_ump MIDI 1.0 UMP Support
 * @ingroup midi_ump
 * @{
 */

/** @brief Bit 7 mask identifying a MIDI 1.0 status byte. */
#define MIDI1_STATUS_BIT     0x80U
/** @brief 7-bit mask for MIDI 1.0 data bytes. */
#define MIDI1_DATA_MASK      MIDI_MSG_DATA_MASK
/** @brief Low-nibble mask for MIDI 1.0 channel numbers (0 to 15). */
#define MIDI1_CHANNEL_MASK   0x0FU
/** @brief High-nibble mask for MIDI 1.0 channel voice commands. */
#define MIDI1_COMMAND_MASK   0xF0U
/** @brief Bit shift for the command nibble in a MIDI 1.0 status byte. */
#define MIDI1_COMMAND_SHIFT  4U
/** @brief Lowest System Common status byte (0xF0). */
#define MIDI1_SYS_COMMON_MIN 0xF0U
/** @brief System Exclusive start byte (SOX). */
#define MIDI1_SYSEX_START    0xF0U
/** @brief System Exclusive end byte (EOX). */
#define MIDI1_SYSEX_END      0xF7U
/** @brief Lowest System Real-Time status byte (0xF8). */
#define MIDI1_REALTIME_MIN   MIDI_MSG_REALTIME_MIN

/**
 * @brief Maximum number of MIDI 1.0 wire bytes produced from a single UMP.
 *
 * A complete 6-byte SysEx7 packet expands to SOX (0xF0), 6 data bytes, and
 * EOX (0xF7), totalling 8 bytes.
 */
#define MIDI1_UMP_TX_MAX_BYTES 8U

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
	uint8_t sysex_buf[MIDI_MSG_SYSEX7_MAX_BYTES];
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
