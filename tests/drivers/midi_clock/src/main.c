/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief Ztest suite for the decoupled MIDI clock generator, measurement,
 *        and math helpers running on QEMU.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/midi_clock/midi_clock_gen.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/drivers/midi_clock/midi_clock_meas.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

/** @brief Test tempo: 60.00 BPM in scaled units. */
#define TEST_SBPM_60		6000U

/** @brief Test tempo: 120.00 BPM in scaled units. */
#define TEST_SBPM_120		12000U

/** @brief Test fractional tempo: 123.45 BPM in scaled units. */
#define TEST_SBPM_FRAC		12345U

/** @brief Expected quarter-note period at 120.00 BPM in microseconds. */
#define TEST_QN_US_120		500000U

/** @brief Expected 24 PPQN pulse period at 120.00 BPM in microseconds. */
#define TEST_PULSE_US_120_24	20833U

/** @brief Expected 48 PPQN pulse period at 120.00 BPM in microseconds. */
#define TEST_PULSE_US_120_48	10417U

/** @brief Reference 1 MHz counter frequency for math tests. */
#define TEST_CLOCK_1MHZ		1000000U

/** @brief Alternative 48 PPQN resolution for math tests. */
#define TEST_PPQN_48		48U

/** @brief Buffer length for BPM string formatting tests. */
#define TEST_BPM_STR_LEN	16U

/** @brief Duration to let generator run during pulse count test (ms). */
#define TEST_RUN_WINDOW_MS	200U

/** @brief Duration to verify stopped generator emits no pulses (ms). */
#define TEST_STOP_WINDOW_MS	100U

/** @brief Duration to fill block-average window at 60 BPM in loopback (ms). */
#define TEST_LOOPBACK_60_MS	500U

/** @brief Duration to fill block-average window at 120 BPM in loopback (ms). */
#define TEST_LOOPBACK_120_MS	300U

/** @brief Minimum expected pulses during 200 ms at 120 BPM (48 Hz). */
#define TEST_MIN_PULSES_200MS	5

/** @brief Acceptable measurement tolerance in QEMU (25% for host timer slack). */
#define TEST_QEMU_SBPM_TOL_60	1500U
#define TEST_QEMU_SBPM_TOL_120	3000U

struct loopback_ctx {
	const struct device *meas_dev;
	atomic_t pulse_count;
};

static void test_pulse_counter_cb(const struct device *dev, void *user_data)
{
	atomic_t *count = (atomic_t *)user_data;

	ARG_UNUSED(dev);

	atomic_inc(count);
}

static void test_loopback_cb(const struct device *dev, void *user_data)
{
	struct loopback_ctx *ctx = (struct loopback_ctx *)user_data;

	ARG_UNUSED(dev);

	atomic_inc(&ctx->pulse_count);
	midi_clock_meas_pulse(ctx->meas_dev);
}

ZTEST(midi_clock_math, test_sbpm_conversions)
{
	uint32_t qn_us;
	uint32_t pulse_us_24;
	uint32_t pulse_us_48;
	uint32_t ticks_24;
	uint16_t sbpm_roundtrip;

	qn_us = midi_clock_sbpm_to_qn_us(TEST_SBPM_120);
	zassert_equal(qn_us, TEST_QN_US_120,
		      "Expected 500000 us for 120.00 BPM quarter note");

	pulse_us_24 = midi_clock_sbpm_to_pulse_us(TEST_SBPM_120,
						  MIDI_CLOCK_PPQN_DEFAULT);
	zassert_equal(pulse_us_24, TEST_PULSE_US_120_24,
		      "Expected 20833 us for 120.00 BPM at 24 PPQN");

	pulse_us_48 = midi_clock_sbpm_to_pulse_us(TEST_SBPM_120, TEST_PPQN_48);
	zassert_equal(pulse_us_48, TEST_PULSE_US_120_48,
		      "Expected 10417 us for 120.00 BPM at 48 PPQN");

	ticks_24 = midi_clock_sbpm_to_ticks(TEST_SBPM_120,
					    MIDI_CLOCK_PPQN_DEFAULT,
					    TEST_CLOCK_1MHZ);
	zassert_equal(ticks_24, TEST_PULSE_US_120_24,
		      "At 1 MHz, ticks must match microseconds");

	sbpm_roundtrip = midi_clock_qn_us_to_sbpm(qn_us);
	zassert_equal(sbpm_roundtrip, TEST_SBPM_120,
		      "Quarter-note round-trip must return 12000");

	sbpm_roundtrip = midi_clock_pulse_us_to_sbpm(pulse_us_24,
						     MIDI_CLOCK_PPQN_DEFAULT);
	zassert_within(sbpm_roundtrip, TEST_SBPM_120, 1U,
		       "Pulse round-trip must be within 0.01 BPM");
}

