/*
 * Copyright 2026 Jan-Willem Smaal <usenet@gispen.org>
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file ble_midi.c
 * @brief BLE-MIDI 1.0 (MMA/AMEI RP-052) packet codec over UMP.
 *
 * @author Jan-Willem Smaal <usenet@gispen.org>
 * @date 2026-12-15
 */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/audio/ble_midi.h>
#include <zephyr/sys/util.h>

#define BLE_MIDI_MIN_PACKET_LEN  2U
#define MIDI1_STATUS_BIT         BIT(7)
#define MIDI1_CHAN_VOICE_MIN     0x80U
#define MIDI1_CHAN_VOICE_MAX     0xEFU
#define MIDI1_SYS_COMMON_MIN     0xF1U
#define MIDI1_SYS_COMMON_MAX     0xF6U

static void emit_if_ready(struct ble_midi_rx *rx, uint8_t byte, uint16_t ts_ms, int *emitted)
{
	struct midi_ump ump[MIDI1_UMP_RX_MAX_PACKETS];
	int parsed;

	parsed = midi1_ump_rx_byte(&rx->ump_rx, byte, ump);
	if (parsed > 0) {
		for (int i = 0; i < parsed; i++) {
			if (rx->cb != NULL) {
				rx->cb(ump[i], ts_ms, rx->user_data);
			}
			(*emitted)++;
		}
	}
}

int ble_midi_rx_init(struct ble_midi_rx *rx, const struct midi1_ump_rx_config *cfg,
		     ble_midi_rx_cb_t cb, void *user_data)
{
	int ret;

	if (rx == NULL) {
		return -EINVAL;
	}

	memset(rx, 0, sizeof(*rx));
	ret = midi1_ump_rx_init(&rx->ump_rx, cfg);
	if (ret != 0) {
		return ret;
	}

	rx->cb = cb;
	rx->user_data = user_data;
	rx->in_sysex = false;
	rx->last_ts_ms = 0U;

	return 0;
}

void ble_midi_rx_reset(struct ble_midi_rx *rx)
{
	if (rx == NULL) {
		return;
	}

	midi1_ump_rx_reset(&rx->ump_rx);
	rx->in_sysex = false;
	rx->last_ts_ms = 0U;
}

