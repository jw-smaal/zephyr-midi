/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi.c
 * @brief Bluetooth LE MIDI 1.0 (MMA/AMEI RP-052) GATT peripheral service.
 *
 * Implements the RP-052 GATT service and exposes a Universal MIDI Packet
 * (UMP) interface (``<zephyr/bluetooth/services/midi.h>``) using
 * ``<zephyr/audio/ble_midi.h>``.
 *
 * Transmit calls (bt_midi_send()) are ISR-safe and non-blocking: UMP packets
 * are timestamped at call time, queued into priority real-time or regular
 * message queues, and coalesced up to ``ATT_MTU - 3`` by a system workqueue
 * item.
 *
 * On the receive path, Bluetooth LE delivers GATT writes in bursts aligned to
 * the connection interval (up to 15 ms per RP-052 §4) and RF retransmissions,
 * which bunches events together on arrival. When ``CONFIG_BT_MIDI_RX_PLAYOUT``
 * is enabled, incoming UMP packets are held in a fixed-lookahead playout buffer
 * keyed to the sender's 13-bit RP-052 millisecond timestamps (RP-052 §9) so
 * inter-event spacing is restored before invoking the application callback.
 *
 * Key design decisions:
 * - Single Central: RP-052 defines one fixed GATT service and characteristic
 *   UUID with no virtual-cable index. Additional peripheral connections and
 *   writes from non-active connections are ignored or rejected.
 * - Locking hierarchy: ``conn_lock`` and ``ops_lock`` are ISR-safe leaf
 *   spinlocks never held across callbacks or bt_conn_unref().
 *   ``rx_lock`` -> ``rx_playout.lock`` is strictly one-way, and neither lock is
 *   held across ``ops->rx_packet_cb()`` when playout is enabled. ``tx_lock``
 *   does not nest with ``rx_lock`` or ``rx_playout.lock``.
 * - TX shadow commit and retry: ``tx_state`` (encoder state and 64-bit
 *   monotonic timestamp floor) is committed only after bt_gatt_notify_cb()
 *   succeeds. Transient failures retain ``tx_pkt_buf`` and retry on notify
 *   completion or after ``BT_MIDI_TX_RETRY_MS`` so multi-packet SysEx remains
 *   intact.
 * - RX callback context: system workqueue with no service locks held when
 *   ``CONFIG_BT_MIDI_RX_PLAYOUT`` is enabled; Bluetooth RX thread (holding
 *   ``rx_lock``) when disabled.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-23
 */

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/ble_midi.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/services/midi.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
#include "midi_playout.h"
#endif

LOG_MODULE_REGISTER(bt_midi, CONFIG_BT_MIDI_LOG_LEVEL);

#define BT_MIDI_GATT_CHAR_ATTR_IDX       1U
#define BT_MIDI_SUPERVISION_TIMEOUT_10MS 400U
#define BT_MIDI_CONN_US_PER_MS           1000U
#define BT_MIDI_CONN_FRAC_DIV            10U
#define BT_MIDI_SUPERVISION_UNIT_MS      10U
#define BT_MIDI_TX_WORK_MAX_LOOPS        8U
#define BT_MIDI_TX_RETRY_MS              5U
#define BT_MIDI_UMP_GROUP_MAX            15U

BUILD_ASSERT(CONFIG_BT_MIDI_CONN_INTERVAL_MIN <= CONFIG_BT_MIDI_CONN_INTERVAL_MAX,
	     "CONFIG_BT_MIDI_CONN_INTERVAL_MIN must not exceed CONFIG_BT_MIDI_CONN_INTERVAL_MAX");

#if defined(CONFIG_BT_MIDI_ENCRYPT)
#define BT_MIDI_GATT_PERMS (BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT)
#else
#define BT_MIDI_GATT_PERMS (BT_GATT_PERM_READ | BT_GATT_PERM_WRITE)
#endif

struct bt_midi_tx_item {
	struct midi_ump ump;
	int64_t timestamp_ms;
	bool is_rt;
};

