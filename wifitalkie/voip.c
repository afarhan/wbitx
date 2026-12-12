// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// voip.c — the talkie's VoIP stream: what it says by UDP, and what it hears.
//
// The author's design for my.sbitx.net's repeater: the dial is the room. The
// talkie's dial is FREQ, which it has no radio to tune; the channel is FREQ
// rounded to the nearest kilohertz, and whoever speaks there is heard here.
// The first to speak holds the channel, a minute at most. accounts/voip.py
// in zbitxre says what the service does, and voip_packet.c lays out the
// packet.
//
// The service gives the stream on the TCP line, VOIP STREAM <id> <nonce>;
// service.c hands it here, and the two keys are made of the nonce, the up
// key for what the talkie sends and the down key for what it is sent. The
// packets go to the service's address and port, the same as the line's.
//
// WHAT IS SENT
//
// A packet of kind 0, where the talkie is tuned, every TUNED_EVERY_MS and
// within TUNED_SOON_MS of FREQ moving to another kilohertz: it puts the
// talkie in its channel and keeps the way back through the home's router
// open. With the PTT down, each twenty milliseconds of the microphone's,
// as microphone.c makes it, goes as a packet of speech; with TONE on, a
// steady 1 kHz goes in its place, to try the way up without a microphone.
// Every packet is numbered, one after another, both kinds together.
//
// With a contact the target, speech goes to its callsign, not the dial:
// the channel of each packet of speech, in Hz, is voip_call_hz() of the
// contact's callsign, and the repeater sends it to that account's radios
// alone. The packets of kind 0 still say the dial, so the talkie stays in
// its channel and hears it as before. A contact whose callsign cannot be
// called that way, past six letters, is not sent to.
//
// VOX: while the PTT is up, the last PREROLL_FRAMES of the microphone's are
// kept, and when the voice keys the talkie (ptt_is_vox()) they go first,
// so that the word that keyed it is not cut: the voice is some tens of
// milliseconds old by the time vox.c is sure of it. The voice is held off
// keying the talkie while a voice is heard and VOX_QUIET_MS after, so that
// the speaker does not key it through the microphone; and so while the
// Morse sidetone sounds and VOX_QUIET_MS after, or it keys the talkie,
// whose PTT mutes the speaker and cuts the tone short.
//
// GSM
//
// Speech goes to my.sbitx.net as GSM 06.10, the author's design of 2
// December 2026, for mobile data: each twenty milliseconds of the
// microphone's made a frame of 33 bytes by libgsm (src/gsm), and ten of
// them sent in one packet, 200 ms, five a second, about 15 kbit/s where
// mu-law's fifty were 78. An over's last packet is filled out with silence.
// The talkie says gsm among what it allows (service.c), so it is sent GSM
// as it came, decoded here a frame at a time into the speaker's queue,
// which paces it as GSM (speaker_gsm()); a radio that speaks mu-law, an
// sBitx, is still sent mu-law, and played as before. Local stays mu-law:
// ESP-NOW takes 250 bytes at most. A packet marked private, encrypted by
// talkies with a passphrase, is dropped: the passphrases are not built yet.
// The longest each took, encoding a frame and decoding a packet, is in
// voip_counts(), to watch the loop's time.
//
// THE THREE CHANNEL SLOTS
//
// The talkie listens to its three slots at once, the author's wish of 2
// December 2026, besides its dial and calls to itself: each packet of kind
// 0 says the slots' channels (voip_listen_fill()), and the repeater puts
// it in those channels too; it is sent again within TUNED_SOON_MS of a slot
// changing, as for the dial. Speech still goes to the dial's alone. Only
// one room is played at a time, the first heard, until it has been quiet
// OVER_GAP_MS: two at once in the queue would be heard as neither. The
// count shown, N HERE, is the dial's.
//
// WHAT IS HEARD
//
// A packet is taken if it is the stream's, its tag is right by the down key,
// it is speech, its number is ahead of the last and not too far, and its
// channel is the talkie's or a slot's, or is a call (voip_is_call()),
// which the repeater sends only to the account it calls; the speech then goes to the
// speaker's queue. While the PTT is down nothing is taken: the talkie is
// one way at a time, as a walkie-talkie is. The speaker's callsign, which
// the service wrote in from the speaker's account, is said on the console
// when they begin, HEARD VU2ESE, and when they have been quiet for
// OVER_GAP_MS, OVER VU2ESE.
//
// WHAT IS LISTENED TO
//
// The talkie is a radio like the others at my.sbitx.net (PROTOCOL.md,
// "From the radio to the service"): it allows streaming, and while somebody
// listens to it from the website the service says AUDIO ON <id> <nonce>,
// and AUDIO OFF when the last has gone. Meanwhile what the talkie hears,
// and what it says with the PTT down, goes to the service as an sBitx's
// receiver does: twenty milliseconds at a time, an RTP packet of mu-law
// between the stream's id and a tag of the "zbitx-audio-1" key, by UDP to
// the same port as VoIP's. It goes steadily, one every twenty milliseconds,
// silence between overs, for the website's player fills a gap with grain;
// service.c says TUNED <FREQ> VOIP when it begins and when FREQ moves.
//
// RECEIPTS
//
// A listener says what it hears to the speaker in a receipt
// (voip_packet.c), sent to the speaker's callsign every RECEIPT_EVERY_MS
// of an over and once as it ends: how many packets of speech came in how
// long. The speaker keeps the last of each listener's, RECEIPT_ROOM of
// them, while the PTT is down and RECEIPT_AFTER_MS after, for the last
// comes after the over; voip_heard_by() says who hears and how much got
// through, at fifty packets a second, or, the PTT down RECEIPT_STALE_MS
// with none, that nobody is heard to hear. An sBitx sends no receipts, so
// on a channel none is "no receipts", not "not heard"; a call goes only to
// a talkie, which does. None in Local, where there is no service.
//
// LOCAL
//
// With the link set to Local the same packets go to local.c instead, as
// ESP-NOW broadcasts to every talkie in hearing, and come from it: the id
// LOCAL_ID, the tag made with LOCAL_KEY, which every talkie knows, and the
// sender's callsign written in by the talkie itself. No packets of kind 0
// are sent, there being no repeater to tell. As at the repeater, the first
// to speak holds the channel: while one is heard, another's speech is
// dropped until OVER_GAP_MS after the first stops. The numbers are each
// sender's own, so they are followed from the start of each over.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>

