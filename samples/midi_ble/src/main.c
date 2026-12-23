/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief BLE-MIDI 1.0 peripheral sample with link/traffic LED, RGB feedback,
 *        and button trigger.
 *
 * Advertises the standard RP-052 BLE-MIDI Service UUID so macOS (Audio MIDI
 * Setup), iOS, or Linux BlueZ hosts can connect.
 *
 * - Blue LED (``led0``): slow blink while advertising, steady on when
 *   connected, brief blink-off on BLE-MIDI TX/RX traffic.
 * - RGB PWM LED (``red-pwm-led``, ``green-pwm-led``, ``blue-pwm-led``):
 *   indicates incoming MIDI message type (Green for Note On scaled by
 *   velocity, Blue for CC/Pitch Bend/Aftertouch, Cyan for Program Change,
 *   Magenta for SysEx7, Red for System Common/Transport).
 * - User button ``sw0`` (SW2 on FRDM-MCXW72): sends Note On (C4) on press
 *   and Note Off (C4) on release.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-15
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <zephyr/audio/midi_msg.h>
#include <zephyr/audio/midi_port.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/services/midi.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#if defined(CONFIG_SETTINGS)
#include <zephyr/settings/settings.h>
#endif

LOG_MODULE_REGISTER(midi_ble_sample, LOG_LEVEL_INF);

#define MIDI_BLE_NODE       DT_NODELABEL(midi_ble0)
#if defined(CONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE)
#define MIDI_UART_NODE      DT_NODELABEL(midi0)
#endif
#define LED0_NODE           DT_ALIAS(led0)
#define SW0_NODE            DT_ALIAS(sw0)
#define RGB_RED_NODE        DT_ALIAS(red_pwm_led)
#define RGB_GREEN_NODE      DT_ALIAS(green_pwm_led)
#define RGB_BLUE_NODE       DT_ALIAS(blue_pwm_led)

#define SAMPLE_MIDI_CHANNEL 1U
#define SAMPLE_NOTE_C4      60U
#define SAMPLE_VELOCITY     100U
#define MIDI_DATA_MAX       127U
#define RGB_LEVEL_FULL      127U
#define RGB_LEVEL_OFF       0U

#define ADV_RESTART_DELAY   K_MSEC(100)
#define BTN_DEBOUNCE_DELAY  K_MSEC(20)
#define ADV_BLINK_PERIOD    K_MSEC(500)
#define TRAFFIC_BLINK_MS    K_MSEC(50)
#define RGB_FLASH_CC_MS     K_MSEC(120)
#define RGB_FLASH_EVENT_MS  K_MSEC(150)
#define SYSEX_HEX_BUF_LEN   24U

struct ble_sample_ctx {
	const struct device *ble_dev;
#if defined(CONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE)
	const struct device *uart_dev;
#endif
	struct midi_port port;
	struct k_mutex rgb_lock;
	struct k_work_delayable adv_work;
	struct k_work_delayable btn_work;
	struct k_work_delayable ble_led_work;
	struct k_work_delayable rgb_off_work;
	struct gpio_callback btn_cb;
	struct gpio_dt_spec ble_led;
	struct gpio_dt_spec btn;
	struct pwm_dt_spec rgb_red;
	struct pwm_dt_spec rgb_green;
	struct pwm_dt_spec rgb_blue;
	atomic_t connected;
	bool has_ble_led;
	bool has_btn;
	bool has_rgb;
	bool ble_led_state;
	bool btn_pressed;
};

static struct ble_sample_ctx sample_ctx;

static const struct bt_data ble_midi_ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_MIDI_SERVICE_VAL),
};

static const struct bt_data ble_midi_sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
		sizeof(CONFIG_BT_DEVICE_NAME) - 1U),
};

static void ble_led_set(struct ble_sample_ctx *ctx, bool on)
{
	if (!ctx->has_ble_led) {
		return;
	}

	ctx->ble_led_state = on;
	if (on) {
		(void)gpio_pin_set_dt(&ctx->ble_led, 1);
	} else {
		(void)gpio_pin_set_dt(&ctx->ble_led, 0);
	}
}

