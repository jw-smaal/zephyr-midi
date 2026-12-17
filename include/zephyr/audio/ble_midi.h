/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file ble_midi.h
 * @brief BLE-MIDI 1.0 (MMA/AMEI RP-052) packet codec over UMP.
 * @ingroup ble_midi_codec
 *
 * Provides a transport-independent stateful decoder (BLE-MIDI 1.0 GATT
 * payloads to ``struct midi_ump``) and encoder (``struct midi_ump`` to
 * BLE-MIDI 1.0 GATT payloads) built on ``<zephyr/audio/midi1_ump.h>``.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-15
 */

#ifndef ZEPHYR_INCLUDE_AUDIO_BLE_MIDI_H_
#define ZEPHYR_INCLUDE_AUDIO_BLE_MIDI_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/audio/midi1_ump.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_BT)
#include <zephyr/bluetooth/uuid.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup ble_midi_codec BLE-MIDI 1.0 packet codec
 * @ingroup midi_ump
 * @{
 */

/** @brief Minimum ATT MTU required by Bluetooth LE (23 bytes). */
#define BLE_MIDI_DEFAULT_ATT_MTU 23U
/** @brief ATT notification/write header overhead (3 bytes). */
#define BLE_MIDI_ATT_OVERHEAD    3U
/** @brief Minimum BLE-MIDI payload capacity (ATT_MTU - 3 = 20 bytes). */
#define BLE_MIDI_MIN_PAYLOAD_LEN (BLE_MIDI_DEFAULT_ATT_MTU - BLE_MIDI_ATT_OVERHEAD)

/**
 * @brief Maximum BLE-MIDI packet length produced from a single UMP.
 *
 * A complete 6-byte SysEx7 packet expands to: header (1), timestamp (1),
 * SOX (1), 6 data bytes, timestamp (1), and EOX (1), totalling 11 bytes.
 */
#define BLE_MIDI_TX_MAX_PACKET_LEN 11U

/** @brief Bit mask for 13-bit BLE-MIDI millisecond timestamps (0 to 8191). */
#define BLE_MIDI_TIMESTAMP_MASK GENMASK(12, 0)
/** @brief Bit 7 marker set on BLE-MIDI header and timestamp bytes. */
#define BLE_MIDI_MSB_BIT        BIT(7)
/** @brief Header byte validity mask (bit 7 = 1, bit 6 = 0). */
#define BLE_MIDI_HEADER_MASK    GENMASK(7, 6)
/** @brief Expected value of ``header & BLE_MIDI_HEADER_MASK``. */
#define BLE_MIDI_HEADER_VALID   BIT(7)
/** @brief Field mask for 6-bit timestampHigh inside the header byte. */
#define BLE_MIDI_TS_HIGH_MASK   GENMASK(5, 0)
/** @brief Field mask for 7-bit timestampLow inside a timestamp byte. */
#define BLE_MIDI_TS_LOW_MASK    GENMASK(6, 0)
/** @brief Bit position of timestampHigh inside the 13-bit timestamp. */
#define BLE_MIDI_TS_HIGH_SHIFT  7U

#if defined(CONFIG_BT)
/**
 * @brief BLE-MIDI 1.0 Service 128-bit UUID value (RP-052 §3).
 *
 * UUID: 03B80E5A-EDE8-4B33-A751-6CE34EC4C700
 */
#define BLE_MIDI_SERVICE_UUID_VAL \
	BT_UUID_128_ENCODE(0x03B80E5A, 0xEDE8, 0x4B33, 0xA751, 0x6CE34EC4C700)

/**
 * @brief BLE-MIDI 1.0 Data I/O Characteristic 128-bit UUID value (RP-052 §3).
 *
 * UUID: 7772E5DB-3868-4112-A1A9-F2669D106BF3
 */
#define BLE_MIDI_IO_CHAR_UUID_VAL \
	BT_UUID_128_ENCODE(0x7772E5DB, 0x3868, 0x4112, 0xA1A9, 0xF2669D106BF3)

/** @brief BLE-MIDI 1.0 Service UUID pointer for GATT definitions. */
#define BT_UUID_MIDI_SERVICE BT_UUID_DECLARE_128(BLE_MIDI_SERVICE_UUID_VAL)
/** @brief BLE-MIDI 1.0 Data I/O Characteristic UUID pointer for GATT definitions. */
#define BT_UUID_MIDI_IO_CHAR BT_UUID_DECLARE_128(BLE_MIDI_IO_CHAR_UUID_VAL)
#endif /* CONFIG_BT */

/**
 * @brief Encode a BLE-MIDI header byte from a 13-bit millisecond timestamp.
 *
 * @param ts_ms Monotonic timestamp in milliseconds (lower 13 bits used).
 * @return Encoded header byte (bit 7 = 1, bit 6 = 0, bits 5:0 = timestampHigh).
 */
static inline uint8_t ble_midi_header_byte(uint16_t ts_ms)
{
	return (uint8_t)(BLE_MIDI_HEADER_VALID |
			 ((ts_ms >> BLE_MIDI_TS_HIGH_SHIFT) & BLE_MIDI_TS_HIGH_MASK));
}

/**
 * @brief Encode a BLE-MIDI timestamp byte from a 13-bit millisecond timestamp.
 *
 * @param ts_ms Monotonic timestamp in milliseconds (lower 7 bits used).
 * @return Encoded timestamp byte (bit 7 = 1, bits 6:0 = timestampLow).
 */
static inline uint8_t ble_midi_timestamp_byte(uint16_t ts_ms)
{
	return (uint8_t)(BLE_MIDI_MSB_BIT | (ts_ms & BLE_MIDI_TS_LOW_MASK));
}

/**
 * @brief Callback invoked for each UMP decoded from a BLE-MIDI packet.
 *
 * @param ump          Decoded Universal MIDI Packet.
 * @param timestamp_ms 13-bit sender timestamp in milliseconds (0 to 8191).
 * @param user_data    Opaque context pointer passed to ble_midi_rx_init().
 */
typedef void (*ble_midi_rx_cb_t)(struct midi_ump ump, uint16_t timestamp_ms, void *user_data);

/**
 * @brief Stateful BLE-MIDI 1.0 packet receiver (BLE packets to UMP).
 */
struct ble_midi_rx {
	/** @cond INTERNAL_HIDDEN */
	struct midi1_ump_rx ump_rx;
	ble_midi_rx_cb_t cb;
	void *user_data;
	bool in_sysex;
	uint16_t last_ts_ms;
	/** @endcond */
};

/**
 * @brief Stateful BLE-MIDI 1.0 packet transmitter (UMP to BLE packets).
 */
struct ble_midi_tx {
	/** @cond INTERNAL_HIDDEN */
	struct midi1_ump_tx ump_tx;
	/** @endcond */
};

/**
 * @brief Builder state for coalescing multiple UMPs into one BLE-MIDI packet.
 */
struct ble_midi_tx_pkt {
	/** @brief Destination payload buffer. */
	uint8_t *buf;
	/** @brief Maximum usable payload size (typically ``ATT_MTU - 3``). */
	size_t capacity;
	/** @brief Current number of encoded bytes in ``buf``. */
	size_t len;
	/** @cond INTERNAL_HIDDEN */
	uint8_t ts_high;
	uint8_t ts_low;
	bool has_ts_low;
	bool wrapped;
	/** @endcond */
};

/**
 * @brief Initialise a BLE-MIDI 1.0 packet receiver instance.
 *
 * When ``cfg`` is non-NULL, the referenced configuration structure must remain
 * valid for the lifetime of ``rx``.
 *
 * @param rx        Receiver instance to initialise.
 * @param cfg       Optional MIDI 1.0 receiver configuration; NULL defaults to
 *                  UMP group 0.
 * @param cb        Callback invoked for each decoded UMP packet.
 * @param user_data Opaque pointer forwarded to ``cb``.
 * @return 0 on success, or ``-EINVAL`` if ``rx`` is NULL or ``cfg->ump_group``
 *         exceeds 15.
 */
int ble_midi_rx_init(struct ble_midi_rx *rx, const struct midi1_ump_rx_config *cfg,
		     ble_midi_rx_cb_t cb, void *user_data);

/**
 * @brief Reset receiver runtime state whilst preserving configuration.
 *
 * Should be called on BLE link disconnect so an interrupted multi-packet
 * SysEx transfer does not corrupt a subsequent connection.
 *
 * @param rx Receiver instance to reset.
 */
void ble_midi_rx_reset(struct ble_midi_rx *rx);

/**
 * @brief Decode one BLE-MIDI 1.0 packet payload into UMP callbacks.
 *
 * Handles header and 13-bit timestamp decoding (including timestampLow wrap),
 * intra-packet running status (including preservation across System Common and
 * System Real-Time messages and cancellation at packet end), multi-packet
 * SysEx continuations, and System Real-Time interleaved inside SysEx.
 *
 * @param rx   Receiver instance.
 * @param data Pointer to raw BLE-MIDI GATT characteristic payload.
 * @param len  Length of ``data`` in bytes (minimum 2).
 * @return Number of UMP packets emitted on success (>= 0), or ``-EINVAL`` if
 *         arguments are NULL or the BLE-MIDI framing is malformed.
 */
int ble_midi_rx_packet(struct ble_midi_rx *rx, const uint8_t *data, size_t len);

/**
 * @brief Initialise a BLE-MIDI 1.0 packet transmitter instance.
 *
 * @param tx Transmitter instance to initialise.
 * @return 0 on success, or ``-EINVAL`` if ``tx`` is NULL.
 */
int ble_midi_tx_init(struct ble_midi_tx *tx);

/**
 * @brief Reset transmitter runtime state.
 *
 * Should be called on BLE link disconnect to clear any unfinished SysEx state.
 *
 * @param tx Transmitter instance to reset.
 */
void ble_midi_tx_reset(struct ble_midi_tx *tx);

/**
 * @brief Encode one UMP packet into a BLE-MIDI 1.0 GATT payload.
 *
 * Supports UMP Message Types 1 (System Common / Real-Time), 2 (MIDI 1.0
 * Channel Voice), and 3 (64-bit Data / SysEx7). Multi-UMP SysEx7 sequences
 * produce RP-052 continuation packets (no timestamp byte after header) and
 * terminate with a timestamp byte preceding EOX (0xF7).
 *
 * @param tx           Transmitter instance.
 * @param ump          Universal MIDI Packet to encode.
 * @param timestamp_ms Sender monotonic timestamp in milliseconds (13-bit).
 * @param out          Destination buffer (at least ``BLE_MIDI_TX_MAX_PACKET_LEN``
 *                     bytes for arbitrary single-UMP packets).
 * @param out_size     Capacity of ``out`` in bytes.
 * @return Number of bytes written to ``out`` (0 to 11) on success, or negative
 *         errno on failure:
 *         ``-EINVAL`` for NULL arguments or malformed UMP fields,
 *         ``-ENOBUFS`` if ``out_size`` is too small,
 *         ``-ENOTSUP`` for unsupported UMP message types.
 */
int ble_midi_tx_encode(struct ble_midi_tx *tx, const struct midi_ump ump, uint16_t timestamp_ms,
		       uint8_t *out, size_t out_size);

/**
 * @brief Initialise a BLE-MIDI TX packet builder for MTU-aware coalescing.
 *
 * @param pkt      Packet builder state to initialise.
 * @param buf      Destination buffer for the coalesced BLE-MIDI payload.
 * @param capacity Maximum payload length in bytes (e.g. ``ATT_MTU - 3``).
 */
void ble_midi_tx_pkt_begin(struct ble_midi_tx_pkt *pkt, uint8_t *buf, size_t capacity);

/**
 * @brief Append one UMP into an in-progress BLE-MIDI TX packet.
 *
 * When ``pkt->len == 0``, encodes a full BLE-MIDI packet header and message.
 * When ``pkt->len > 0``, coalesces subsequent Channel Voice, System Common,
 * System Real-Time, or in-progress SysEx7 chunks into the same BLE-MIDI
 * packet whilst enforcing the RP-052 §9 rule of at most one ``timestampLow``
 * wrap per packet.
 *
 * Neither ``tx`` nor ``pkt`` is modified when returning ``-EAGAIN`` or
 * ``-ENOBUFS``; the caller should transmit ``pkt->buf`` (length ``pkt->len``),
 * call ble_midi_tx_pkt_begin(), and retry appending the same UMP.
 *
 * @param tx           Transmitter instance.
 * @param pkt          Packet builder initialised by ble_midi_tx_pkt_begin().
 * @param ump          Universal MIDI Packet to append.
 * @param timestamp_ms Sender monotonic timestamp in milliseconds (13-bit).
 * @return Number of bytes appended (>= 0) on success, or negative errno:
 *         ``-EAGAIN`` if the packet must be flushed before encoding ``ump``
 *         (e.g. timestamp wrap limit or switching into a new SysEx),
 *         ``-ENOBUFS`` if ``pkt`` lacks remaining capacity,
 *         ``-EINVAL`` or ``-ENOTSUP`` for invalid or unsupported UMPs.
 */
int ble_midi_tx_pkt_append(struct ble_midi_tx *tx, struct ble_midi_tx_pkt *pkt,
			   const struct midi_ump ump, uint16_t timestamp_ms);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_AUDIO_BLE_MIDI_H_ */
