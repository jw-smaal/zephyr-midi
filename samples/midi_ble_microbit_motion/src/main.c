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
 * Uses the Zephyr State Machine Framework (SMF) and device power management
 * to suspend both sensors while disconnected (with fast-to-slow advertising)
 * and to suspend the magnetometer with 10 Hz accelerometer wake polling after
 * inactivity while connected.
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
#include <zephyr/bluetooth/gap.h>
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
#include <zephyr/pm/device.h>
#include <zephyr/smf.h>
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

#if defined(CONFIG_LIS2DH) && DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(accel0))
#define MOTION_HAS_ACCEL_DEV 1
#endif

#if defined(CONFIG_LIS2MDL) && DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(magn0))
#define MOTION_HAS_MAGN_DEV 1
#endif

#if defined(MOTION_USE_ACCEL)
BUILD_ASSERT(IS_ENABLED(CONFIG_LIS2DH),
	     "CONFIG_MIDI_BLE_MOTION_MOD_WHEEL requires CONFIG_LIS2DH");
#endif

#if defined(MOTION_USE_MAGN)
BUILD_ASSERT(IS_ENABLED(CONFIG_LIS2MDL),
	     "CONFIG_MIDI_BLE_MOTION_FILTER_CUTOFF requires CONFIG_LIS2MDL");
#endif

#define MIDI_BLE_NODE          DT_NODELABEL(midi_ble0)
#if defined(MOTION_HAS_ACCEL_DEV)
#define ACCEL_NODE             DT_ALIAS(accel0)
#endif
#if defined(MOTION_HAS_MAGN_DEV)
#define MAGN_NODE              DT_ALIAS(magn0)
#endif
#if defined(MOTION_USE_MAGN)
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

#define SENSOR_ODR_ACTIVE_HZ    100
#define SENSOR_ODR_IDLE_HZ      10
#define SAMPLE_PERIOD_MS        10
#define IDLE_POLL_PERIOD_MS     100
#define UPDATE_PERIOD_MS        50
#define UPDATE_DIVIDER          ((uint32_t)(UPDATE_PERIOD_MS / SAMPLE_PERIOD_MS))
#define MAGN_WAKEUP_DELAY_MS    20

#define FIR_NUM_TAPS            10U
#define FIR_BLOCK_SIZE          1U
#define FIR_STATE_LEN           (FIR_NUM_TAPS + FIR_BLOCK_SIZE - 1U)
#define FIR_TAP_WEIGHT          (1.0f / (float32_t)FIR_NUM_TAPS)

#define ACCEL_FULL_THROW_MG     850
#define ACCEL_DEADZONE_MG       60
#define YAW_FULL_THROW_DEG      90
#define CC_MIN_DELTA            2U
#define WAKE_MOTION_THRESH_MG   80
#define ACCEL_NUM_AXES          3U
#define IDLE_TIMEOUT_MS         ((int64_t)CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S * MSEC_PER_SEC)

#define PI_F                    3.14159265358979323846f
#define TWO_PI_F                (2.0f * PI_F)
#define RAD_TO_DEG_F            (180.0f / PI_F)

#define ADV_RESTART_DELAY       K_MSEC(100)
#define ADV_FAST_DURATION       K_SECONDS(30)

enum motion_power_state {
	STATE_DISCONNECTED = 0,
	STATE_ACTIVE,
	STATE_IDLE,
};

struct fir_channel {
	arm_fir_instance_f32 inst;
	float32_t state[FIR_STATE_LEN];
	float32_t last_out;
	bool primed;
};