static void ble_led_work_handler(struct k_work *work)
{
	struct k_work_delayable *dwork = k_work_delayable_from_work(work);
	struct ble_sample_ctx *ctx = CONTAINER_OF(dwork, struct ble_sample_ctx, ble_led_work);

	if (atomic_get(&ctx->connected) != 0) {
		/* Restore steady ON after a traffic blink-off. */
		ble_led_set(ctx, true);
		return;
	}

	/* Slow blink while advertising and awaiting a Central. */
	ble_led_set(ctx, !ctx->ble_led_state);
	k_work_reschedule(&ctx->ble_led_work, ADV_BLINK_PERIOD);
}

static void ble_led_signal_traffic(struct ble_sample_ctx *ctx)
{
	if (!ctx->has_ble_led || atomic_get(&ctx->connected) == 0) {
		return;
	}

	/* Brief blink-off on top of steady ON to indicate TX/RX traffic. */
	ble_led_set(ctx, false);
	k_work_reschedule(&ctx->ble_led_work, TRAFFIC_BLINK_MS);
}

static void rgb_channel_set(const struct pwm_dt_spec *spec, uint8_t level)
{
	uint32_t pulse;

	if (level > MIDI_DATA_MAX) {
		level = MIDI_DATA_MAX;
	}

	pulse = (uint32_t)(((uint64_t)spec->period * (uint64_t)level) / MIDI_DATA_MAX);
	(void)pwm_set_pulse_dt(spec, pulse);
}

static void rgb_set(struct ble_sample_ctx *ctx, uint8_t r, uint8_t g, uint8_t b)
{
	if (!ctx->has_rgb) {
		return;
	}

	k_mutex_lock(&ctx->rgb_lock, K_FOREVER);
	rgb_channel_set(&ctx->rgb_red, r);
	rgb_channel_set(&ctx->rgb_green, g);
	rgb_channel_set(&ctx->rgb_blue, b);
	k_mutex_unlock(&ctx->rgb_lock);
}

static void rgb_off_work_handler(struct k_work *work)
{
	struct k_work_delayable *dwork = k_work_delayable_from_work(work);
	struct ble_sample_ctx *ctx = CONTAINER_OF(dwork, struct ble_sample_ctx, rgb_off_work);

	rgb_set(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_OFF);
}

static void rgb_flash(struct ble_sample_ctx *ctx, uint8_t r, uint8_t g, uint8_t b,
		      k_timeout_t duration)
{
	rgb_set(ctx, r, g, b);
	k_work_reschedule(&ctx->rgb_off_work, duration);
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
		err = midi_port_note_on(&ctx->port, SAMPLE_NOTE_C4, SAMPLE_VELOCITY);
		if (err == 0) {
			ble_led_signal_traffic(ctx);
			LOG_INF("SW2 pressed -> TX Note On (note=%u vel=%u)", SAMPLE_NOTE_C4,
				SAMPLE_VELOCITY);
		} else {
			LOG_WRN("SW2 pressed -> TX Note On failed (%d)", err);
		}
	} else if (val == 0 && ctx->btn_pressed) {
		ctx->btn_pressed = false;
		err = midi_port_note_off(&ctx->port, SAMPLE_NOTE_C4, 0U);
		if (err == 0) {
			ble_led_signal_traffic(ctx);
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

	atomic_set(&sample_ctx.connected, 1);
	k_work_cancel_delayable(&sample_ctx.ble_led_work);
	ble_led_set(&sample_ctx, true);
	LOG_INF("BLE Central connected");
}

static void sample_disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);

	LOG_INF("BLE Central disconnected (reason=0x%02x)", reason);
	atomic_set(&sample_ctx.connected, 0);
	k_work_cancel_delayable(&sample_ctx.rgb_off_work);
	rgb_set(&sample_ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_OFF);
	k_work_reschedule(&sample_ctx.ble_led_work, ADV_BLINK_PERIOD);
	k_work_reschedule(&sample_ctx.adv_work, ADV_RESTART_DELAY);
}

