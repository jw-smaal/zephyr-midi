/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_ble.c
 * @brief BLE-MIDI 1.0 (MMA/AMEI RP-052) GATT peripheral MIDI driver.
 *
 * Implements the transport-independent Zephyr MIDI driver API
 * (``<zephyr/drivers/midi.h>``) over a Bluetooth LE GATT peripheral service
 * using ``<zephyr/audio/ble_midi.h>``.
 *
 * Transmit calls (midi_send()) are ISR-safe and non-blocking: UMP packets are
 * timestamped at call time, queued into priority real-time or regular message
 * queues, and coalesced up to ``ATT_MTU - 3`` by a system workqueue item.
 *
 * On the receive path, Bluetooth LE delivers GATT writes in bursts aligned to
 * the connection interval (up to 15 ms per RP-052 §4) and RF retransmissions,
 * which bunches events together on arrival. When ``CONFIG_MIDI_BLE_RX_PLAYOUT``
 * is enabled, incoming UMP packets are held in a fixed-lookahead playout buffer
 * keyed to the sender's 13-bit RP-052 millisecond timestamps (RP-052 §9) so
 * inter-event spacing is restored before invoking the application callback.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-15
 */

#define DT_DRV_COMPAT zephyr_midi_ble

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/ble_midi.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
#include "midi_ble_playout.h"
#endif

LOG_MODULE_REGISTER(midi_ble, CONFIG_MIDI_LOG_LEVEL);

#define MIDI_BLE_GATT_CHAR_ATTR_IDX       1U
#define MIDI_BLE_SUPERVISION_TIMEOUT_10MS 400U
#define MIDI_BLE_TX_WORK_MAX_LOOPS        8U

#if defined(CONFIG_MIDI_BLE_ENCRYPT)
#define MIDI_BLE_GATT_PERMS (BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT)
#else
#define MIDI_BLE_GATT_PERMS (BT_GATT_PERM_READ | BT_GATT_PERM_WRITE)
#endif

struct midi_ble_tx_item {
	struct midi_ump ump;
	uint16_t timestamp_ms;
	bool is_rt;
};

struct midi_ble_config {
	const struct bt_gatt_service_static *svc;
	struct midi1_ump_rx_config rx_ump_cfg;
};

struct midi_ble_data {
	const struct device *dev;
	struct k_mutex tx_lock;
	struct k_mutex rx_lock;
	struct k_spinlock ops_lock;
	struct k_spinlock conn_lock;

	const struct midi_ops *ops;
	void *user_data;

	struct ble_midi_rx rx;
	struct ble_midi_tx tx;
#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
	struct midi_ble_rx_playout rx_playout;
#endif

	struct bt_conn *conn;

	struct k_msgq tx_msgq;
	struct midi_ble_tx_item tx_msgq_buf[CONFIG_MIDI_BLE_TX_QUEUE_SIZE];

	struct k_msgq tx_rt_msgq;
	struct midi_ble_tx_item tx_rt_msgq_buf[CONFIG_MIDI_BLE_TX_RT_QUEUE_SIZE];

	struct k_work tx_work;
	uint8_t tx_pkt_buf[CONFIG_MIDI_BLE_TX_MAX_PAYLOAD];
	struct midi_ble_tx_item pending_item;
	bool has_pending_item;

	atomic_t rx_overruns;
	atomic_t tx_overruns;
	atomic_t tx_rt_overruns;
};

static size_t midi_ble_effective_payload(struct bt_conn *conn)
{
	uint16_t mtu = bt_gatt_get_mtu(conn);
	size_t payload;

	if (mtu > BLE_MIDI_ATT_OVERHEAD) {
		payload = (size_t)(mtu - BLE_MIDI_ATT_OVERHEAD);
	} else {
		payload = BLE_MIDI_MIN_PAYLOAD_LEN;
	}

	payload = MIN(payload, (size_t)CONFIG_MIDI_BLE_TX_MAX_PAYLOAD);

	return payload;
}

static bool midi_ble_tx_dequeue(struct midi_ble_data *data, struct midi_ble_tx_item *out)
{
	if (data->has_pending_item) {
		*out = data->pending_item;
		data->has_pending_item = false;
		return true;
	}

	if (k_msgq_get(&data->tx_rt_msgq, out, K_NO_WAIT) == 0) {
		return true;
	}

	if (k_msgq_get(&data->tx_msgq, out, K_NO_WAIT) == 0) {
		return true;
	}

	return false;
}