#include "lwip/sockets.h"

#include "auth.h"
#include "console.h"
#include "contacts.h"
#include "local.h"
#include "microphone.h"
#include "power.h"
#include "ptt.h"
#include "settings.h"
#include "sha256.h"
#include "speaker.h"
#include "telephone.h"
#include "voip.h"
#include "voip_packet.h"
#include "src/gsm/gsm.h"
#include "esp_timer.h"

#define NOT_OPEN (-1)
#define TUNED_EVERY_MS 15000
#define TUNED_SOON_MS 1000
#define BUSY_SHOWN_MS 3000
#define OVER_GAP_MS 1000
#define PREROLL_FRAMES 8
#define VOX_QUIET_MS 600
#define TEXT_ROOM 48
#define TONE_STEPS 8
#define AUDIO_KEY_WORDS "zbitx-audio-1"
#define RTP_HEADER_BYTES 12
#define AUDIO_PACKET_BYTES (VOIP_STREAM_ID_BYTES + RTP_HEADER_BYTES + VOIP_SOUND_BYTES + VOIP_TAG_BYTES)
#define AUDIO_FRAME_MS 20
// frames of sound kept for the stream, against the unevenness of their coming
#define AUDIO_QUEUE 16
// fallen this far behind, the stream's clock starts again from now
#define AUDIO_BEHIND_MS 200
#define AUDIO_SSRC 0x77626974u
#define ULAW_SILENCE 0xff
#define RECEIPT_EVERY_MS 2000
#define RECEIPT_ROOM 4
#define RECEIPT_STALE_MS 5000
#define RECEIPT_AFTER_MS 3000
#define FRAME_MS 20
#define PERCENT 100

// 1 kHz at 8000 a second, about 10 dB below full scale
static const int16_t tone_steps[TONE_STEPS] = {
	0, 7071, 10000, 7071, 0, -7071, -10000, -7071
};

#define LOCAL_KEY "wifitalkie-local-1"

static const uint8_t LOCAL_ID[VOIP_STREAM_ID_BYTES] = {'W', 'T', 'L', 'O', 'C', 'A', 'L', '1'};