int ble_midi_rx_packet(struct ble_midi_rx *rx, const uint8_t *data, size_t len)
{
	uint8_t ts_high;
	uint8_t ts_low = 0U;
	bool have_ts_low = false;
	bool expect_after_ts = false;
	uint8_t packet_running_status = 0U;
	int emitted = 0;

	if (rx == NULL || data == NULL || len < BLE_MIDI_MIN_PACKET_LEN) {
		return -EINVAL;
	}

	/* RP-052 §7: Header byte must have bit 7 = 1 and bit 6 = 0. */
	if ((data[0] & BLE_MIDI_HEADER_MASK) != BLE_MIDI_HEADER_VALID) {
		return -EINVAL;
	}

	ts_high = data[0] & BLE_MIDI_TS_HIGH_MASK;

	/*
	 * RP-052 §7 rule 4: Running Status does not span BLE packets.
	 * Only an active SysEx transfer may continue across packets.
	 */
	if (!rx->in_sysex) {
		midi1_ump_rx_reset(&rx->ump_rx);
	}

	for (size_t i = 1U; i < len; i++) {
		uint8_t byte = data[i];

		if (expect_after_ts) {
			expect_after_ts = false;

			if ((byte & MIDI1_STATUS_BIT) != 0U) {
				if (byte >= MIDI1_REALTIME_MIN) {
					/*
					 * RP-052 §7/§8.4: System Real-Time does
					 * not cancel Running Status or SysEx.
					 */
					emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
				} else if (byte == MIDI1_SYSEX_START) {
					packet_running_status = 0U;
					rx->in_sysex = true;
					emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
				} else if (byte == MIDI1_SYSEX_END) {
					packet_running_status = 0U;
					rx->in_sysex = false;
					emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
				} else if (IN_RANGE(byte, MIDI1_SYS_COMMON_MIN,
						    MIDI1_SYS_COMMON_MAX)) {
					/*
					 * RP-052 §7 rule 3: System Common does
					 * not cancel intra-packet Running Status,
					 * but aborts any unterminated SysEx.
					 */
					rx->in_sysex = false;
					emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
				} else if (IN_RANGE(byte, MIDI1_CHAN_VOICE_MIN,
						    MIDI1_CHAN_VOICE_MAX)) {
					rx->in_sysex = false;
					packet_running_status = byte;
					emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
				} else {
					return -EINVAL;
				}
			} else {
				/*
				 * RP-052 §7: Data byte immediately following a
				 * timestamp byte uses intra-packet Running Status.
				 */
				if (rx->in_sysex || packet_running_status == 0U) {
					return -EINVAL;
				}

				/*
				 * Re-inject packet_running_status so that a
				 * preceding System Common message cannot break
				 * intra-packet Running Status in midi1_ump_rx.
				 */
				emit_if_ready(rx, packet_running_status, rx->last_ts_ms, &emitted);
				emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
			}
		} else if ((byte & MIDI1_STATUS_BIT) != 0U) {
			uint8_t new_low = byte & BLE_MIDI_TS_LOW_MASK;

			/* RP-052 §9: Track timestampLow wrap within a packet. */
			if (have_ts_low && new_low < ts_low) {
				ts_high = (uint8_t)((ts_high + 1U) & BLE_MIDI_TS_HIGH_MASK);
			}

			ts_low = new_low;
			have_ts_low = true;
			rx->last_ts_ms = (uint16_t)(((uint16_t)ts_high << BLE_MIDI_TS_HIGH_SHIFT) |
						    (uint16_t)ts_low);
			expect_after_ts = true;
		} else {
			/*
			 * Data byte without preceding timestamp: either a
			 * SysEx continuation (i == 1 or after RT), a data byte
			 * of the current message, or Running Status without a
			 * new timestamp.
			 */
			if (i == 1U && !rx->in_sysex) {
				return -EINVAL;
			}

			emit_if_ready(rx, byte, rx->last_ts_ms, &emitted);
		}
	}

	if (expect_after_ts) {
		return -EINVAL;
	}

	if (!rx->in_sysex) {
		midi1_ump_rx_reset(&rx->ump_rx);
	}

	return emitted;
}

int ble_midi_tx_init(struct ble_midi_tx *tx)
{
	if (tx == NULL) {
		return -EINVAL;
	}

	memset(tx, 0, sizeof(*tx));

	/* Disable wire running status so each encoded UMP is self-contained. */
	return midi1_ump_tx_init(&tx->ump_tx, NULL);
}

void ble_midi_tx_reset(struct ble_midi_tx *tx)
{
	if (tx == NULL) {
		return;
	}

	midi1_ump_tx_reset(&tx->ump_tx);
}