/*
 * Committed or shadow TX state paired with the built packet in tx_pkt_buf.
 * Bundled so a successful bt_gatt_notify_cb() commits encoder state and the
 * 64-bit monotonic timestamp floor in one assignment.
 */
struct bt_midi_tx_state {
	struct ble_midi_tx encoder;
	int64_t last_ts_ms;
	bool has_last_ts;
};

struct bt_midi_ctx {
	const struct bt_gatt_service_static *svc;
	struct midi1_ump_rx_config rx_ump_cfg;

	struct k_mutex tx_lock;
	struct k_mutex rx_lock;
	struct k_spinlock ops_lock;
	struct k_spinlock conn_lock;

	const struct bt_midi_ops *ops;
	void *user_data;

	struct ble_midi_rx rx;
	struct bt_midi_tx_state tx_state;
#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
	struct bt_midi_rx_playout rx_playout;
#endif

	struct bt_conn *conn;

	struct k_msgq tx_msgq;
	struct bt_midi_tx_item tx_msgq_buf[CONFIG_BT_MIDI_TX_QUEUE_SIZE];

	struct k_msgq tx_rt_msgq;
	struct bt_midi_tx_item tx_rt_msgq_buf[CONFIG_BT_MIDI_TX_RT_QUEUE_SIZE];

	struct k_work_delayable tx_work;
	uint8_t tx_pkt_buf[CONFIG_BT_MIDI_TX_MAX_PAYLOAD];
	struct bt_midi_tx_item pending_item;
	bool has_pending_item;
	struct bt_midi_tx_state pending_tx;
	/* Non-zero while tx_pkt_buf holds a built packet awaiting retry. */
	uint16_t pending_pkt_len;
	atomic_t tx_retry_pending;

	atomic_t rx_overruns;
	atomic_t tx_overruns;
	atomic_t tx_rt_overruns;
};

static struct bt_midi_ctx bt_midi_ctx;

static size_t bt_midi_effective_payload(struct bt_conn *conn)
{
	uint16_t mtu = bt_gatt_get_mtu(conn);
	size_t payload;

	if (mtu > BLE_MIDI_ATT_OVERHEAD) {
		payload = (size_t)(mtu - BLE_MIDI_ATT_OVERHEAD);
	} else {
		payload = BLE_MIDI_MIN_PAYLOAD_LEN;
	}

	payload = MIN(payload, (size_t)CONFIG_BT_MIDI_TX_MAX_PAYLOAD);

	return payload;
}

static bool bt_midi_tx_dequeue(struct bt_midi_ctx *ctx, struct bt_midi_tx_item *out)
{
	if (ctx->has_pending_item) {
		*out = ctx->pending_item;
		ctx->has_pending_item = false;
		return true;
	}

	if (k_msgq_get(&ctx->tx_rt_msgq, out, K_NO_WAIT) == 0) {
		return true;
	}

	if (k_msgq_get(&ctx->tx_msgq, out, K_NO_WAIT) == 0) {
		return true;
	}

	return false;
}

static bool bt_midi_tx_has_queued(struct bt_midi_ctx *ctx)
{
	return ctx->has_pending_item ||
	       k_msgq_num_used_get(&ctx->tx_rt_msgq) > 0U ||
	       k_msgq_num_used_get(&ctx->tx_msgq) > 0U;
}

static void bt_midi_tx_reset_locked(struct bt_midi_ctx *ctx)
{
	(void)k_work_cancel_delayable(&ctx->tx_work);
	atomic_set(&ctx->tx_retry_pending, 0);
	ctx->has_pending_item = false;
	ctx->pending_pkt_len = 0U;
	ctx->tx_state.has_last_ts = false;
	ctx->tx_state.last_ts_ms = 0;
	k_msgq_purge(&ctx->tx_rt_msgq);
	k_msgq_purge(&ctx->tx_msgq);
	ble_midi_tx_reset(&ctx->tx_state.encoder);
}

static bool bt_midi_notify_is_transient(int err)
{
	return err == -ENOMEM || err == -ENOBUFS || err == -EAGAIN || err == -EPERM;
}

