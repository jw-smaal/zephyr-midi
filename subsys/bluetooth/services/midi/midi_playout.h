/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_playout.h
 * @brief Internal RX timestamp playout buffer for the BLE-MIDI service.
 *
 * Schedules incoming UMP packets using the sender's 13-bit RP-052 millisecond
 * timestamps and a fixed lookahead delay so Bluetooth LE connection-interval
 * bunching and RF retransmission jitter are removed prior to delivery.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-23
 */

#ifndef ZEPHYR_SUBSYS_BLUETOOTH_SERVICES_MIDI_PLAYOUT_H_
#define ZEPHYR_SUBSYS_BLUETOOTH_SERVICES_MIDI_PLAYOUT_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/kernel.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Delivery callback invoked from the system workqueue when an item is due.
 *
 * @param ump       Universal MIDI Packet ready for delivery.
 * @param user_data Opaque pointer registered with bt_midi_rx_playout_init().
 */
typedef void (*bt_midi_rx_playout_cb_t)(struct midi_ump ump, void *user_data);

/** @brief Single scheduled entry in the RX playout FIFO. */
struct bt_midi_rx_item {
	struct midi_ump ump;
	int64_t due_ticks;
};

/**
 * @brief Per-instance RX playout buffer and clock-skew tracker state.
 *
 * - A FIFO ``k_msgq`` suffices because ``due_ticks`` is clamped to be
 *   monotonically non-decreasing, which also guarantees strict FIFO delivery
 *   for simultaneous chord notes and multi-chunk SysEx7.
 * - Scheduled delivery uses ``k_work_delayable`` on the system workqueue
 *   rather than a ``k_timer`` ISR so ``deliver_cb`` always executes in thread
 *   context (safe for UART bridging, mutexes, and logging).
 * - Lock ordering: caller's ``rx_lock`` -> ``po->lock``. ``po->lock`` is never
 *   held across ``deliver_cb``.
 */
struct bt_midi_rx_playout {
	struct k_mutex lock;
	struct k_work_delayable work;
	struct k_msgq queue;
	struct bt_midi_rx_item queue_buf[CONFIG_BT_MIDI_RX_PLAYOUT_QUEUE_SIZE];
	bt_midi_rx_playout_cb_t deliver_cb;
	void *user_data;
	bool synced;
	uint16_t last_ts13;
	int64_t sender_ms;
	int64_t offset_ticks;
	int64_t offset_q8;
	int64_t drift_q8_per_ms;
	int64_t last_rx_ticks;
	int64_t last_due_ticks;
	int64_t window_start_ticks;
	int64_t window_min_offset_ticks;
	int64_t pending_drift_ticks;
	uint32_t window_samples;
};

/**
 * @brief Initialise an RX playout instance.
 *
 * @param po         Playout instance to initialise.
 * @param deliver_cb Callback invoked on the system workqueue when items are due.
 * @param user_data  Opaque pointer passed to @p deliver_cb.
 */
void bt_midi_rx_playout_init(struct bt_midi_rx_playout *po,
			     bt_midi_rx_playout_cb_t deliver_cb, void *user_data);

/**
 * @brief Cancel pending work, purge queued packets, and clear clock-sync state.
 *
 * @param po Playout instance to reset.
 */
void bt_midi_rx_playout_reset(struct bt_midi_rx_playout *po);

/**
 * @brief Enqueue an incoming UMP packet for timestamped playout.
 *
 * @param po   Playout instance.
 * @param ump  Decoded Universal MIDI Packet.
 * @param ts13 Sender 13-bit RP-052 millisecond timestamp.
 *
 * @retval 0        Packet queued and work item armed if required.
 * @retval -ENOBUFS Playout queue is full; packet was dropped.
 */
int bt_midi_rx_playout_push(struct bt_midi_rx_playout *po, struct midi_ump ump, uint16_t ts13);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_SUBSYS_BLUETOOTH_SERVICES_MIDI_PLAYOUT_H_ */
