/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief BBC micro:bit v2 BLE-MIDI motion controller sample.
 *
 * Reads the onboard ST LSM303AGR accelerometer (``DT_ALIAS(accel0)``) and
 * magnetometer (``DT_ALIAS(magn0)``) via the Zephyr sensor subsystem, smooths
 * readings with a 100 ms CMSIS-DSP moving-average FIR filter, maps values with
 * ``linear_interpolate()``, and transmits MIDI 1.0 Modulation Wheel (CC 1)
 * and Filter Cutoff (configurable CC, default CC 74) over Bluetooth LE
 * (``midi_ble``).
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-24
 */

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <arm_math.h>
#include <zephyr/audio/midi_port.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/services/midi.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#if defined(CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF)
#include <zephyr/drivers/gpio.h>
#endif
#include <zephyr/drivers/midi.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/math/interpolation.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_SETTINGS)
#include <zephyr/settings/settings.h>
#endif

LOG_MODULE_REGISTER(midi_ble_microbit_motion, LOG_LEVEL_INF);

BUILD_ASSERT(IS_ENABLED(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL) ||
	     IS_ENABLED(CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF),
	     "Enable at least one CONFIG_MIDI_BLE_MOTION_* control");

#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
#define MOTION_USE_ACCEL 1
#endif

#if defined(CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF)
#define MOTION_USE_MAGN 1
#endif

#define MIDI_BLE_NODE          DT_NODELABEL(midi_ble0)
#if defined(MOTION_USE_ACCEL)
#define ACCEL_NODE             DT_ALIAS(accel0)
#endif
#if defined(MOTION_USE_MAGN)
#define MAGN_NODE              DT_ALIAS(magn0)
#define BTN_A_NODE             DT_ALIAS(sw0)
#endif

#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
#define MIDI_CC_MOD_WHEEL      1U
#endif
#if defined(CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF)
#define MIDI_CC_FILTER_CUTOFF  ((uint8_t)CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF_CC)
#endif
#define MIDI_CC_VALUE_MIN      0U
#define MIDI_CC_VALUE_MAX      127U

#define SENSOR_ODR_HZ          100
#define SAMPLE_PERIOD_MS       10
#define UPDATE_PERIOD_MS       50
#define UPDATE_DIVIDER         ((uint32_t)(UPDATE_PERIOD_MS / SAMPLE_PERIOD_MS))

#define FIR_NUM_TAPS           10U
#define FIR_BLOCK_SIZE         1U
#define FIR_STATE_LEN          (FIR_NUM_TAPS + FIR_BLOCK_SIZE - 1U)
#define FIR_TAP_WEIGHT         (1.0f / (float32_t)FIR_NUM_TAPS)

#define ACCEL_FULL_THROW_MG    850
#define ACCEL_DEADZONE_MG      60
#define YAW_FULL_THROW_DEG     90
#define CC_MIN_DELTA           2U

#define PI_F                   3.14159265358979323846f
#define TWO_PI_F               (2.0f * PI_F)
#define RAD_TO_DEG_F           (180.0f / PI_F)

#define ADV_RESTART_DELAY      K_MSEC(100)

struct fir_channel {
	arm_fir_instance_f32 inst;
	float32_t state[FIR_STATE_LEN];
	float32_t last_out;
	bool primed;
};

struct motion_ctrl_ctx {
#if defined(MOTION_USE_ACCEL)
	const struct device *accel_dev;
#endif
#if defined(MOTION_USE_MAGN)
	const struct device *magn_dev;
	struct gpio_dt_spec btn_a;
	bool has_btn_a;
	bool btn_a_prev;
#endif
	struct midi_port port;
	struct k_work_delayable adv_work;
	atomic_t connected;
	atomic_t reset_tracking;
#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
	struct fir_channel ay;
	uint8_t last_mod;
	bool mod_valid;
#endif
#if defined(MOTION_USE_MAGN)
	struct fir_channel mx;
	struct fir_channel my;
	float32_t yaw_ref_rad;
	bool yaw_ref_set;
	uint8_t last_cutoff;
	bool cutoff_valid;
#endif
};

static struct motion_ctrl_ctx ctrl_ctx;

static const float32_t fir_ma_coeffs[FIR_NUM_TAPS] = {
	FIR_TAP_WEIGHT, FIR_TAP_WEIGHT, FIR_TAP_WEIGHT, FIR_TAP_WEIGHT, FIR_TAP_WEIGHT,
	FIR_TAP_WEIGHT, FIR_TAP_WEIGHT, FIR_TAP_WEIGHT, FIR_TAP_WEIGHT, FIR_TAP_WEIGHT,
};

