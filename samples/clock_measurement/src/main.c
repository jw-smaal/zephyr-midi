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

LOG_MODULE_REGISTER(midi_clock_meas_sample, LOG_LEVEL_INF);

/** @brief Buffer length for formatted BPM text. */
#define BPM_STR_BUF_LEN		16U

/** @brief Polling interval for tempo logging in milliseconds. */
#define TEMPO_POLL_INTERVAL_MS	250U

static void clock_rx_packet_cb(const struct device *midi_dev, const struct midi_ump ump,
			       void *user_data)
{
	const struct device *meas_dev = (const struct device *)user_data;

	ARG_UNUSED(midi_dev);

	if (UMP_MT(ump) == UMP_MT_SYS_RT_COMMON &&
	    UMP_MIDI_STATUS(ump) == UMP_SYS_TIMING_CLOCK) {
		midi_clock_meas_pulse(meas_dev);
	}
}

static const struct midi_ops clock_midi_ops = {
	.rx_packet_cb = clock_rx_packet_cb,
};

int main(void)
{
	const struct device *meas_dev = DEVICE_DT_GET_ANY(zephyr_midi_clock_meas);
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi0));
	char bpm_str[BPM_STR_BUF_LEN];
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

	err = midi_set_ops(midi_dev, &clock_midi_ops, (void *)meas_dev);
	if (err != 0) {
		LOG_ERR("Failed to register MIDI callbacks: %d", err);
		return err;
	}

	LOG_INF("Listening for incoming MIDI clock pulses (%u PPQN)",
		midi_clock_meas_get_ppqn(meas_dev));

	while (true) {
		if (midi_clock_meas_is_valid(meas_dev)) {
			uint16_t current_sbpm = midi_clock_meas_get_sbpm(meas_dev);

			if (current_sbpm != last_sbpm) {
				(void)midi_clock_sbpm_to_str(current_sbpm, bpm_str,
							     sizeof(bpm_str));
				LOG_INF("Measured incoming clock: %s BPM", bpm_str);
				last_sbpm = current_sbpm;
			}
		}

		k_msleep(TEMPO_POLL_INTERVAL_MS);
	}

	return 0;
}