static void bt_midi_tx_notify_complete(struct bt_conn *conn, void *user_data)
{
	struct bt_midi_ctx *ctx = (struct bt_midi_ctx *)user_data;

	ARG_UNUSED(conn);

	if (atomic_get(&ctx->tx_retry_pending) != 0) {
		(void)k_work_reschedule(&ctx->tx_work, K_NO_WAIT);
	}
}

static int bt_midi_tx_send_pkt(struct bt_midi_ctx *ctx, struct bt_conn *conn,
			       const struct bt_gatt_attr *io_attr, const uint8_t *buf,
			       uint16_t len)
{
	struct bt_gatt_notify_params params = {
		.attr = io_attr,
		.data = buf,
		.len = len,
		.func = bt_midi_tx_notify_complete,
		.user_data = ctx,
	};

	return bt_gatt_notify_cb(conn, &params);
}

static size_t bt_midi_tx_build_pkt(struct bt_midi_ctx *ctx, size_t max_payload,
				   struct bt_midi_tx_state *next)
{
	struct ble_midi_tx_pkt pkt;
	struct bt_midi_tx_item item;

	*next = ctx->tx_state;
	ble_midi_tx_pkt_begin(&pkt, ctx->tx_pkt_buf, max_payload);

	while (bt_midi_tx_dequeue(ctx, &item)) {
		int64_t ts_ms = item.timestamp_ms;
		int ret;

		/*
		 * RP-052 §9: Sender timestamps must be monotonically
		 * non-decreasing. Clamp against the last emitted 64-bit
		 * uptime timestamp so RT preemption or concurrent callers
		 * cannot send a timestamp backwards, while preserving pauses
		 * longer than half the 13-bit wrap period.
		 */
		if (next->has_last_ts && ts_ms < next->last_ts_ms) {
			ts_ms = next->last_ts_ms;
		}

		ret = ble_midi_tx_pkt_append(&next->encoder, &pkt, item.ump,
					     (uint16_t)(ts_ms & BLE_MIDI_TIMESTAMP_MASK));
		if (ret == -EAGAIN || ret == -ENOBUFS) {
			if (pkt.len > 0U) {
				/* Flush current packet and retry item next iteration. */
				ctx->pending_item = item;
				ctx->has_pending_item = true;
				break;
			}
			/* Single UMP did not fit even in an empty packet -> drop. */
			if (item.is_rt) {
				atomic_inc(&ctx->tx_rt_overruns);
			} else {
				atomic_inc(&ctx->tx_overruns);
			}
			continue;
		}

		if (ret < 0) {
			LOG_DBG("bt_midi dropped invalid TX UMP (err=%d)", ret);
			continue;
		}

		if (ret > 0) {
			next->last_ts_ms = ts_ms;
			next->has_last_ts = true;
		}
	}

	return pkt.len;
}

static void bt_midi_tx_work_handler(struct k_work *work)
{
	struct k_work_delayable *dwork = k_work_delayable_from_work(work);
	struct bt_midi_ctx *ctx = CONTAINER_OF(dwork, struct bt_midi_ctx, tx_work);
	const struct bt_gatt_attr *io_attr = &ctx->svc->attrs[BT_MIDI_GATT_CHAR_ATTR_IDX];
	struct bt_conn *conn = NULL;
	k_spinlock_key_t key;
	size_t max_payload;

	key = k_spin_lock(&ctx->conn_lock);
	if (ctx->conn != NULL) {
		conn = bt_conn_ref(ctx->conn);
	}
	k_spin_unlock(&ctx->conn_lock, key);

	if (conn == NULL || !bt_gatt_is_subscribed(conn, io_attr, BT_GATT_CCC_NOTIFY)) {
		if (conn != NULL) {
			bt_conn_unref(conn);
		}
		k_mutex_lock(&ctx->tx_lock, K_FOREVER);
		bt_midi_tx_reset_locked(ctx);
		k_mutex_unlock(&ctx->tx_lock);
		return;
	}

	max_payload = bt_midi_effective_payload(conn);

	k_mutex_lock(&ctx->tx_lock, K_FOREVER);
	atomic_set(&ctx->tx_retry_pending, 0);

	for (uint32_t loop = 0U; loop < BT_MIDI_TX_WORK_MAX_LOOPS; loop++) {
		int ret;

		if (ctx->pending_pkt_len == 0U) {
			ctx->pending_pkt_len = (uint16_t)bt_midi_tx_build_pkt(ctx, max_payload,
									      &ctx->pending_tx);
			if (ctx->pending_pkt_len == 0U) {
				break;
			}
		}

		ret = bt_midi_tx_send_pkt(ctx, conn, io_attr, ctx->tx_pkt_buf,
					  ctx->pending_pkt_len);
		if (ret == 0) {
			ctx->tx_state = ctx->pending_tx;
			ctx->pending_pkt_len = 0U;
		} else if (bt_midi_notify_is_transient(ret)) {
			atomic_set(&ctx->tx_retry_pending, 1);
			(void)k_work_reschedule(&ctx->tx_work, K_MSEC(BT_MIDI_TX_RETRY_MS));
			break;
		} else {
			ctx->pending_pkt_len = 0U;
			break;
		}

		if (!bt_midi_tx_has_queued(ctx)) {
			break;
		}
	}

	if (ctx->pending_pkt_len == 0U && bt_midi_tx_has_queued(ctx)) {
		(void)k_work_schedule(&ctx->tx_work, K_NO_WAIT);
	}

	k_mutex_unlock(&ctx->tx_lock);
	bt_conn_unref(conn);
}