static void midi_ble_tx_work_handler(struct k_work *work)
{
	struct midi_ble_data *data = CONTAINER_OF(work, struct midi_ble_data, tx_work);
	const struct device *dev = data->dev;
	const struct midi_ble_config *cfg = dev->config;
	const struct bt_gatt_attr *io_attr = &cfg->svc->attrs[MIDI_BLE_GATT_CHAR_ATTR_IDX];
	struct bt_conn *conn = NULL;
	k_spinlock_key_t key;
	size_t max_payload;

	key = k_spin_lock(&data->conn_lock);
	if (data->conn != NULL) {
		conn = bt_conn_ref(data->conn);
	}
	k_spin_unlock(&data->conn_lock, key);

	if (conn == NULL || !bt_gatt_is_subscribed(conn, io_attr, BT_GATT_CCC_NOTIFY)) {
		if (conn != NULL) {
			bt_conn_unref(conn);
		}
		k_mutex_lock(&data->tx_lock, K_FOREVER);
		data->has_pending_item = false;
		k_msgq_purge(&data->tx_rt_msgq);
		k_msgq_purge(&data->tx_msgq);
		k_mutex_unlock(&data->tx_lock);
		return;
	}

	max_payload = midi_ble_effective_payload(conn);

	k_mutex_lock(&data->tx_lock, K_FOREVER);

	for (uint32_t loop = 0U; loop < MIDI_BLE_TX_WORK_MAX_LOOPS; loop++) {
		struct ble_midi_tx next_tx;
		struct ble_midi_tx_pkt pkt;
		struct midi_ble_tx_item item;
		bool batch_has_rt = false;
		int ret;

		next_tx = data->tx;
		ble_midi_tx_pkt_begin(&pkt, data->tx_pkt_buf, max_payload);

		while (midi_ble_tx_dequeue(data, &item)) {
			ret = ble_midi_tx_pkt_append(&next_tx, &pkt, item.ump, item.timestamp_ms);
			if (ret == -EAGAIN || ret == -ENOBUFS) {
				if (pkt.len > 0U) {
					/* Flush current packet and retry item next iteration. */
					data->pending_item = item;
					data->has_pending_item = true;
					break;
				}
				/* Single UMP did not fit even in an empty packet -> drop. */
				if (item.is_rt) {
					atomic_inc(&data->tx_rt_overruns);
				} else {
					atomic_inc(&data->tx_overruns);
				}
				continue;
			}

			if (ret < 0) {
				LOG_DBG("%s dropped invalid TX UMP (err=%d)", dev->name, ret);
				continue;
			}

			if (item.is_rt) {
				batch_has_rt = true;
			}
		}

		if (pkt.len == 0U) {
			break;
		}

		ret = bt_gatt_notify(conn, io_attr, pkt.buf, (uint16_t)pkt.len);
		if (ret == 0) {
			data->tx = next_tx;
		} else {
			if (ret == -ENOMEM || ret == -ENOBUFS) {
				if (batch_has_rt) {
					atomic_inc(&data->tx_rt_overruns);
				} else {
					atomic_inc(&data->tx_overruns);
				}
			}
			break;
		}

		if (!data->has_pending_item &&
		    k_msgq_num_used_get(&data->tx_rt_msgq) == 0U &&
		    k_msgq_num_used_get(&data->tx_msgq) == 0U) {
			break;
		}
	}

	if (data->has_pending_item ||
	    k_msgq_num_used_get(&data->tx_rt_msgq) > 0U ||
	    k_msgq_num_used_get(&data->tx_msgq) > 0U) {
		k_work_submit(&data->tx_work);
	}

	k_mutex_unlock(&data->tx_lock);
	bt_conn_unref(conn);
}

static void midi_ble_deliver_ump(const struct device *dev, struct midi_ump ump)
{
	struct midi_ble_data *data = dev->data;
	const struct midi_ops *ops;
	void *cb_user_data;
	k_spinlock_key_t key;

	key = k_spin_lock(&data->ops_lock);
	ops = data->ops;
	cb_user_data = data->user_data;
	k_spin_unlock(&data->ops_lock, key);

	if (ops != NULL && ops->rx_packet_cb != NULL) {
		ops->rx_packet_cb(dev, ump, cb_user_data);
	}
}

#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
static void midi_ble_playout_deliver_cb(struct midi_ump ump, void *user_data)
{
	const struct device *dev = (const struct device *)user_data;

	midi_ble_deliver_ump(dev, ump);
}
#endif