static void sample_security_changed(struct bt_conn *conn, bt_security_t level,
				    enum bt_security_err err)
{
	ARG_UNUSED(conn);

	if (err != BT_SECURITY_ERR_SUCCESS) {
		LOG_WRN("BLE security failed (level=%u, err=%u)", level, err);
	} else {
		LOG_INF("BLE security changed (level=%u)", level);
	}
}

BT_CONN_CB_DEFINE(sample_conn_cb) = {
	.connected = sample_connected,
	.disconnected = sample_disconnected,
	.security_changed = sample_security_changed,
};

static void on_note_on(uint8_t group, uint8_t channel, uint8_t note, uint8_t velocity,
		       void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	k_work_cancel_delayable(&ctx->rgb_off_work);
	if (velocity > 0U) {
		rgb_set(ctx, RGB_LEVEL_OFF, velocity, RGB_LEVEL_OFF);
	} else {
		rgb_set(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_OFF);
	}
	LOG_INF("RX Note On:  ch=%u note=%u vel=%u", (unsigned int)(channel + 1U), note, velocity);
}

static void on_note_off(uint8_t group, uint8_t channel, uint8_t note, uint8_t velocity,
			void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	k_work_cancel_delayable(&ctx->rgb_off_work);
	rgb_set(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_OFF);
	LOG_INF("RX Note Off: ch=%u note=%u vel=%u", (unsigned int)(channel + 1U), note, velocity);
}

static void on_poly_aftertouch(uint8_t group, uint8_t channel, uint8_t note, uint8_t pressure,
			       void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_FULL, RGB_FLASH_CC_MS);
	LOG_INF("RX PolyAT:   ch=%u note=%u pressure=%u", (unsigned int)(channel + 1U), note,
		pressure);
}

static void on_control_change(uint8_t group, uint8_t channel, uint8_t controller, uint8_t value,
			      void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_FULL, RGB_FLASH_CC_MS);
	LOG_INF("RX CC:       ch=%u cc=%u val=%u", (unsigned int)(channel + 1U), controller, value);
}

static void on_program_change(uint8_t group, uint8_t channel, uint8_t program, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_OFF, RGB_LEVEL_FULL, RGB_LEVEL_FULL, RGB_FLASH_EVENT_MS);
	LOG_INF("RX Program:  ch=%u prog=%u", (unsigned int)(channel + 1U), program);
}

static void on_channel_aftertouch(uint8_t group, uint8_t channel, uint8_t pressure, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_FULL, RGB_FLASH_CC_MS);
	LOG_INF("RX ChanAT:   ch=%u pressure=%u", (unsigned int)(channel + 1U), pressure);
}

static void on_pitch_bend(uint8_t group, uint8_t channel, uint16_t value, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_FULL, RGB_FLASH_CC_MS);
	LOG_INF("RX PitchBnd: ch=%u val=%u", (unsigned int)(channel + 1U), value);
}

static void on_mtc_quarter_frame(uint8_t group, uint8_t data, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_FULL, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_FLASH_EVENT_MS);
	LOG_INF("RX MTC:      0x%02X", data);
}

static void on_song_position(uint8_t group, uint16_t position, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_FULL, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_FLASH_EVENT_MS);
	LOG_INF("RX SongPos:  %u", position);
}

static void on_song_select(uint8_t group, uint8_t song, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_FULL, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_FLASH_EVENT_MS);
	LOG_INF("RX SongSel:  %u", song);
}

static void on_tune_request(uint8_t group, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_FULL, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_FLASH_EVENT_MS);
	LOG_INF("RX TuneReq");
}

