/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file midi_port.h
 * @brief Port-oriented MIDI transmit convenience helpers.
 *
 * Provides a lightweight handle binding a MIDI device, UMP group, and
 * 1-based MIDI channel (1 to 16) so application code can transmit Channel
 * Voice and System Real-Time messages without constructing Universal MIDI
 * Packets (UMP) manually on every call.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-12
 */

#ifndef ZEPHYR_INCLUDE_AUDIO_MIDI_PORT_H_
#define ZEPHYR_INCLUDE_AUDIO_MIDI_PORT_H_

#include <errno.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>
#include <zephyr/sys/util.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup midi_port MIDI Port Transmit Helpers
 * @ingroup midi_interface
 * @{
 */

/** @brief Minimum valid musician-facing MIDI channel number (1-based). */
#define MIDI_PORT_CHANNEL_MIN         1U
/** @brief Maximum valid musician-facing MIDI channel number (1-based). */
#define MIDI_PORT_CHANNEL_MAX         16U
/** @brief Default UMP group used when none is specified. */
#define MIDI_PORT_UMP_GROUP_DEFAULT   0U
/** @brief Maximum valid UMP group number (0 to 15). */
#define MIDI_PORT_UMP_GROUP_MAX       15U
/** @brief Bitmask for the lower 7-bit LSB of a 14-bit MIDI value. */
#define MIDI_PORT_14BIT_LSB_MASK      GENMASK(6, 0)
/** @brief Bitmask for the upper 7-bit MSB of a 14-bit MIDI value. */
#define MIDI_PORT_14BIT_MSB_MASK      GENMASK(13, 7)
/** @brief Centre value for 14-bit MIDI Pitch Bend (8192). */
#define MIDI_PORT_PITCH_BEND_CENTER   0x2000U
/** @brief Maximum value for 14-bit MIDI Pitch Bend (16383). */
#define MIDI_PORT_PITCH_BEND_MAX      0x3FFFU
/** @brief Centre value for 14-bit MIDI values (8192). */
#define MIDI_PORT_14BIT_CENTER        0x2000U
/** @brief Maximum value for 14-bit MIDI values (16383). */
#define MIDI_PORT_14BIT_MAX           0x3FFFU
/** @brief Maximum MSB controller number supporting 14-bit CC pairs (0 to 31). */
#define MIDI_PORT_CC_14BIT_MSB_MAX    31U
/** @brief Controller offset from 14-bit CC MSB (0 to 31) to its LSB pair (32 to 63). */
#define MIDI_PORT_CC_14BIT_LSB_OFFSET 32U
/** @brief Unused parameter placeholder for single- or zero-parameter UMPs. */
#define MIDI_PORT_UNUSED_PARAM        0U
/** @brief MIDI Channel Mode controller number for All Sound Off. */
#define MIDI_PORT_CC_ALL_SOUND_OFF    120U
/** @brief MIDI Channel Mode controller number for All Notes Off. */
#define MIDI_PORT_CC_ALL_NOTES_OFF    123U
/** @brief Parameter value required by Channel Mode All Sound/Notes Off. */
#define MIDI_PORT_CC_MODE_VALUE_ZERO  0U

/**
 * @brief Handle binding a MIDI device, UMP group, and active MIDI channel.
 *
 * The ``channel`` field is stored internally as the 0-based wire nibble
 * (0 to 15) while all public API functions accept and return the standard
 * 1-based MIDI channel number (1 to 16).
 */
struct midi_port {
	/** @brief Target MIDI device instance (must support midi_send()). */
	const struct device *dev;
	/** @brief UMP group number (0 to 15). */
	uint8_t group;
	/** @brief Internal 0-based MIDI wire channel (0 to 15). */
	uint8_t channel;
};

/**
 * @brief Initialise a MIDI port handle with an explicit UMP group.
 *
 * @param port    Pointer to port handle to initialise.
 * @param dev     Target MIDI device instance.
 * @param group   UMP group number (0 to 15).
 * @param channel 1-based MIDI channel number (1 to 16).
 * @return 0 on success, or ``-EINVAL`` if any argument is out of range.
 */
static inline int midi_port_init_group(struct midi_port *port,
				       const struct device *dev,
				       uint8_t group, uint8_t channel)
{
	if (port == NULL || dev == NULL) {
		return -EINVAL;
	}

	if (group > MIDI_PORT_UMP_GROUP_MAX) {
		return -EINVAL;
	}

	if (channel < MIDI_PORT_CHANNEL_MIN || channel > MIDI_PORT_CHANNEL_MAX) {
		return -EINVAL;
	}

	port->dev = dev;
	port->group = group;
	port->channel = (uint8_t)(channel - MIDI_PORT_CHANNEL_MIN);

	return 0;
}

/**
 * @brief Initialise a MIDI port handle on default UMP group 0.
 *
 * @param port    Pointer to port handle to initialise.
 * @param dev     Target MIDI device instance.
 * @param channel 1-based MIDI channel number (1 to 16).
 * @return 0 on success, or ``-EINVAL`` if any argument is out of range.
 */
static inline int midi_port_init(struct midi_port *port,
				 const struct device *dev, uint8_t channel)
{
	return midi_port_init_group(port, dev, MIDI_PORT_UMP_GROUP_DEFAULT,
				    channel);
}

/**
 * @brief Change the active MIDI channel of an initialised port handle.
 *
 * @param port    Pointer to port handle.
 * @param channel New 1-based MIDI channel number (1 to 16).
 * @return 0 on success, or ``-EINVAL`` if ``port`` is NULL or ``channel`` is
 *         outside 1 to 16.
 */
static inline int midi_port_set_channel(struct midi_port *port, uint8_t channel)
{
	if (port == NULL) {
		return -EINVAL;
	}

	if (channel < MIDI_PORT_CHANNEL_MIN || channel > MIDI_PORT_CHANNEL_MAX) {
		return -EINVAL;
	}

	port->channel = (uint8_t)(channel - MIDI_PORT_CHANNEL_MIN);

	return 0;
}

/**
 * @brief Read the current 1-based MIDI channel number from a port handle.
 *
 * @param port Pointer to port handle.
 * @return Current MIDI channel (1 to 16), or 0 if ``port`` is NULL.
 */
static inline uint8_t midi_port_get_channel(const struct midi_port *port)
{
	if (port == NULL) {
		return 0U;
	}

	return (uint8_t)(port->channel + MIDI_PORT_CHANNEL_MIN);
}

/**
 * @brief Transmit a MIDI Note On message.
 *
 * @param port     Initialised port handle.
 * @param note     MIDI note number (0 to 127).
 * @param velocity Attack velocity (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_note_on(const struct midi_port *port, uint8_t note,
				    uint8_t velocity)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_NOTE_ON,
				      port->channel, note, velocity);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Note Off message.
 *
 * @param port     Initialised port handle.
 * @param note     MIDI note number (0 to 127).
 * @param velocity Release velocity (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_note_off(const struct midi_port *port, uint8_t note,
				     uint8_t velocity)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_NOTE_OFF,
				      port->channel, note, velocity);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Polyphonic Key Pressure (Aftertouch) message.
 *
 * @param port     Initialised port handle.
 * @param note     MIDI note number (0 to 127).
 * @param pressure Key pressure value (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_poly_aftertouch(const struct midi_port *port,
					    uint8_t note, uint8_t pressure)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_AFTERTOUCH,
				      port->channel, note, pressure);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Control Change message.
 *
 * @param port       Initialised port handle.
 * @param controller Controller number (0 to 127).
 * @param value      Controller value (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_control_change(const struct midi_port *port,
					   uint8_t controller, uint8_t value)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_CONTROL_CHANGE,
				      port->channel, controller, value);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a 14-bit MIDI 1.0 Control Change pair (MSB then LSB).
 *
 * Sends the upper 7 bits on @p controller (0 to 31) followed by the lower
 * 7 bits on ``controller + 32`` (32 to 63).
 *
 * @param port       Initialised port handle.
 * @param controller MSB controller number (0 to 31).
 * @param value      14-bit controller value (0 to 16383).
 * @return 0 on success, ``-EINVAL`` if @p port is invalid or @p controller
 *         exceeds 31, or negative errno from midi_send().
 */
static inline int midi_port_control_change_14bit(const struct midi_port *port,
						 uint8_t controller,
						 uint16_t value)
{
	uint8_t msb;
	uint8_t lsb;
	int err;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	if (controller > MIDI_PORT_CC_14BIT_MSB_MAX) {
		return -EINVAL;
	}

	msb = (uint8_t)FIELD_GET(MIDI_PORT_14BIT_MSB_MASK, value);
	lsb = (uint8_t)FIELD_GET(MIDI_PORT_14BIT_LSB_MASK, value);

	err = midi_port_control_change(port, controller, msb);
	if (err != 0) {
		return err;
	}

	return midi_port_control_change(port,
					(uint8_t)(controller + MIDI_PORT_CC_14BIT_LSB_OFFSET),
					lsb);
}

/**
 * @brief Transmit a MIDI Program Change message.
 *
 * @param port    Initialised port handle.
 * @param program Program number (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_program_change(const struct midi_port *port,
					   uint8_t program)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_PROGRAM_CHANGE,
				      port->channel, program,
				      MIDI_PORT_UNUSED_PARAM);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Channel Pressure (Aftertouch) message.
 *
 * @param port     Initialised port handle.
 * @param pressure Channel pressure value (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_channel_aftertouch(const struct midi_port *port,
					       uint8_t pressure)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_CHAN_AFTERTOUCH,
				      port->channel, pressure,
				      MIDI_PORT_UNUSED_PARAM);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Pitch Bend message.
 *
 * Splits the 14-bit pitch bend value into 7-bit LSB and MSB wire bytes.
 *
 * @param port  Initialised port handle.
 * @param value 14-bit pitch bend value (0 to 16383, centre 8192).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_pitch_bend(const struct midi_port *port,
				       uint16_t value)
{
	uint8_t lsb;
	uint8_t msb;
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	lsb = (uint8_t)FIELD_GET(MIDI_PORT_14BIT_LSB_MASK, value);
	msb = (uint8_t)FIELD_GET(MIDI_PORT_14BIT_MSB_MASK, value);
	ump = UMP_MIDI1_CHANNEL_VOICE(port->group, UMP_MIDI_PITCH_BEND,
				      port->channel, lsb, msb);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI All Notes Off Channel Mode message (CC 123).
 *
 * @param port Initialised port handle.
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_all_notes_off(const struct midi_port *port)
{
	return midi_port_control_change(port, MIDI_PORT_CC_ALL_NOTES_OFF,
					MIDI_PORT_CC_MODE_VALUE_ZERO);
}

/**
 * @brief Transmit a MIDI All Sound Off Channel Mode message (CC 120).
 *
 * @param port Initialised port handle.
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_all_sound_off(const struct midi_port *port)
{
	return midi_port_control_change(port, MIDI_PORT_CC_ALL_SOUND_OFF,
					MIDI_PORT_CC_MODE_VALUE_ZERO);
}

/**
 * @brief Transmit a MIDI Timing Clock System Real-Time message (0xF8).
 *
 * @param port Initialised port handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_clock(const struct midi_port *port)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(port->group, UMP_SYS_TIMING_CLOCK,
				MIDI_PORT_UNUSED_PARAM, MIDI_PORT_UNUSED_PARAM);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Start System Real-Time message (0xFA).
 *
 * @param port Initialised port handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_start(const struct midi_port *port)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(port->group, UMP_SYS_START,
				MIDI_PORT_UNUSED_PARAM, MIDI_PORT_UNUSED_PARAM);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Continue System Real-Time message (0xFB).
 *
 * @param port Initialised port handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_continue(const struct midi_port *port)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(port->group, UMP_SYS_CONTINUE,
				MIDI_PORT_UNUSED_PARAM, MIDI_PORT_UNUSED_PARAM);

	return midi_send(port->dev, ump);
}

/**
 * @brief Transmit a MIDI Stop System Real-Time message (0xFC).
 *
 * @param port Initialised port handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi_port_stop(const struct midi_port *port)
{
	struct midi_ump ump;

	if (port == NULL || port->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(port->group, UMP_SYS_STOP,
				MIDI_PORT_UNUSED_PARAM, MIDI_PORT_UNUSED_PARAM);

	return midi_send(port->dev, ump);
}

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_AUDIO_MIDI_PORT_H_ */