static int fd = NOT_OPEN;
static uint8_t id[VOIP_STREAM_ID_BYTES];
static char up_key[SHA256_HEX_ROOM];
static char down_key[SHA256_HEX_ROOM];
static uint32_t number_sent;
static uint32_t number_taken;
static int is_taken_begun;
static long tuned_ms;
static long channel_told = -1;
static uint8_t listen_told[VOIP_SOUND_BYTES];
static uint32_t hearing_room;	// voip_room_of() the speaker's, while is_hearing
static int is_tuned_begun;
static char room[TEXT_ROOM];
static int here = -1;
static char busy[TEXT_ROOM];
static long busy_ms;
static long polled_ms;
static int is_tone;
static int tone_at;
static int was_talking;
static int16_t preroll[PREROLL_FRAMES][TELEPHONE_FRAME_SAMPLES];
static int preroll_at;
static int preroll_count;
static int is_hearing;
static long heard_ms;
static long toned_ms;
static char speaker_callsign[VOIP_CALLSIGN_ROOM];
// the listener's count of the over heard, for its receipts
static unsigned window_heard;
static long window_began_ms;
// the speaker's: the last receipt of each listener, while talking
static struct voip_receipt receipts[RECEIPT_ROOM];
static long receipt_ms[RECEIPT_ROOM];
static long talk_began_ms;
static long talk_ended_ms;
static uint32_t count_sent;
static uint32_t count_heard;
static gsm encoder;
static gsm decoder;
static uint8_t gsm_out[VOIP_GSM_SOUND_BYTES];	// the frames of the packet being made
static int gsm_frames;
static long encode_most_us;
static long decode_most_us;
static uint32_t count_refused;
static uint32_t count_dropped;
static int is_audio_on;
static uint8_t audio_id[VOIP_STREAM_ID_BYTES];
static char audio_key[SHA256_HEX_ROOM];
static uint16_t audio_sequence;
static uint32_t audio_timestamp;
static long audio_due_ms;
static uint8_t audio_queue[AUDIO_QUEUE][VOIP_SOUND_BYTES];
static int audio_first;
static int audio_count;

void voip_open(const struct sockaddr_in *service, const char *id_hex, const char *nonce,
		const char *stretched) {
	voip_close();
	if (voip_id_of_hex(id_hex, id) < 0) {
		console_say("VOIP STREAM NOT UNDERSTOOD");
		return;
	}
	auth_stream_key(stretched, "zbitx-voip-up-1", nonce, up_key);
	auth_stream_key(stretched, "zbitx-voip-down-1", nonce, down_key);
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0 || connect(fd, (const struct sockaddr *)service, sizeof(*service)) < 0) {
		console_say("VOIP NO SOCKET");
		voip_close();
		return;
	}
	fcntl(fd, F_SETFL, O_NONBLOCK);
	number_sent = 0;
	is_taken_begun = 0;
	is_tuned_begun = 0;
	channel_told = -1;
	memset(listen_told, 0, sizeof(listen_told));
	console_say("VOIP STREAM OPEN");
}

// the sound asked for by the service, AUDIO ON, while somebody listens
void voip_audio_on(const char *id_hex, const char *nonce, const char *stretched, long now) {
	if (voip_id_of_hex(id_hex, audio_id) < 0) {
		console_say("AUDIO ON NOT UNDERSTOOD");
		return;
	}
	auth_stream_key(stretched, AUDIO_KEY_WORDS, nonce, audio_key);
	is_audio_on = 1;
	audio_count = 0;
	audio_due_ms = now;
	console_say("AUDIO ON: SOMEBODY IS LISTENING");
}

void voip_audio_off(void) {
	if (is_audio_on)
		console_say("AUDIO OFF");
	is_audio_on = 0;
}

int voip_audio_is_on(void) {
	return is_audio_on && fd != NOT_OPEN;
}

// twenty milliseconds heard or said, for the stream
static void audio_keep(const uint8_t *sound) {
	if (!is_audio_on)
		return;
	if (audio_count == AUDIO_QUEUE) {
		audio_first = (audio_first + 1) % AUDIO_QUEUE;
		audio_count--;
	}
	memcpy(audio_queue[(audio_first + audio_count) % AUDIO_QUEUE], sound, VOIP_SOUND_BYTES);
	audio_count++;
}