struct motion_ctrl_ctx {
	/* Must be the first member so SMF_CTX() casts safely. */
	struct smf_ctx smf;
#if defined(MOTION_HAS_ACCEL_DEV)
	const struct device *accel_dev;
	int32_t idle_ref_mg[ACCEL_NUM_AXES];
	bool idle_ref_valid;
#endif
#if defined(MOTION_HAS_MAGN_DEV)
	const struct device *magn_dev;
#endif
#if defined(MOTION_USE_MAGN)
	struct gpio_dt_spec btn_a;
	bool has_btn_a;
	bool btn_a_prev;
	bool rezero_on_wake;
#endif
	struct midi_port port;
	struct k_sem wake_sem;
	struct k_work_delayable adv_work;
	struct k_work_delayable adv_slow_work;
	atomic_t connected;
	atomic_t reset_tracking;
	int64_t last_activity_ms;
	uint32_t tick_count;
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
static const struct smf_state motion_states[];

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

static const struct bt_le_adv_param ble_midi_adv_slow = BT_LE_ADV_PARAM_INIT(
	BT_LE_ADV_OPT_CONN, BT_GAP_ADV_SLOW_INT_MIN, BT_GAP_ADV_SLOW_INT_MAX, NULL);

static void sensor_pm_suspend(const struct device *dev, const char *name)
{
	int err;

	err = pm_device_action_run(dev, PM_DEVICE_ACTION_SUSPEND);
	if (err != 0 && err != -EALREADY) {
		LOG_WRN("Failed to suspend %s (%d)", name, err);
	}
}

static void sensor_pm_resume(const struct device *dev, const char *name)
{
	int err;

	err = pm_device_action_run(dev, PM_DEVICE_ACTION_RESUME);
	if (err != 0 && err != -EALREADY) {
		LOG_WRN("Failed to resume %s (%d)", name, err);
	}
}

#if defined(MOTION_HAS_ACCEL_DEV)
static void accel_set_odr(const struct device *accel_dev, int32_t odr_hz)
{
	struct sensor_value odr = {
		.val1 = odr_hz,
		.val2 = 0,
	};
	int err;

	err = sensor_attr_set(accel_dev, SENSOR_CHAN_ACCEL_XYZ,
			      SENSOR_ATTR_SAMPLING_FREQUENCY, &odr);
	if (err != 0) {
		LOG_WRN("Failed to set accel0 ODR to %" PRId32 " Hz (%d)", odr_hz, err);
	}
}

static int32_t abs_diff_i32(int32_t a, int32_t b)
{
	if (a > b) {
		return a - b;
	}

	return b - a;
}

static bool motion_accel_detected_wake(struct motion_ctrl_ctx *ctx)
{
	struct sensor_value accel[ACCEL_NUM_AXES];
	int32_t sample_mg[ACCEL_NUM_AXES];
	size_t i;
	int err;

	err = sensor_sample_fetch_chan(ctx->accel_dev, SENSOR_CHAN_ACCEL_XYZ);
	if (err == -ENODATA) {
		return false;
	}
	if (err != 0) {
		LOG_WRN("idle accel sample fetch failed (%d)", err);
		return false;
	}

	err = sensor_channel_get(ctx->accel_dev, SENSOR_CHAN_ACCEL_XYZ, accel);
	if (err != 0) {
		LOG_WRN("idle accel channel get failed (%d)", err);
		return false;
	}

	for (i = 0U; i < ACCEL_NUM_AXES; i++) {
		sample_mg[i] = sensor_ms2_to_mg(&accel[i]);
	}

	if (!ctx->idle_ref_valid) {
		for (i = 0U; i < ACCEL_NUM_AXES; i++) {
			ctx->idle_ref_mg[i] = sample_mg[i];
		}
		ctx->idle_ref_valid = true;
		return false;
	}

	for (i = 0U; i < ACCEL_NUM_AXES; i++) {
		if (abs_diff_i32(sample_mg[i], ctx->idle_ref_mg[i]) >= WAKE_MOTION_THRESH_MG) {
			return true;
		}
	}

	return false;
}
#endif /* MOTION_HAS_ACCEL_DEV */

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

	if (!ctx->yaw_ref_set || ctx->rezero_on_wake) {
		ctx->yaw_ref_rad = atan2f(ctx->my.last_out, ctx->mx.last_out);
		ctx->yaw_ref_set = true;
		if (ctx->rezero_on_wake) {
			ctx->rezero_on_wake = false;
			ctx->cutoff_valid = false;
			LOG_INF("Yaw reference re-zeroed on wake");
		}
	}
}

