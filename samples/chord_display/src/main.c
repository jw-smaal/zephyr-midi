/*
 * SPDX-License-Identifier: Apache-2.0
 */

 /*  
  * This program analyses incoming MIDI notes 
  * and displays the chord on a display. 
  * 
  * @author Jan-Willem Smaal <usenet@gispen.org>
  * @file main.c
  * @date 20260504
  */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/audio/midi_msg.h>
#include <zephyr/drivers/midi.h>
#include "chord_detector.h"
#include "display.h"

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

static void chord_rx_packet_cb(const struct device *dev, const struct midi_ump ump,
			       void *user_data)
{
	ARG_UNUSED(dev);

	(void)midi_msg_dispatch(chord_detector_get_callbacks(), ump, user_data);
}

static const struct midi_ops chord_midi_ops = {
	.rx_packet_cb = chord_rx_packet_cb,
};

int main(void)
{
	LOG_INF("Harmonic Chord Detection Sample Started");
	const struct device *midi_dev = DEVICE_DT_GET(DT_NODELABEL(midi));
	if (!device_is_ready(midi_dev)) {
		LOG_ERR("MIDI device not ready");
		return -ENODEV;
	}

	chord_detector_init(midi_dev);

	/* Register callbacks from the detector module */
	(void)midi_set_ops(midi_dev, &chord_midi_ops, NULL);

	while (1) {
		(void)midi_process(midi_dev, K_FOREVER);
		k_yield();
	}

	return 0;
}