#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
static const int32_t mod_x_axis[] = {
	ACCEL_DEADZONE_MG,
	ACCEL_FULL_THROW_MG,
};

static const int32_t mod_y_axis[] = {
	(int32_t)MIDI_CC_VALUE_MIN,
	(int32_t)MIDI_CC_VALUE_MAX,
};
#endif

#if defined(MOTION_USE_MAGN)
static const int32_t cutoff_x_axis[] = {
	-YAW_FULL_THROW_DEG,
	YAW_FULL_THROW_DEG,
};

static const int32_t cutoff_y_axis[] = {
	(int32_t)MIDI_CC_VALUE_MIN,
	(int32_t)MIDI_CC_VALUE_MAX,
};
#endif

static const struct bt_data ble_midi_ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_MIDI_SERVICE_VAL),
};

static const struct bt_data ble_midi_sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
		sizeof(CONFIG_BT_DEVICE_NAME) - 1U),
};

static void fir_channel_init(struct fir_channel *ch)
{
	ch->last_out = 0.0f;
	ch->primed = false;
	arm_fir_init_f32(&ch->inst, FIR_NUM_TAPS, fir_ma_coeffs, ch->state, FIR_BLOCK_SIZE);
}

static float32_t fir_channel_push(struct fir_channel *ch, float32_t sample)
{
	float32_t out = 0.0f;

	if (!ch->primed) {
		size_t i;

		for (i = 0U; i < FIR_STATE_LEN; i++) {
			ch->state[i] = sample;
		}
		ch->primed = true;
	}

	arm_fir_f32(&ch->inst, &sample, &out, FIR_BLOCK_SIZE);
	ch->last_out = out;
	return out;
}

static bool value_changed_significantly(uint8_t cur, uint8_t last, bool valid, uint8_t threshold,
					uint8_t min_val, uint8_t max_val)
{
	uint8_t diff;

	if (!valid) {
		return true;
	}

	if (cur == last) {
		return false;
	}

	if (cur == min_val || cur == max_val) {
		return true;
	}

	if (cur > last) {
		diff = (uint8_t)(cur - last);
	} else {
		diff = (uint8_t)(last - cur);
	}

	return diff >= threshold;
}

#if defined(MOTION_USE_ACCEL)
static void motion_sample_accel(struct motion_ctrl_ctx *ctx)
{
	struct sensor_value accel[3];
	int32_t ay_mg;
	int err;

	err = sensor_sample_fetch_chan(ctx->accel_dev, SENSOR_CHAN_ACCEL_XYZ);
	if (err == -ENODATA) {
		return;
	}
	if (err != 0) {
		LOG_WRN("accel sample fetch failed (%d)", err);
		return;
	}

	err = sensor_channel_get(ctx->accel_dev, SENSOR_CHAN_ACCEL_XYZ, accel);
	if (err != 0) {
		LOG_WRN("accel channel get failed (%d)", err);
		return;
	}

	ay_mg = sensor_ms2_to_mg(&accel[1]);
	(void)fir_channel_push(&ctx->ay, (float32_t)ay_mg);
}
#endif /* MOTION_USE_ACCEL */

#if defined(MOTION_USE_MAGN)
static int32_t compute_yaw_delta_deg(const struct motion_ctrl_ctx *ctx)
{
	float32_t heading_rad;
	float32_t delta_rad;

	heading_rad = atan2f(ctx->my.last_out, ctx->mx.last_out);
	delta_rad = heading_rad - ctx->yaw_ref_rad;

	while (delta_rad > PI_F) {
		delta_rad -= TWO_PI_F;
	}

	while (delta_rad < -PI_F) {
		delta_rad += TWO_PI_F;
	}

	return (int32_t)roundf(delta_rad * RAD_TO_DEG_F);
}

static void motion_sample_magn(struct motion_ctrl_ctx *ctx)
{
	struct sensor_value magn[3];
	float32_t mx;
	float32_t my;
	int err;

	err = sensor_sample_fetch_chan(ctx->magn_dev, SENSOR_CHAN_MAGN_XYZ);
	if (err != 0) {
		LOG_WRN("magn sample fetch failed (%d)", err);
		return;
	}

	err = sensor_channel_get(ctx->magn_dev, SENSOR_CHAN_MAGN_XYZ, magn);
	if (err != 0) {
		LOG_WRN("magn channel get failed (%d)", err);
		return;
	}

	mx = (float32_t)sensor_value_to_float(&magn[0]);
	my = (float32_t)sensor_value_to_float(&magn[1]);

	/* Filter Cartesian components prior to atan2f() to avoid +/-180 deg wrap artifacts. */
	(void)fir_channel_push(&ctx->mx, mx);
	(void)fir_channel_push(&ctx->my, my);

	if (!ctx->yaw_ref_set) {
		ctx->yaw_ref_rad = atan2f(ctx->my.last_out, ctx->mx.last_out);
		ctx->yaw_ref_set = true;
	}
}

