// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// voip_packet.c — the packet of my.sbitx.net's repeater, made and opened.
//
// The same 196 bytes go each way by UDP, as accounts/voip.py in zbitxre
// lays them out:
//
//      0   8   the stream's id, given on the TCP line by VOIP STREAM
//      8   1   kind: 0 where the talkie is tuned, 3 speech
//      9   1   codec: 0 mu-law, 8000 a second, 20 ms
//     10  10   callsign, noughts after it; empty going up, the service
//              writes in the speaker's from the account
//     20   4   the dial's frequency in Hz, the more significant byte first
//     24   4   the packet's number, likewise
//     28 160   sound
//    188   8   tag: the first eight bytes of HMAC-SHA256 of all before it
//
// The key of the tag is the stream's up key for what the talkie sends and
// its down key for what it is sent, each the 64 hex digits auth.c makes,
// used as they are written. The tag is compared without stopping at the
// first byte that differs, so that how long the comparing takes says
// nothing of where a forged tag goes wrong.
//
// A packet numbered at or behind the last taken, or too far ahead of it,
// is not taken: voip_is_ahead() says which, as the radio's daemon does.
//
// A CALL BY CALLSIGN
//
// The frequency at 20 says where speech goes, and is also where a callsign
// goes: from VOIP_CALL_BASE up it is not a frequency but a callsign of up
// to six letters and figures, read as a number in base 37 (a blank 0, the
// figures 1 to 10, the letters 11 to 36), VOIP_CALL_BASE being 2^32 less
// 37^6. Every frequency below 1.729 GHz is left as it was, and no two
// callsigns are the same number. The repeater sends speech so addressed to
// the radios of the account with that callsign alone, wherever they are
// tuned, with the number as it came, so that the talkie hearing it knows it
// for a call to itself; voip.py in zbitxre does the same reckoning.
//
// A RECEIPT
//
// A listener says that it hears, in a packet of its own of 44 bytes: the
// same head, kind 5, eight bytes of report where the sound would be, then
// the tag. Its frequency is the speaker's callsign (voip_call_hz()), so
// the service sends it to the speaker's account alone; its number is the
// listener's own, in turn with its other packets:
//
//      0   8   the stream's id
//      8  20   the head: kind 5, codec 0, callsign, frequency, number
//     28   2   speech packets heard in the window, the more significant first
//     30   2   the window, in milliseconds, likewise
//     32   4   noughts, kept for later
//     36   8   tag, as for the others
//
// The service numbers afresh what it sends each radio, so a listener never
// sees the speaker's own numbers: what it heard over how long, at fifty
// packets a second, says what got through, both legs together. The
// repeater of before, and the sBitx's daemon, drop a packet of any other
// length than theirs without a word and without counting it, so a receipt
// changes nothing for them.
//
// GSM
//
// Speech may go as GSM 06.10, codec 1, ten frames of 33 bytes, 200 ms, in
// a packet of VOIP_GSM_PACKET_BYTES, 366, the same head and tag about them,
// for mobile data (PROTOCOL.md, "GSM, for mobile data"): about 15 kbit/s
// where mu-law's is 78. The service sends a radio that takes it GSM as it
// came. A packet whose codec has VOIP_PRIVATE is encrypted by the talkies,
// 382 bytes; it is opened as one, its codec saying so, and voip.c does not
// play it yet. A codec that is not its length's is not opened.
//
// MORE ROOMS
//
// A packet of kind 0 has no sound, so the talkie puts there the
// frequencies it listens to besides its dial, VOIP_LISTEN_MOST at most,
// four bytes each, the more significant first, in Hz, noughts after
// (voip_listen_fill()); the repeater puts it in those channels too
// (PROTOCOL.md, "More rooms to listen to"). All noughts is none, which is
// what the repeater of before took, and still takes. voip_room_of() tells
// one room heard from another: a channel, or a call to the talkie.

#include <string.h>

#include "sha256.h"
#include "voip_packet.h"