static void audio_send(const uint8_t *sound) {
	uint8_t packet[AUDIO_PACKET_BYTES];
	uint8_t hash[SHA256_BYTES];
	uint8_t *rtp = packet + VOIP_STREAM_ID_BYTES;

	audio_sequence++;
	audio_timestamp += VOIP_SOUND_BYTES;
	memcpy(packet, audio_id, VOIP_STREAM_ID_BYTES);
	rtp[0] = 0x80;
	rtp[1] = 0;	// PCMU
	rtp[2] = (uint8_t)(audio_sequence >> 8);
	rtp[3] = (uint8_t)audio_sequence;
	rtp[4] = (uint8_t)(audio_timestamp >> 24);
	rtp[5] = (uint8_t)(audio_timestamp >> 16);
	rtp[6] = (uint8_t)(audio_timestamp >> 8);
	rtp[7] = (uint8_t)audio_timestamp;
	rtp[8] = (uint8_t)(AUDIO_SSRC >> 24);
	rtp[9] = (uint8_t)(AUDIO_SSRC >> 16);
	rtp[10] = (uint8_t)(AUDIO_SSRC >> 8);
	rtp[11] = (uint8_t)AUDIO_SSRC;
	memcpy(rtp + RTP_HEADER_BYTES, sound, VOIP_SOUND_BYTES);
	hmac_sha256((const uint8_t *)audio_key, strlen(audio_key), packet,
		AUDIO_PACKET_BYTES - VOIP_TAG_BYTES, hash);
	memcpy(packet + AUDIO_PACKET_BYTES - VOIP_TAG_BYTES, hash, VOIP_TAG_BYTES);
	send(fd, packet, sizeof(packet), 0);
}

// a packet every twenty milliseconds while the sound is on: what was kept,
// or silence
static void audio_poll(long now) {
	static const uint8_t silence[VOIP_SOUND_BYTES] = {[0 ... VOIP_SOUND_BYTES - 1] = ULAW_SILENCE};

	if (!voip_audio_is_on() || settings.is_local)
		return;
	if (now - audio_due_ms > AUDIO_BEHIND_MS)
		audio_due_ms = now;
	while (now - audio_due_ms >= 0) {
		audio_due_ms += AUDIO_FRAME_MS;
		if (audio_count > 0) {
			audio_send(audio_queue[audio_first]);
			audio_first = (audio_first + 1) % AUDIO_QUEUE;
			audio_count--;
		} else {
			audio_send(silence);
		}
	}
}

void voip_close(void) {
	if (fd != NOT_OPEN)
		close(fd);
	fd = NOT_OPEN;
	room[0] = 0;
	here = -1;
	busy[0] = 0;
}

void voip_room_heard(long channel, int count) {
	char said[TEXT_ROOM];

	// the slots' counts come too, as the talkie is in their rooms
	if (channel != voip_channel_of(settings.hz))
		return;
	here = count;
	snprintf(said, sizeof(said), "%ld KHZ, %d HERE", channel, count);
	if (!strcmp(said, room))
		return;
	snprintf(room, sizeof(room), "%s", said);
	console_say("ROOM %s", room);
}

void voip_busy_heard(const char *why, long now) {
	int i;

	snprintf(busy, sizeof(busy), "%.40s", why);
	for (i = 0; busy[i] != 0; i++) {
		if (busy[i] >= 'a' && busy[i] <= 'z')
			busy[i] = (char)(busy[i] - 'a' + 'A');
	}
	busy_ms = now;
	console_say("BUSY %s", busy);
}

void voip_tone(int is_on) {
	is_tone = is_on;
}

// whether packets can go: the stream with my.sbitx.net, or Local
static int is_linked(void) {
	return settings.is_local ? local_is_open() : fd != NOT_OPEN;
}

// where speech goes: the dial, or with a contact the target, its callsign;
// 0 nowhere
static uint32_t speech_hz(void) {
	if (settings.is_local || settings.target < SETTINGS_TARGET_CONTACT)
		return settings.hz;
	return voip_call_hz(settings.contacts[settings.target - SETTINGS_TARGET_CONTACT]);
}