ZTEST(midi_clock_math, test_zero_guards_and_formatting)
{
	char buf[TEST_BPM_STR_LEN];
	int ret;

	zassert_equal(midi_clock_sbpm_to_qn_us(0U), 0U);
	zassert_equal(midi_clock_sbpm_to_pulse_us(0U, MIDI_CLOCK_PPQN_DEFAULT),
		      0U);
	zassert_equal(midi_clock_sbpm_to_pulse_us(TEST_SBPM_120, 0U), 0U);
	zassert_equal(midi_clock_sbpm_to_ticks(0U, MIDI_CLOCK_PPQN_DEFAULT,
					       TEST_CLOCK_1MHZ), 0U);
	zassert_equal(midi_clock_sbpm_to_ticks(TEST_SBPM_120, 0U,
					       TEST_CLOCK_1MHZ), 0U);
	zassert_equal(midi_clock_sbpm_to_ticks(TEST_SBPM_120,
					       MIDI_CLOCK_PPQN_DEFAULT, 0U),
		      0U);
	zassert_equal(midi_clock_qn_us_to_sbpm(0U), 0U);
	zassert_equal(midi_clock_pulse_us_to_sbpm(0U, MIDI_CLOCK_PPQN_DEFAULT),
		      0U);
	zassert_equal(midi_clock_pulse_us_to_sbpm(TEST_PULSE_US_120_24, 0U),
		      0U);

	ret = midi_clock_sbpm_to_str(TEST_SBPM_FRAC, buf, sizeof(buf));
	zassert_true(ret > 0, "Expected positive character count");
	zassert_str_equal(buf, "123.45", "Expected formatted string 123.45");

	zassert_equal(midi_clock_sbpm_to_str(TEST_SBPM_120, NULL, sizeof(buf)),
		      -EINVAL);
	zassert_equal(midi_clock_sbpm_to_str(TEST_SBPM_120, buf, 0U), -EINVAL);
}