static void on_realtime(uint8_t group, uint8_t status, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;
	const char *name;

	ARG_UNUSED(group);

	if (status == UMP_SYS_TIMING_CLOCK || status == UMP_SYS_ACTIVE_SENSING) {
		return;
	}

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_FULL, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_FLASH_EVENT_MS);

	switch (status) {
	case UMP_SYS_START:
		name = "Start";
		break;
	case UMP_SYS_CONTINUE:
		name = "Continue";
		break;
	case UMP_SYS_STOP:
		name = "Stop";
		break;
	case UMP_SYS_RESET:
		name = "Reset";
		break;
	default:
		name = "Unknown";
		break;
	}

	LOG_INF("RX RealTime: %s (0x%02X)", name, status);
}

static void on_sysex7(uint8_t group, uint8_t status, const uint8_t *data, size_t len,
		      void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;
	char hex[SYSEX_HEX_BUF_LEN];
	size_t pos = 0U;
	const char *tag;

	ARG_UNUSED(group);

	ble_led_signal_traffic(ctx);
	rgb_flash(ctx, RGB_LEVEL_FULL, RGB_LEVEL_OFF, RGB_LEVEL_FULL, RGB_FLASH_EVENT_MS);

	switch (status) {
	case MIDI_MSG_SYSEX7_COMPLETE:
		tag = "COMPLETE";
		break;
	case MIDI_MSG_SYSEX7_START:
		tag = "START";
		break;
	case MIDI_MSG_SYSEX7_CONTINUE:
		tag = "CONT";
		break;
	case MIDI_MSG_SYSEX7_END:
		tag = "END";
		break;
	default:
		tag = "UNKNOWN";
		break;
	}

	hex[0] = '\0';
	for (size_t i = 0U; i < len && pos + 3U < sizeof(hex); i++) {
		int written;

		if (i > 0U) {
			written = snprintf(&hex[pos], sizeof(hex) - pos, " %02X", data[i]);
		} else {
			written = snprintf(&hex[pos], sizeof(hex) - pos, "%02X", data[i]);
		}
		if (written > 0) {
			pos += (size_t)written;
		}
	}

	LOG_INF("RX SysEx7 [%s] (%uB): %s", tag, (unsigned int)len, hex);
}

static void on_unhandled_ump(const struct midi_ump ump, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	ble_led_signal_traffic(ctx);
	LOG_INF("RX Raw UMP (MT=%u): 0x%08x 0x%08x", (unsigned int)UMP_MT(ump), ump.data[0],
		ump.data[1]);
}

static const struct midi_msg_callbacks sample_msg_cbs = {
	.note_on = on_note_on,
	.note_off = on_note_off,
	.poly_aftertouch = on_poly_aftertouch,
	.control_change = on_control_change,
	.program_change = on_program_change,
	.channel_aftertouch = on_channel_aftertouch,
	.pitch_bend = on_pitch_bend,
	.mtc_quarter_frame = on_mtc_quarter_frame,
	.song_position = on_song_position,
	.song_select = on_song_select,
	.tune_request = on_tune_request,
	.realtime = on_realtime,
	.sysex7 = on_sysex7,
	.unhandled_ump = on_unhandled_ump,
};

static void sample_rx_packet_cb(const struct device *dev, const struct midi_ump ump,
				void *user_data)
{
#if defined(CONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE)
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;

	if (ctx->uart_dev != NULL) {
		int err = midi_send(ctx->uart_dev, ump);

		if (err != 0) {
			LOG_WRN("BLE -> UART forward failed (%d)", err);
		}
	}
#endif

	ARG_UNUSED(dev);

	(void)midi_msg_dispatch(&sample_msg_cbs, ump, user_data);
}

static const struct midi_ops sample_midi_ops = {
	.rx_packet_cb = sample_rx_packet_cb,
};

#if defined(CONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE)
static void uart_rx_packet_cb(const struct device *dev, const struct midi_ump ump, void *user_data)
{
	struct ble_sample_ctx *ctx = (struct ble_sample_ctx *)user_data;
	int err;

	ARG_UNUSED(dev);

	if (ctx->ble_dev == NULL) {
		return;
	}

	err = midi_send(ctx->ble_dev, ump);
	if (err == 0) {
		ble_led_signal_traffic(ctx);
	} else if (err != -ENOTCONN) {
		LOG_WRN("UART -> BLE forward failed (%d)", err);
	}
}