static void send_packet(int kind, const uint8_t *sound) {
	uint8_t packet[VOIP_PACKET_BYTES];
	uint32_t hz = kind == VOIP_KIND_SPEECH ? speech_hz() : settings.hz;

	number_sent++;
	if (settings.is_local) {
		voip_packet_make_as(packet, LOCAL_ID, LOCAL_KEY, settings.callsign, kind, settings.hz,
			number_sent, sound);
		if (local_send(packet))
			count_sent++;
		return;
	}
	voip_packet_make(packet, id, up_key, kind, hz, number_sent, sound);
	if (send(fd, packet, sizeof(packet), 0) == (ssize_t)sizeof(packet))
		count_sent++;
}

// the coders, made once, as the stream is first opened; 0 if there is no
// heap for them
static int is_coding(void) {
	if (encoder == NULL)
		encoder = gsm_create();
	if (decoder == NULL)
		decoder = gsm_create();
	return encoder != NULL && decoder != NULL;
}

// the frames made so far sent in a packet of GSM, filled out with silence
static void send_gsm(void) {
	uint8_t packet[VOIP_GSM_PACKET_BYTES];
	gsm_signal silence[TELEPHONE_FRAME_SAMPLES];

	if (gsm_frames == 0)
		return;
	memset(silence, 0, sizeof(silence));
	while (gsm_frames < VOIP_GSM_FRAMES)
		gsm_encode(encoder, silence, gsm_out + VOIP_GSM_FRAME_BYTES * gsm_frames++);
	gsm_frames = 0;
	number_sent++;
	voip_packet_make_gsm(packet, id, up_key, speech_hz(), number_sent, gsm_out);
	if (send(fd, packet, sizeof(packet), 0) == (ssize_t)sizeof(packet))
		count_sent++;
}

// a frame of the microphone's into the GSM packet being made, sent with
// its tenth
static void speak_gsm(int16_t samples[TELEPHONE_FRAME_SAMPLES]) {
	int64_t began = esp_timer_get_time();
	long took;

	gsm_encode(encoder, samples, gsm_out + VOIP_GSM_FRAME_BYTES * gsm_frames++);
	took = (long)(esp_timer_get_time() - began);
	if (took > encode_most_us)
		encode_most_us = took;
	if (gsm_frames == VOIP_GSM_FRAMES)
		send_gsm();
}

// one frame of the microphone's sent as speech, or the tone in its place
static void speak_frame(int16_t samples[TELEPHONE_FRAME_SAMPLES]) {
	uint8_t sound[TELEPHONE_FRAME_SAMPLES];
	int i;

	for (i = 0; i < TELEPHONE_FRAME_SAMPLES; i++) {
		if (is_tone) {
			samples[i] = tone_steps[tone_at];
			tone_at = (tone_at + 1) % TONE_STEPS;
		}
		sound[i] = telephone_ulaw_of(samples[i]);
	}
	if (!settings.is_local && is_coding())
		speak_gsm(samples);
	else
		send_packet(VOIP_KIND_SPEECH, sound);
	audio_keep(sound);
}

static void speak(int is_talking) {
	int16_t samples[TELEPHONE_FRAME_SAMPLES];
	int i;

	while (microphone_frame(samples)) {
		if (!is_talking) {
			memcpy(preroll[preroll_at], samples, sizeof(samples));
			preroll_at = (preroll_at + 1) % PREROLL_FRAMES;
			if (preroll_count < PREROLL_FRAMES)
				preroll_count++;
			continue;
		}
		if (!is_linked() || speech_hz() == 0)
			continue;
		if (preroll_count > 0 && ptt_is_vox()) {
			for (i = preroll_count; i > 0; i--)
				speak_frame(preroll[(preroll_at - i + PREROLL_FRAMES) % PREROLL_FRAMES]);
		}
		preroll_count = 0;
		speak_frame(samples);
	}
	if (is_talking)
		preroll_count = 0;
}

static void tell_where_tuned(long now) {
	long channel = voip_channel_of(settings.hz);
	uint8_t listening[VOIP_SOUND_BYTES];

	if (fd == NOT_OPEN || settings.hz == 0 || settings.is_local)
		return;
	voip_listen_fill(listening, settings.slot_hz, SETTINGS_SLOTS, settings.hz);
	if (is_tuned_begun && now - tuned_ms < TUNED_EVERY_MS
			&& ((channel == channel_told && !memcmp(listening, listen_told, sizeof(listening)))
				|| now - tuned_ms < TUNED_SOON_MS))
		return;
	send_packet(VOIP_KIND_TUNED, listening);
	is_tuned_begun = 1;
	tuned_ms = now;
	channel_told = channel;
	memcpy(listen_told, listening, sizeof(listen_told));
}