static void bt_midi_deliver_ump(struct bt_midi_ctx *ctx, struct midi_ump ump)
{
	const struct bt_midi_ops *ops;
	void *cb_user_data;
	k_spinlock_key_t key;

	key = k_spin_lock(&ctx->ops_lock);
	ops = ctx->ops;
	cb_user_data = ctx->user_data;
	k_spin_unlock(&ctx->ops_lock, key);

	if (ops != NULL && ops->rx_packet_cb != NULL) {
		ops->rx_packet_cb(ump, cb_user_data);
	}
}

#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
static void bt_midi_playout_deliver_cb(struct midi_ump ump, void *user_data)
{
	struct bt_midi_ctx *ctx = (struct bt_midi_ctx *)user_data;

	bt_midi_deliver_ump(ctx, ump);
}
#endif

static void bt_midi_rx_ump_cb(struct midi_ump ump, uint16_t timestamp_ms, void *user_data)
{
	struct bt_midi_ctx *ctx = (struct bt_midi_ctx *)user_data;

#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
	if (bt_midi_rx_playout_push(&ctx->rx_playout, ump, timestamp_ms) != 0) {
		atomic_inc(&ctx->rx_overruns);
	}
#else
	ARG_UNUSED(timestamp_ms);
	bt_midi_deliver_ump(ctx, ump);
#endif
}

static ssize_t bt_midi_gatt_read(struct bt_conn *conn, const struct bt_gatt_attr *attr,
				 void *buf, uint16_t len, uint16_t offset)
{
	/*
	 * RP-052 §5: The Central reads the MIDI I/O characteristic on initial
	 * connection; the Peripheral shall respond with an empty payload.
	 */
	return bt_gatt_attr_read(conn, attr, buf, len, offset, NULL, 0U);
}

static ssize_t bt_midi_gatt_write(struct bt_conn *conn, const struct bt_gatt_attr *attr,
				  const void *buf, uint16_t len, uint16_t offset, uint8_t flags)
{
	struct bt_midi_ctx *ctx = (struct bt_midi_ctx *)attr->user_data;
	k_spinlock_key_t key;
	bool active_conn;
	int ret;

	ARG_UNUSED(flags);

	if (offset != 0U) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	}

	key = k_spin_lock(&ctx->conn_lock);
	active_conn = (ctx->conn == conn);
	k_spin_unlock(&ctx->conn_lock, key);

	if (!active_conn) {
		return BT_GATT_ERR(BT_ATT_ERR_WRITE_REQ_REJECTED);
	}

	k_mutex_lock(&ctx->rx_lock, K_FOREVER);
	ret = ble_midi_rx_packet(&ctx->rx, (const uint8_t *)buf, (size_t)len);
	k_mutex_unlock(&ctx->rx_lock);

	if (ret < 0) {
		atomic_inc(&ctx->rx_overruns);
		LOG_DBG("bt_midi malformed packet (len=%u, err=%d)", len, ret);
	}

	return (ssize_t)len;
}