static const struct midi_ops uart_midi_ops = {
	.rx_packet_cb = uart_rx_packet_cb,
};
#endif

static void sample_io_init(struct ble_sample_ctx *ctx)
{
#if DT_NODE_HAS_STATUS_OKAY(LED0_NODE)
	ctx->ble_led = (struct gpio_dt_spec)GPIO_DT_SPEC_GET(LED0_NODE, gpios);
	if (gpio_is_ready_dt(&ctx->ble_led) &&
	    gpio_pin_configure_dt(&ctx->ble_led, GPIO_OUTPUT_INACTIVE) == 0) {
		ctx->has_ble_led = true;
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

#if DT_NODE_HAS_STATUS_OKAY(RGB_RED_NODE) && DT_NODE_HAS_STATUS_OKAY(RGB_GREEN_NODE) &&            \
	DT_NODE_HAS_STATUS_OKAY(RGB_BLUE_NODE)
	ctx->rgb_red = (struct pwm_dt_spec)PWM_DT_SPEC_GET(RGB_RED_NODE);
	ctx->rgb_green = (struct pwm_dt_spec)PWM_DT_SPEC_GET(RGB_GREEN_NODE);
	ctx->rgb_blue = (struct pwm_dt_spec)PWM_DT_SPEC_GET(RGB_BLUE_NODE);
	if (pwm_is_ready_dt(&ctx->rgb_red) && pwm_is_ready_dt(&ctx->rgb_green) &&
	    pwm_is_ready_dt(&ctx->rgb_blue)) {
		ctx->has_rgb = true;
		rgb_set(ctx, RGB_LEVEL_OFF, RGB_LEVEL_OFF, RGB_LEVEL_OFF);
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

	k_mutex_init(&sample_ctx.rgb_lock);
	atomic_set(&sample_ctx.connected, 0);
	sample_ctx.ble_dev = midi_dev;

	err = midi_port_init(&sample_ctx.port, midi_dev, SAMPLE_MIDI_CHANNEL);
	if (err != 0) {
		LOG_ERR("midi_port_init failed (%d)", err);
		return err;
	}

#if defined(CONFIG_MIDI_BLE_SAMPLE_UART_BRIDGE)
	sample_ctx.uart_dev = DEVICE_DT_GET(MIDI_UART_NODE);
	if (!device_is_ready(sample_ctx.uart_dev)) {
		LOG_ERR("MIDI UART device not ready");
		return -ENODEV;
	}

	err = midi_set_ops(sample_ctx.uart_dev, &uart_midi_ops, &sample_ctx);
	if (err != 0) {
		LOG_ERR("MIDI UART midi_set_ops failed (%d)", err);
		return err;
	}

	LOG_INF("BLE <-> UART MIDI bridge enabled on %s", sample_ctx.uart_dev->name);
#endif

	err = midi_set_ops(midi_dev, &sample_midi_ops, &sample_ctx);
	if (err != 0) {
		LOG_ERR("midi_set_ops failed (%d)", err);
		return err;
	}

	k_work_init_delayable(&sample_ctx.adv_work, adv_start_work_handler);
	k_work_init_delayable(&sample_ctx.btn_work, btn_work_handler);
	k_work_init_delayable(&sample_ctx.ble_led_work, ble_led_work_handler);
	k_work_init_delayable(&sample_ctx.rgb_off_work, rgb_off_work_handler);
	sample_io_init(&sample_ctx);

	err = bt_enable(NULL);
	if (err != 0) {
		LOG_ERR("Bluetooth init failed (%d)", err);
		return err;
	}

#if defined(CONFIG_SETTINGS)
	err = settings_load();
	if (err != 0) {
		LOG_WRN("Settings load failed (%d)", err);
	}
#endif

	k_work_schedule(&sample_ctx.adv_work, K_NO_WAIT);
	k_work_schedule(&sample_ctx.ble_led_work, ADV_BLINK_PERIOD);

	while (true) {
		k_sleep(K_FOREVER);
	}

	return 0;
}