// the listener's receipt to the speaker, for what was heard since the
// window began, up to until; the window begins again there
static void send_receipt(long until) {
	uint8_t packet[VOIP_RECEIPT_BYTES];
	uint32_t hz = voip_call_hz(speaker_callsign);

	if (fd != NOT_OPEN && !settings.is_local && hz != 0 && window_heard > 0) {
		number_sent++;
		voip_receipt_make(packet, id, up_key, hz, number_sent, window_heard,
			(unsigned)(until - window_began_ms));
		send(fd, packet, sizeof(packet), 0);
	}
	window_heard = 0;
	window_began_ms = until;
}

// the speaker's: a listener's receipt kept, in its own place or the oldest
static void keep_receipt(const struct voip_receipt *receipt, long now) {
	int at = 0;
	int i;

	for (i = 0; i < RECEIPT_ROOM; i++) {
		if (!strcmp(receipts[i].callsign, receipt->callsign)) {
			at = i;
			break;
		}
		if (receipt_ms[i] < receipt_ms[at])
			at = i;
	}
	receipts[at] = *receipt;
	receipt_ms[at] = now;
}

static void take_receipt(const uint8_t *packet, int length, int is_talking, long now) {
	struct voip_receipt receipt;

	if (voip_receipt_open(packet, (size_t)length, id, down_key, &receipt) != VOIP_OPENED) {
		count_refused++;
		return;
	}
	if (!voip_is_ahead(is_taken_begun, number_taken, receipt.number)) {
		count_dropped++;
		return;
	}
	is_taken_begun = 1;
	number_taken = receipt.number;
	if (!is_talking && now - talk_ended_ms > RECEIPT_AFTER_MS)
		return;
	keep_receipt(&receipt, now);
	console_say("RECEIPT %s %u IN %u MS", receipt.callsign, (unsigned)receipt.heard,
		(unsigned)receipt.window_ms);
}

// the speaker's receipts forgotten as another over begins
static void forget_receipts(void) {
	memset(receipts, 0, sizeof(receipts));
	memset(receipt_ms, 0, sizeof(receipt_ms));
}

// a channel listened to: the dial's or a slot's
static int is_listened(uint32_t hz) {
	int i;

	if (voip_channel_of(hz) == voip_channel_of(settings.hz))
		return 1;
	for (i = 0; i < SETTINGS_SLOTS; i++)
		if (settings.slot_hz[i] != 0 && voip_channel_of(hz) == voip_channel_of(settings.slot_hz[i]))
			return 1;
	return 0;
}

// a packet of GSM's ten frames decoded into the speaker's queue, and the
// website's listeners'
static void play_gsm(const uint8_t *frames, long now) {
	gsm_signal samples[TELEPHONE_FRAME_SAMPLES];
	uint8_t ulaw[TELEPHONE_FRAME_SAMPLES];
	int64_t began = esp_timer_get_time();
	long took;
	int n;
	int i;

	speaker_gsm(1);
	for (n = 0; n < VOIP_GSM_FRAMES; n++) {
		if (gsm_decode(decoder, (gsm_byte *)frames + VOIP_GSM_FRAME_BYTES * n, samples) != 0)
			memset(samples, 0, sizeof(samples));
		for (i = 0; i < TELEPHONE_FRAME_SAMPLES; i++)
			ulaw[i] = telephone_ulaw_of(samples[i]);
		speaker_take(ulaw, now);
		audio_keep(ulaw);
	}
	took = (long)(esp_timer_get_time() - began);
	if (took > decode_most_us)
		decode_most_us = took;
}