static void midi_ble_rx_ump_cb(struct midi_ump ump, uint16_t timestamp_ms, void *user_data)
{
	const struct device *dev = (const struct device *)user_data;

#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
	struct midi_ble_data *data = dev->data;

	if (midi_ble_rx_playout_push(&data->rx_playout, ump, timestamp_ms) != 0) {
		atomic_inc(&data->rx_overruns);
	}
#else
	ARG_UNUSED(timestamp_ms);
	midi_ble_deliver_ump(dev, ump);
#endif
}

static ssize_t midi_ble_gatt_read(struct bt_conn *conn, const struct bt_gatt_attr *attr,
				  void *buf, uint16_t len, uint16_t offset)
{
	/*
	 * RP-052 §5: The Central reads the MIDI I/O characteristic on initial
	 * connection; the Peripheral shall respond with an empty payload.
	 */
	return bt_gatt_attr_read(conn, attr, buf, len, offset, NULL, 0U);
}

static ssize_t midi_ble_gatt_write(struct bt_conn *conn, const struct bt_gatt_attr *attr,
				   const void *buf, uint16_t len, uint16_t offset, uint8_t flags)
{
	const struct device *dev = (const struct device *)attr->user_data;
	struct midi_ble_data *data = dev->data;
	k_spinlock_key_t key;
	bool active_conn;
	int ret;

	ARG_UNUSED(flags);

	if (offset != 0U) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	}

	key = k_spin_lock(&data->conn_lock);
	active_conn = (data->conn == conn);
	k_spin_unlock(&data->conn_lock, key);

	if (!active_conn) {
		return BT_GATT_ERR(BT_ATT_ERR_WRITE_REQ_REJECTED);
	}

	k_mutex_lock(&data->rx_lock, K_FOREVER);
	ret = ble_midi_rx_packet(&data->rx, (const uint8_t *)buf, (size_t)len);
	k_mutex_unlock(&data->rx_lock);

	if (ret < 0) {
		atomic_inc(&data->rx_overruns);
		LOG_DBG("%s malformed BLE-MIDI packet (len=%u, err=%d)", dev->name, len, ret);
	}

	return (ssize_t)len;
}

static void midi_ble_ccc_changed(const struct device *dev, uint16_t value)
{
	if (value == BT_GATT_CCC_NOTIFY) {
		LOG_INF("%s notifications enabled", dev->name);
	} else {
		LOG_INF("%s notifications disabled", dev->name);
	}
}

static void midi_ble_connected(const struct device *dev, struct bt_conn *conn, uint8_t err)
{
	struct midi_ble_data *data = dev->data;
	struct bt_conn_info info;
	const struct bt_le_conn_param param = BT_LE_CONN_PARAM_INIT(
		CONFIG_MIDI_BLE_CONN_INTERVAL_MIN, CONFIG_MIDI_BLE_CONN_INTERVAL_MAX, 0U,
		MIDI_BLE_SUPERVISION_TIMEOUT_10MS);
	k_spinlock_key_t key;
	int ret;

	if (err != 0U) {
		LOG_WRN("%s connection failed (err=0x%02x)", dev->name, err);
		return;
	}

	if (bt_conn_get_info(conn, &info) != 0 || info.role != BT_CONN_ROLE_PERIPHERAL) {
		return;
	}

	key = k_spin_lock(&data->conn_lock);
	if (data->conn != NULL) {
		k_spin_unlock(&data->conn_lock, key);
		LOG_WRN("%s already connected; ignoring additional peripheral connection",
			dev->name);
		return;
	}
	data->conn = bt_conn_ref(conn);
	k_spin_unlock(&data->conn_lock, key);

	k_mutex_lock(&data->rx_lock, K_FOREVER);
	ble_midi_rx_reset(&data->rx);
#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
	midi_ble_rx_playout_reset(&data->rx_playout);
#endif
	k_mutex_unlock(&data->rx_lock);

	k_mutex_lock(&data->tx_lock, K_FOREVER);
	data->has_pending_item = false;
	k_msgq_purge(&data->tx_rt_msgq);
	k_msgq_purge(&data->tx_msgq);
	ble_midi_tx_reset(&data->tx);
	k_mutex_unlock(&data->tx_lock);

	/* RP-052 §4: Request a connection interval of 15 ms or less. */
	ret = bt_conn_le_param_update(conn, &param);
	if (ret != 0 && ret != -EALREADY) {
		LOG_DBG("%s conn param update request returned %d", dev->name, ret);
	}
}