static void bt_midi_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;

	ARG_UNUSED(attr);

	if (value == BT_GATT_CCC_NOTIFY) {
		LOG_INF("BLE-MIDI notifications enabled");
	} else {
		LOG_INF("BLE-MIDI notifications disabled");
		k_mutex_lock(&ctx->tx_lock, K_FOREVER);
		bt_midi_tx_reset_locked(ctx);
		k_mutex_unlock(&ctx->tx_lock);
	}
}

static void bt_midi_reset_session(struct bt_midi_ctx *ctx)
{
	k_mutex_lock(&ctx->rx_lock, K_FOREVER);
	ble_midi_rx_reset(&ctx->rx);
#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
	bt_midi_rx_playout_reset(&ctx->rx_playout);
#endif
	k_mutex_unlock(&ctx->rx_lock);

	k_mutex_lock(&ctx->tx_lock, K_FOREVER);
	bt_midi_tx_reset_locked(ctx);
	k_mutex_unlock(&ctx->tx_lock);
}

static void bt_midi_log_conn_params(const char *event, uint32_t interval_us,
				    uint16_t latency, uint16_t timeout)
{
	uint32_t ms = interval_us / BT_MIDI_CONN_US_PER_MS;
	uint32_t frac = (interval_us % BT_MIDI_CONN_US_PER_MS) / BT_MIDI_CONN_FRAC_DIV;
	uint32_t timeout_ms = (uint32_t)timeout * BT_MIDI_SUPERVISION_UNIT_MS;

	LOG_INF("BLE-MIDI %s (interval %" PRIu32 ".%02" PRIu32
		" ms, latency %u, timeout %" PRIu32 " ms)",
		event, ms, frac, latency, timeout_ms);

#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
	if (interval_us > ((uint32_t)CONFIG_BT_MIDI_RX_PLAYOUT_LOOKAHEAD_MS *
			   BT_MIDI_CONN_US_PER_MS)) {
		LOG_WRN("BLE-MIDI interval (%" PRIu32 ".%02" PRIu32
			" ms) exceeds RX playout lookahead (%u ms)",
			ms, frac, CONFIG_BT_MIDI_RX_PLAYOUT_LOOKAHEAD_MS);
	}
#endif
}

static void bt_midi_connected(struct bt_conn *conn, uint8_t err)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	struct bt_conn_info info;
	const struct bt_le_conn_param param = BT_LE_CONN_PARAM_INIT(
		CONFIG_BT_MIDI_CONN_INTERVAL_MIN, CONFIG_BT_MIDI_CONN_INTERVAL_MAX, 0U,
		BT_MIDI_SUPERVISION_TIMEOUT_10MS);
	k_spinlock_key_t key;
	int ret;

	if (err != 0U) {
		LOG_WRN("BLE-MIDI connection failed (err=0x%02x)", err);
		return;
	}

	if (bt_conn_get_info(conn, &info) != 0 || info.role != BT_CONN_ROLE_PERIPHERAL) {
		return;
	}

	key = k_spin_lock(&ctx->conn_lock);
	if (ctx->conn != NULL) {
		k_spin_unlock(&ctx->conn_lock, key);
		LOG_WRN("BLE-MIDI already connected; ignoring additional peripheral connection");
		return;
	}
	ctx->conn = bt_conn_ref(conn);
	k_spin_unlock(&ctx->conn_lock, key);

	bt_midi_reset_session(ctx);
	bt_midi_log_conn_params("connected", info.le.interval_us, info.le.latency, info.le.timeout);

	/* RP-052 §4: Request the configured low-latency connection interval. */
	ret = bt_conn_le_param_update(conn, &param);
	if (ret != 0 && ret != -EALREADY) {
		LOG_DBG("BLE-MIDI conn param update request returned %d", ret);
	}
}

