/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file channel.h
 * @brief MIDI 1.0 channel-oriented transmit convenience helpers.
 *
 * Provides a lightweight handle binding a MIDI device, UMP group, and
 * 1-based MIDI channel (1 to 16) so application code can transmit standard
 * MIDI 1.0 Channel Voice and System Real-Time messages without constructing
 * Universal MIDI Packets (UMP) manually on every call.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-12
 */

#ifndef ZEPHYR_INCLUDE_MIDI1_CHANNEL_H_
#define ZEPHYR_INCLUDE_MIDI1_CHANNEL_H_

#include <errno.h>
#include <stdint.h>

#include <zephyr/audio/midi.h>
#include <zephyr/device.h>
#include <zephyr/drivers/midi.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup midi1_channel MIDI 1.0 Channel Transmit Helpers
 * @ingroup midi_interface
 * @{
 */

/** @brief Minimum valid musician-facing MIDI channel number (1-based). */
#define MIDI1_CHANNEL_MIN         1U
/** @brief Maximum valid musician-facing MIDI channel number (1-based). */
#define MIDI1_CHANNEL_MAX         16U
/** @brief Default UMP group used when none is specified. */
#define MIDI1_UMP_GROUP_DEFAULT   0U
/** @brief Maximum valid UMP group number (0 to 15). */
#define MIDI1_UMP_GROUP_MAX       15U
/** @brief 7-bit mask for MIDI 1.0 data bytes. */
#define MIDI1_DATA_MASK           0x7FU
/** @brief Bit shift separating 7-bit LSB and MSB in 14-bit Pitch Bend values. */
#define MIDI1_PITCH_BEND_SHIFT    7U
/** @brief Centre value for 14-bit MIDI Pitch Bend (8192). */
#define MIDI1_PITCH_BEND_CENTER   0x2000U
/** @brief Maximum value for 14-bit MIDI Pitch Bend (16383). */
#define MIDI1_PITCH_BEND_MAX      0x3FFFU
/** @brief Unused parameter placeholder for single- or zero-parameter UMPs. */
#define MIDI1_UNUSED_PARAM        0U
/** @brief MIDI Channel Mode controller number for All Sound Off. */
#define MIDI1_CC_ALL_SOUND_OFF    120U
/** @brief MIDI Channel Mode controller number for All Notes Off. */
#define MIDI1_CC_ALL_NOTES_OFF    123U
/** @brief Parameter value required by Channel Mode All Sound/Notes Off. */
#define MIDI1_CC_MODE_VALUE_ZERO  0U

/**
 * @brief Handle binding a MIDI device, UMP group, and MIDI channel.
 *
 * The ``channel`` field is stored internally as the 0-based wire nibble
 * (0 to 15) while all public API functions accept and return the standard
 * 1-based MIDI channel number (1 to 16).
 */
struct midi1_channel {
	/** @brief Target MIDI device instance (must support midi_send()). */
	const struct device *dev;
	/** @brief UMP group number (0 to 15). */
	uint8_t group;
	/** @brief Internal 0-based MIDI wire channel (0 to 15). */
	uint8_t channel;
};

/**
 * @brief Initialise a MIDI 1.0 channel handle with explicit UMP group.
 *
 * @param ch      Pointer to channel handle to initialise.
 * @param dev     Target MIDI device instance.
 * @param group   UMP group number (0 to 15).
 * @param channel 1-based MIDI channel number (1 to 16).
 * @return 0 on success, or ``-EINVAL`` if any argument is out of range.
 */
static inline int midi1_channel_init_group(struct midi1_channel *ch,
					   const struct device *dev,
					   uint8_t group, uint8_t channel)
{
	if (ch == NULL || dev == NULL) {
		return -EINVAL;
	}

	if (group > MIDI1_UMP_GROUP_MAX) {
		return -EINVAL;
	}

	if (channel < MIDI1_CHANNEL_MIN || channel > MIDI1_CHANNEL_MAX) {
		return -EINVAL;
	}

	ch->dev = dev;
	ch->group = group;
	ch->channel = (uint8_t)(channel - MIDI1_CHANNEL_MIN);

	return 0;
}

/**
 * @brief Initialise a MIDI 1.0 channel handle on default UMP group 0.
 *
 * @param ch      Pointer to channel handle to initialise.
 * @param dev     Target MIDI device instance.
 * @param channel 1-based MIDI channel number (1 to 16).
 * @return 0 on success, or ``-EINVAL`` if any argument is out of range.
 */
static inline int midi1_channel_init(struct midi1_channel *ch,
				     const struct device *dev, uint8_t channel)
{
	return midi1_channel_init_group(ch, dev, MIDI1_UMP_GROUP_DEFAULT,
					channel);
}

/**
 * @brief Change the MIDI channel of an initialised handle.
 *
 * @param ch      Pointer to channel handle.
 * @param channel New 1-based MIDI channel number (1 to 16).
 * @return 0 on success, or ``-EINVAL`` if ``ch`` is NULL or ``channel`` is
 *         outside 1 to 16.
 */
static inline int midi1_channel_set(struct midi1_channel *ch, uint8_t channel)
{
	if (ch == NULL) {
		return -EINVAL;
	}

	if (channel < MIDI1_CHANNEL_MIN || channel > MIDI1_CHANNEL_MAX) {
		return -EINVAL;
	}

	ch->channel = (uint8_t)(channel - MIDI1_CHANNEL_MIN);

	return 0;
}

/**
 * @brief Read the current 1-based MIDI channel number from a handle.
 *
 * @param ch Pointer to channel handle.
 * @return Current MIDI channel (1 to 16), or 0 if ``ch`` is NULL.
 */
static inline uint8_t midi1_channel_get(const struct midi1_channel *ch)
{
	if (ch == NULL) {
		return 0U;
	}

	return (uint8_t)(ch->channel + MIDI1_CHANNEL_MIN);
}

/**
 * @brief Transmit a MIDI 1.0 Note On message.
 *
 * @param ch       Initialised channel handle.
 * @param note     MIDI note number (0 to 127).
 * @param velocity Attack velocity (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_note_on(const struct midi1_channel *ch, uint8_t note,
				uint8_t velocity)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_NOTE_ON, ch->channel,
				      note, velocity);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Note Off message.
 *
 * @param ch       Initialised channel handle.
 * @param note     MIDI note number (0 to 127).
 * @param velocity Release velocity (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_note_off(const struct midi1_channel *ch, uint8_t note,
				 uint8_t velocity)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_NOTE_OFF, ch->channel,
				      note, velocity);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Polyphonic Key Pressure (Aftertouch) message.
 *
 * @param ch       Initialised channel handle.
 * @param note     MIDI note number (0 to 127).
 * @param pressure Key pressure value (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_poly_aftertouch(const struct midi1_channel *ch,
					uint8_t note, uint8_t pressure)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_AFTERTOUCH,
				      ch->channel, note, pressure);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Control Change message.
 *
 * @param ch         Initialised channel handle.
 * @param controller Controller number (0 to 127).
 * @param value      Controller value (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_control_change(const struct midi1_channel *ch,
				       uint8_t controller, uint8_t value)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_CONTROL_CHANGE,
				      ch->channel, controller, value);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Program Change message.
 *
 * @param ch      Initialised channel handle.
 * @param program Program number (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_program_change(const struct midi1_channel *ch,
				       uint8_t program)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_PROGRAM_CHANGE,
				      ch->channel, program, MIDI1_UNUSED_PARAM);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Channel Pressure (Aftertouch) message.
 *
 * @param ch       Initialised channel handle.
 * @param pressure Channel pressure value (0 to 127).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_channel_aftertouch(const struct midi1_channel *ch,
					   uint8_t pressure)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_CHAN_AFTERTOUCH,
				      ch->channel, pressure,
				      MIDI1_UNUSED_PARAM);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Pitch Bend message.
 *
 * Splits the 14-bit pitch bend value into 7-bit LSB and MSB wire bytes.
 *
 * @param ch    Initialised channel handle.
 * @param value 14-bit pitch bend value (0 to 16383, centre 8192).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_pitch_bend(const struct midi1_channel *ch,
				   uint16_t value)
{
	uint8_t lsb;
	uint8_t msb;
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	lsb = (uint8_t)(value & MIDI1_DATA_MASK);
	msb = (uint8_t)((value >> MIDI1_PITCH_BEND_SHIFT) & MIDI1_DATA_MASK);
	ump = UMP_MIDI1_CHANNEL_VOICE(ch->group, UMP_MIDI_PITCH_BEND,
				      ch->channel, lsb, msb);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 All Notes Off Channel Mode message (CC 123).
 *
 * @param ch Initialised channel handle.
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_all_notes_off(const struct midi1_channel *ch)
{
	return midi1_control_change(ch, MIDI1_CC_ALL_NOTES_OFF,
				    MIDI1_CC_MODE_VALUE_ZERO);
}

/**
 * @brief Transmit a MIDI 1.0 All Sound Off Channel Mode message (CC 120).
 *
 * @param ch Initialised channel handle.
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_all_sound_off(const struct midi1_channel *ch)
{
	return midi1_control_change(ch, MIDI1_CC_ALL_SOUND_OFF,
				    MIDI1_CC_MODE_VALUE_ZERO);
}

/**
 * @brief Transmit a MIDI 1.0 Timing Clock System Real-Time message (0xF8).
 *
 * @param ch Initialised channel handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_clock(const struct midi1_channel *ch)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(ch->group, UMP_SYS_TIMING_CLOCK,
				MIDI1_UNUSED_PARAM, MIDI1_UNUSED_PARAM);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Start System Real-Time message (0xFA).
 *
 * @param ch Initialised channel handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_start(const struct midi1_channel *ch)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(ch->group, UMP_SYS_START,
				MIDI1_UNUSED_PARAM, MIDI1_UNUSED_PARAM);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Continue System Real-Time message (0xFB).
 *
 * @param ch Initialised channel handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_continue(const struct midi1_channel *ch)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(ch->group, UMP_SYS_CONTINUE,
				MIDI1_UNUSED_PARAM, MIDI1_UNUSED_PARAM);

	return midi_send(ch->dev, ump);
}

/**
 * @brief Transmit a MIDI 1.0 Stop System Real-Time message (0xFC).
 *
 * @param ch Initialised channel handle (uses ``dev`` and ``group``).
 * @return 0 on success, ``-EINVAL`` on invalid handle, or negative errno from
 *         midi_send().
 */
static inline int midi1_stop(const struct midi1_channel *ch)
{
	struct midi_ump ump;

	if (ch == NULL || ch->dev == NULL) {
		return -EINVAL;
	}

	ump = UMP_SYS_RT_COMMON(ch->group, UMP_SYS_STOP,
				MIDI1_UNUSED_PARAM, MIDI1_UNUSED_PARAM);

	return midi_send(ch->dev, ump);
}

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_MIDI1_CHANNEL_H_ */
