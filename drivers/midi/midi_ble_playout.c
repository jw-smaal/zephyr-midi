/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_ble_playout.c
 * @brief Fixed-lookahead RX timestamp playout buffer for BLE-MIDI 1.0 (RP-052).
 *
 * Tracks the offset and first-order clock skew between the BLE Central's
 * 13-bit RP-052 millisecond timestamps and the local Zephyr tick counter,
 * scheduling UMP delivery on the system workqueue to remove BLE
 * connection-interval bunching and RF retransmission jitter.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-19
 */

#include "midi_ble_playout.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/ble_midi.h>
#include <zephyr/sys/util.h>

/*
 * RP-052 §9 timestamps are 13-bit millisecond counters (0 to 8191 ms).
 * HALF_PERIOD is used to unwrap signed deltas across the 8192 ms boundary.
 */
#define MIDI_BLE_TS_PERIOD_MS           8192
#define MIDI_BLE_TS_HALF_PERIOD_MS      4096

/*
 * If no packet arrives for 4000 ms (roughly half the 13-bit period), a wrap
 * can no longer be distinguished from a normal gap, so the clock offset is
 * resynchronised from scratch.
 */
#define MIDI_BLE_RX_RESYNC_IDLE_MS      4000

/* Sudden offset discontinuity (> 500 ms) triggers immediate resync. */
#define MIDI_BLE_RX_RESYNC_JUMP_MS      500

/*
 * Minimum-offset and first-order clock-skew tracking. Because some MCUs clock
 * SysTick from an internal RC oscillator (for example, FIRC at +/-2% =
 * +/-20,000 ppm) rather than a quartz crystal, the local clock can run faster
 * than the BLE Central's crystal. A 0th-order window minimum alone lags a
 * rising ramp by up to two full windows and can exhaust the lookahead margin.
 * Tracking the skew rate in fixed-point 1/256-tick-per-millisecond units
 * (MIDI_BLE_RX_DRIFT_SCALE) keeps offset_ticks aligned with the true clock
 * ratio across +/-20,000 ppm, whilst a 1000 ms window spans the BLE
 * connection-interval beat cycle and residual offset corrections are bled
 * smoothly at <= 250 us per packet. Requiring at least 4 samples prevents
 * sparse single notes that encounter an RF delay from shifting the baseline.
 */
#define MIDI_BLE_RX_OFFSET_WINDOW_MS    1000
#define MIDI_BLE_RX_OFFSET_MIN_SAMPLES  4U
#define MIDI_BLE_RX_OFFSET_DRIFT_MAX_MS 20
#define MIDI_BLE_RX_OFFSET_BLEED_US     250
#define MIDI_BLE_RX_DRIFT_SCALE         256
#define MIDI_BLE_RX_DRIFT_UP_DIV        2
#define MIDI_BLE_RX_DRIFT_DOWN_DIV      4

static int32_t playout_unwrap_delta_ms(uint16_t ts13, uint16_t last_ts13)
{
	int32_t delta_ms = (int32_t)((ts13 - last_ts13) & BLE_MIDI_TIMESTAMP_MASK);

	if (delta_ms >= MIDI_BLE_TS_HALF_PERIOD_MS) {
		delta_ms -= MIDI_BLE_TS_PERIOD_MS;
	}

	return delta_ms;
}

static void playout_reset_baseline(struct midi_ble_rx_playout *po, int64_t offset_ticks,
				   int64_t now_ticks)
{
	po->offset_ticks = offset_ticks;
	po->offset_q8 = offset_ticks * MIDI_BLE_RX_DRIFT_SCALE;
	po->drift_q8_per_ms = 0;
	po->window_start_ticks = now_ticks;
	po->window_min_offset_ticks = offset_ticks;
	po->pending_drift_ticks = 0;
	po->window_samples = 1U;
}

static void playout_track_window(struct midi_ble_rx_playout *po, int64_t obs_offset_ticks,
				 int64_t now_ticks, int64_t drift_max_ticks,
				 int64_t drift_rate_max_q8)
{
	const int64_t window_ticks = (int64_t)k_ms_to_ticks_near64(MIDI_BLE_RX_OFFSET_WINDOW_MS);
	const int64_t bleed_ticks = (int64_t)k_us_to_ticks_ceil64(MIDI_BLE_RX_OFFSET_BLEED_US);

	/*
	 * Track the minimum observed offset over the current window: RF retries
	 * raise obs_offset_ticks, whereas genuine upward clock drift lifts the
	 * window minimum.
	 */
	if (obs_offset_ticks < po->window_min_offset_ticks) {
		po->window_min_offset_ticks = obs_offset_ticks;
	}
	po->window_samples++;

	if ((now_ticks - po->window_start_ticks) >= window_ticks) {
		if (po->window_samples >= MIDI_BLE_RX_OFFSET_MIN_SAMPLES &&
		    po->window_min_offset_ticks > po->offset_ticks) {
			int64_t excess = MIN(po->window_min_offset_ticks - po->offset_ticks,
					     drift_max_ticks);
			int64_t rate_step = (excess * MIDI_BLE_RX_DRIFT_SCALE) /
					    (MIDI_BLE_RX_DRIFT_UP_DIV *
					     MIDI_BLE_RX_OFFSET_WINDOW_MS);

			po->pending_drift_ticks = excess;
			po->drift_q8_per_ms = CLAMP(po->drift_q8_per_ms + rate_step,
						    -drift_rate_max_q8, drift_rate_max_q8);
		}
		po->window_start_ticks = now_ticks;
		po->window_min_offset_ticks = obs_offset_ticks;
		po->window_samples = 1U;
	}

	if (po->pending_drift_ticks > 0) {
		if (po->pending_drift_ticks > bleed_ticks) {
			po->offset_ticks += bleed_ticks;
			po->pending_drift_ticks -= bleed_ticks;
		} else {
			po->offset_ticks += po->pending_drift_ticks;
			po->pending_drift_ticks = 0;
		}
		po->offset_q8 = po->offset_ticks * MIDI_BLE_RX_DRIFT_SCALE;
	}
}