ZTEST(midi_clock_drivers, test_gen_lifecycle_and_errors)
{
	const struct device *gen_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_gen);
	atomic_t pulse_count = ATOMIC_INIT(0);
	atomic_val_t count_after_stop;
	int err;

	zassert_not_null(gen_dev, "Generator device not found in devicetree");
	zassert_true(device_is_ready(gen_dev), "Generator device not ready");
	zassert_equal(midi_clock_gen_get_ppqn(gen_dev),
		      MIDI_CLOCK_PPQN_DEFAULT);
	zassert_true(midi_clock_gen_get_frequency(gen_dev) > 0U,
		     "Expected non-zero counter frequency");

	zassert_equal(midi_clock_gen_start_sbpm(gen_dev, 0U), -EINVAL);
	zassert_equal(midi_clock_gen_start_ticks(gen_dev, 0U), -EINVAL);
	zassert_equal(midi_clock_gen_start_us(gen_dev, 0U), -EINVAL);
	zassert_equal(midi_clock_gen_update_ticks(gen_dev, 0U), -EINVAL);

	err = midi_clock_gen_register_callback(gen_dev, test_pulse_counter_cb,
					       &pulse_count);
	zassert_equal(err, 0, "Callback registration failed: %d", err);

	err = midi_clock_gen_start_sbpm(gen_dev, TEST_SBPM_120);
	zassert_equal(err, 0, "Failed to start generator: %d", err);
	zassert_true(midi_clock_gen_is_running(gen_dev));
	zassert_equal(midi_clock_gen_get_sbpm(gen_dev), TEST_SBPM_120);

	k_msleep(TEST_RUN_WINDOW_MS);

	err = midi_clock_gen_stop(gen_dev);
	zassert_equal(err, 0, "Failed to stop generator: %d", err);
	zassert_false(midi_clock_gen_is_running(gen_dev));

	count_after_stop = atomic_get(&pulse_count);
	zassert_true(count_after_stop >= TEST_MIN_PULSES_200MS,
		     "Expected at least %d pulses, got %ld",
		     TEST_MIN_PULSES_200MS, (long)count_after_stop);

	k_msleep(TEST_STOP_WINDOW_MS);
	zassert_equal(atomic_get(&pulse_count), count_after_stop,
		      "Generator emitted pulses after stop()");

	(void)midi_clock_gen_register_callback(gen_dev, NULL, NULL);
}

static void midi_clock_drivers_after(void *fixture)
{
	const struct device *gen_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_gen);

	ARG_UNUSED(fixture);

	if ((gen_dev != NULL) && device_is_ready(gen_dev)) {
		(void)midi_clock_gen_stop(gen_dev);
		(void)midi_clock_gen_register_callback(gen_dev, NULL, NULL);
	}
}

ZTEST(midi_clock_drivers, test_gen_to_meas_loopback)
{
	const struct device *gen_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_gen);
	const struct device *meas_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_meas);
	struct loopback_ctx ctx = {
		.meas_dev = meas_dev,
		.pulse_count = ATOMIC_INIT(0),
	};
	uint16_t measured_60;
	uint16_t measured_120;
	int err;

	zassert_not_null(gen_dev, "Generator device not found");
	zassert_not_null(meas_dev, "Measurement device not found");
	zassert_true(device_is_ready(gen_dev), "Generator device not ready");
	zassert_true(device_is_ready(meas_dev), "Measurement device not ready");
	zassert_equal(midi_clock_meas_get_ppqn(meas_dev),
		      MIDI_CLOCK_PPQN_DEFAULT);

	err = midi_clock_gen_register_callback(gen_dev, test_loopback_cb, &ctx);
	zassert_equal(err, 0);

	err = midi_clock_gen_start_sbpm(gen_dev, TEST_SBPM_60);
	zassert_equal(err, 0);

	k_msleep(TEST_LOOPBACK_60_MS);

	zassert_true(midi_clock_meas_is_valid(meas_dev),
		     "Measurement driver did not report valid BPM");
	zassert_true(midi_clock_meas_get_interval_ticks(meas_dev) > 0U,
		     "Expected non-zero measured interval ticks");
	zassert_true(midi_clock_meas_get_interval_us(meas_dev) > 0U,
		     "Expected non-zero measured interval microseconds");
	measured_60 = midi_clock_meas_get_sbpm(meas_dev);
	zassert_within(measured_60, TEST_SBPM_60, TEST_QEMU_SBPM_TOL_60,
		       "Measured %u sbpm, expected ~%u sbpm",
		       measured_60, TEST_SBPM_60);

	/* Switch tempo to 120.00 BPM and verify measurement tracks it. */
	err = midi_clock_gen_start_sbpm(gen_dev, TEST_SBPM_120);
	zassert_equal(err, 0);

	k_msleep(TEST_LOOPBACK_120_MS);

	measured_120 = midi_clock_meas_get_sbpm(meas_dev);
	zassert_within(measured_120, TEST_SBPM_120, TEST_QEMU_SBPM_TOL_120,
		       "Measured %u sbpm, expected ~%u sbpm",
		       measured_120, TEST_SBPM_120);
	zassert_true(measured_120 > measured_60,
		     "Expected 120 BPM (%u) to measure faster than 60 BPM (%u)",
		     measured_120, measured_60);
}