static void take(const uint8_t *packet, int length, int is_talking, long now) {
	struct voip_heard heard;

	if (voip_packet_open(packet, (size_t)length, id, down_key, &heard) != VOIP_OPENED) {
		count_refused++;
		return;
	}
	if (!voip_is_ahead(is_taken_begun, number_taken, heard.number)) {
		count_dropped++;
		return;
	}
	is_taken_begun = 1;
	number_taken = heard.number;
	if ((!voip_is_call(heard.hz) && !is_listened(heard.hz)) || is_talking
			|| !contacts_is_heard(&settings, heard.callsign, voip_is_call(heard.hz))
			|| (is_hearing && voip_room_of(heard.hz) != hearing_room)) {
		count_dropped++;
		return;
	}
	// private speech: no passphrases yet to open it with
	if ((heard.codec & VOIP_PRIVATE) || (heard.codec == VOIP_CODEC_GSM && !is_coding())) {
		count_dropped++;
		return;
	}
	hearing_room = voip_room_of(heard.hz);
	count_heard++;
	power_wake(now);
	if (heard.codec == VOIP_CODEC_GSM) {
		play_gsm(heard.sound, now);
	} else {
		speaker_gsm(0);
		speaker_take(heard.sound, now);
		audio_keep(heard.sound);
	}
	if (!is_hearing || strcmp(heard.callsign, speaker_callsign)) {
		if (is_hearing)
			send_receipt(heard_ms + FRAME_MS);
		snprintf(speaker_callsign, sizeof(speaker_callsign), "%s", heard.callsign);
		if (voip_is_call(heard.hz))
			console_say("HEARD %s, A CALL", speaker_callsign);
		else
			console_say("HEARD %s ON %ld KHZ", speaker_callsign, voip_channel_of(heard.hz));
		window_heard = 0;
		window_began_ms = now;
	}
	window_heard += heard.codec == VOIP_CODEC_GSM ? VOIP_GSM_FRAMES : 1;
	is_hearing = 1;
	heard_ms = now;
	if (now - window_began_ms + FRAME_MS >= RECEIPT_EVERY_MS)
		send_receipt(now + FRAME_MS);
}

// a packet from another talkie in Local: taken as one from the repeater,
// but the first heard holds the channel, and each sender's numbers are
// followed from the start of its over
static void take_local(const uint8_t *packet, int is_talking, long now) {
	struct voip_heard heard;

	if (voip_packet_open(packet, VOIP_PACKET_BYTES, LOCAL_ID, LOCAL_KEY, &heard) != VOIP_OPENED) {
		count_refused++;
		return;
	}
	if (voip_channel_of(heard.hz) != voip_channel_of(settings.hz) || is_talking) {
		count_dropped++;
		return;
	}
	if (is_hearing && strcmp(heard.callsign, speaker_callsign)) {
		count_dropped++;
		return;
	}
	if (!is_hearing)
		is_taken_begun = 0;
	if (!voip_is_ahead(is_taken_begun, number_taken, heard.number)) {
		count_dropped++;
		return;
	}
	is_taken_begun = 1;
	number_taken = heard.number;
	count_heard++;
	power_wake(now);
	speaker_take(heard.sound, now);
	audio_keep(heard.sound);
	if (!is_hearing) {
		snprintf(speaker_callsign, sizeof(speaker_callsign), "%s", heard.callsign);
		console_say("HEARD %s", speaker_callsign);
	}
	is_hearing = 1;
	heard_ms = now;
}

void voip_poll(long now) {
	uint8_t packet[VOIP_PACKET_MOST + 1];
	int is_talking = ptt_is_down();
	int got;

	polled_ms = now;
	if (speaker_is_toning())
		toned_ms = now;
	microphone_vox_hold(is_hearing || now - heard_ms < VOX_QUIET_MS || now - toned_ms < VOX_QUIET_MS);
	if (is_talking != was_talking) {
		was_talking = is_talking;
		speaker_mute(is_talking);
		if (is_talking) {
			forget_receipts();
			talk_began_ms = now;
			gsm_frames = 0;
		} else {
			talk_ended_ms = now;
			if (fd != NOT_OPEN && !settings.is_local)
				send_gsm();
		}
		if (is_talking && !is_linked())
			console_say("PTT: NOT ONLINE, NOTHING IS SENT");
		if (is_talking && settings.is_local && settings.callsign[0] == 0)
			console_say("PTT: LOCAL, BUT NO CALLSIGN SET");
		if (is_talking && settings.hz == 0)
			console_say("PTT: SET FREQ FIRST");
	}
	speak(is_talking);
	tell_where_tuned(now);
	while (fd != NOT_OPEN && (got = recv(fd, packet, sizeof(packet), 0)) > 0) {
		if (got == VOIP_RECEIPT_BYTES)
			take_receipt(packet, got, is_talking, now);
		else
			take(packet, got, is_talking, now);
	}
	while (settings.is_local && local_take(packet))
		take_local(packet, is_talking, now);
	if (is_hearing && now - heard_ms > OVER_GAP_MS) {
		send_receipt(heard_ms + FRAME_MS);
		is_hearing = 0;
		console_say("OVER %s", speaker_callsign);
	}
	audio_poll(now);
	ptt_lamp(is_talking || is_hearing);
}