static void playout_update_offset(struct midi_ble_rx_playout *po, int64_t obs_offset_ticks,
				  int64_t now_ticks)
{
	const int64_t jump_resync_ticks = (int64_t)k_ms_to_ticks_near64(MIDI_BLE_RX_RESYNC_JUMP_MS);
	const int64_t drift_max_ticks =
		(int64_t)k_ms_to_ticks_near64(MIDI_BLE_RX_OFFSET_DRIFT_MAX_MS);
	const int64_t drift_rate_max_q8 =
		(drift_max_ticks * MIDI_BLE_RX_DRIFT_SCALE) / MIDI_BLE_RX_OFFSET_WINDOW_MS;
	int64_t diff_ticks = obs_offset_ticks - po->offset_ticks;

	if (diff_ticks > jump_resync_ticks || diff_ticks < -jump_resync_ticks) {
		/* Large discontinuity in sender clock -> resync immediately. */
		playout_reset_baseline(po, obs_offset_ticks, now_ticks);
		return;
	}

	if (obs_offset_ticks < po->offset_ticks) {
		/*
		 * RP-052 §9: Sender timestamps are never in the future, so a
		 * lower observed offset reflects lower BLE transport delay.
		 * Also nudge the skew estimate gently downward in case the
		 * predicted rate overshot.
		 */
		int64_t err_ticks = po->offset_ticks - obs_offset_ticks;
		int64_t rate_step = (err_ticks * MIDI_BLE_RX_DRIFT_SCALE) /
				    (MIDI_BLE_RX_DRIFT_DOWN_DIV * MIDI_BLE_RX_OFFSET_WINDOW_MS);

		po->offset_ticks = obs_offset_ticks;
		po->offset_q8 = po->offset_ticks * MIDI_BLE_RX_DRIFT_SCALE;
		po->drift_q8_per_ms = CLAMP(po->drift_q8_per_ms - rate_step,
					    -drift_rate_max_q8, drift_rate_max_q8);
		po->window_start_ticks = now_ticks;
		po->window_min_offset_ticks = obs_offset_ticks;
		po->pending_drift_ticks = 0;
		po->window_samples = 1U;
		return;
	}

	playout_track_window(po, obs_offset_ticks, now_ticks, drift_max_ticks, drift_rate_max_q8);
}

static int64_t midi_ble_rx_compute_due_ticks(struct midi_ble_rx_playout *po, uint16_t ts13,
					     int64_t now_ticks)
{
	const int64_t lookahead_ticks =
		(int64_t)k_ms_to_ticks_near64(CONFIG_MIDI_BLE_RX_PLAYOUT_LOOKAHEAD_MS);
	const int64_t idle_resync_ticks = (int64_t)k_ms_to_ticks_near64(MIDI_BLE_RX_RESYNC_IDLE_MS);
	int64_t sender_ticks;
	int64_t due_ticks;

	ts13 &= BLE_MIDI_TIMESTAMP_MASK;

	/*
	 * Resync if not yet locked or if the link has been idle long enough
	 * that a 13-bit (8192 ms) timestamp wrap is ambiguous.
	 */
	if (!po->synced || (now_ticks - po->last_rx_ticks) >= idle_resync_ticks) {
		po->synced = true;
		po->last_ts13 = ts13;
		/*
		 * Anchor sender_ms above one full 13-bit period so it stays
		 * non-negative for k_ms_to_ticks_near64() even if a peer emits
		 * a slight backward timestamp, and convert the cumulative
		 * millisecond count directly to ticks to avoid per-delta
		 * rounding drift on non-integer tick rates.
		 */
		po->sender_ms = (int64_t)MIDI_BLE_TS_PERIOD_MS + (int64_t)ts13;
		sender_ticks = (int64_t)k_ms_to_ticks_near64((uint64_t)po->sender_ms);
		playout_reset_baseline(po, now_ticks - sender_ticks, now_ticks);
	} else {
		int32_t delta_ms = playout_unwrap_delta_ms(ts13, po->last_ts13);
		int64_t obs_offset_ticks;

		po->last_ts13 = ts13;
		po->sender_ms = MAX(po->sender_ms + (int64_t)delta_ms,
				    (int64_t)MIDI_BLE_TS_PERIOD_MS);

		/*
		 * Advance the predicted offset by the estimated local-vs-sender
		 * clock skew so RC oscillator drift does not erode the
		 * lookahead margin between minimum-tracking windows.
		 */
		po->offset_q8 += (int64_t)delta_ms * po->drift_q8_per_ms;
		po->offset_ticks = po->offset_q8 / MIDI_BLE_RX_DRIFT_SCALE;

		sender_ticks = (int64_t)k_ms_to_ticks_near64((uint64_t)po->sender_ms);
		obs_offset_ticks = now_ticks - sender_ticks;
		playout_update_offset(po, obs_offset_ticks, now_ticks);
	}

	po->last_rx_ticks = now_ticks;
	due_ticks = sender_ticks + po->offset_ticks + lookahead_ticks;

	/*
	 * Preserve strict FIFO ordering for chords and multi-chunk SysEx7 even
	 * when offset_ticks steps down during a burst.
	 */
	if (k_msgq_num_used_get(&po->queue) > 0U) {
		due_ticks = MAX(due_ticks, po->last_due_ticks);
	}

	po->last_due_ticks = due_ticks;
	return due_ticks;
}

