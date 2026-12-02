// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// voip_packet.h — the packet of my.sbitx.net's repeater. See voip_packet.c.

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VOIP_STREAM_ID_BYTES 8
#define VOIP_CALLSIGN_BYTES 10
#define VOIP_CALLSIGN_ROOM (VOIP_CALLSIGN_BYTES + 1)
#define VOIP_HEAD_BYTES (1 + 1 + VOIP_CALLSIGN_BYTES + 4 + 4)
#define VOIP_SOUND_BYTES 160
#define VOIP_TAG_BYTES 8
#define VOIP_PACKET_BYTES (VOIP_STREAM_ID_BYTES + VOIP_HEAD_BYTES + VOIP_SOUND_BYTES + VOIP_TAG_BYTES)
#define VOIP_KIND_TUNED 0
#define VOIP_KIND_SPEECH 3
#define VOIP_KIND_RECEIPT 5     // 1, 2 and 4 are the sBitx's own (zbitxre voip.py)
#define VOIP_REPORT_BYTES 8
#define VOIP_RECEIPT_BYTES (VOIP_STREAM_ID_BYTES + VOIP_HEAD_BYTES + VOIP_REPORT_BYTES + VOIP_TAG_BYTES)
#define VOIP_CODEC_MULAW 0
#define VOIP_CODEC_GSM 1
#define VOIP_PRIVATE 0x80	// the codec's top bit: encrypted by the talkies
#define VOIP_GSM_FRAME_BYTES 33
#define VOIP_GSM_FRAMES 10
#define VOIP_GSM_SOUND_BYTES (VOIP_GSM_FRAMES * VOIP_GSM_FRAME_BYTES)
#define VOIP_GSM_PACKET_BYTES (VOIP_STREAM_ID_BYTES + VOIP_HEAD_BYTES + VOIP_GSM_SOUND_BYTES + VOIP_TAG_BYTES)
#define VOIP_NONCE_BYTES 8
#define VOIP_SEAL_BYTES 8
#define VOIP_PRIVATE_PACKET_BYTES (VOIP_GSM_PACKET_BYTES + VOIP_NONCE_BYTES + VOIP_SEAL_BYTES)
#define VOIP_PACKET_MOST VOIP_PRIVATE_PACKET_BYTES
#define VOIP_AHEAD_MOST 3000
#define VOIP_HZ_A_CHANNEL 1000
// a frequency from here up is a callsign (voip_packet.c): 2^32 - 37^6
#define VOIP_CALL_BASE 1729240887u
#define VOIP_CALL_LETTERS 6
#define VOIP_CALL_RADIX 37
// the most rooms listened to besides the dial's (zbitxre voip.py LISTEN_MOST)
#define VOIP_LISTEN_MOST 3

#define VOIP_OPENED 0
#define VOIP_NOT_OURS 1
#define VOIP_WRONG_TAG 2
#define VOIP_NOT_SPEECH 3

// what a packet of speech sent to the talkie says
struct voip_heard {
	char callsign[VOIP_CALLSIGN_ROOM];
	uint32_t hz;
	uint32_t number;
	int codec;		// VOIP_CODEC_MULAW, VOIP_CODEC_GSM, or with VOIP_PRIVATE
	const uint8_t *sound;	// 160 bytes of mu-law, or ten GSM frames
};

// what a receipt says: who heard (the service writes in the listener's
// callsign going down), and how much of the over they heard lately
struct voip_receipt {
	char callsign[VOIP_CALLSIGN_ROOM];
	uint32_t hz;
	uint32_t number;
	uint16_t heard;
	uint16_t window_ms;
};

int voip_id_of_hex(const char *hex, uint8_t id[VOIP_STREAM_ID_BYTES]);
long voip_channel_of(uint32_t hz);
uint32_t voip_call_hz(const char *callsign);
int voip_is_call(uint32_t hz);
int voip_listen_fill(uint8_t sound[VOIP_SOUND_BYTES], const uint32_t *hz, int count,
	uint32_t dial_hz);
uint32_t voip_room_of(uint32_t hz);
void voip_packet_make(uint8_t packet[VOIP_PACKET_BYTES], const uint8_t id[VOIP_STREAM_ID_BYTES],
	const char *key, int kind, uint32_t hz, uint32_t number, const uint8_t *sound);
void voip_packet_make_as(uint8_t packet[VOIP_PACKET_BYTES], const uint8_t id[VOIP_STREAM_ID_BYTES],
	const char *key, const char *callsign, int kind, uint32_t hz, uint32_t number,
	const uint8_t *sound);
void voip_packet_make_gsm(uint8_t packet[VOIP_GSM_PACKET_BYTES],
	const uint8_t id[VOIP_STREAM_ID_BYTES], const char *key, uint32_t hz, uint32_t number,
	const uint8_t sound[VOIP_GSM_SOUND_BYTES]);
int voip_packet_open(const uint8_t *packet, size_t length, const uint8_t id[VOIP_STREAM_ID_BYTES],
	const char *key, struct voip_heard *heard);
void voip_receipt_make(uint8_t packet[VOIP_RECEIPT_BYTES], const uint8_t id[VOIP_STREAM_ID_BYTES],
	const char *key, uint32_t hz, uint32_t number, unsigned heard, unsigned window_ms);
int voip_receipt_open(const uint8_t *packet, size_t length, const uint8_t id[VOIP_STREAM_ID_BYTES],
	const char *key, struct voip_receipt *receipt);
int voip_is_ahead(int is_begun, uint32_t last, uint32_t number);

#ifdef __cplusplus
}
#endif
