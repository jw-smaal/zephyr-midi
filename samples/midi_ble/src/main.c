/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief BLE-MIDI 1.0 peripheral sample with LED feedback and button trigger.
 *
 * Advertises the standard RP-052 BLE-MIDI Service UUID so macOS (Audio MIDI
 * Setup), iOS, or Linux BlueZ hosts can connect.
 *
 * - Pressing user button ``sw0`` (SW2 on FRDM-MCXW72) sends Note On (C4) and
 *   lights ``led0``; releasing it sends Note Off (C4) and turns ``led0`` off.
 * - Incoming MIDI Note On (velocity > 0) turns ``led0`` on; Note Off turns
 *   ``led0`` off.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-15
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/audio/ble_midi.h>
#include <zephyr/audio/midi_port.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(midi_ble_sample, LOG_LEVEL_INF);

#define MIDI_BLE_NODE       DT_NODELABEL(midi_ble0)
#define LED0_NODE           DT_ALIAS(led0)
#define SW0_NODE            DT_ALIAS(sw0)

#define SAMPLE_MIDI_CHANNEL 1U
#define SAMPLE_NOTE_C4      60U
#define SAMPLE_VELOCITY     100U
#define ADV_RESTART_DELAY   K_MSEC(100)
#define BTN_DEBOUNCE_DELAY  K_MSEC(20)

struct ble_sample_ctx {
	struct midi_port port;
	struct k_work_delayable adv_work;
	struct k_work_delayable btn_work;
	struct gpio_callback btn_cb;
	struct gpio_dt_spec led;
	struct gpio_dt_spec btn;
	bool has_led;
	bool has_btn;
	bool btn_pressed;
};

static struct ble_sample_ctx sample_ctx;

static const struct bt_data ble_midi_ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BLE_MIDI_SERVICE_UUID_VAL),
};

static const struct bt_data ble_midi_sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
		sizeof(CONFIG_BT_DEVICE_NAME) - 1U),
};

static void sample_led_set(struct ble_sample_ctx *ctx, bool on)
{
	if (!ctx->has_led) {
		return;
	}

	if (on) {
		(void)gpio_pin_set_dt(&ctx->led, 1);
	} else {
		(void)gpio_pin_set_dt(&ctx->led, 0);
	}
}

static void adv_start_work_handler(struct k_work *work)
{
	int err;

	ARG_UNUSED(work);

	err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ble_midi_ad, ARRAY_SIZE(ble_midi_ad),
			      ble_midi_sd, ARRAY_SIZE(ble_midi_sd));
	if (err != 0 && err != -EALREADY) {
		LOG_ERR("Advertising start failed (%d)", err);
		return;
	}

	LOG_INF("Advertising as '%s' (BLE-MIDI)", CONFIG_BT_DEVICE_NAME);
}

static void btn_work_handler(struct k_work *work)
{
	struct k_work_delayable *dwork = k_work_delayable_from_work(work);
	struct ble_sample_ctx *ctx = CONTAINER_OF(dwork, struct ble_sample_ctx, btn_work);
	int val;
	int err;

	val = gpio_pin_get_dt(&ctx->btn);
	if (val < 0) {
		return;
	}

	if (val > 0 && !ctx->btn_pressed) {
		ctx->btn_pressed = true;
		sample_led_set(ctx, true);
		err = midi_port_note_on(&ctx->port, SAMPLE_NOTE_C4, SAMPLE_VELOCITY);
		if (err == 0) {
			LOG_INF("SW2 pressed -> TX Note On (note=%u vel=%u)", SAMPLE_NOTE_C4,
				SAMPLE_VELOCITY);
		} else {
			LOG_WRN("SW2 pressed -> TX Note On failed (%d)", err);
		}
	} else if (val == 0 && ctx->btn_pressed) {
		ctx->btn_pressed = false;
		sample_led_set(ctx, false);
		err = midi_port_note_off(&ctx->port, SAMPLE_NOTE_C4, 0U);
		if (err == 0) {
			LOG_INF("SW2 released -> TX Note Off (note=%u)", SAMPLE_NOTE_C4);
		}
	}
}

static void btn_isr_cb(const struct device *port, struct gpio_callback *cb, uint32_t pins)
{
	struct ble_sample_ctx *ctx = CONTAINER_OF(cb, struct ble_sample_ctx, btn_cb);

	ARG_UNUSED(port);
	ARG_UNUSED(pins);

	k_work_reschedule(&ctx->btn_work, BTN_DEBOUNCE_DELAY);
}

static void sample_connected(struct bt_conn *conn, uint8_t err)
{
	ARG_UNUSED(conn);

	if (err != 0U) {
		LOG_WRN("BLE connection failed (err=0x%02x)", err);
		return;
	}

	LOG_INF("BLE Central connected");
}