void voip_describe(char *text, int room_size) {
	if (settings.is_local) {
		if (local_is_open())
			snprintf(text, room_size, "LOCAL ON CHANNEL %d", LOCAL_CHANNEL);
		else
			snprintf(text, room_size, "LOCAL, NOT STARTED");
		return;
	}
	if (fd == NOT_OPEN) {
		snprintf(text, room_size, "NO STREAM");
		return;
	}
	if (busy[0] != 0 && polled_ms - busy_ms < BUSY_SHOWN_MS) {
		snprintf(text, room_size, "BUSY %s", busy);
		return;
	}
	if (room[0] != 0) {
		snprintf(text, room_size, "%s", room);
		return;
	}
	snprintf(text, room_size, "ONLINE");
}

// how many are in the room, as the service last said, or -1 not knowing
int voip_here(void) {
	return here;
}

// whether my.sbitx.net said the room was busy, a moment ago, and why
int voip_busy(char *why, int room_size) {
	snprintf(why, room_size, "%s", busy);
	return busy[0] != 0 && polled_ms - busy_ms < BUSY_SHOWN_MS;
}

// whether an over is being heard, and whose
int voip_hearing(char *callsign, int room_size) {
	snprintf(callsign, room_size, "%s", speaker_callsign);
	return is_hearing;
}

// the slot whose room is heard, 0 to SETTINGS_SLOTS - 1; -1 for a call, or
// the dial off the slots, or nothing heard
int voip_hearing_slot(void) {
	int i;

	if (!is_hearing || voip_is_call(hearing_room))
		return -1;
	for (i = 0; i < SETTINGS_SLOTS; i++)
		if (settings.slot_hz[i] != 0 && (uint32_t)voip_channel_of(settings.slot_hz[i]) == hearing_room)
			return i;
	return -1;
}

// while talking and a moment after, who hears and how much got through:
// 0 with nothing to say yet
int voip_heard_by(char *text, int room_size) {
	int is_talking = ptt_is_down();
	int count = 0;
	int last = 0;
	unsigned percent;
	int i;

	if (settings.is_local || fd == NOT_OPEN || talk_began_ms == 0
			|| (!is_talking && polled_ms - talk_ended_ms > RECEIPT_AFTER_MS))
		return 0;
	for (i = 0; i < RECEIPT_ROOM; i++) {
		if (receipts[i].callsign[0] != 0 && polled_ms - receipt_ms[i] <= RECEIPT_STALE_MS) {
			count++;
			last = i;
		}
	}
	if (count == 1) {
		percent = receipts[last].window_ms == 0 ? PERCENT
			: (unsigned)receipts[last].heard * FRAME_MS * PERCENT / receipts[last].window_ms;
		snprintf(text, room_size, "Heard by %s %u%%", receipts[last].callsign,
			percent > PERCENT ? PERCENT : percent);
	} else if (count > 1) {
		snprintf(text, room_size, "Heard by %d", count);
	} else if (is_talking && polled_ms - talk_began_ms >= RECEIPT_STALE_MS) {
		snprintf(text, room_size, settings.target >= SETTINGS_TARGET_CONTACT ? "Not heard" : "No receipts");
	} else {
		return 0;
	}
	return 1;
}

void voip_counts(char *text, int room_size) {
	snprintf(text, room_size, "SENT %u HEARD %u REFUSED %u DROPPED %u, GSM MOST %ld US A FRAME, %ld A PACKET",
		(unsigned)count_sent, (unsigned)count_heard, (unsigned)count_refused,
		(unsigned)count_dropped, encode_most_us, decode_most_us);
}