static void bt_midi_disconnected(struct bt_conn *conn, uint8_t reason)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	struct bt_conn *old_conn = NULL;
	k_spinlock_key_t key;

	ARG_UNUSED(reason);

	key = k_spin_lock(&ctx->conn_lock);
	if (ctx->conn == conn) {
		old_conn = ctx->conn;
		ctx->conn = NULL;
	}
	k_spin_unlock(&ctx->conn_lock, key);

	if (old_conn == NULL) {
		return;
	}

	/* Drop the final reference outside conn_lock (BT teardown must not run locked). */
	bt_conn_unref(old_conn);
	bt_midi_reset_session(ctx);
}

static void bt_midi_le_param_updated(struct bt_conn *conn, uint16_t interval,
				     uint16_t latency, uint16_t timeout)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	k_spinlock_key_t key;
	bool active;

	key = k_spin_lock(&ctx->conn_lock);
	active = (ctx->conn == conn);
	k_spin_unlock(&ctx->conn_lock, key);

	if (!active) {
		return;
	}

	bt_midi_log_conn_params("conn params updated",
				BT_CONN_INTERVAL_TO_US((uint32_t)interval),
				latency, timeout);
}

#if defined(CONFIG_BT_USER_CONN_PARAM_REJECTED)
static void bt_midi_le_param_update_rejected(struct bt_conn *conn, uint8_t hci_err)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	k_spinlock_key_t key;
	bool active;

	key = k_spin_lock(&ctx->conn_lock);
	active = (ctx->conn == conn);
	k_spin_unlock(&ctx->conn_lock, key);

	if (!active) {
		return;
	}

	LOG_WRN("BLE-MIDI conn param update rejected (err=0x%02x)", hci_err);
}
#endif

BT_CONN_CB_DEFINE(bt_midi_conn_cb) = {
	.connected = bt_midi_connected,
	.disconnected = bt_midi_disconnected,
	.le_param_updated = bt_midi_le_param_updated,
#if defined(CONFIG_BT_USER_CONN_PARAM_REJECTED)
	.le_param_update_rejected = bt_midi_le_param_update_rejected,
#endif
};

BT_GATT_SERVICE_DEFINE(bt_midi_svc,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_MIDI_SERVICE),
	BT_GATT_CHARACTERISTIC(BT_UUID_MIDI_IO_CHAR,
		BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE |
		BT_GATT_CHRC_WRITE_WITHOUT_RESP | BT_GATT_CHRC_NOTIFY,
		BT_MIDI_GATT_PERMS,
		bt_midi_gatt_read, bt_midi_gatt_write,
		&bt_midi_ctx),
	BT_GATT_CCC(bt_midi_ccc_changed, BT_MIDI_GATT_PERMS),
);

int bt_midi_set_ops(const struct bt_midi_ops *ops, void *user_data)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	k_spinlock_key_t key;

	key = k_spin_lock(&ctx->ops_lock);
	ctx->ops = ops;
	ctx->user_data = user_data;
	k_spin_unlock(&ctx->ops_lock, key);

	return 0;
}

int bt_midi_set_ump_group(uint8_t group)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	int ret;

	if (group > BT_MIDI_UMP_GROUP_MAX) {
		return -EINVAL;
	}

	k_mutex_lock(&ctx->rx_lock, K_FOREVER);
	ctx->rx_ump_cfg.ump_group = group;
	ret = ble_midi_rx_init(&ctx->rx, &ctx->rx_ump_cfg, bt_midi_rx_ump_cb, ctx);
#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
	bt_midi_rx_playout_reset(&ctx->rx_playout);
#endif
	k_mutex_unlock(&ctx->rx_lock);

	return ret;
}