#define KIND_AT 0
#define CODEC_AT 1
#define CALLSIGN_AT 2
#define HZ_AT (CALLSIGN_AT + VOIP_CALLSIGN_BYTES)
#define NUMBER_AT (HZ_AT + 4)
#define SOUND_AT (VOIP_STREAM_ID_BYTES + VOIP_HEAD_BYTES)
#define TAG_AT (SOUND_AT + VOIP_SOUND_BYTES)
#define REPORT_AT SOUND_AT
#define RECEIPT_TAG_AT (REPORT_AT + VOIP_REPORT_BYTES)
#define BE16_MOST 0xffffu
#define HEX_DIGITS_A_BYTE 2
#define HEX_BASE 16

static void put_be32(uint8_t *at, uint32_t value) {
	at[0] = (uint8_t)(value >> 24);
	at[1] = (uint8_t)(value >> 16);
	at[2] = (uint8_t)(value >> 8);
	at[3] = (uint8_t)value;
}

static uint32_t be32(const uint8_t *at) {
	return (uint32_t)at[0] << 24 | (uint32_t)at[1] << 16 | (uint32_t)at[2] << 8 | at[3];
}

// the rooms listened to besides the dial's, each once, into a packet of
// kind 0's sound; how many
int voip_listen_fill(uint8_t sound[VOIP_SOUND_BYTES], const uint32_t *hz, int count,
		uint32_t dial_hz) {
	int put = 0;
	int i;
	int j;

	memset(sound, 0, VOIP_SOUND_BYTES);
	for (i = 0; i < count && put < VOIP_LISTEN_MOST; i++) {
		int is_had = hz[i] == 0 || voip_is_call(hz[i])
			|| voip_channel_of(hz[i]) == voip_channel_of(dial_hz);

		for (j = 0; j < put && !is_had; j++)
			is_had = voip_channel_of(be32(sound + 4 * j)) == voip_channel_of(hz[i]);
		if (is_had)
			continue;
		put_be32(sound + 4 * put, hz[i]);
		put++;
	}
	return put;
}

// a room: a channel, or a call, which is its own number, far above any
// channel
uint32_t voip_room_of(uint32_t hz) {
	return voip_is_call(hz) ? hz : (uint32_t)voip_channel_of(hz);
}

// held to 16 bits
static void put_be16(uint8_t *at, unsigned value) {
	if (value > BE16_MOST)
		value = BE16_MOST;
	at[0] = (uint8_t)(value >> 8);
	at[1] = (uint8_t)value;
}

static uint16_t be16(const uint8_t *at) {
	return (uint16_t)(at[0] << 8 | at[1]);
}

static int hex_value(char digit) {
	if (digit >= '0' && digit <= '9')
		return digit - '0';
	if (digit >= 'a' && digit <= 'f')
		return digit - 'a' + 10;
	if (digit >= 'A' && digit <= 'F')
		return digit - 'A' + 10;
	return -1;
}

// 0 with the id, -1 if the text is not 16 hex digits
int voip_id_of_hex(const char *hex, uint8_t id[VOIP_STREAM_ID_BYTES]) {
	int high;
	int low;
	int i;

	if (strlen(hex) != HEX_DIGITS_A_BYTE * VOIP_STREAM_ID_BYTES)
		return -1;
	for (i = 0; i < VOIP_STREAM_ID_BYTES; i++) {
		high = hex_value(hex[HEX_DIGITS_A_BYTE * i]);
		low = hex_value(hex[HEX_DIGITS_A_BYTE * i + 1]);
		if (high < 0 || low < 0)
			return -1;
		id[i] = (uint8_t)(high * HEX_BASE + low);
	}
	return 0;
}

long voip_channel_of(uint32_t hz) {
	return (long)((hz + VOIP_HZ_A_CHANNEL / 2) / VOIP_HZ_A_CHANNEL);
}

static int base37_of(char letter) {
	if (letter >= '0' && letter <= '9')
		return letter - '0' + 1;
	if (letter >= 'A' && letter <= 'Z')
		return letter - 'A' + 11;
	if (letter >= 'a' && letter <= 'z')
		return letter - 'a' + 11;
	return -1;
}

