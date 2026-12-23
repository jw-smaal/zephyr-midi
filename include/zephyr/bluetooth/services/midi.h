/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi.h
 * @brief Bluetooth LE MIDI 1.0 (MMA/AMEI RP-052) GATT service API.
 * @ingroup bt_midi
 *
 * Exposes the standard RP-052 BLE-MIDI Service and Data I/O Characteristic
 * UUIDs together with a transport-level Universal MIDI Packet (UMP) interface
 * (``struct midi_ump`` from ``<zephyr/audio/midi.h>``).
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-23
 */

#ifndef ZEPHYR_INCLUDE_BLUETOOTH_SERVICES_MIDI_H_
#define ZEPHYR_INCLUDE_BLUETOOTH_SERVICES_MIDI_H_

#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/bluetooth/uuid.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup bt_midi Bluetooth LE MIDI 1.0 Service
 * @ingroup bluetooth
 * @{
 */

/**
 * @brief BLE-MIDI 1.0 Service 128-bit UUID value (RP-052 §3).
 *
 * UUID: 03B80E5A-EDE8-4B33-A751-6CE34EC4C700
 */
#define BT_UUID_MIDI_SERVICE_VAL \
	BT_UUID_128_ENCODE(0x03B80E5A, 0xEDE8, 0x4B33, 0xA751, 0x6CE34EC4C700)

/**
 * @brief BLE-MIDI 1.0 Data I/O Characteristic 128-bit UUID value (RP-052 §3).
 *
 * UUID: 7772E5DB-3868-4112-A1A9-F2669D106BF3
 */
#define BT_UUID_MIDI_IO_CHAR_VAL \
	BT_UUID_128_ENCODE(0x7772E5DB, 0x3868, 0x4112, 0xA1A9, 0xF2669D106BF3)

/** @brief BLE-MIDI 1.0 Service UUID pointer for GATT definitions. */
#define BT_UUID_MIDI_SERVICE BT_UUID_DECLARE_128(BT_UUID_MIDI_SERVICE_VAL)

/** @brief BLE-MIDI 1.0 Data I/O Characteristic UUID pointer for GATT definitions. */
#define BT_UUID_MIDI_IO_CHAR BT_UUID_DECLARE_128(BT_UUID_MIDI_IO_CHAR_VAL)

/**
 * @brief Application callbacks for the Bluetooth LE MIDI service.
 *
 * Instances of this structure may reside in read-only memory (ROM).
 */
struct bt_midi_ops {
	/**
	 * @brief Invoked when a complete Universal MIDI Packet is received.
	 *
	 * Executes on the system workqueue with no service locks held when
	 * ``CONFIG_BT_MIDI_RX_PLAYOUT`` is enabled, or on the Bluetooth RX
	 * thread (holding the service RX mutex) when disabled.
	 *
	 * @param ump       Received Universal MIDI Packet.
	 * @param user_data Opaque pointer supplied to bt_midi_set_ops().
	 */
	void (*rx_packet_cb)(const struct midi_ump ump, void *user_data);
};

/**
 * @brief Buffer overrun diagnostic counters reported by the BLE-MIDI service.
 */
struct bt_midi_stats {
	/** @brief Number of malformed packets or dropped playout RX packets. */
	uint32_t rx_overruns;
	/** @brief Number of regular TX packets rejected due to a full queue or MTU limit. */
	uint32_t tx_overruns;
	/** @brief Number of System Real-Time TX packets rejected due to a full queue or MTU limit. */
	uint32_t tx_rt_overruns;
};

/**
 * @brief Register application receive callbacks for the BLE-MIDI service.
 *
 * @param ops       Pointer to callback structure (may reside in ROM), or NULL
 *                  to clear callbacks.
 * @param user_data Opaque context pointer forwarded to @p ops callbacks.
 *
 * @retval 0 Callbacks updated.
 */
int bt_midi_set_ops(const struct bt_midi_ops *ops, void *user_data);

/**
 * @brief Configure the UMP group assigned to incoming BLE-MIDI packets.
 *
 * Resets the RX parser state (and playout buffer, when enabled) so partially
 * received transfers cannot span a group change.
 *
 * @param group UMP group number (0 to 15).
 *
 * @retval 0       UMP group updated.
 * @retval -EINVAL @p group exceeds 15.
 */
int bt_midi_set_ump_group(uint8_t group);

/**
 * @brief Queue a Universal MIDI Packet for transmission over BLE-MIDI.
 *
 * This function is ISR-safe and non-blocking. System Real-Time messages
 * (0xF8 to 0xFF) are placed in a priority queue drained ahead of regular
 * traffic. Transmission is performed on the system workqueue with MTU-aware
 * coalescing up to ``min(ATT_MTU - 3, CONFIG_BT_MIDI_TX_MAX_PAYLOAD)``.
 *
 * @param ump Universal MIDI Packet to transmit.
 *
 * @retval 0        Packet queued for transmission.
 * @retval -ENOTCONN No active BLE Central connection.
 * @retval -ENOBUFS Target transmit queue is full; packet was dropped.
 */
int bt_midi_send(const struct midi_ump ump);

/**
 * @brief Read diagnostic overrun counters from the BLE-MIDI service.
 *
 * @param stats Output structure receiving current counter values.
 *
 * @retval 0       Counters copied to @p stats.
 * @retval -EINVAL @p stats is NULL.
 */
int bt_midi_get_stats(struct bt_midi_stats *stats);

/**
 * @brief Reset diagnostic overrun counters on the BLE-MIDI service to zero.
 *
 * @retval 0 Counters cleared.
 */
int bt_midi_reset_stats(void);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_BLUETOOTH_SERVICES_MIDI_H_ */