int ble_midi_tx_encode(struct ble_midi_tx *tx, const struct midi_ump ump, uint16_t timestamp_ms,
		       uint8_t *out, size_t out_size)
{
	struct midi1_ump_tx next_tx;
	uint8_t wire[MIDI1_UMP_TX_MAX_BYTES];
	bool is_rt = false;
	uint8_t hdr;
	uint8_t ts;
	uint8_t mt;
	size_t needed;
	size_t pos = 0U;
	int wire_len;

	if (tx == NULL || out == NULL) {
		return -EINVAL;
	}

	next_tx = tx->ump_tx;
	wire_len = midi1_ump_tx_encode(&next_tx, ump, 0U, wire, sizeof(wire), &is_rt);
	if (wire_len < 0) {
		return wire_len;
	}

	if (wire_len == 0) {
		tx->ump_tx = next_tx;
		return 0;
	}

	hdr = ble_midi_header_byte(timestamp_ms);
	ts = ble_midi_timestamp_byte(timestamp_ms);
	mt = (uint8_t)UMP_MT(ump);

	if (mt == UMP_MT_DATA_64) {
		uint8_t sysex_status = (uint8_t)UMP_SYSEX7_STATUS(ump);

		switch (sysex_status) {
		case UMP_SYSEX7_COMPLETE:
			/* [hdr] [ts] [0xF0] [data...] [ts] [0xF7] */
			needed = (size_t)wire_len + 3U;
			if (out_size < needed) {
				return -ENOBUFS;
			}
			out[pos++] = hdr;
			out[pos++] = ts;
			memcpy(&out[pos], wire, (size_t)wire_len - 1U);
			pos += (size_t)wire_len - 1U;
			out[pos++] = ts;
			out[pos++] = wire[wire_len - 1];
			break;

		case UMP_SYSEX7_START:
			/* [hdr] [ts] [0xF0] [data...] */
			needed = (size_t)wire_len + 2U;
			if (out_size < needed) {
				return -ENOBUFS;
			}
			out[pos++] = hdr;
			out[pos++] = ts;
			memcpy(&out[pos], wire, (size_t)wire_len);
			pos += (size_t)wire_len;
			break;

		case UMP_SYSEX7_CONTINUE:
			/* RP-052 §8.3: Continuation packet has no timestamp byte. */
			needed = (size_t)wire_len + 1U;
			if (out_size < needed) {
				return -ENOBUFS;
			}
			out[pos++] = hdr;
			memcpy(&out[pos], wire, (size_t)wire_len);
			pos += (size_t)wire_len;
			break;

		case UMP_SYSEX7_END:
			/* [hdr] [data...] [ts] [0xF7] */
			needed = (size_t)wire_len + 2U;
			if (out_size < needed) {
				return -ENOBUFS;
			}
			out[pos++] = hdr;
			if (wire_len > 1) {
				memcpy(&out[pos], wire, (size_t)wire_len - 1U);
				pos += (size_t)wire_len - 1U;
			}
			out[pos++] = ts;
			out[pos++] = wire[wire_len - 1];
			break;

		default:
			return -EINVAL;
		}
	} else {
		/* MT=1 (System Common / Real-Time) or MT=2 (Channel Voice). */
		needed = (size_t)wire_len + 2U;
		if (out_size < needed) {
			return -ENOBUFS;
		}
		out[pos++] = hdr;
		out[pos++] = ts;
		memcpy(&out[pos], wire, (size_t)wire_len);
		pos += (size_t)wire_len;
	}

	tx->ump_tx = next_tx;
	return (int)pos;
}

void ble_midi_tx_pkt_begin(struct ble_midi_tx_pkt *pkt, uint8_t *buf, size_t capacity)
{
	if (pkt == NULL) {
		return;
	}

	memset(pkt, 0, sizeof(*pkt));
	pkt->buf = buf;
	pkt->capacity = capacity;
}

static bool ts_fits_in_pkt(const struct ble_midi_tx_pkt *pkt, uint16_t timestamp_ms,
			   uint8_t *next_high, uint8_t *next_low, bool *next_wrapped)
{
	uint8_t new_high =
		(uint8_t)((timestamp_ms >> BLE_MIDI_TS_HIGH_SHIFT) & BLE_MIDI_TS_HIGH_MASK);
	uint8_t new_low = (uint8_t)(timestamp_ms & BLE_MIDI_TS_LOW_MASK);

	if (!pkt->has_ts_low) {
		if (new_high != pkt->ts_high) {
			return false;
		}
		*next_high = new_high;
		*next_low = new_low;
		*next_wrapped = pkt->wrapped;
		return true;
	}

	if (new_high == pkt->ts_high && new_low >= pkt->ts_low) {
		*next_high = new_high;
		*next_low = new_low;
		*next_wrapped = pkt->wrapped;
		return true;
	}

	/* RP-052 §9: At most one timestampLow wrap is permitted per BLE packet. */
	if (!pkt->wrapped &&
	    new_high == (uint8_t)((pkt->ts_high + 1U) & BLE_MIDI_TS_HIGH_MASK) &&
	    new_low < pkt->ts_low) {
		*next_high = new_high;
		*next_low = new_low;
		*next_wrapped = true;
		return true;
	}

	return false;
}