ZTEST(midi_clock_drivers, test_meas_jitter_stats_and_reset)
{
	const struct device *gen_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_gen);
	const struct device *meas_dev =
		DEVICE_DT_GET_ANY(zephyr_midi_clock_meas);
	struct loopback_ctx ctx = {
		.meas_dev = meas_dev,
		.pulse_count = ATOMIC_INIT(0),
	};
	struct midi_clock_meas_stats stats;
	int err;

	zassert_not_null(gen_dev, "Generator device not found");
	zassert_not_null(meas_dev, "Measurement device not found");
	zassert_equal(midi_clock_meas_get_stats(meas_dev, NULL), -EINVAL);

	midi_clock_meas_reset(meas_dev);
	zassert_false(midi_clock_meas_is_valid(meas_dev),
		      "Expected invalid state after full reset");

	err = midi_clock_meas_get_stats(meas_dev, &stats);
	zassert_equal(err, 0);
	zassert_equal(stats.sample_count, 0U);

	err = midi_clock_gen_register_callback(gen_dev, test_loopback_cb, &ctx);
	zassert_equal(err, 0);

	err = midi_clock_gen_start_sbpm(gen_dev, TEST_SBPM_120);
	zassert_equal(err, 0);

	k_msleep(TEST_LOOPBACK_120_MS);

	err = midi_clock_gen_stop(gen_dev);
	zassert_equal(err, 0);

	err = midi_clock_meas_get_stats(meas_dev, &stats);
	zassert_equal(err, 0);
	zassert_true(stats.sample_count > 1U,
		     "Expected multiple interval samples, got %u",
		     stats.sample_count);
	zassert_true(stats.min_interval_us > 0U,
		     "Expected non-zero min interval");
	zassert_true(stats.min_interval_us <= stats.mean_interval_us,
		     "min (%u) must be <= mean (%u)",
		     stats.min_interval_us, stats.mean_interval_us);
	zassert_true(stats.mean_interval_us <= stats.max_interval_us,
		     "mean (%u) must be <= max (%u)",
		     stats.mean_interval_us, stats.max_interval_us);
	zassert_equal(stats.peak_to_peak_us,
		      stats.max_interval_us - stats.min_interval_us,
		      "peak_to_peak_us must equal max - min");
	zassert_true(stats.rms_jitter_us <= stats.peak_to_peak_us,
		     "rms (%u) must be <= peak-to-peak (%u)",
		     stats.rms_jitter_us, stats.peak_to_peak_us);
	zassert_true(stats.max_adj_diff_us <= stats.peak_to_peak_us,
		     "adj_max (%u) must be <= peak-to-peak (%u)",
		     stats.max_adj_diff_us, stats.peak_to_peak_us);

	/*
	 * reset_stats() clears jitter counters while keeping BPM sync valid.
	 */
	midi_clock_meas_reset_stats(meas_dev);
	zassert_true(midi_clock_meas_is_valid(meas_dev),
		     "reset_stats() must not invalidate BPM sync");
	err = midi_clock_meas_get_stats(meas_dev, &stats);
	zassert_equal(err, 0);
	zassert_equal(stats.sample_count, 0U);

	/*
	 * Full reset() clears both BPM validity and jitter statistics.
	 */
	midi_clock_meas_reset(meas_dev);
	zassert_false(midi_clock_meas_is_valid(meas_dev),
		      "reset() must invalidate BPM sync");
}

ZTEST_SUITE(midi_clock_math, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(midi_clock_drivers, NULL, NULL, NULL, midi_clock_drivers_after,
	    NULL);