static void midi_ble_disconnected(const struct device *dev, struct bt_conn *conn, uint8_t reason)
{
	struct midi_ble_data *data = dev->data;
	struct bt_conn *old_conn = NULL;
	k_spinlock_key_t key;

	ARG_UNUSED(reason);

	key = k_spin_lock(&data->conn_lock);
	if (data->conn == conn) {
		old_conn = data->conn;
		data->conn = NULL;
	}
	k_spin_unlock(&data->conn_lock, key);

	if (old_conn == NULL) {
		return;
	}

	bt_conn_unref(old_conn);

	k_mutex_lock(&data->rx_lock, K_FOREVER);
	ble_midi_rx_reset(&data->rx);
#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
	midi_ble_rx_playout_reset(&data->rx_playout);
#endif
	k_mutex_unlock(&data->rx_lock);

	k_mutex_lock(&data->tx_lock, K_FOREVER);
	data->has_pending_item = false;
	k_msgq_purge(&data->tx_rt_msgq);
	k_msgq_purge(&data->tx_msgq);
	ble_midi_tx_reset(&data->tx);
	k_mutex_unlock(&data->tx_lock);
}

static int midi_ble_set_ops(const struct device *dev, const struct midi_ops *ops, void *user_data)
{
	struct midi_ble_data *data = dev->data;
	k_spinlock_key_t key;

	key = k_spin_lock(&data->ops_lock);
	data->ops = ops;
	data->user_data = user_data;
	k_spin_unlock(&data->ops_lock, key);

	return 0;
}

static int midi_ble_send(const struct device *dev, const struct midi_ump ump)
{
	struct midi_ble_data *data = dev->data;
	struct midi_ble_tx_item item;
	k_spinlock_key_t key;
	bool connected;
	int ret;

	key = k_spin_lock(&data->conn_lock);
	connected = (data->conn != NULL);
	k_spin_unlock(&data->conn_lock, key);

	if (!connected) {
		return -ENOTCONN;
	}

	item.ump = ump;
	item.timestamp_ms = (uint16_t)(k_uptime_get_32() & BLE_MIDI_TIMESTAMP_MASK);
	item.is_rt = (UMP_MT(ump) == UMP_MT_SYS_RT_COMMON &&
		      UMP_MIDI_STATUS(ump) >= MIDI1_REALTIME_MIN);

	if (item.is_rt) {
		ret = k_msgq_put(&data->tx_rt_msgq, &item, K_NO_WAIT);
		if (ret != 0) {
			atomic_inc(&data->tx_rt_overruns);
			return -ENOBUFS;
		}
	} else {
		ret = k_msgq_put(&data->tx_msgq, &item, K_NO_WAIT);
		if (ret != 0) {
			atomic_inc(&data->tx_overruns);
			return -ENOBUFS;
		}
	}

	k_work_submit(&data->tx_work);
	return 0;
}

static int midi_ble_process(const struct device *dev, k_timeout_t timeout)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(timeout);

	/* Incoming BLE-MIDI writes are delivered directly from the BT RX thread. */
	return -ENOSYS;
}

static int midi_ble_get_stats(const struct device *dev, struct midi_stats *stats)
{
	struct midi_ble_data *data = dev->data;

	stats->rx_overruns = (uint32_t)atomic_get(&data->rx_overruns);
	stats->tx_overruns = (uint32_t)atomic_get(&data->tx_overruns);
	stats->tx_rt_overruns = (uint32_t)atomic_get(&data->tx_rt_overruns);

	return 0;
}

static int midi_ble_reset_stats(const struct device *dev)
{
	struct midi_ble_data *data = dev->data;

	atomic_set(&data->rx_overruns, 0);
	atomic_set(&data->tx_overruns, 0);
	atomic_set(&data->tx_rt_overruns, 0);

	return 0;
}