int bt_midi_send(const struct midi_ump ump)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	struct bt_midi_tx_item item;
	k_spinlock_key_t key;
	bool connected;
	int ret;

	key = k_spin_lock(&ctx->conn_lock);
	connected = (ctx->conn != NULL);
	k_spin_unlock(&ctx->conn_lock, key);

	if (!connected) {
		return -ENOTCONN;
	}

	item.ump = ump;
	item.timestamp_ms = k_uptime_get();
	item.is_rt = (UMP_MT(ump) == UMP_MT_SYS_RT_COMMON &&
		      UMP_MIDI_STATUS(ump) >= MIDI1_REALTIME_MIN);

	if (item.is_rt) {
		ret = k_msgq_put(&ctx->tx_rt_msgq, &item, K_NO_WAIT);
		if (ret != 0) {
			atomic_inc(&ctx->tx_rt_overruns);
			return -ENOBUFS;
		}
	} else {
		ret = k_msgq_put(&ctx->tx_msgq, &item, K_NO_WAIT);
		if (ret != 0) {
			atomic_inc(&ctx->tx_overruns);
			return -ENOBUFS;
		}
	}

	(void)k_work_schedule(&ctx->tx_work, K_NO_WAIT);
	return 0;
}

int bt_midi_get_stats(struct bt_midi_stats *stats)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;

	if (stats == NULL) {
		return -EINVAL;
	}

	stats->rx_overruns = (uint32_t)atomic_get(&ctx->rx_overruns);
	stats->tx_overruns = (uint32_t)atomic_get(&ctx->tx_overruns);
	stats->tx_rt_overruns = (uint32_t)atomic_get(&ctx->tx_rt_overruns);

	return 0;
}

int bt_midi_reset_stats(void)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;

	atomic_set(&ctx->rx_overruns, 0);
	atomic_set(&ctx->tx_overruns, 0);
	atomic_set(&ctx->tx_rt_overruns, 0);

	return 0;
}

static int bt_midi_init(void)
{
	struct bt_midi_ctx *ctx = &bt_midi_ctx;
	int ret;

	ctx->svc = &bt_midi_svc;
	ctx->rx_ump_cfg.ump_group = CONFIG_BT_MIDI_UMP_GROUP;
	k_mutex_init(&ctx->tx_lock);
	k_mutex_init(&ctx->rx_lock);
	k_work_init_delayable(&ctx->tx_work, bt_midi_tx_work_handler);
#if defined(CONFIG_BT_MIDI_RX_PLAYOUT)
	bt_midi_rx_playout_init(&ctx->rx_playout, bt_midi_playout_deliver_cb, ctx);
#endif

	k_msgq_init(&ctx->tx_msgq, (char *)ctx->tx_msgq_buf, sizeof(struct bt_midi_tx_item),
		    CONFIG_BT_MIDI_TX_QUEUE_SIZE);
	k_msgq_init(&ctx->tx_rt_msgq, (char *)ctx->tx_rt_msgq_buf,
		    sizeof(struct bt_midi_tx_item), CONFIG_BT_MIDI_TX_RT_QUEUE_SIZE);

	ctx->ops = NULL;
	ctx->user_data = NULL;
	ctx->conn = NULL;
	ctx->has_pending_item = false;
	ctx->pending_pkt_len = 0U;
	ctx->tx_state.has_last_ts = false;
	ctx->tx_state.last_ts_ms = 0;

	atomic_set(&ctx->tx_retry_pending, 0);
	atomic_set(&ctx->rx_overruns, 0);
	atomic_set(&ctx->tx_overruns, 0);
	atomic_set(&ctx->tx_rt_overruns, 0);

	ret = ble_midi_rx_init(&ctx->rx, &ctx->rx_ump_cfg, bt_midi_rx_ump_cb, ctx);
	if (ret != 0) {
		return ret;
	}

	ret = ble_midi_tx_init(&ctx->tx_state.encoder);
	if (ret != 0) {
		return ret;
	}

	LOG_INF("BLE-MIDI service initialised (UMP group %u)", ctx->rx_ump_cfg.ump_group);
	return 0;
}

BUILD_ASSERT(CONFIG_BT_MIDI_CONN_INTERVAL_MIN <= CONFIG_BT_MIDI_CONN_INTERVAL_MAX,
	     "CONFIG_BT_MIDI_CONN_INTERVAL_MIN must not exceed CONFIG_BT_MIDI_CONN_INTERVAL_MAX");

SYS_INIT(bt_midi_init, POST_KERNEL, CONFIG_BT_MIDI_INIT_PRIORITY);