static bool motion_button_a_pressed(struct motion_ctrl_ctx *ctx)
{
	int val;
	bool pressed;
	bool rising;

	if (!ctx->has_btn_a) {
		return false;
	}

	val = gpio_pin_get_dt(&ctx->btn_a);
	if (val < 0) {
		return false;
	}

	pressed = (val > 0);
	rising = (pressed && !ctx->btn_a_prev);
	ctx->btn_a_prev = pressed;
	return rising;
}
#endif /* MOTION_USE_MAGN */

static bool motion_publish_midi(struct motion_ctrl_ctx *ctx)
{
	bool sent = false;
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
		return false;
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
				sent = true;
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
				sent = true;
				LOG_INF("TX CC %" PRIu8 " (Filter Cutoff): %" PRIu8
					" (yaw=%" PRId32 " deg)",
					MIDI_CC_FILTER_CUTOFF, cutoff_val, yaw_deg);
			} else if (err != -ENOTCONN) {
				LOG_WRN("Filter Cutoff send failed (%d)", err);
			}
		}
	}
#endif

	return sent;
}

static void state_disconnected_entry(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

#if defined(MOTION_HAS_ACCEL_DEV)
	sensor_pm_suspend(ctx->accel_dev, "accel0");
#endif
#if defined(MOTION_HAS_MAGN_DEV)
	sensor_pm_suspend(ctx->magn_dev, "magn0");
#endif

	LOG_INF("Power state: DISCONNECTED (sensors suspended)");

	if (atomic_get(&ctx->connected) == 0) {
		(void)k_work_reschedule(&ctx->adv_work, ADV_RESTART_DELAY);
	}
}

static enum smf_state_result state_disconnected_run(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

	if (atomic_get(&ctx->connected) != 0) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_ACTIVE]);
		return SMF_EVENT_HANDLED;
	}

	(void)k_sem_take(&ctx->wake_sem, K_FOREVER);

	if (atomic_get(&ctx->connected) != 0) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_ACTIVE]);
	}

	return SMF_EVENT_HANDLED;
}

static void state_disconnected_exit(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

	(void)k_work_cancel_delayable(&ctx->adv_work);
	(void)k_work_cancel_delayable(&ctx->adv_slow_work);
}

static void state_active_entry(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

#if defined(MOTION_USE_ACCEL)
	sensor_pm_resume(ctx->accel_dev, "accel0");
	accel_set_odr(ctx->accel_dev, SENSOR_ODR_ACTIVE_HZ);
	fir_channel_init(&ctx->ay);
#elif defined(MOTION_HAS_ACCEL_DEV)
	sensor_pm_suspend(ctx->accel_dev, "accel0");
#endif

#if defined(MOTION_USE_MAGN)
	sensor_pm_resume(ctx->magn_dev, "magn0");
	k_sleep(K_MSEC(MAGN_WAKEUP_DELAY_MS));
	fir_channel_init(&ctx->mx);
	fir_channel_init(&ctx->my);
#endif

	ctx->tick_count = 0U;
	ctx->last_activity_ms = k_uptime_get();
	LOG_INF("Power state: ACTIVE");
}

static enum smf_state_result state_active_run(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

	if (atomic_get(&ctx->connected) == 0) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_DISCONNECTED]);
		return SMF_EVENT_HANDLED;
	}

	(void)k_sem_take(&ctx->wake_sem, K_MSEC(SAMPLE_PERIOD_MS));

	if (atomic_get(&ctx->connected) == 0) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_DISCONNECTED]);
		return SMF_EVENT_HANDLED;
	}

#if defined(MOTION_USE_ACCEL)
	motion_sample_accel(ctx);
#endif
#if defined(MOTION_USE_MAGN)
	motion_sample_magn(ctx);
	if (motion_button_a_pressed(ctx)) {
		if (ctx->mx.primed && ctx->my.primed) {
			ctx->yaw_ref_rad = atan2f(ctx->my.last_out, ctx->mx.last_out);
			ctx->yaw_ref_set = true;
			ctx->cutoff_valid = false;
			LOG_INF("Yaw reference re-zeroed");
		}
		ctx->last_activity_ms = k_uptime_get();
	}