// the number that calls a callsign, as the frequency of a packet; what
// follows a '-', the radio's name (VU2ESE-sbitx), is not part of it, the
// call going to all the account's radios. 0 if it cannot be called: empty,
// longer than six, or with other than letters and figures
uint32_t voip_call_hz(const char *callsign) {
	uint32_t value = 0;
	int count = 0;
	int digit;

	for (; *callsign != 0 && *callsign != '-'; callsign++) {
		digit = base37_of(*callsign);
		if (digit < 0 || ++count > VOIP_CALL_LETTERS)
			return 0;
		value = value * VOIP_CALL_RADIX + (uint32_t)digit;
	}
	if (count == 0)
		return 0;
	for (; count < VOIP_CALL_LETTERS; count++)
		value *= VOIP_CALL_RADIX;
	return VOIP_CALL_BASE + value;
}

int voip_is_call(uint32_t hz) {
	return hz >= VOIP_CALL_BASE;
}

// sound is NULL for a packet of kind 0, whose sound is silence
void voip_packet_make(uint8_t packet[VOIP_PACKET_BYTES], const uint8_t id[VOIP_STREAM_ID_BYTES],
		const char *key, int kind, uint32_t hz, uint32_t number, const uint8_t *sound) {
	voip_packet_make_as(packet, id, key, "", kind, hz, number, sound);
}

// the same, with the callsign of who sends it written in, as the service
// does going down; for Local (local.c), where there is no service
// a packet of sound_bytes of sound, the tag after it
static void make(uint8_t *packet, const uint8_t id[VOIP_STREAM_ID_BYTES], const char *key,
		const char *callsign, int kind, int codec, uint32_t hz, uint32_t number,
		const uint8_t *sound, size_t sound_bytes) {
	uint8_t *head = packet + VOIP_STREAM_ID_BYTES;
	uint8_t hash[SHA256_BYTES];
	size_t length = strlen(callsign);
	size_t tag_at = SOUND_AT + sound_bytes;

	memset(packet, 0, tag_at);
	memcpy(packet, id, VOIP_STREAM_ID_BYTES);
	memcpy(head + CALLSIGN_AT, callsign, length < VOIP_CALLSIGN_BYTES ? length : VOIP_CALLSIGN_BYTES);
	head[KIND_AT] = (uint8_t)kind;
	head[CODEC_AT] = (uint8_t)codec;
	put_be32(head + HZ_AT, hz);
	put_be32(head + NUMBER_AT, number);
	if (sound != NULL)
		memcpy(packet + SOUND_AT, sound, sound_bytes);
	hmac_sha256((const uint8_t *)key, strlen(key), packet, tag_at, hash);
	memcpy(packet + tag_at, hash, VOIP_TAG_BYTES);
}

void voip_packet_make_as(uint8_t packet[VOIP_PACKET_BYTES], const uint8_t id[VOIP_STREAM_ID_BYTES],
		const char *key, const char *callsign, int kind, uint32_t hz, uint32_t number,
		const uint8_t *sound) {
	make(packet, id, key, callsign, kind, VOIP_CODEC_MULAW, hz, number, sound, VOIP_SOUND_BYTES);
}

// speech as GSM, ten frames
void voip_packet_make_gsm(uint8_t packet[VOIP_GSM_PACKET_BYTES],
		const uint8_t id[VOIP_STREAM_ID_BYTES], const char *key, uint32_t hz, uint32_t number,
		const uint8_t sound[VOIP_GSM_SOUND_BYTES]) {
	make(packet, id, key, "", VOIP_KIND_SPEECH, VOIP_CODEC_GSM, hz, number, sound,
		VOIP_GSM_SOUND_BYTES);
}

// the codec a packet of speech of this length has, or -1
static int codec_of_length(size_t length) {
	if (length == VOIP_PACKET_BYTES)
		return VOIP_CODEC_MULAW;
	if (length == VOIP_GSM_PACKET_BYTES)
		return VOIP_CODEC_GSM;
	if (length == VOIP_PRIVATE_PACKET_BYTES)
		return VOIP_CODEC_GSM | VOIP_PRIVATE;
	return -1;
}