static void motion_poll_rezero_button(struct motion_ctrl_ctx *ctx)
{
	int val;
	bool pressed;

	if (!ctx->has_btn_a) {
		return;
	}

	val = gpio_pin_get_dt(&ctx->btn_a);
	if (val < 0) {
		return;
	}

	pressed = (val > 0);
	if (pressed && !ctx->btn_a_prev && ctx->mx.primed && ctx->my.primed) {
		ctx->yaw_ref_rad = atan2f(ctx->my.last_out, ctx->mx.last_out);
		ctx->yaw_ref_set = true;
		ctx->cutoff_valid = false;
		LOG_INF("Yaw reference re-zeroed");
	}
	ctx->btn_a_prev = pressed;
}
#endif /* MOTION_USE_MAGN */

static void motion_publish_midi(struct motion_ctrl_ctx *ctx)
{
	int err;

	if (atomic_cas(&ctx->reset_tracking, 1, 0)) {
#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
		ctx->mod_valid = false;
#endif
#if defined(MOTION_USE_MAGN)
		ctx->cutoff_valid = false;
#endif
	}

	if (atomic_get(&ctx->connected) == 0) {
		return;
	}

#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
	if (ctx->ay.primed) {
		int32_t ay_mg = (int32_t)roundf(ctx->ay.last_out);
		uint8_t mod_val;

		mod_val = (uint8_t)linear_interpolate(mod_x_axis, mod_y_axis,
						      (uint8_t)ARRAY_SIZE(mod_x_axis), ay_mg);
		if (value_changed_significantly(mod_val, ctx->last_mod, ctx->mod_valid,
						CC_MIN_DELTA, MIDI_CC_VALUE_MIN,
						MIDI_CC_VALUE_MAX)) {
			err = midi_port_control_change(&ctx->port, MIDI_CC_MOD_WHEEL, mod_val);
			if (err == 0) {
				ctx->last_mod = mod_val;
				ctx->mod_valid = true;
				LOG_INF("TX CC %" PRIu8 " (Mod Wheel): %" PRIu8
					" (ay=%" PRId32 " mg)",
					(uint8_t)MIDI_CC_MOD_WHEEL, mod_val, ay_mg);
			} else if (err != -ENOTCONN) {
				LOG_WRN("Mod Wheel send failed (%d)", err);
			}
		}
	}
#endif

#if defined(MOTION_USE_MAGN)
	if (ctx->mx.primed && ctx->my.primed && ctx->yaw_ref_set) {
		int32_t yaw_deg = compute_yaw_delta_deg(ctx);
		uint8_t cutoff_val;

		cutoff_val = (uint8_t)linear_interpolate(cutoff_x_axis, cutoff_y_axis,
							 (uint8_t)ARRAY_SIZE(cutoff_x_axis),
							 yaw_deg);
		if (value_changed_significantly(cutoff_val, ctx->last_cutoff, ctx->cutoff_valid,
						CC_MIN_DELTA, MIDI_CC_VALUE_MIN,
						MIDI_CC_VALUE_MAX)) {
			err = midi_port_control_change(&ctx->port, MIDI_CC_FILTER_CUTOFF,
						       cutoff_val);
			if (err == 0) {
				ctx->last_cutoff = cutoff_val;
				ctx->cutoff_valid = true;
				LOG_INF("TX CC %" PRIu8 " (Filter Cutoff): %" PRIu8
					" (yaw=%" PRId32 " deg)",
					MIDI_CC_FILTER_CUTOFF, cutoff_val, yaw_deg);
			} else if (err != -ENOTCONN) {
				LOG_WRN("Filter Cutoff send failed (%d)", err);
			}
		}
	}
#endif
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

static void bt_connected_cb(struct bt_conn *conn, uint8_t err)
{
	ARG_UNUSED(conn);

	if (err != 0U) {
		LOG_ERR("BLE connection failed (err=0x%02x)", err);
		k_work_reschedule(&ctrl_ctx.adv_work, ADV_RESTART_DELAY);
		return;
	}

	atomic_set(&ctrl_ctx.connected, 1);
	atomic_set(&ctrl_ctx.reset_tracking, 1);
	LOG_INF("BLE Central connected");
}

static void bt_disconnected_cb(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);

	LOG_INF("BLE Central disconnected (reason=0x%02x)", reason);
	atomic_set(&ctrl_ctx.connected, 0);
	atomic_set(&ctrl_ctx.reset_tracking, 1);
	k_work_reschedule(&ctrl_ctx.adv_work, ADV_RESTART_DELAY);
}