#endif

	ctx->tick_count++;
	if (ctx->tick_count >= UPDATE_DIVIDER) {
		ctx->tick_count = 0U;
		if (motion_publish_midi(ctx)) {
			ctx->last_activity_ms = k_uptime_get();
		}
	}

	if (IDLE_TIMEOUT_MS > 0 && (k_uptime_get() - ctx->last_activity_ms) >= IDLE_TIMEOUT_MS) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_IDLE]);
	}

	return SMF_EVENT_HANDLED;
}

static void state_idle_entry(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

#if defined(MOTION_HAS_MAGN_DEV)
	sensor_pm_suspend(ctx->magn_dev, "magn0");
#endif
#if defined(MOTION_HAS_ACCEL_DEV)
	sensor_pm_resume(ctx->accel_dev, "accel0");
	accel_set_odr(ctx->accel_dev, SENSOR_ODR_IDLE_HZ);
	ctx->idle_ref_valid = false;
	LOG_INF("Power state: IDLE (magnetometer suspended, accel at %d Hz)", SENSOR_ODR_IDLE_HZ);
#else
	LOG_INF("Power state: IDLE (sensors suspended)");
#endif
}

static enum smf_state_result state_idle_run(void *obj)
{
	struct motion_ctrl_ctx *ctx = (struct motion_ctrl_ctx *)obj;

	if (atomic_get(&ctx->connected) == 0) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_DISCONNECTED]);
		return SMF_EVENT_HANDLED;
	}

	(void)k_sem_take(&ctx->wake_sem, K_MSEC(IDLE_POLL_PERIOD_MS));

	if (atomic_get(&ctx->connected) == 0) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_DISCONNECTED]);
		return SMF_EVENT_HANDLED;
	}

#if defined(MOTION_USE_MAGN)
	if (motion_button_a_pressed(ctx)) {
		ctx->rezero_on_wake = true;
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_ACTIVE]);
		return SMF_EVENT_HANDLED;
	}
#endif

#if defined(MOTION_HAS_ACCEL_DEV)
	if (motion_accel_detected_wake(ctx)) {
		smf_set_state(SMF_CTX(ctx), &motion_states[STATE_ACTIVE]);
		return SMF_EVENT_HANDLED;
	}
#endif

	return SMF_EVENT_HANDLED;
}

static const struct smf_state motion_states[] = {
	[STATE_DISCONNECTED] = SMF_CREATE_STATE(state_disconnected_entry, state_disconnected_run,
						state_disconnected_exit, NULL, NULL),
	[STATE_ACTIVE] = SMF_CREATE_STATE(state_active_entry, state_active_run, NULL, NULL, NULL),
	[STATE_IDLE] = SMF_CREATE_STATE(state_idle_entry, state_idle_run, NULL, NULL, NULL),
};

static void adv_start_work_handler(struct k_work *work)
{
	int err;

	ARG_UNUSED(work);

	if (atomic_get(&ctrl_ctx.connected) != 0) {
		return;
	}

	err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ble_midi_ad, ARRAY_SIZE(ble_midi_ad),
			      ble_midi_sd, ARRAY_SIZE(ble_midi_sd));
	if (err == 0) {
		LOG_INF("Advertising as '%s' (fast interval)", CONFIG_BT_DEVICE_NAME);
		(void)k_work_reschedule(&ctrl_ctx.adv_slow_work, ADV_FAST_DURATION);
	} else if (err != -EALREADY) {
		LOG_ERR("Fast advertising start failed (%d)", err);
	}
}