// 1 if the tag at tag_at is the key's of all before it, compared to the end
static int is_tagged(const uint8_t *packet, size_t tag_at, const char *key) {
	uint8_t hash[SHA256_BYTES];
	uint8_t differing = 0;
	int i;

	hmac_sha256((const uint8_t *)key, strlen(key), packet, tag_at, hash);
	for (i = 0; i < VOIP_TAG_BYTES; i++)
		differing |= (uint8_t)(hash[i] ^ packet[tag_at + i]);
	return !differing;
}

int voip_packet_open(const uint8_t *packet, size_t length, const uint8_t id[VOIP_STREAM_ID_BYTES],
		const char *key, struct voip_heard *heard) {
	const uint8_t *head = packet + VOIP_STREAM_ID_BYTES;

	int codec = codec_of_length(length);

	if (codec < 0 || memcmp(packet, id, VOIP_STREAM_ID_BYTES) != 0)
		return VOIP_NOT_OURS;
	if (!is_tagged(packet, length - VOIP_TAG_BYTES, key))
		return VOIP_WRONG_TAG;
	if (head[KIND_AT] != VOIP_KIND_SPEECH || head[CODEC_AT] != codec)
		return VOIP_NOT_SPEECH;
	heard->codec = codec;
	memcpy(heard->callsign, head + CALLSIGN_AT, VOIP_CALLSIGN_BYTES);
	heard->callsign[VOIP_CALLSIGN_BYTES] = 0;
	heard->hz = be32(head + HZ_AT);
	heard->number = be32(head + NUMBER_AT);
	heard->sound = packet + SOUND_AT;
	return VOIP_OPENED;
}

void voip_receipt_make(uint8_t packet[VOIP_RECEIPT_BYTES], const uint8_t id[VOIP_STREAM_ID_BYTES],
		const char *key, uint32_t hz, uint32_t number, unsigned heard, unsigned window_ms) {
	uint8_t *head = packet + VOIP_STREAM_ID_BYTES;
	uint8_t hash[SHA256_BYTES];

	memset(packet, 0, VOIP_RECEIPT_BYTES);
	memcpy(packet, id, VOIP_STREAM_ID_BYTES);
	head[KIND_AT] = VOIP_KIND_RECEIPT;
	head[CODEC_AT] = VOIP_CODEC_MULAW;
	put_be32(head + HZ_AT, hz);
	put_be32(head + NUMBER_AT, number);
	put_be16(packet + REPORT_AT, heard);
	put_be16(packet + REPORT_AT + 2, window_ms);
	hmac_sha256((const uint8_t *)key, strlen(key), packet, RECEIPT_TAG_AT, hash);
	memcpy(packet + RECEIPT_TAG_AT, hash, VOIP_TAG_BYTES);
}

int voip_receipt_open(const uint8_t *packet, size_t length, const uint8_t id[VOIP_STREAM_ID_BYTES],
		const char *key, struct voip_receipt *receipt) {
	const uint8_t *head = packet + VOIP_STREAM_ID_BYTES;

	if (length != VOIP_RECEIPT_BYTES || memcmp(packet, id, VOIP_STREAM_ID_BYTES) != 0)
		return VOIP_NOT_OURS;
	if (!is_tagged(packet, RECEIPT_TAG_AT, key))
		return VOIP_WRONG_TAG;
	if (head[KIND_AT] != VOIP_KIND_RECEIPT)
		return VOIP_NOT_SPEECH;
	memcpy(receipt->callsign, head + CALLSIGN_AT, VOIP_CALLSIGN_BYTES);
	receipt->callsign[VOIP_CALLSIGN_BYTES] = 0;
	receipt->hz = be32(head + HZ_AT);
	receipt->number = be32(head + NUMBER_AT);
	receipt->heard = be16(packet + REPORT_AT);
	receipt->window_ms = be16(packet + REPORT_AT + 2);
	return VOIP_OPENED;
}

int voip_is_ahead(int is_begun, uint32_t last, uint32_t number) {
	if (!is_begun)
		return 1;
	return (uint32_t)(number - last - 1) < VOIP_AHEAD_MOST;
}
