/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief BBC micro:bit v2 BLE-MIDI 1.0 monophonic piezo speaker sample.
 *
 * Receives MIDI 1.0 Note On, Note Off, and All Notes Off messages over
 * Bluetooth LE (``midi_ble``) and drives the onboard piezo buzzer
 * (``DT_ALIAS(buzzer0)``) using the precomputed frequency lookup table in
 * ``<zephyr/midi1/note.h>``.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-16
 */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/audio/midi_msg.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/services/midi.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/midi1/note.h>

#if defined(CONFIG_SETTINGS)
#include <zephyr/settings/settings.h>
#endif

LOG_MODULE_REGISTER(midi_ble_microbit, LOG_LEVEL_INF);

#define MIDI_BLE_NODE          DT_NODELABEL(midi_ble0)
#define BUZZER_NODE            DT_ALIAS(buzzer0)

#define NOTE_STACK_SIZE        16U
#define NOTE_NAME_BUF_LEN      8U
#define MIDI_NOTE_MAX          127U
#define MIDI_CC_ALL_SOUND_OFF  120U
#define MIDI_CC_ALL_NOTES_OFF  123U
#define PWM_DUTY_HALF_DIV      2U
#define ADV_RESTART_DELAY      K_MSEC(100)

struct microbit_synth {
	struct pwm_dt_spec buzzer;
	struct k_mutex lock;
	struct k_work_delayable adv_work;
	uint8_t note_stack[NOTE_STACK_SIZE];
	size_t note_count;
};

static struct microbit_synth synth_ctx;

static const struct bt_data ble_midi_ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_MIDI_SERVICE_VAL),
};

static const struct bt_data ble_midi_sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
		sizeof(CONFIG_BT_DEVICE_NAME) - 1U),
};

static void synth_silence_locked(struct microbit_synth *ctx)
{
	int err;

	err = pwm_set_pulse_dt(&ctx->buzzer, 0U);
	if (err != 0) {
		LOG_WRN("Failed to silence buzzer (%d)", err);
	}
}

static void synth_play_note_locked(struct microbit_synth *ctx, uint8_t note)
{
	float freq_hz;
	uint32_t period_ns;
	char name[NOTE_NAME_BUF_LEN];
	int err;

	if (note > MIDI_NOTE_MAX) {
		return;
	}

	freq_hz = harm_note_to_freq(note);
	if (freq_hz <= 0.0f) {
		return;
	}

	period_ns = (uint32_t)((float)NSEC_PER_SEC / freq_hz);
	err = pwm_set_dt(&ctx->buzzer, period_ns, period_ns / PWM_DUTY_HALF_DIV);
	if (err != 0) {
		LOG_WRN("pwm_set_dt failed for note %u (%d)", note, err);
		return;
	}

	harm_note_to_text_w_oct(note, false, name, sizeof(name));
	LOG_INF("Note On:  %s (%u Hz)", name, (unsigned int)freq_hz);
}

static void synth_remove_note_locked(struct microbit_synth *ctx, uint8_t note)
{
	size_t i;

	for (i = 0U; i < ctx->note_count; i++) {
		if (ctx->note_stack[i] == note) {
			size_t j;

			for (j = i; (j + 1U) < ctx->note_count; j++) {
				ctx->note_stack[j] = ctx->note_stack[j + 1U];
			}
			ctx->note_count--;
			return;
		}
	}
}

static void synth_note_on(struct microbit_synth *ctx, uint8_t note)
{
	k_mutex_lock(&ctx->lock, K_FOREVER);

	/* Avoid duplicates; move note to top for last-note priority. */
	synth_remove_note_locked(ctx, note);
	if (ctx->note_count >= NOTE_STACK_SIZE) {
		size_t i;

		for (i = 0U; (i + 1U) < ctx->note_count; i++) {
			ctx->note_stack[i] = ctx->note_stack[i + 1U];
		}
		ctx->note_count--;
	}

	ctx->note_stack[ctx->note_count] = note;
	ctx->note_count++;
	synth_play_note_locked(ctx, note);

	k_mutex_unlock(&ctx->lock);
}

static void synth_note_off(struct microbit_synth *ctx, uint8_t note)
{
	char name[NOTE_NAME_BUF_LEN];

	k_mutex_lock(&ctx->lock, K_FOREVER);

	synth_remove_note_locked(ctx, note);
	if (ctx->note_count > 0U) {
		synth_play_note_locked(ctx, ctx->note_stack[ctx->note_count - 1U]);
	} else {
		synth_silence_locked(ctx);
		harm_note_to_text_w_oct(note, false, name, sizeof(name));
		LOG_INF("Note Off: %s", name);
	}

	k_mutex_unlock(&ctx->lock);
}

