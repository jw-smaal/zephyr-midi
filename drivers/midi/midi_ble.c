/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_ble.c
 * @brief Generic MIDI device driver wrapper for the BLE-MIDI GATT service.
 *
 * Adapts the Bluetooth LE MIDI 1.0 service
 * (``<zephyr/bluetooth/services/midi.h>``) to the transport-independent Zephyr
 * MIDI driver API (``<zephyr/drivers/midi.h>``) for ``zephyr,midi-ble``
 * devicetree nodes.
 *
 * Because RP-052 defines a single fixed GATT service and characteristic UUID
 * without a virtual-cable index, a build-time assertion restricts devicetree
 * instances to one.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-23
 */

#define DT_DRV_COMPAT zephyr_midi_ble

#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/bluetooth/services/midi.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_ble, CONFIG_MIDI_LOG_LEVEL);

struct midi_ble_config {
	uint8_t ump_group;
};

struct midi_ble_data {
	struct k_spinlock ops_lock;
	const struct midi_ops *ops;
	void *user_data;
};

static void midi_ble_service_rx_cb(const struct midi_ump ump, void *user_data)
{
	const struct device *dev = (const struct device *)user_data;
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

static const struct bt_midi_ops midi_ble_service_ops = {
	.rx_packet_cb = midi_ble_service_rx_cb,
};

static int midi_ble_send(const struct device *dev, const struct midi_ump ump)
{
	ARG_UNUSED(dev);

	return bt_midi_send(ump);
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

static int midi_ble_get_stats(const struct device *dev, struct midi_stats *stats)
{
	struct bt_midi_stats bt_stats;
	int ret;

	ARG_UNUSED(dev);

	ret = bt_midi_get_stats(&bt_stats);
	if (ret != 0) {
		return ret;
	}

	stats->rx_overruns = bt_stats.rx_overruns;
	stats->tx_overruns = bt_stats.tx_overruns;
	stats->tx_rt_overruns = bt_stats.tx_rt_overruns;

	return 0;
}

static int midi_ble_reset_stats(const struct device *dev)
{
	ARG_UNUSED(dev);

	return bt_midi_reset_stats();
}

static int midi_ble_init(const struct device *dev)
{
	const struct midi_ble_config *cfg = dev->config;
	struct midi_ble_data *data = dev->data;
	int ret;

	data->ops = NULL;
	data->user_data = NULL;

	ret = bt_midi_set_ump_group(cfg->ump_group);
	if (ret != 0) {
		return ret;
	}

	ret = bt_midi_set_ops(&midi_ble_service_ops, (void *)dev);
	if (ret != 0) {
		return ret;
	}

	LOG_INF("%s initialised (UMP group %u)", dev->name, cfg->ump_group);
	return 0;
}

static DEVICE_API(midi, midi_ble_driver_api) = {
	.send = midi_ble_send,
	.set_ops = midi_ble_set_ops,
	.get_stats = midi_ble_get_stats,
	.reset_stats = midi_ble_reset_stats,
};

#define MIDI_BLE_DEFINE(inst)                                                                      \
	static struct midi_ble_data midi_ble_data_##inst;                                          \
	static const struct midi_ble_config midi_ble_config_##inst = {                             \
		.ump_group = DT_INST_PROP(inst, ump_group),                                        \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(inst, midi_ble_init, NULL, &midi_ble_data_##inst,                    \
			      &midi_ble_config_##inst, POST_KERNEL, CONFIG_MIDI_INIT_PRIORITY,     \
			      &midi_ble_driver_api);

BUILD_ASSERT(CONFIG_BT_MIDI_INIT_PRIORITY < CONFIG_MIDI_INIT_PRIORITY,
	     "CONFIG_BT_MIDI_INIT_PRIORITY must run before CONFIG_MIDI_INIT_PRIORITY");
BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) <= 1,
	     "Only a single zephyr,midi-ble instance is supported");

DT_INST_FOREACH_STATUS_OKAY(MIDI_BLE_DEFINE)