static void adv_slow_work_handler(struct k_work *work)
{
	int err;

	ARG_UNUSED(work);

	if (atomic_get(&ctrl_ctx.connected) != 0) {
		return;
	}

	(void)bt_le_adv_stop();

	if (atomic_get(&ctrl_ctx.connected) != 0) {
		return;
	}

	err = bt_le_adv_start(&ble_midi_adv_slow, ble_midi_ad, ARRAY_SIZE(ble_midi_ad),
			      ble_midi_sd, ARRAY_SIZE(ble_midi_sd));
	if (err == 0) {
		LOG_INF("Advertising switched to slow interval");
	} else if (err != -EALREADY) {
		LOG_ERR("Slow advertising start failed (%d)", err);
	}
}

static void bt_connected_cb(struct bt_conn *conn, uint8_t err)
{
	ARG_UNUSED(conn);

	if (err != 0U) {
		LOG_ERR("BLE connection failed (err=0x%02x)", err);
		(void)k_work_reschedule(&ctrl_ctx.adv_work, ADV_RESTART_DELAY);
		return;
	}

	atomic_set(&ctrl_ctx.connected, 1);
	atomic_set(&ctrl_ctx.reset_tracking, 1);
	(void)k_work_cancel_delayable(&ctrl_ctx.adv_work);
	(void)k_work_cancel_delayable(&ctrl_ctx.adv_slow_work);
	k_sem_give(&ctrl_ctx.wake_sem);
	LOG_INF("BLE Central connected");
}

static void bt_disconnected_cb(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);

	LOG_INF("BLE Central disconnected (reason=0x%02x)", reason);
	atomic_set(&ctrl_ctx.connected, 0);
	atomic_set(&ctrl_ctx.reset_tracking, 1);
	k_sem_give(&ctrl_ctx.wake_sem);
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
		.val1 = SENSOR_ODR_ACTIVE_HZ,
		.val2 = 0,
	};
#endif
	int err;

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("BLE-MIDI device not ready");
		return -ENODEV;
	}

#if defined(MOTION_HAS_ACCEL_DEV)
	ctrl_ctx.accel_dev = DEVICE_DT_GET(ACCEL_NODE);
	if (!device_is_ready(ctrl_ctx.accel_dev)) {
		LOG_ERR("Accelerometer device not ready");
		return -ENODEV;
	}
#endif

#if defined(MOTION_HAS_MAGN_DEV)
	ctrl_ctx.magn_dev = DEVICE_DT_GET(MAGN_NODE);
	if (!device_is_ready(ctrl_ctx.magn_dev)) {
		LOG_ERR("Magnetometer device not ready");
		return -ENODEV;
	}
#endif

#if defined(MOTION_USE_MAGN)
	err = sensor_attr_set(ctrl_ctx.magn_dev, SENSOR_CHAN_MAGN_XYZ,
			      SENSOR_ATTR_SAMPLING_FREQUENCY, &odr);
	if (err != 0) {
		LOG_WRN("Failed to set magnetometer ODR to %d Hz (%d)", SENSOR_ODR_ACTIVE_HZ, err);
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

	k_sem_init(&ctrl_ctx.wake_sem, 0, 1);
	atomic_set(&ctrl_ctx.connected, 0);
	atomic_set(&ctrl_ctx.reset_tracking, 1);
	k_work_init_delayable(&ctrl_ctx.adv_work, adv_start_work_handler);
	k_work_init_delayable(&ctrl_ctx.adv_slow_work, adv_slow_work_handler);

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
		" (mod=%d cutoff=CC%" PRIu8 " idle=%ds)",
		midi_port_get_channel(&ctrl_ctx.port),
		IS_ENABLED(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL),
		MIDI_CC_FILTER_CUTOFF,
		CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S);
#else
	LOG_INF("BLE-MIDI motion controller ready on channel %" PRIu8
		" (mod=%d cutoff=off idle=%ds)",
		midi_port_get_channel(&ctrl_ctx.port),
		IS_ENABLED(CONFIG_MIDI_BLE_MOTION_MOD_WHEEL),
		CONFIG_MIDI_BLE_MOTION_IDLE_TIMEOUT_S);
#endif

	smf_set_initial(SMF_CTX(&ctrl_ctx), &motion_states[STATE_DISCONNECTED]);

	while (true) {
		(void)smf_run_state(SMF_CTX(&ctrl_ctx));
	}

	return 0;
}