static void sample_disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);

	LOG_INF("BLE Central disconnected (reason=0x%02x)", reason);
	sample_led_set(&sample_ctx, false);
	k_work_reschedule(&sample_ctx.adv_work, ADV_RESTART_DELAY);
}

BT_CONN_CB_DEFINE(sample_conn_cb) = {
	.connected = sample_connected,
	.disconnected = sample_disconnected,
};

static void sample_rx_packet_cb(const struct device *dev, const struct midi_ump ump,
				void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;
	uint8_t mt = (uint8_t)UMP_MT(ump);

	ARG_UNUSED(dev);

	if (mt == UMP_MT_MIDI1_CHANNEL_VOICE) {
		uint8_t cmd = (uint8_t)UMP_MIDI_COMMAND(ump);
		uint8_t p1 = (uint8_t)UMP_MIDI1_P1(ump);
		uint8_t p2 = (uint8_t)UMP_MIDI1_P2(ump);

		if (cmd == UMP_MIDI_NOTE_ON && p2 > 0U) {
			sample_led_set(ctx, true);
		} else if (cmd == UMP_MIDI_NOTE_OFF || (cmd == UMP_MIDI_NOTE_ON && p2 == 0U)) {
			sample_led_set(ctx, false);
		}

		LOG_INF("RX CV: cmd=0x%x ch=%u p1=%u p2=%u", cmd,
			(unsigned int)(UMP_MIDI_CHANNEL(ump) + 1U), p1, p2);
	} else if (mt == UMP_MT_SYS_RT_COMMON) {
		uint8_t status = (uint8_t)UMP_MIDI_STATUS(ump);

		if (status != UMP_SYS_TIMING_CLOCK && status != UMP_SYS_ACTIVE_SENSING) {
			LOG_INF("RX SYS: status=0x%02x p1=%u p2=%u", status,
				(unsigned int)UMP_MIDI1_P1(ump), (unsigned int)UMP_MIDI1_P2(ump));
		}
	} else if (mt == UMP_MT_DATA_64) {
		LOG_INF("RX SYSEX7: status=%u len=%u", (unsigned int)UMP_SYSEX7_STATUS(ump),
			(unsigned int)UMP_SYSEX7_NUM_BYTES(ump));
	}
}

static const struct midi_ops sample_midi_ops = {
	.rx_packet_cb = sample_rx_packet_cb,
};

static void sample_gpio_init(struct ble_sample_ctx *ctx)
{
#if DT_NODE_HAS_STATUS_OKAY(LED0_NODE)
	ctx->led = (struct gpio_dt_spec)GPIO_DT_SPEC_GET(LED0_NODE, gpios);
	if (gpio_is_ready_dt(&ctx->led) &&
	    gpio_pin_configure_dt(&ctx->led, GPIO_OUTPUT_INACTIVE) == 0) {
		ctx->has_led = true;
	}
#endif

#if DT_NODE_HAS_STATUS_OKAY(SW0_NODE)
	ctx->btn = (struct gpio_dt_spec)GPIO_DT_SPEC_GET(SW0_NODE, gpios);
	if (gpio_is_ready_dt(&ctx->btn) &&
	    gpio_pin_configure_dt(&ctx->btn, GPIO_INPUT) == 0 &&
	    gpio_pin_interrupt_configure_dt(&ctx->btn, GPIO_INT_EDGE_BOTH) == 0) {
		gpio_init_callback(&ctx->btn_cb, btn_isr_cb, BIT(ctx->btn.pin));
		if (gpio_add_callback(ctx->btn.port, &ctx->btn_cb) == 0) {
			ctx->has_btn = true;
		}
	}
#endif
}

int main(void)
{
	const struct device *midi_dev = DEVICE_DT_GET(MIDI_BLE_NODE);
	int err;

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("BLE-MIDI device not ready");
		return -ENODEV;
	}

	err = midi_port_init(&sample_ctx.port, midi_dev, SAMPLE_MIDI_CHANNEL);
	if (err != 0) {
		LOG_ERR("midi_port_init failed (%d)", err);
		return err;
	}

	err = midi_set_ops(midi_dev, &sample_midi_ops, &sample_ctx);
	if (err != 0) {
		LOG_ERR("midi_set_ops failed (%d)", err);
		return err;
	}

	k_work_init_delayable(&sample_ctx.adv_work, adv_start_work_handler);
	k_work_init_delayable(&sample_ctx.btn_work, btn_work_handler);
	sample_gpio_init(&sample_ctx);

	err = bt_enable(NULL);
	if (err != 0) {
		LOG_ERR("Bluetooth init failed (%d)", err);
		return err;
	}

	k_work_schedule(&sample_ctx.adv_work, K_NO_WAIT);

	while (true) {
		k_sleep(K_FOREVER);
	}

	return 0;
}
