/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file main.c
 * @brief MIDI clock measurement sample using the MIDI UART driver.
 *
 * Receives incoming MIDI timing clock packets on MIDI IN through the
 * ``zephyr,midi-uart`` driver and logs the measured tempo whenever it changes.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-06
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/drivers/midi_clock/midi_clock_math.h>
#include <zephyr/drivers/midi_clock/midi_clock_meas.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>

LOG_MODULE_REGISTER(midi_clock_meas_sample, LOG_LEVEL_INF);

/** @brief Buffer length for formatted BPM text. */
#define BPM_STR_BUF_LEN		16U

/** @brief Polling interval for tempo change logging in milliseconds. */
#define TEMPO_POLL_INTERVAL_MS	250U

/** @brief Minimum tempo delta in scaled BPM (0.50 BPM) to log a change. */
#define BPM_LOG_HYSTERESIS_SBPM	50U

/** @brief Exact number of pulse intervals per jitter report (8 bars at 24 PPQN). */
#define JITTER_REPORT_SAMPLES	768U

struct clock_meas_ctx {
	const struct device *meas_dev;
	struct k_sem report_sem;
	struct k_spinlock stats_lock;
	struct midi_clock_meas_stats pending_stats;
	bool has_pending_report;
};

static void clock_rx_packet_cb(const struct device *midi_dev, const struct midi_ump ump,
			       void *user_data)
{
	struct clock_meas_ctx *ctx = (struct clock_meas_ctx *)user_data;
	struct midi_clock_meas_stats stats;
	k_spinlock_key_t key;
	uint8_t status;
	int err;

	ARG_UNUSED(midi_dev);

	if (UMP_MT(ump) != UMP_MT_SYS_RT_COMMON) {
		return;
	}

	status = UMP_MIDI_STATUS(ump);
	if (status == UMP_SYS_TIMING_CLOCK) {
		midi_clock_meas_pulse(ctx->meas_dev);
		err = midi_clock_meas_get_stats(ctx->meas_dev, &stats);
		if ((err == 0) && (stats.sample_count >= JITTER_REPORT_SAMPLES)) {
			midi_clock_meas_reset_stats(ctx->meas_dev);

			key = k_spin_lock(&ctx->stats_lock);
			ctx->pending_stats = stats;
			ctx->has_pending_report = true;
			k_spin_unlock(&ctx->stats_lock, key);

			k_sem_give(&ctx->report_sem);
		}
	} else if ((status == UMP_SYS_START) ||
		   (status == UMP_SYS_CONTINUE) ||
		   (status == UMP_SYS_STOP)) {
		midi_clock_meas_reset(ctx->meas_dev);
	}
}

static const struct midi_ops clock_midi_ops = {
	.rx_packet_cb = clock_rx_packet_cb,
};

int main(void)
{
	const struct device *meas_dev = DEVICE_DT_GET_ANY(zephyr_midi_clock_meas);
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
	struct clock_meas_ctx ctx = {
		.meas_dev = meas_dev,
		.has_pending_report = false,
	};
	char bpm_str[BPM_STR_BUF_LEN];
	uint16_t ppqn;
	uint16_t last_sbpm = 0U;
	int err;

	if (meas_dev == NULL) {
		LOG_ERR("No zephyr,midi-clock-meas device found in devicetree");
		return -ENODEV;
	}

	if (!device_is_ready(meas_dev)) {
		LOG_ERR("MIDI clock measurement device %s is not ready", meas_dev->name);
		return -ENODEV;
	}

	if (!device_is_ready(midi_dev)) {
		LOG_ERR("MIDI UART device %s is not ready", midi_dev->name);
		return -ENODEV;
	}

	k_sem_init(&ctx.report_sem, 0, 1);

	err = midi_set_ops(midi_dev, &clock_midi_ops, &ctx);
	if (err != 0) {
		LOG_ERR("Failed to register MIDI callbacks: %d", err);
		return err;
	}

	ppqn = midi_clock_meas_get_ppqn(meas_dev);
	LOG_INF("Listening for incoming MIDI clock pulses (%u PPQN)", ppqn);

	while (true) {
		struct midi_clock_meas_stats stats;
		bool report_ready = false;
		k_spinlock_key_t key;

		(void)k_sem_take(&ctx.report_sem, K_MSEC(TEMPO_POLL_INTERVAL_MS));

		if (midi_clock_meas_is_valid(meas_dev)) {
			uint16_t current_sbpm = midi_clock_meas_get_sbpm(meas_dev);
			uint16_t sbpm_diff;

			if (current_sbpm >= last_sbpm) {
				sbpm_diff = current_sbpm - last_sbpm;
			} else {
				sbpm_diff = last_sbpm - current_sbpm;
			}

			if ((last_sbpm == 0U) ||
			    (sbpm_diff >= BPM_LOG_HYSTERESIS_SBPM)) {
				(void)midi_clock_sbpm_to_str(current_sbpm, bpm_str,
							     sizeof(bpm_str));
				LOG_INF("Measured incoming clock: %s BPM", bpm_str);
				last_sbpm = current_sbpm;
			}
		}

		key = k_spin_lock(&ctx.stats_lock);
		if (ctx.has_pending_report) {
			stats = ctx.pending_stats;
			ctx.has_pending_report = false;
			report_ready = true;
		}
		k_spin_unlock(&ctx.stats_lock, key);

		if (report_ready) {
			uint16_t mean_sbpm = midi_clock_pulse_us_to_sbpm(
				stats.mean_interval_us, ppqn);

			(void)midi_clock_sbpm_to_str(mean_sbpm,
						     bpm_str, sizeof(bpm_str));
			LOG_INF("Clock stats (%s BPM, n=%u): "
				"mean=%uus min=%uus max=%uus p2p=%uus rms=%uus adj_max=%uus",
				bpm_str, stats.sample_count,
				stats.mean_interval_us, stats.min_interval_us,
				stats.max_interval_us, stats.peak_to_peak_us,
				stats.rms_jitter_us, stats.max_adj_diff_us);
		}
	}

	return 0;
}