BT_CONN_CB_DEFINE(motion_conn_cbs) = {
	.connected = bt_connected_cb,
	.disconnected = bt_disconnected_cb,
};

int main(void)
{
	const struct device *midi_dev = DEVICE_DT_GET(MIDI_BLE_NODE);
#if defined(MOTION_USE_MAGN)
	struct sensor_value odr = {
		.val1 = SENSOR_ODR_HZ,
		.val2 = 0,
	};
#endif
	uint32_t tick_count = 0U;
	int err;

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("BLE-MIDI device not ready");
		return -ENODEV;
	}

#if defined(MOTION_USE_ACCEL)
	ctrl_ctx.accel_dev = DEVICE_DT_GET(ACCEL_NODE);
	if (!device_is_ready(ctrl_ctx.accel_dev)) {
		LOG_ERR("Accelerometer device not ready");
		return -ENODEV;
	}
#endif

#if defined(MOTION_USE_MAGN)
	ctrl_ctx.magn_dev = DEVICE_DT_GET(MAGN_NODE);
	if (!device_is_ready(ctrl_ctx.magn_dev)) {
		LOG_ERR("Magnetometer device not ready");
		return -ENODEV;
	}

	err = sensor_attr_set(ctrl_ctx.magn_dev, SENSOR_CHAN_MAGN_XYZ,
			      SENSOR_ATTR_SAMPLING_FREQUENCY, &odr);
	if (err != 0) {
		LOG_WRN("Failed to set magnetometer ODR to %d Hz (%d)", SENSOR_ODR_HZ, err);
	}

#if DT_NODE_HAS_STATUS_OKAY(BTN_A_NODE)
	ctrl_ctx.btn_a = (struct gpio_dt_spec)GPIO_DT_SPEC_GET(BTN_A_NODE, gpios);
	if (gpio_is_ready_dt(&ctrl_ctx.btn_a) &&
	    gpio_pin_configure_dt(&ctrl_ctx.btn_a, GPIO_INPUT) == 0) {
		ctrl_ctx.has_btn_a = true;
	}
#endif
#endif /* MOTION_USE_MAGN */

	err = midi_port_init(&ctrl_ctx.port, midi_dev, CONFIG_MIDI_BLE_MOTION_CHANNEL);
	if (err != 0) {
		LOG_ERR("midi_port_init failed (%d)", err);
		return err;
	}

#if defined(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL)
	fir_channel_init(&ctrl_ctx.ay);
#endif
#if defined(MOTION_USE_MAGN)
	fir_channel_init(&ctrl_ctx.mx);
	fir_channel_init(&ctrl_ctx.my);
#endif

	atomic_set(&ctrl_ctx.connected, 0);
	atomic_set(&ctrl_ctx.reset_tracking, 1);
	k_work_init_delayable(&ctrl_ctx.adv_work, adv_start_work_handler);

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

#if defined(CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF)
	LOG_INF("BLE-MIDI motion controller ready on channel %" PRIu8
		" (mod=%d cutoff=CC%" PRIu8 ")",
		midi_port_get_channel(&ctrl_ctx.port),
		IS_ENABLED(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL),
		MIDI_CC_FILTER_CUTOFF);
#else
	LOG_INF("BLE-MIDI motion controller ready on channel %" PRIu8
		" (mod=%d cutoff=off)",
		midi_port_get_channel(&ctrl_ctx.port),
		IS_ENABLED(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL));
#endif

	k_work_schedule(&ctrl_ctx.adv_work, K_NO_WAIT);

	while (true) {
		k_sleep(K_MSEC(SAMPLE_PERIOD_MS));

#if defined(MOTION_USE_ACCEL)
		motion_sample_accel(&ctrl_ctx);
#endif
#if defined(MOTION_USE_MAGN)
		motion_sample_magn(&ctrl_ctx);
		motion_poll_rezero_button(&ctrl_ctx);
#endif

		tick_count++;
		if (tick_count >= UPDATE_DIVIDER) {
			tick_count = 0U;
			motion_publish_midi(&ctrl_ctx);
		}
	}

	return 0;
}