static void midi_ble_rx_work_handler(struct k_work *work)
{
	struct k_work_delayable *dwork = k_work_delayable_from_work(work);
	struct midi_ble_rx_playout *po = CONTAINER_OF(dwork, struct midi_ble_rx_playout, work);

	while (true) {
		struct midi_ble_rx_item item;
		int64_t now_ticks;
		bool ready = false;

		k_mutex_lock(&po->lock, K_FOREVER);
		if (k_msgq_peek(&po->queue, &item) != 0) {
			k_mutex_unlock(&po->lock);
			break;
		}

		now_ticks = k_uptime_ticks();
		if (item.due_ticks <= now_ticks) {
			(void)k_msgq_get(&po->queue, &item, K_NO_WAIT);
			ready = true;
		} else {
			int64_t remaining = item.due_ticks - now_ticks;

			k_work_reschedule(&po->work, K_TICKS((k_ticks_t)remaining));
		}
		k_mutex_unlock(&po->lock);

		if (!ready) {
			break;
		}

		if (po->deliver_cb != NULL) {
			po->deliver_cb(item.ump, po->user_data);
		}
	}
}

void midi_ble_rx_playout_init(struct midi_ble_rx_playout *po,
			      midi_ble_rx_playout_cb_t deliver_cb, void *user_data)
{
	k_mutex_init(&po->lock);
	k_work_init_delayable(&po->work, midi_ble_rx_work_handler);
	k_msgq_init(&po->queue, (char *)po->queue_buf, sizeof(struct midi_ble_rx_item),
		    CONFIG_MIDI_BLE_RX_PLAYOUT_QUEUE_SIZE);
	po->deliver_cb = deliver_cb;
	po->user_data = user_data;
	midi_ble_rx_playout_reset(po);
}

void midi_ble_rx_playout_reset(struct midi_ble_rx_playout *po)
{
	k_mutex_lock(&po->lock, K_FOREVER);
	(void)k_work_cancel_delayable(&po->work);
	k_msgq_purge(&po->queue);
	po->synced = false;
	po->last_ts13 = 0U;
	po->sender_ms = 0;
	po->offset_ticks = 0;
	po->offset_q8 = 0;
	po->drift_q8_per_ms = 0;
	po->last_rx_ticks = 0;
	po->last_due_ticks = 0;
	po->window_start_ticks = 0;
	po->window_min_offset_ticks = 0;
	po->pending_drift_ticks = 0;
	po->window_samples = 0U;
	k_mutex_unlock(&po->lock);
}

int midi_ble_rx_playout_push(struct midi_ble_rx_playout *po, struct midi_ump ump, uint16_t ts13)
{
	struct midi_ble_rx_item item;
	int64_t now_ticks;
	int64_t due_ticks;
	bool was_empty;

	k_mutex_lock(&po->lock, K_FOREVER);

	if (k_msgq_num_free_get(&po->queue) == 0U) {
		k_mutex_unlock(&po->lock);
		return -ENOBUFS;
	}

	now_ticks = k_uptime_ticks();
	due_ticks = midi_ble_rx_compute_due_ticks(po, ts13, now_ticks);

	was_empty = (k_msgq_num_used_get(&po->queue) == 0U);
	item.ump = ump;
	item.due_ticks = due_ticks;
	(void)k_msgq_put(&po->queue, &item, K_NO_WAIT);

	/*
	 * Only reschedule when inserting into an empty queue: because
	 * due_ticks is monotonically non-decreasing, a newly appended item can
	 * never be due earlier than the existing head already armed on po->work.
	 */
	if (was_empty) {
		int64_t remaining = due_ticks - now_ticks;

		if (remaining <= 0) {
			k_work_reschedule(&po->work, K_NO_WAIT);
		} else {
			k_work_reschedule(&po->work, K_TICKS((k_ticks_t)remaining));
		}
	}

	k_mutex_unlock(&po->lock);
	return 0;
}