static void synth_all_notes_off(struct microbit_synth *ctx)
{
	k_mutex_lock(&ctx->lock, K_FOREVER);
	ctx->note_count = 0U;
	synth_silence_locked(ctx);
	k_mutex_unlock(&ctx->lock);
}

static void on_note_on(uint8_t group, uint8_t channel, uint8_t note, uint8_t velocity,
		       void *user_data)
{
	struct microbit_synth *ctx = (struct microbit_synth *)user_data;

	ARG_UNUSED(group);
	ARG_UNUSED(channel);

	if (velocity == 0U) {
		synth_note_off(ctx, note);
	} else {
		synth_note_on(ctx, note);
	}
}

static void on_note_off(uint8_t group, uint8_t channel, uint8_t note, uint8_t velocity,
			void *user_data)
{
	struct microbit_synth *ctx = (struct microbit_synth *)user_data;

	ARG_UNUSED(group);
	ARG_UNUSED(channel);
	ARG_UNUSED(velocity);

	synth_note_off(ctx, note);
}

static void on_control_change(uint8_t group, uint8_t channel, uint8_t controller, uint8_t value,
			      void *user_data)
{
	struct microbit_synth *ctx = (struct microbit_synth *)user_data;

	ARG_UNUSED(group);
	ARG_UNUSED(channel);
	ARG_UNUSED(value);

	if ((controller == MIDI_CC_ALL_SOUND_OFF) || (controller == MIDI_CC_ALL_NOTES_OFF)) {
		synth_all_notes_off(ctx);
	}
}

static const struct midi_msg_callbacks synth_msg_cbs = {
	.note_on = on_note_on,
	.note_off = on_note_off,
	.control_change = on_control_change,
};

static void midi_rx_cb(const struct device *dev, const struct midi_ump ump, void *user_data)
{
	ARG_UNUSED(dev);

	(void)midi_msg_dispatch(&synth_msg_cbs, ump, user_data);
}

static const struct midi_ops synth_midi_ops = {
	.rx_packet_cb = midi_rx_cb,
};

static void adv_start_work_handler(struct k_work *work)
{
	int err;

	ARG_UNUSED(work);

	err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ble_midi_ad, ARRAY_SIZE(ble_midi_ad),
			      ble_midi_sd, ARRAY_SIZE(ble_midi_sd));
	if ((err != 0) && (err != -EALREADY)) {
		LOG_ERR("Advertising start failed (%d)", err);
		return;
	}

	LOG_INF("Advertising as '%s' (BLE-MIDI)", CONFIG_BT_DEVICE_NAME);
}

static void bt_connected_cb(struct bt_conn *conn, uint8_t err)
{
	ARG_UNUSED(conn);

	if (err != 0U) {
		LOG_ERR("BLE connection failed (err=0x%02x)", err);
		k_work_reschedule(&synth_ctx.adv_work, ADV_RESTART_DELAY);
		return;
	}

	LOG_INF("BLE Central connected");
}

static void bt_disconnected_cb(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);

	LOG_INF("BLE Central disconnected (reason=0x%02x)", reason);
	synth_all_notes_off(&synth_ctx);
	k_work_reschedule(&synth_ctx.adv_work, ADV_RESTART_DELAY);
}

BT_CONN_CB_DEFINE(synth_conn_cbs) = {
	.connected = bt_connected_cb,
	.disconnected = bt_disconnected_cb,
};

int main(void)
{
	const struct device *midi_dev = DEVICE_DT_GET(MIDI_BLE_NODE);
	int err;

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("BLE-MIDI device not ready");
		return -ENODEV;
	}

	synth_ctx.buzzer = (struct pwm_dt_spec)PWM_DT_SPEC_GET(BUZZER_NODE);
	if (!pwm_is_ready_dt(&synth_ctx.buzzer)) {
		LOG_ERR("Buzzer PWM device not ready");
		return -ENODEV;
	}

	k_mutex_init(&synth_ctx.lock);
	k_work_init_delayable(&synth_ctx.adv_work, adv_start_work_handler);
	synth_all_notes_off(&synth_ctx);

	err = midi_set_ops(midi_dev, &synth_midi_ops, &synth_ctx);
	if (err != 0) {
		LOG_ERR("midi_set_ops failed (%d)", err);
		return err;
	}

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

	k_work_schedule(&synth_ctx.adv_work, K_NO_WAIT);

	while (true) {
		k_sleep(K_FOREVER);
	}

	return 0;
}