static int midi_ble_init(const struct device *dev)
{
	const struct midi_ble_config *cfg = dev->config;
	struct midi_ble_data *data = dev->data;
	int ret;

	data->dev = dev;
	k_mutex_init(&data->tx_lock);
	k_mutex_init(&data->rx_lock);
	k_work_init(&data->tx_work, midi_ble_tx_work_handler);
#if defined(CONFIG_MIDI_BLE_RX_PLAYOUT)
	midi_ble_rx_playout_init(&data->rx_playout, midi_ble_playout_deliver_cb, (void *)dev);
#endif

	k_msgq_init(&data->tx_msgq, (char *)data->tx_msgq_buf, sizeof(struct midi_ble_tx_item),
		    CONFIG_MIDI_BLE_TX_QUEUE_SIZE);
	k_msgq_init(&data->tx_rt_msgq, (char *)data->tx_rt_msgq_buf,
		    sizeof(struct midi_ble_tx_item), CONFIG_MIDI_BLE_TX_RT_QUEUE_SIZE);

	data->ops = NULL;
	data->user_data = NULL;
	data->conn = NULL;
	data->has_pending_item = false;

	atomic_set(&data->rx_overruns, 0);
	atomic_set(&data->tx_overruns, 0);
	atomic_set(&data->tx_rt_overruns, 0);

	ret = ble_midi_rx_init(&data->rx, &cfg->rx_ump_cfg,
			       midi_ble_rx_ump_cb, (void *)dev);
	if (ret != 0) {
		return ret;
	}

	ret = ble_midi_tx_init(&data->tx);
	if (ret != 0) {
		return ret;
	}

	LOG_INF("%s initialised (UMP group %u)", dev->name, cfg->rx_ump_cfg.ump_group);
	return 0;
}

static DEVICE_API(midi, midi_ble_driver_api) = {
	.send = midi_ble_send,
	.set_ops = midi_ble_set_ops,
	.process = midi_ble_process,
	.get_stats = midi_ble_get_stats,
	.reset_stats = midi_ble_reset_stats,
};

#define MIDI_BLE_DEFINE(inst)                                                                      \
	static void midi_ble_ccc_changed_##inst(const struct bt_gatt_attr *attr, uint16_t value)   \
	{                                                                                          \
		ARG_UNUSED(attr);                                                                  \
		midi_ble_ccc_changed(DEVICE_DT_INST_GET(inst), value);                             \
	}                                                                                          \
                                                                                                   \
	static void midi_ble_connected_##inst(struct bt_conn *conn, uint8_t err)                   \
	{                                                                                          \
		midi_ble_connected(DEVICE_DT_INST_GET(inst), conn, err);                           \
	}                                                                                          \
                                                                                                   \
	static void midi_ble_disconnected_##inst(struct bt_conn *conn, uint8_t reason)             \
	{                                                                                          \
		midi_ble_disconnected(DEVICE_DT_INST_GET(inst), conn, reason);                     \
	}                                                                                          \
                                                                                                   \
	BT_CONN_CB_DEFINE(midi_ble_conn_cb_##inst) = {                                             \
		.connected = midi_ble_connected_##inst,                                            \
		.disconnected = midi_ble_disconnected_##inst,                                      \
	};                                                                                         \
                                                                                                   \
	BT_GATT_SERVICE_DEFINE(midi_ble_svc_##inst,                                                \
		BT_GATT_PRIMARY_SERVICE(BT_UUID_MIDI_SERVICE),                                     \
		BT_GATT_CHARACTERISTIC(BT_UUID_MIDI_IO_CHAR,                                       \
			BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE |                                   \
			BT_GATT_CHRC_WRITE_WITHOUT_RESP | BT_GATT_CHRC_NOTIFY,                     \
			MIDI_BLE_GATT_PERMS,                                                       \
			midi_ble_gatt_read, midi_ble_gatt_write,                                   \
			(void *)DEVICE_DT_INST_GET(inst)),                                         \
		BT_GATT_CCC(midi_ble_ccc_changed_##inst, MIDI_BLE_GATT_PERMS),                     \
	);                                                                                         \
                                                                                                   \
	static struct midi_ble_data midi_ble_data_##inst;                                          \
	static const struct midi_ble_config midi_ble_config_##inst = {                             \
		.svc = &midi_ble_svc_##inst,                                                       \
		.rx_ump_cfg = {.ump_group = DT_INST_PROP(inst, ump_group)},                        \
	};                                                                                         \
                                                                                                   \
	DEVICE_DT_INST_DEFINE(inst, midi_ble_init, NULL, &midi_ble_data_##inst,                    \
			      &midi_ble_config_##inst, POST_KERNEL, CONFIG_MIDI_INIT_PRIORITY,     \
			      &midi_ble_driver_api);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) <= 1,
	     "Only a single zephyr,midi-ble instance is supported");

DT_INST_FOREACH_STATUS_OKAY(MIDI_BLE_DEFINE)