int ble_midi_tx_pkt_append(struct ble_midi_tx *tx, struct ble_midi_tx_pkt *pkt,
			   const struct midi_ump ump, uint16_t timestamp_ms)
{
	struct midi1_ump_tx next_tx;
	uint8_t wire[MIDI1_UMP_TX_MAX_BYTES];
	bool is_rt = false;
	uint8_t next_high;
	uint8_t next_low;
	bool next_wrapped;
	uint8_t mt;
	size_t needed;
	int wire_len;

	if (tx == NULL || pkt == NULL || pkt->buf == NULL) {
		return -EINVAL;
	}

	if (pkt->len == 0U) {
		int encoded;

		encoded = ble_midi_tx_encode(tx, ump, timestamp_ms, pkt->buf, pkt->capacity);
		if (encoded <= 0) {
			return encoded;
		}

		pkt->len = (size_t)encoded;
		pkt->ts_high = (uint8_t)((timestamp_ms >> BLE_MIDI_TS_HIGH_SHIFT) &
					 BLE_MIDI_TS_HIGH_MASK);
		pkt->ts_low = (uint8_t)(timestamp_ms & BLE_MIDI_TS_LOW_MASK);
		pkt->wrapped = false;
		if (UMP_MT(ump) == UMP_MT_DATA_64 &&
		    UMP_SYSEX7_STATUS(ump) == UMP_SYSEX7_CONTINUE) {
			pkt->has_ts_low = false;
		} else {
			pkt->has_ts_low = true;
		}

		return encoded;
	}

	next_tx = tx->ump_tx;
	wire_len = midi1_ump_tx_encode(&next_tx, ump, 0U, wire, sizeof(wire), &is_rt);
	if (wire_len < 0) {
		return wire_len;
	}

	if (wire_len == 0) {
		tx->ump_tx = next_tx;
		return 0;
	}

	mt = (uint8_t)UMP_MT(ump);

	if (tx->ump_tx.in_sysex) {
		if (is_rt) {
			if (!ts_fits_in_pkt(pkt, timestamp_ms, &next_high, &next_low,
					    &next_wrapped)) {
				return -EAGAIN;
			}
			needed = 2U;
			if (pkt->len + needed > pkt->capacity) {
				return -ENOBUFS;
			}
			pkt->buf[pkt->len++] = ble_midi_timestamp_byte(timestamp_ms);
			pkt->buf[pkt->len++] = wire[0];
			pkt->ts_high = next_high;
			pkt->ts_low = next_low;
			pkt->has_ts_low = true;
			pkt->wrapped = next_wrapped;
			tx->ump_tx = next_tx;
			return (int)needed;
		}

		if (mt != UMP_MT_DATA_64) {
			return -EAGAIN;
		}

		switch ((uint8_t)UMP_SYSEX7_STATUS(ump)) {
		case UMP_SYSEX7_CONTINUE:
			needed = (size_t)wire_len;
			if (pkt->len + needed > pkt->capacity) {
				return -ENOBUFS;
			}
			memcpy(&pkt->buf[pkt->len], wire, needed);
			pkt->len += needed;
			tx->ump_tx = next_tx;
			return (int)needed;

		case UMP_SYSEX7_END:
			if (!ts_fits_in_pkt(pkt, timestamp_ms, &next_high, &next_low,
					    &next_wrapped)) {
				return -EAGAIN;
			}
			needed = (size_t)wire_len + 1U;
			if (pkt->len + needed > pkt->capacity) {
				return -ENOBUFS;
			}
			if (wire_len > 1) {
				memcpy(&pkt->buf[pkt->len], wire, (size_t)wire_len - 1U);
				pkt->len += (size_t)wire_len - 1U;
			}
			pkt->buf[pkt->len++] = ble_midi_timestamp_byte(timestamp_ms);
			pkt->buf[pkt->len++] = wire[wire_len - 1];
			pkt->ts_high = next_high;
			pkt->ts_low = next_low;
			pkt->has_ts_low = true;
			pkt->wrapped = next_wrapped;
			tx->ump_tx = next_tx;
			return (int)needed;

		default:
			return -EAGAIN;
		}
	}

	/* Start new SysEx messages on a fresh BLE packet boundary. */
	if (mt == UMP_MT_DATA_64) {
		return -EAGAIN;
	}

	if (!ts_fits_in_pkt(pkt, timestamp_ms, &next_high, &next_low, &next_wrapped)) {
		return -EAGAIN;
	}

	needed = (size_t)wire_len + 1U;
	if (pkt->len + needed > pkt->capacity) {
		return -ENOBUFS;
	}

	pkt->buf[pkt->len++] = ble_midi_timestamp_byte(timestamp_ms);
	memcpy(&pkt->buf[pkt->len], wire, (size_t)wire_len);
	pkt->len += (size_t)wire_len;
	pkt->ts_high = next_high;
	pkt->ts_low = next_low;
	pkt->has_ts_low = true;
	pkt->wrapped = next_wrapped;
	tx->ump_tx = next_tx;

	return (int)needed;
}
