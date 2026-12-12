// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// test_units.c — the talkie's code that knows nothing of the ESP32, tried on
// this computer: mu-law, the filters, the duty, the keys, the dial, the text entry, the letters halved, the networks remembered, the speech's
// high-pass and gate, the cookie and the stretch.
//
//     make check
//
// The stretch done a few rounds at a time must come out as sha256.c's
// pbkdf2_sha256_hex(), which zbitxre's daemon and tests already trust; the
// filters must pass speech at its level and keep what lies above 4 kHz
// down. tests/test_service.py tries the packets against the service's own
// code. Each failure prints a line; the exit status is the number of them.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../wifitalkie/auth.h"
#include "../wifitalkie/battery.h"
#include "../wifitalkie/button.h"
#include "../wifitalkie/dial.h"
#include "../wifitalkie/entry.h"
#include "../wifitalkie/morse.h"
#include "../wifitalkie/text.h"
#include "../wifitalkie/contacts.h"
#include "../wifitalkie/known.h"
#include "../wifitalkie/playback.h"
#include "../wifitalkie/settings.h"
#include "../wifitalkie/speech.h"
#include "../wifitalkie/vox.h"
#include "../wifitalkie/telephone.h"
#include "../wifitalkie/voip_packet.h"
#include "../wifitalkie/src/gsm/gsm.h"

#define SETTLE_SAMPLES 200
#define MEASURE_SAMPLES 1600
#define TEST_AMPLITUDE 10000.0
#define PASS_HZ 1000.0
#define STOP_HZ 5000.0
#define PASS_TOLERANCE_DB 1.0
#define STOP_LEAST_DB 30.0
#define STEP_ROUNDS 777
#define PLAYBACK_SETTLE_SAMPLES 2000
#define PLAYBACK_MEASURE_SAMPLES 62500
#define HIGH_PASS_HZ 3000.0
#define IMAGE_LEAST_DB 50.0
#define SPEECH_TAPS 255
#define QUIET_LEVEL (12.0 * 256.0)
#define SHAPING_LEAST_DB 20.0
#define HUM_HZ 50.0
#define HUM_LEAST_DB 25.0
#define SPEECH_RATE 8000
#define NOISE_SIZE 30
#define VOICE_SIZE 3000.0
#define QUIET_VOICE_SIZE 120.0
#define GATE_SETTLE_MS 20
#define GATE_LEARN_MS 1000
#define BOUNCE_MS 16
#define KEY_HELD_TRY_MS 3000
#define KEY_SHORT_MS 200

static int failures;

static void expect(int is_true, const char *what) {
	if (is_true)
		return;
	printf("FAIL: %s\n", what);
	failures++;
}

// the size of one frequency in a run of samples, by Goertzel's recurrence
static double size_at(const double *samples, int count, double hz, double rate) {
	double w = 2.0 * M_PI * hz / rate;
	double c = 2.0 * cos(w);
	double s1 = 0;
	double s2 = 0;
	double s;
	int i;

	for (i = 0; i < count; i++) {
		s = samples[i] + c * s1 - s2;
		s2 = s1;
		s1 = s;
	}
	return 2.0 * sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / count;
}

static double decibels(double ratio) {
	return 20.0 * log10(ratio);
}

static void test_ulaw(void) {
	int code;
	int is_round = 1;

	expect(telephone_ulaw_of(0) == 0xff, "mu-law of 0 is 0xff");
	expect(telephone_ulaw_of(32767) == 0x80, "mu-law of the most is 0x80");
	expect(telephone_ulaw_of(-32767) == 0x00, "mu-law of the least is 0x00");
	for (code = 0; code < 256; code++) {
		// 0x7f is the negative zero, which comes back as 0xff
		if (code == 0x7f)
			continue;
		if (telephone_ulaw_of(telephone_linear_of((uint8_t)code)) != code)
			is_round = 0;
	}
	expect(is_round, "every mu-law code comes back as itself");
}

static double down_size(double hz, double at_hz) {
	struct telephone_down d;
	double kept[MEASURE_SAMPLES];
	int16_t out;
	int made = 0;
	int i;

	telephone_down_begin(&d);
	for (i = 0; made < SETTLE_SAMPLES + MEASURE_SAMPLES; i++) {
		if (!telephone_down_take(&d, (int16_t)lrint(TEST_AMPLITUDE * sin(2.0 * M_PI * hz * i / DOUBLE_RATE_HZ)), &out))
			continue;
		if (made >= SETTLE_SAMPLES)
			kept[made - SETTLE_SAMPLES] = out;
		made++;
	}
	return size_at(kept, MEASURE_SAMPLES, at_hz, TELEPHONE_RATE_HZ);
}

static void test_down(void) {
	double passed = down_size(PASS_HZ, PASS_HZ);
	double folded = down_size(STOP_HZ, TELEPHONE_RATE_HZ - STOP_HZ);

	printf("down: 1 kHz at %+.2f dB, 5 kHz folded to 3 kHz at %+.1f dB\n",
		decibels(passed / TEST_AMPLITUDE), decibels(folded / TEST_AMPLITUDE));
	expect(fabs(decibels(passed / TEST_AMPLITUDE)) < PASS_TOLERANCE_DB, "down passes 1 kHz at its level");
	expect(decibels(folded / TEST_AMPLITUDE) < -STOP_LEAST_DB, "down keeps 5 kHz from folding");
}

// a tone at 8000 a second, made 62500 by playback.c, its level and the
// size of its image at the telephone's rate less it
static void playback_sizes(double hz, double *passed, double *image) {
	struct playback p;
	static double kept[PLAYBACK_MEASURE_SAMPLES];
	uint32_t step = (uint32_t)((uint64_t)PLAYBACK_ONE * TELEPHONE_RATE_HZ / PLAYBACK_RATE_HZ);
	double off = (double)step * PLAYBACK_RATE_HZ / PLAYBACK_ONE / TELEPHONE_RATE_HZ;
	int pushed = 0;
	int made;

	playback_begin(&p);
	for (made = 0; made < PLAYBACK_SETTLE_SAMPLES + PLAYBACK_MEASURE_SAMPLES; made++) {
		while (playback_wants(&p)) {
			playback_push(&p, (int16_t)lrint(TEST_AMPLITUDE * sin(2.0 * M_PI * hz * pushed / TELEPHONE_RATE_HZ)));
			pushed++;
		}
		if (made >= PLAYBACK_SETTLE_SAMPLES)
			kept[made - PLAYBACK_SETTLE_SAMPLES] = playback_make(&p, step);
		else
			playback_make(&p, step);
	}
	// step is rounded, so the tone comes out a hair off its frequency
	*passed = size_at(kept, PLAYBACK_MEASURE_SAMPLES, hz * off, PLAYBACK_RATE_HZ);
	*image = size_at(kept, PLAYBACK_MEASURE_SAMPLES, (TELEPHONE_RATE_HZ - hz) * off, PLAYBACK_RATE_HZ);
}

static void test_playback(void) {
	double passed;
	double image;
	double high;
	double high_image;

	playback_sizes(PASS_HZ, &passed, &image);
	playback_sizes(HIGH_PASS_HZ, &high, &high_image);
	printf("playback: 1 kHz at %+.2f dB, its image at 7 kHz at %+.1f dB; 3 kHz at %+.2f dB, its image at 5 kHz at %+.1f dB\n",
		decibels(passed / TEST_AMPLITUDE), decibels(image / TEST_AMPLITUDE),
		decibels(high / TEST_AMPLITUDE), decibels(high_image / TEST_AMPLITUDE));
	expect(fabs(decibels(passed / TEST_AMPLITUDE)) < PASS_TOLERANCE_DB, "playback passes 1 kHz at its level");
	expect(fabs(decibels(high / TEST_AMPLITUDE)) < PASS_TOLERANCE_DB, "playback passes 3 kHz at its level");
	expect(decibels(image / TEST_AMPLITUDE) < -IMAGE_LEAST_DB, "playback keeps the image at 7 kHz down");
	expect(decibels(high_image / TEST_AMPLITUDE) < -IMAGE_LEAST_DB, "playback keeps the image at 5 kHz down");
}

// the power below 4 kHz of a run of errors, by a long windowed sinc in
// floating point
static double speech_power(const double *errors, int count) {
	double shape[SPEECH_TAPS];
	double wide = 2.0 * (TELEPHONE_RATE_HZ / 2) / PLAYBACK_RATE_HZ;
	double centre = (SPEECH_TAPS - 1) / 2.0;
	double power = 0;
	double sum;
	double x;
	int i;
	int tap;

	for (tap = 0; tap < SPEECH_TAPS; tap++) {
		x = tap - centre;
		if (x == 0)
			shape[tap] = wide;
		else
			shape[tap] = sin(M_PI * wide * x) / (M_PI * x);
		shape[tap] *= 0.54 - 0.46 * cos(2.0 * M_PI * tap / (SPEECH_TAPS - 1));
	}
	for (i = SPEECH_TAPS; i < count; i++) {
		sum = 0;
		for (tap = 0; tap < SPEECH_TAPS; tap++)
			sum += shape[tap] * errors[i - tap];
		power += sum * sum;
	}
	return power / (count - SPEECH_TAPS);
}

// a quiet tone, as VOL 10 makes it, rounded to steps of duty plainly and by
// playback_duty(): the latter's error must be far less below 4 kHz
static void test_duty(void) {
	struct playback p;
	static double shaped[PLAYBACK_MEASURE_SAMPLES];
	static double plain[PLAYBACK_MEASURE_SAMPLES];
	double level;
	double gain;
	int duty;
	int i;

	playback_begin(&p);
	for (i = 0; i < PLAYBACK_MEASURE_SAMPLES; i++) {
		level = QUIET_LEVEL * sin(2.0 * M_PI * PASS_HZ * i / PLAYBACK_RATE_HZ);
		duty = playback_duty(&p, (int32_t)lrint(level)) - PLAYBACK_DUTY_MIDDLE;
		shaped[i] = duty * 256.0 - level;
		plain[i] = floor(level / 256.0 + 0.5) * 256.0 - level;
	}
	gain = 10.0 * log10(speech_power(plain, PLAYBACK_MEASURE_SAMPLES) / speech_power(shaped, PLAYBACK_MEASURE_SAMPLES));
	printf("duty: the rounding's error below 4 kHz is %.1f dB less than plain rounding's\n", gain);
	expect(gain > SHAPING_LEAST_DB, "the duty's rounding error is pushed above the speech");
}

// a key's level held from one millisecond to another: how many things it
// said, and the last
static int button_run(struct button *b, int is_pressed, long from, long to, int *last) {
	int count = 0;
	int what;
	long now;

	*last = BUTTON_NOTHING;
	for (now = from; now < to; now++) {
		what = button_step(b, is_pressed, now);
		if (what == BUTTON_NOTHING)
			continue;
		*last = what;
		count++;
	}
	return count;
}

static void test_buttons(void) {
	struct button b;
	int last;
	int count;
	long at;

	button_begin(&b, BUTTON_PLAIN);
	count = 0;
	for (at = 0; at < BOUNCE_MS; at += 2)
		count += button_run(&b, (int)(at / 2 % 2), at, at + 2, &last);
	expect(count == 0, "a key bouncing says nothing");
	count = button_run(&b, 1, BOUNCE_MS, BOUNCE_MS + KEY_HELD_TRY_MS, &last);
	expect(count == 1 && last == BUTTON_PRESSED, "a plain key held says pressed once");
	count = button_run(&b, 0, BOUNCE_MS + KEY_HELD_TRY_MS, BOUNCE_MS + 2 * KEY_HELD_TRY_MS, &last);
	expect(count == 0, "a plain key let go says nothing");

	button_begin(&b, BUTTON_REPEATING);
	count = button_run(&b, 1, 0, BUTTON_DEBOUNCE_MS + BUTTON_REPEAT_AFTER_MS + 2 * BUTTON_REPEAT_EVERY_MS + 1, &last);
	expect(count == 4 && last == BUTTON_REPEATED, "a repeating key held says pressed, then repeats");

	button_begin(&b, BUTTON_HOLDING);
	count = button_run(&b, 1, 0, KEY_SHORT_MS, &last);
	expect(count == 0, "a holding key says nothing going down");
	count = button_run(&b, 0, KEY_SHORT_MS, 2 * KEY_SHORT_MS, &last);
	expect(count == 1 && last == BUTTON_PRESSED, "a holding key let go soon says pressed");
	count = button_run(&b, 1, 2 * KEY_SHORT_MS, 2 * KEY_SHORT_MS + KEY_HELD_TRY_MS, &last);
	expect(count == 1 && last == BUTTON_HELD, "a holding key held says held once");
	count = button_run(&b, 0, 2 * KEY_SHORT_MS + KEY_HELD_TRY_MS, 3 * KEY_SHORT_MS + KEY_HELD_TRY_MS, &last);
	expect(count == 0, "a holding key let go after held says nothing");
	button_begin(&b, BUTTON_HOLDING_REPEATING);
	count = button_run(&b, 1, 0, BUTTON_DEBOUNCE_MS + BUTTON_HELD_MS + 2 * BUTTON_HELD_EVERY_MS + 1, &last);
	expect(count == 3 && last == BUTTON_REPEATED, "a holding, repeating key held says held, then repeats");
	count = button_run(&b, 0, BUTTON_DEBOUNCE_MS + BUTTON_HELD_MS + 2 * BUTTON_HELD_EVERY_MS + 1,
		3 * BUTTON_HELD_MS, &last);
	expect(count == 0, "a holding, repeating key let go after held says nothing");

	button_begin(&b, BUTTON_REPEATING);
	button_run(&b, 1, 0, BUTTON_FAST_AFTER_MS, &last);
	count = button_run(&b, 1, BUTTON_FAST_AFTER_MS, BUTTON_FAST_AFTER_MS + BUTTON_REPEAT_EVERY_MS, &last);
	expect(count >= BUTTON_REPEAT_EVERY_MS / BUTTON_FAST_EVERY_MS - 1, "a repeating key held long repeats faster");
	printf("buttons: debounce, repeat, press and hold as they should\n");
}

// a tone's level through the high-pass, in dB
static double high_pass_db(double hz) {
	struct speech s;
	double sum = 0;
	int16_t out;
	int i;

	speech_begin(&s, SPEECH_RATE);
	for (i = 0; i < SETTLE_SAMPLES + MEASURE_SAMPLES; i++) {
		out = speech_high_pass(&s, (int16_t)lrint(TEST_AMPLITUDE * sin(2 * M_PI * hz * i / SPEECH_RATE)));
		if (i >= SETTLE_SAMPLES)
			sum += (double)out * out;
	}
	return 20 * log10(sqrt(sum / MEASURE_SAMPLES) / (TEST_AMPLITUDE / sqrt(2)));
}

static int16_t noise_sample(void) {
	static uint32_t next = 1;

	next = next * 1103515245 + 12345;
	return (int16_t)((int)(next >> 16) % (2 * NOISE_SIZE + 1) - NOISE_SIZE);
}

// the largest sample out of the gate over ms milliseconds of noise, with a
// tone of voice_size on it, and the mean size of what came out
static int gate_run(struct speech *s, double voice_size, int ms, double *mean_size) {
	int largest = 0;
	double sum = 0;
	int16_t out;
	int count = ms * SPEECH_RATE / 1000;
	int i;

	for (i = 0; i < count; i++) {
		out = speech_gate(s, (int16_t)(noise_sample() + lrint(voice_size * sin(2 * M_PI * PASS_HZ * i / SPEECH_RATE))), SPEECH_RATE);
		if (abs(out) > largest)
			largest = abs(out);
		sum += abs(out);
	}
	if (mean_size)
		*mean_size = sum / count;
	return largest;
}

// the largest of a voice's first cycle out of the gate, the gate shut when
// it began
static int gate_onset(struct speech *s) {
	int largest = 0;
	int16_t out;
	int i;

	for (i = 0; i < SPEECH_AHEAD_SAMPLES + SPEECH_RATE / (int)PASS_HZ; i++) {
		out = speech_gate(s, (int16_t)(noise_sample() + lrint(VOICE_SIZE * sin(2 * M_PI * PASS_HZ * i / SPEECH_RATE))), SPEECH_RATE);
		if (i >= SPEECH_AHEAD_SAMPLES && abs(out) > largest)
			largest = abs(out);
	}
	return largest;
}

static void test_dial(void) {
	expect(dial_step(21080000, 1, 0) == 21081000, "the dial steps up a kilohertz");
	expect(dial_step(21080000, 0, 0) == 21079000, "the dial steps down a kilohertz");
	expect(dial_step(7074500, 1, 0) == 7075000 && dial_step(7074500, 0, 0) == 7074000,
		"a channel off the kilohertz comes onto it");
	expect(dial_step(21083000, 1, DIAL_TENS_AFTER_MS) == 21090000, "held, the dial steps ten kilohertz, on round ones");
	expect(dial_step(21083000, 0, DIAL_HUNDREDS_AFTER_MS) == 21000000, "held longer, a hundred");
	expect(dial_step(DIAL_LEAST_HZ, 0, 0) == DIAL_LEAST_HZ, "the dial stops at its bottom");
	expect(dial_step(DIAL_MOST_HZ, 1, DIAL_HUNDREDS_AFTER_MS) == DIAL_MOST_HZ, "the dial stops at its top");
	printf("dial: kilohertz steps, faster held, and its ends\n");
}

static void test_entry(void) {
	struct entry e;
	int i;

	entry_begin(&e, ENTRY_CALLSIGN, "", SETTINGS_CALLSIGN_ROOM - 1);
	expect(entry_around(&e, 0) == 'A' && entry_around(&e, -1) == '/' && entry_around(&e, 1) == 'B',
		"the entry starts at the set's first, its neighbours round it");
	entry_scroll(&e, 0);
	expect(entry_around(&e, 0) == '/', "scrolling down from the first goes round to the last");
	entry_scroll(&e, 1);
	entry_scroll(&e, 1);
	entry_add(&e);
	for (i = 0; i < 21; i++)
		entry_scroll(&e, 1);
	entry_add(&e);
	expect(!strcmp(e.text, "BW"), "characters are added as chosen");
	entry_delete(&e);
	expect(!strcmp(e.text, "B"), "the last is taken off");
	expect(entry_delete(&e) && !entry_delete(&e) && e.text[0] == 0, "an empty text stays empty");
	entry_begin(&e, ENTRY_ANY, "VU2ESE", 8);
	expect(e.length == 6 && entry_around(&e, 0) == 'a', "an entry begins with the text it is given");
	entry_add(&e);
	entry_add(&e);
	expect(!entry_add(&e) && !strcmp(e.text, "VU2ESEaa"), "the text stops at its most");
	expect((int)strlen(ENTRY_ANY) == '~' - ' ' + 1, "the whole set is all of printable ASCII");
	printf("entry: scrolled round, added, taken off, kept to its length\n");
}

static void test_keyboard(void) {
	struct entry e;
	int layer, i;
	char seen[128] = {0};

	for (layer = 0; layer < ENTRY_LAYERS; layer++) {
		expect((int)strlen(entry_keyboard(layer)) == ENTRY_KEYS, "each layer has all its keys");
		for (i = 0; i < ENTRY_KEYS; i++)
			seen[(int)entry_keyboard(layer)[i]] = 1;
	}
	for (i = ' '; i <= '~'; i++)
		expect(seen[i], "every printable character is on a layer");
	entry_begin(&e, ENTRY_ANY, "", 8);
	expect(entry_key(&e) == 'a', "the keyboard starts at a");
	entry_key_move(&e, -1);
	expect(entry_key_at(&e, e.key_at) == ' ' && e.key_at == 3 * ENTRY_KEYS - 1,
		"back from the first goes round to the symbols' last");
	entry_key_move(&e, 1);
	for (i = 0; i < ENTRY_KEYBOARD_ACROSS; i++)
		entry_key_move(&e, 1);
	expect(entry_key(&e) == 'l', "on from a row's end to the next row's start");
	e.key_at = ENTRY_KEYS - 1;
	entry_key_move(&e, 1);
	expect(entry_key(&e) == 'A', "on from the small letters' last to the capitals' first");
	expect(entry_key_take(&e) && !strcmp(e.text, "A"), "the chosen is typed");
	e.key_at = 2 * ENTRY_KEYS + 2;
	expect(entry_key_take(&e) && !strcmp(e.text, "A#"), "a symbol typed");
	expect(entry_delete(&e) && !strcmp(e.text, "A"), "and taken off");
	entry_begin(&e, ENTRY_CALLSIGN, "", SETTINGS_CALLSIGN_ROOM - 1);
	expect(!entry_layer_is_open(&e, ENTRY_LOWER) && entry_layer_is_open(&e, ENTRY_UPPER)
		&& !entry_layer_is_open(&e, ENTRY_SYMBOLS), "a callsign's is all on the capitals");
	expect(entry_key(&e) == 'A', "a callsign starts at A");
	e.key_at = ENTRY_KEYS + 2 * ENTRY_KEYBOARD_ACROSS + 3;	/* Z */
	entry_key_move(&e, 1);
	expect(entry_key(&e) == '/', "the space, stop, comma and dash are passed over");
	e.key_at = ENTRY_KEYS + ENTRY_KEYS - 2;	/* 9 */
	entry_key_move(&e, 1);
	expect(entry_key(&e) == 'A', "on past a callsign's last goes round to A");
	entry_key_move(&e, -1);
	expect(entry_key(&e) == '9', "and back");
	printf("entry: the keyboard's three layers as one strip, a callsign's on the capitals\n");
}

#define KEYED_WPM 12
#define KEYED_UNIT_MS (MORSE_MS_A_WPM / KEYED_WPM)
#define KEYED_TURN_MS 5

// the paddles held as they are from *now for ms, a turn at a time; what
// the keyer said last that was not MORSE_NOTHING, the code keyed so far
// in *code if it is given, the letter in *letter
static int keyed_for(struct morse *m, int is_dit, int is_dah, long *now, long ms, char *letter) {
	long until = *now + ms;
	int said = MORSE_NOTHING;
	int got;

	for (; *now < until; *now += KEYED_TURN_MS) {
		got = morse_keys(m, is_dit, is_dah, *now, letter);
		if (got != MORSE_NOTHING)
			said = got;
	}
	return said;
}

// code tapped an element at a time, each let go of at once; the letter
// taken at the gap after, 0 for none
static char tapped(const char *code) {
	struct morse m;
	long now = 1000;
	char letter = 0;

	morse_begin(&m, KEYED_WPM);
	for (; *code; code++) {
		keyed_for(&m, *code == '.', *code == '-', &now, KEYED_TURN_MS, &letter);
		keyed_for(&m, 0, 0, &now, ((*code == '.' ? MORSE_DIT_UNITS : MORSE_DAH_UNITS) + 1) * KEYED_UNIT_MS, &letter);
	}
	if (keyed_for(&m, 0, 0, &now, KEYED_UNIT_MS * MORSE_LETTER_UNITS, &letter) != MORSE_LETTER)
		return 0;
	return letter;
}

// the paddles held for tenths of a unit and let go; the elements keyed,
// in code
static void held(struct morse *m, int is_dit, int is_dah, int tenths, char *code, int room) {
	long now = 1000;
	long until = now + (long)tenths * KEYED_UNIT_MS / 10 + 6 * KEYED_UNIT_MS;
	char letter;
	int n = 0;
	int said;

	morse_begin(m, KEYED_WPM);
	for (; now < until; now += KEYED_TURN_MS) {
		int is_down = now < 1000 + (long)tenths * KEYED_UNIT_MS / 10;

		said = morse_keys(m, is_down && is_dit, is_down && is_dah, now, &letter);
		if ((said == MORSE_DIT || said == MORSE_DAH) && n < room - 1)
			code[n++] = said == MORSE_DIT ? '.' : '-';
	}
	code[n] = 0;
}

static void test_morse(void) {
	const char *every = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/?.,-=+@";
	struct morse m;
	char code[MORSE_MOST + 1];
	long now = 1000;
	char letter = 0;
	const char *c;
	int ok = 1;

	for (c = every; *c; c++)
		if (tapped(morse_code_of(*c)) != *c)
			ok = 0;
	expect(ok, "every character, tapped, is taken");
	expect(morse_letter_of("......") == 0, "a code that is none is no character");
	held(&m, 1, 0, 65, code, sizeof(code));
	expect(!strcmp(code, "...."), "the dit paddle held keys dits, a space between each");
	{
		morse_begin(&m, 12);
		now = 1000;
		keyed_for(&m, 1, 0, &now, 150, &letter);
		expect(keyed_for(&m, 0, 0, &now, 400, &letter) == MORSE_LETTER && letter == 'E',
			"a press let go within the dit and its space is E");
		expect(keyed_for(&m, 0, 0, &now, 500, &letter) == MORSE_WORD,
			"the gap between words after it");
		expect(keyed_for(&m, 0, 0, &now, 2000, &letter) == MORSE_NOTHING, "and only once");
		{
			long began[3];
			int n = 0;

			morse_begin(&m, 12);
			for (now = 1000; now < 1550; now += KEYED_TURN_MS)
				if (morse_keys(&m, 1, 0, now, &letter) == MORSE_DIT && n < 3)
					began[n++] = now;
			expect(n == 3 && began[1] - began[0] == 200 && began[2] - began[1] == 200,
				"dits held come evenly, a unit's space between each");
		}
		// 2, ..---, each key let go 50 ms after the next is pressed
		morse_begin(&m, 12);
		now = 1000;
		keyed_for(&m, 1, 0, &now, 200, &letter);
		keyed_for(&m, 0, 0, &now, 50, &letter);
		keyed_for(&m, 1, 0, &now, 150, &letter);
		keyed_for(&m, 1, 1, &now, 50, &letter);
		keyed_for(&m, 0, 1, &now, 1050, &letter);
		expect(keyed_for(&m, 0, 0, &now, 500, &letter) == MORSE_LETTER && letter == '2',
			"..--- rolled from one key to the other, held, is 2");
		now = 1000;
	}
	held(&m, 0, 1, 45, code, sizeof(code));
	expect(!strcmp(code, "--"), "the dah paddle held keys dahs");
	held(&m, 1, 1, 25, code, sizeof(code));
	expect(!strcmp(code, ".-"), "squeezed, dit and dah in turn; let go, no more than the one keying");
	held(&m, 1, 1, 85, code, sizeof(code));
	expect(!strcmp(code, ".-.-"), "squeezed longer, they go on in turn");
	morse_begin(&m, KEYED_WPM);
	keyed_for(&m, 0, 1, &now, KEYED_TURN_MS, &letter);
	keyed_for(&m, 1, 0, &now, KEYED_TURN_MS, &letter);
	keyed_for(&m, 0, 0, &now, 6 * KEYED_UNIT_MS, &letter);
	expect(!strcmp(m.code, "-."), "a dit pressed during a dah is kept and keyed after it");
	morse_begin(&m, KEYED_WPM);
	expect(keyed_for(&m, 1, 0, &now, KEYED_TURN_MS, &letter) == MORSE_DIT, "an element is said as it begins");
	expect(keyed_for(&m, 0, 0, &now, KEYED_UNIT_MS * 2, &letter) == MORSE_NOTHING,
		"not taken before the gap between letters");
	expect(keyed_for(&m, 0, 0, &now, KEYED_UNIT_MS * 2, &letter) == MORSE_LETTER && letter == 'E',
		"taken at the gap");
	{
		char got[4] = {0};
		int n = 0;
		long at;
		long pressed[] = {0, 2, 4, 8};
		int i;

		// SE: three dits, a unit's space each, three units' silence, a dit
		morse_begin(&m, KEYED_WPM);
		for (at = 0; at < 14 * KEYED_UNIT_MS; at += KEYED_TURN_MS) {
			int down = 0;

			for (i = 0; i < 4; i++)
				if (at >= pressed[i] * KEYED_UNIT_MS && at < pressed[i] * KEYED_UNIT_MS + KEYED_UNIT_MS / 2)
					down = 1;
			if (morse_keys(&m, down, 0, 1000 + at, &letter) == MORSE_LETTER && n < 3)
				got[n++] = letter;
		}
		expect(!strcmp(got, "SE"), "three units' silence ends a letter: SE, not H");
	}
	keyed_for(&m, 0, 1, &now, KEYED_TURN_MS, &letter);
	morse_abort(&m);
	expect(keyed_for(&m, 0, 0, &now, 10 * KEYED_UNIT_MS, &letter) == MORSE_NOTHING, "dropped, nothing is taken");
	keyed_for(&m, 1, 0, &now, KEYED_TURN_MS, &letter);
	expect(keyed_for(&m, 0, 0, &now, 4 * KEYED_UNIT_MS, &letter) == MORSE_LETTER, "a letter keyed");
	morse_abort(&m);
	expect(keyed_for(&m, 0, 0, &now, 20 * KEYED_UNIT_MS, &letter) == MORSE_NOTHING,
		"dropped after a letter, no word is due");
	morse_begin(&m, 1);
	expect(m.unit_ms == MORSE_MS_A_WPM / MORSE_WPM_LEAST, "the speed is kept within its range");
	printf("morse: iambic, every character, held, squeezed, kept, taken at the gap\n");
}

// the tones a player sounds, from 0 ms in steps of 5, until it is idle:
// when each began, in began, and how long, in lengths; how many
static int played(struct text_play *p, long *began, int *lengths, int most, long until) {
	int n = 0;
	long now;
	int ms;

	for (now = 0; now < until; now += 5) {
		ms = text_play_next(p, now, 1);
		if (ms > 0 && n < most) {
			began[n] = now;
			lengths[n++] = ms;
		}
	}
	return n;
}

static void test_text(void) {
	static struct text t;
	struct text_play p;
	int found[TEXT_RUNS];
	long began[8];
	int lengths[8];
	char word[8];
	int i;

	text_begin(&t);
	text_add(&t, "VU2XZ", "VU2ESE", "HELLO");
	text_add(&t, "VU2XZ", "VU2ESE", "OM");
	expect(t.count == 1 && !strcmp(text_run(&t, 0)->words, "HELLO OM"),
		"words from the same to the same go on one run");
	text_add(&t, "VU2ESE", "VU2XZ", "HI");
	text_add(&t, "W1AW", "7074", "CQ");
	expect(t.count == 3 && !strcmp(text_run(&t, 2)->words, "CQ"), "another's begins a run");
	expect(text_runs_of(&t, "VU2XZ", found, TEXT_RUNS) == 2 && found[0] == 0 && found[1] == 1
		&& text_runs_of(&t, "7074", found, TEXT_RUNS) == 1 && found[0] == 2,
		"a party's runs are those from it and to it");
	text_forget(&t, "VU2XZ");
	expect(t.count == 1 && !strcmp(text_run(&t, 0)->words, "CQ")
		&& text_runs_of(&t, "VU2XZ", found, TEXT_RUNS) == 0,
		"a party's runs forgotten, the others kept");
	text_add(&t, "W1AW", "7074", "DE");
	expect(t.count == 1 && !strcmp(text_run(&t, 0)->words, "CQ DE"), "and words go on after");
	for (i = 0; i < TEXT_RUNS + 5; i++) {
		snprintf(word, sizeof(word), "W%d", i);
		text_add(&t, i % 2 ? "A1A" : "B1B", "7074", word);
	}
	expect(t.count == TEXT_RUNS && !strcmp(text_run(&t, TEXT_RUNS - 1)->words, "W36")
		&& !strcmp(text_run(&t, 0)->words, "W5"), "the oldest runs are let go");
	text_add(&t, "VU2XZ", "7075", "X");
	text_forget(&t, "7074");
	expect(t.count == 1 && !strcmp(text_run(&t, 0)->words, "X"), "forgotten round the ring's end");
	text_forget(&t, "VU2XZ");
	expect(t.count == 0, "and to none");
	expect(text_clock_now(&t, 1000) == -1, "no time before it is told");
	text_clock_set(&t, 1763112000LL, 5000);
	expect(text_clock_now(&t, 65000) == 1763112060LL, "the time is what was told, and millis() since");
	expect(text_last(&t, "VU2XZ") == 0, "nobody has spoken yet");
	text_touch(&t, "VU2XZ", 125000);
	expect(text_last(&t, "VU2XZ") == 1763112120LL, "when one last spoke is kept");
	text_play_begin(&p);
	text_play_add(&p, "EE", 12);
	text_play_add(&p, "T", 12);
	expect(played(&p, began, lengths, 8, 5000) == 3 && lengths[0] == 100 && began[1] - began[0] == 400
		&& lengths[2] == 300 && began[2] - began[1] == 800,
		"played at its speed: three units between letters, seven between words");
	text_play_begin(&p);
	text_play_add(&p, "E", 20);
	expect(text_play_next(&p, 0, 0) == 0 && text_play_is_busy(&p), "nothing is begun while a voice is heard");
	expect(text_play_next(&p, 10, 1) == 60, "and the word is played after");
	printf("text: runs of words, forgotten, the time, who spoke when, played as Morse\n");
}

static void test_known(void) {
	struct settings s;
	char ssid[SETTINGS_SSID_ROOM];
	int i;

	memset(&s, 0, sizeof(s));
	expect(known_find(&s, "home") < 0 && known_find(&s, "") < 0, "nothing is known at first");
	expect(known_remember(&s, "home", "one") && known_find(&s, "home") == 0, "a network joined is remembered");
	expect(!known_remember(&s, "home", "one"), "the same again changes nothing");
	known_remember(&s, "hotspot", "two");
	expect(known_find(&s, "hotspot") == 0 && known_find(&s, "home") == 1, "the last joined is first");
	known_remember(&s, "home", "three");
	expect(known_find(&s, "home") == 0 && !strcmp(s.known_password[0], "three")
		&& known_find(&s, "hotspot") == 1, "joined again, it comes to the front with its new key");
	for (i = 0; i < SETTINGS_KNOWN; i++) {
		snprintf(ssid, sizeof(ssid), "club%d", i);
		known_remember(&s, ssid, "x");
	}
	expect(known_find(&s, "home") < 0 && known_find(&s, "club0") == SETTINGS_KNOWN - 1,
		"the one joined longest ago is forgotten for a new one");
	expect(!known_remember(&s, "", "x"), "a network without a name is not remembered");
	expect(known_count(&s) == SETTINGS_KNOWN, "the list is full");
	expect(known_forget(&s, 0) && known_find(&s, "club8") == 0 && known_count(&s) == SETTINGS_KNOWN - 1
		&& s.known_ssid[SETTINGS_KNOWN - 1][0] == 0, "one forgotten, those after it move up");
	expect(!known_forget(&s, SETTINGS_KNOWN - 1) && !known_forget(&s, -1), "nothing there, nothing forgotten");
	printf("known: remembered, last first, the oldest forgotten\n");
}

static void test_contacts(void) {
	struct settings s;
	char call[SETTINGS_CALLSIGN_ROOM];
	int i;

	memset(&s, 0, sizeof(s));
	expect(contacts_count(&s) == 0 && contacts_find(&s, "VU2ESE") < 0, "no contacts at first");
	expect(contacts_add(&s, " vu2ese ") && !strcmp(s.contacts[0], "VU2ESE"), "added in capitals, trimmed");
	expect(!contacts_add(&s, "VU2ESE"), "not added twice");
	expect(!contacts_add(&s, "VU2 ESE") && !contacts_add(&s, "VU2-ESE") && !contacts_add(&s, "  "),
		"not a callsign, not added");
	expect(!contacts_add(&s, "ABCDEFGHIJKLMNOP"), "too long, not added");
	expect(contacts_add(&s, "VU3XYZ/P") && contacts_find(&s, "VU3XYZ/P") == 1, "a stroke is kept");
	expect(contacts_forget(&s, 0) && !strcmp(s.contacts[0], "VU3XYZ/P") && contacts_count(&s) == 1,
		"one taken out, those after it move up");
	contacts_add(&s, "W1AW");
	expect(contacts_replace(&s, 0, "vu3xyz") && !strcmp(s.contacts[0], "VU3XYZ"), "edited in its place, in capitals");
	expect(contacts_replace(&s, 0, "VU3XYZ"), "edited to itself");
	expect(!contacts_replace(&s, 0, "W1AW") && !strcmp(s.contacts[0], "VU3XYZ"), "not edited to another already there");
	expect(!contacts_replace(&s, 0, "VU 3") && !contacts_replace(&s, 2, "K1ABC"), "not a callsign, or no such contact");
	contacts_forget(&s, 1);
	for (i = 1; i < SETTINGS_CONTACTS; i++) {
		snprintf(call, sizeof(call), "VU%d", i);
		contacts_add(&s, call);
	}
	expect(contacts_count(&s) == SETTINGS_CONTACTS && !contacts_add(&s, "W1AW"), "full, no more added");
	memset(&s, 0, sizeof(s));
	contacts_add(&s, "A1A");
	contacts_add(&s, "B1B");
	contacts_add(&s, "C1C");
	s.contacts_quiet = 1u << 2;
	s.contacts_blocked = 1u << 0 | 1u << 2;
	s.target = SETTINGS_TARGET_CONTACT + 2;
	contacts_forget(&s, 1);
	expect(s.contacts_quiet == 1u << 1 && s.contacts_blocked == (1u << 0 | 1u << 1),
		"a contact's flags move up with it");
	expect(s.target == SETTINGS_TARGET_CONTACT + 1, "the target follows its contact up");
	contacts_forget(&s, 1);
	expect(s.target == 0 && s.contacts_quiet == 0 && s.contacts_blocked == 1u << 0,
		"its contact deleted, the target is F1, and the flags go with it");
	s.contacts_quiet = 1u << 1;
	contacts_add(&s, "D1D");
	expect(s.contacts_quiet == 0, "one added starts read out and not blocked");
	printf("contacts: added in capitals, once, edited, taken out, flags moving with them\n");
}

static void test_heard(void) {
	struct settings s;

	memset(&s, 0, sizeof(s));
	contacts_add(&s, "VU2ESE");
	contacts_add(&s, "VU3XYZ");
	s.target = 1;
	expect(contacts_is_heard(&s, "ANON-7F3A", 0) && contacts_is_heard(&s, "W1AW", 0)
		&& contacts_is_heard(&s, "VU3XYZ?", 1), "a slot the target: rooms and calls heard");
	s.contacts_blocked = 1u << 1;
	expect(!contacts_is_heard(&s, "VU3XYZ", 0) && !contacts_is_heard(&s, "VU3XYZ?", 1)
		&& contacts_is_heard(&s, "VU2ESE", 0), "a blocked contact not heard, in a room or calling");
	s.contacts_blocked = 0;
	s.target = SETTINGS_TARGET_CONTACT;
	expect(contacts_is_heard(&s, "VU2ESE", 1) && contacts_is_heard(&s, "VU2ESE?", 1)
		&& contacts_is_heard(&s, "vu2ese", 1), "the target's call heard, registered or a guest");
	expect(!contacts_is_heard(&s, "VU2ESE", 0), "the target heard in a room is not");
	expect(!contacts_is_heard(&s, "ANON-7F3A", 0) && !contacts_is_heard(&s, "ANON-7F3A", 1)
		&& !contacts_is_heard(&s, "VU3XYZ", 1) && !contacts_is_heard(&s, "W1AW", 1)
		&& !contacts_is_heard(&s, "", 1), "with a contact the target, nobody else, calling or not");
	s.contacts_blocked = 1u << 0;
	expect(!contacts_is_heard(&s, "VU2ESE", 1), "the target blocked is not heard either");
	printf("heard: a contact the target, only its call; a blocked contact, never\n");
}

static void test_speech(void) {
	struct speech s;
	double noise_size = NOISE_SIZE / 2.0;
	double size;

	expect(high_pass_db(HUM_HZ) < -HUM_LEAST_DB, "the high-pass takes the mains' hum off");
	expect(fabs(high_pass_db(PASS_HZ)) < PASS_TOLERANCE_DB, "the high-pass passes speech at 1 kHz");
	speech_begin(&s, SPEECH_RATE);
	gate_run(&s, 0, GATE_LEARN_MS, NULL);
	gate_run(&s, 0, GATE_SETTLE_MS * 10, &size);
	expect(size > noise_size / SPEECH_COMFORT_PART / 2 && size < noise_size * 0.75,
		"the gate sends noise alone as comfort noise, quieter than it");
	gate_run(&s, VOICE_SIZE, GATE_SETTLE_MS, NULL);
	expect(gate_run(&s, VOICE_SIZE, GATE_SETTLE_MS, NULL) > VOICE_SIZE * 0.95, "the gate passes a voice whole");
	gate_run(&s, 0, SPEECH_HOLD_MS / 2, &size);
	expect(size > noise_size * 0.75, "the gate holds open a while after the voice");
	gate_run(&s, 0, SPEECH_HOLD_MS + SPEECH_CLOSING_MS, NULL);
	gate_run(&s, 0, GATE_SETTLE_MS * 10, &size);
	expect(size < noise_size * 0.75, "the gate shuts after its hold");
	expect(gate_onset(&s) > VOICE_SIZE * 0.9, "the gate is open by a word's first sound");
	speech_begin(&s, SPEECH_RATE);
	gate_run(&s, 0, GATE_LEARN_MS, NULL);
	gate_run(&s, QUIET_VOICE_SIZE, GATE_SETTLE_MS, NULL);
	expect(gate_run(&s, QUIET_VOICE_SIZE, GATE_SETTLE_MS, NULL) > QUIET_VOICE_SIZE * 0.9,
		"a voice a few times the noise opens the gate");
	printf("speech: hum off, speech through, comfort noise %.1f in the gaps for noise of %.1f\n", size, noise_size);
}

static uint8_t counted_byte(void) {
	static uint8_t next;

	next = (uint8_t)(next * 37 + 11);
	return next;
}

static void test_cookie(void) {
	char cookie[AUTH_COOKIE_ROOM];
	char shown[AUTH_COOKIE_SHOWN_ROOM];

	auth_cookie_make(cookie, counted_byte);
	expect(auth_is_cookie(cookie), "a made cookie is a cookie");
	auth_cookie_show(cookie, shown);
	expect(strlen(shown) == 14 && shown[4] == '-' && shown[9] == '-', "a cookie is shown in fours");
	expect(!auth_is_cookie("abcdefghijkl"), "i and l are not in a cookie");
	expect(!auth_is_cookie("abcd"), "a cookie has twelve letters");
}

static void test_stretch(void) {
	struct auth_stretch s;
	char ours[SHA256_HEX_ROOM];
	char theirs[SHA256_HEX_ROOM];

	auth_stretch_begin(&s, "abcdefghjkmn", "VU2ESE");
	while (!auth_stretch_step(&s, STEP_ROUNDS))
		continue;
	auth_stretch_hex(&s, ours);
	pbkdf2_sha256_hex("abcdefghjkmn", "zbitx-1 vu2ese", AUTH_STRETCH_ROUNDS, theirs);
	expect(!strcmp(ours, theirs), "the stretch in steps is sha256.c's PBKDF2");
}

// a guest's key, device id and name, as zbitxre's accounts.py makes them
// (the vectors from Python's hmac and hashlib), and its proof
static void test_guest(void) {
	char key[SHA256_HEX_ROOM];
	char device[AUTH_DEVICE_ROOM];
	char name[AUTH_ANON_ROOM];
	char proof[SHA256_HEX_ROOM];

	auth_guest_key("abcdefghjkmn", key);
	expect(!strcmp(key, "a4c90a12e85610a4735ac80eece1554b9ed94858464eda2a66b37af657390308"),
		"the guest key is HMAC-SHA256 of zbitx-guest-1 with the cookie");
	auth_device_id(key, device);
	expect(!strcmp(device, "68e8bb8b"), "the device id is the key's SHA-256, its first 8 hex");
	auth_anon_name(device, name);
	expect(!strcmp(name, "ANON-68E8"), "a guest with no callsign is ANON and four of its id");
	auth_proof(key, "guest", device, "00112233445566778899aabbccddeeff",
		"ffeeddccbbaa99887766554433221100", proof);
	expect(!strcmp(proof, "7009ff7b41ca125d0184f40f2729856c7b4b9ce9b5e3194582414d5943ec6901"),
		"a guest's proof");
	expect(auth_is_callsign("VU2ESE") && auth_is_callsign("MOMS") && auth_is_callsign("K1AB"),
		"four to six letters and figures are a callsign");
	expect(!auth_is_callsign("ABC") && !auth_is_callsign("VU2ESEX") && !auth_is_callsign("1234")
		&& !auth_is_callsign("VU2/P") && !auth_is_callsign("vu2ese"),
		"too short, too long, no letter, a stroke, small letters are not");
	{
		char call[SETTINGS_CALLSIGN_ROOM];

		expect(contacts_callsign("VU2ESE?", call) && !strcmp(call, "VU2ESE"),
			"an unregistered callsign heard, VU2ESE?, is kept as VU2ESE");
		expect(!contacts_callsign("ANON-7F3A", call), "an ANON guest cannot be a contact");
	}
}

// Local's packet: the callsign written in comes out, cut to ten, and the
// tag is checked
static void test_local_packet(void) {
	static const uint8_t id[VOIP_STREAM_ID_BYTES] = {'W', 'T', 'L', 'O', 'C', 'A', 'L', '1'};
	uint8_t packet[VOIP_PACKET_BYTES];
	uint8_t sound[VOIP_SOUND_BYTES];
	struct voip_heard heard;

	memset(sound, 0x55, sizeof(sound));
	voip_packet_make_as(packet, id, "local", "VU2TUV", VOIP_KIND_SPEECH, 21090000, 7, sound);
	expect(voip_packet_open(packet, sizeof(packet), id, "local", &heard) == VOIP_OPENED,
		"a local packet opens");
	expect(!strcmp(heard.callsign, "VU2TUV") && heard.hz == 21090000 && heard.number == 7,
		"a local packet says who sent it, where and its number");
	voip_packet_make_as(packet, id, "local", "VU2TUV/P/QRP", VOIP_KIND_SPEECH, 1, 1, sound);
	voip_packet_open(packet, sizeof(packet), id, "local", &heard);
	expect(!strcmp(heard.callsign, "VU2TUV/P/Q"), "a callsign past ten is cut");
	packet[VOIP_PACKET_BYTES - 1] ^= 1;
	expect(voip_packet_open(packet, sizeof(packet), id, "local", &heard) == VOIP_WRONG_TAG,
		"a local packet spoilt is refused");
}

// a callsign as a channel: above every channel, one number for each,
// the radio's name not part of it, and none for what cannot be called
static void test_gsm_packet(void) {
	uint8_t id[VOIP_STREAM_ID_BYTES] = {1, 2, 3, 4, 5, 6, 7, 8};
	uint8_t sound[VOIP_GSM_SOUND_BYTES];
	uint8_t packet[VOIP_GSM_PACKET_BYTES];
	struct voip_heard heard;
	int i;

	for (i = 0; i < VOIP_GSM_SOUND_BYTES; i++)
		sound[i] = (uint8_t)i;
	expect(VOIP_GSM_PACKET_BYTES == 366 && VOIP_PRIVATE_PACKET_BYTES == 382, "GSM's lengths, as voip.py's");
	voip_packet_make_gsm(packet, id, "down", 7074000, 9, sound);
	expect(packet[VOIP_STREAM_ID_BYTES + 1] == VOIP_CODEC_GSM, "codec 1");
	expect(voip_packet_open(packet, sizeof(packet), id, "down", &heard) == VOIP_OPENED, "GSM opens");
	expect(heard.codec == VOIP_CODEC_GSM && heard.hz == 7074000 && heard.number == 9, "its head");
	expect(!memcmp(heard.sound, sound, sizeof(sound)), "its ten frames");
	expect(voip_packet_open(packet, sizeof(packet), id, "up", &heard) == VOIP_WRONG_TAG, "another key's tag");
	expect(voip_packet_open(packet, VOIP_PACKET_BYTES, id, "down", &heard) != VOIP_OPENED,
		"cut to mu-law's length, not opened");
	packet[VOIP_STREAM_ID_BYTES + 1] = VOIP_CODEC_MULAW;
	expect(voip_packet_open(packet, sizeof(packet), id, "down", &heard) != VOIP_OPENED,
		"mu-law's codec in GSM's length, not opened");
}

// libgsm as built for the talkie: a tone through it comes back at its level
static void test_gsm_coder(void) {
	gsm coder = gsm_create();
	gsm decoder = gsm_create();
	gsm_signal tone[TELEPHONE_FRAME_SAMPLES];
	gsm_signal back[TELEPHONE_FRAME_SAMPLES];
	gsm_byte frame[VOIP_GSM_FRAME_BYTES];
	int peak = 0;
	int n;
	int i;

	expect(sizeof(gsm_frame) == VOIP_GSM_FRAME_BYTES, "a frame is 33 bytes");
	for (n = 0; n < 10; n++) {
		for (i = 0; i < TELEPHONE_FRAME_SAMPLES; i++)
			tone[i] = (gsm_signal)(8000 * sin(2 * M_PI * 1000 * (n * TELEPHONE_FRAME_SAMPLES + i) / 8000.0));
		gsm_encode(coder, tone, frame);
		expect(gsm_decode(decoder, frame, back) == 0, "a frame of its own decodes");
		for (i = 0; n == 9 && i < TELEPHONE_FRAME_SAMPLES; i++)
			if (abs(back[i]) > peak)
				peak = abs(back[i]);
	}
	expect(peak > 6000 && peak < 10000, "1 kHz at 8000 comes back near 8000");
	gsm_destroy(coder);
	gsm_destroy(decoder);
}

static void test_listen_fill(void) {
	uint8_t sound[VOIP_SOUND_BYTES];
	uint32_t slots[4] = {21090000, 7074000, 14230400, 7150000};
	uint32_t same[3] = {7074000, 7074300, 0};

	memset(sound, 0x55, sizeof(sound));
	expect(voip_listen_fill(sound, slots, 4, 21090000) == 3, "three rooms besides the dial's");
	expect(sound[0] == 0x00 && sound[1] == 0x6b && sound[2] == 0xf0 && sound[3] == 0xd0,
		"7074000 in Hz, the more significant byte first");
	expect(sound[12] == 0 && sound[159] == 0, "noughts after");
	expect(voip_listen_fill(sound, same, 3, 21090000) == 1, "a channel once, a blank slot none");
	expect(voip_listen_fill(sound, slots, 1, 21090400) == 0, "the dial's own channel is not said");
	slots[0] = voip_call_hz("VU2ESE");
	expect(voip_listen_fill(sound, slots, 1, 7074000) == 0, "a call is not a room to listen to");
	expect(voip_room_of(7074400) == 7074, "a channel's room is its kHz");
	expect(voip_room_of(slots[0]) == slots[0], "a call's room is its own number");
	expect(voip_room_of(slots[0]) != voip_room_of(7074000), "a call is not a channel");
}

static void test_call_hz(void) {
	expect(voip_call_hz("A") == VOIP_CALL_BASE + 11u * 37 * 37 * 37 * 37 * 37, "A is 11 then five blanks");
	expect(voip_call_hz("ZZZZZZ") == 0xffffffffu, "ZZZZZZ is the last number there is");
	expect(voip_call_hz("vu2ese") == voip_call_hz("VU2ESE"), "a callsign's case does not count");
	expect(voip_call_hz("VU2ESE-sbitx") == voip_call_hz("VU2ESE"), "the radio's name is not part of it");
	expect(voip_call_hz("VU2ES") != voip_call_hz("VU2ESE") && voip_call_hz("VU2ES") != 0,
		"a callsign and one longer are not the same");
	expect(voip_is_call(voip_call_hz("0")) && !voip_is_call(1300000000u) && !voip_is_call(21090000),
		"a call is above the channels, the 23 cm band among them");
	expect(voip_call_hz("") == 0 && voip_call_hz("VU2ESEX") == 0 && voip_call_hz("VU2/P") == 0
		&& voip_call_hz("-sbitx") == 0, "nothing for what cannot be called");
}

// a receipt: 44 bytes, what it says comes out, its tag checked, a speech
// packet not taken for one nor one for speech, the report held to 16 bits
static void test_receipt(void) {
	static const uint8_t id[VOIP_STREAM_ID_BYTES] = {1, 2, 3, 4, 5, 6, 7, 8};
	uint8_t receipt[VOIP_RECEIPT_BYTES];
	uint8_t packet[VOIP_PACKET_BYTES];
	struct voip_receipt got;
	struct voip_heard heard;

	expect(VOIP_RECEIPT_BYTES == 44, "a receipt is 44 bytes");
	voip_receipt_make(receipt, id, "key", voip_call_hz("VU2ESE"), 12, 98, 2000);
	expect(voip_receipt_open(receipt, sizeof(receipt), id, "key", &got) == VOIP_OPENED,
		"a receipt opens");
	expect(got.hz == voip_call_hz("VU2ESE") && got.number == 12 && got.heard == 98
		&& got.window_ms == 2000 && got.callsign[0] == 0, "a receipt says to whom, its number and the report");
	expect(voip_packet_open(receipt, sizeof(receipt), id, "key", &heard) == VOIP_NOT_OURS,
		"a receipt is not taken for speech");
	voip_packet_make(packet, id, "key", VOIP_KIND_SPEECH, 21090000, 1, NULL);
	expect(voip_receipt_open(packet, sizeof(packet), id, "key", &got) == VOIP_NOT_OURS,
		"speech is not taken for a receipt");
	expect(voip_receipt_open(receipt, sizeof(receipt), id, "other", &got) == VOIP_WRONG_TAG,
		"a receipt by another key is refused");
	receipt[VOIP_RECEIPT_BYTES - 1] ^= 1;
	expect(voip_receipt_open(receipt, sizeof(receipt), id, "key", &got) == VOIP_WRONG_TAG,
		"a receipt spoilt is refused");
	voip_receipt_make(receipt, id, "key", 1, 1, 70000, 90000);
	voip_receipt_open(receipt, sizeof(receipt), id, "key", &got);
	expect(got.heard == 0xffff && got.window_ms == 0xffff, "the report is held to 16 bits");
}

// the pin's volts for a cell, as the divider and the pull-up make them
static int pin_for(double cell) {
	double r1 = BATTERY_TOP_OHMS, r2 = BATTERY_BOTTOM_OHMS, rp = BATTERY_PULLUP_OHMS;
	double rail = (BATTERY_SAG_AT_0_MV + cell * BATTERY_SAG_PER_MILLE) / 1000.0;

	if (rail > BATTERY_RAIL_MV / 1000.0)
		rail = BATTERY_RAIL_MV / 1000.0;

	return (int)(1000 * (cell / r1 + rail / rp) / (1 / r1 + 1 / r2 + 1 / rp) + 0.5);
}

static void test_battery(void) {
	expect(abs(pin_for(3.7) - 2345) <= 2, "the pin at a cell of 3.7 V, the rail sagged, is 2.35 V");
	expect(pin_for(3.7) * 1000 >= 750 * (BATTERY_SAG_AT_0_MV + 3.7 * BATTERY_SAG_PER_MILLE),
		"at 3.7 V the pin still reads high on the sagged rail");
	expect(abs(battery_cell_mv(pin_for(4.0), 0) - 4000) <= 5, "4.0 V, under the knee, reads back");
	expect(abs(battery_cell_mv(pin_for(5.0), 0) - 5000) <= 5, "5.0 V, over the knee, reads back");
	expect(abs(battery_cell_mv(2361, 0) - 3740) <= 20, "the bench's 3.7 V point reads 3.74 V");
	expect(pin_for(4.4) < 2950, "at 4.4 V the pin is under the ADC's top");
	expect(abs(battery_cell_mv(pin_for(3.7), 0) - 3700) <= 5, "3.7 V reads back");
	expect(abs(battery_cell_mv(pin_for(4.2), 0) - 4200) <= 5, "4.2 V reads back");
	expect(abs(battery_cell_mv(pin_for(4.4), 0) - 4400) <= 5, "4.4 V reads back");
	expect(battery_cell_mv(pin_for(4.0), 120) - battery_cell_mv(pin_for(4.0), 0) == 120,
		"the offset is added");
	expect(battery_cell_mv(pin_for(3.9), battery_offset_for(pin_for(3.9), 3950)) == 3950,
		"the offset found makes the meter's reading");
	expect(battery_cell_mv(0, 0) == 0, "a pin at 0 V is no cell, not less");
}

// a second of samples of mean size near size, a square wave of it
static void vox_feed(struct vox *v, int size, int ms, int level, int is_held_off) {
	int i;

	for (i = 0; i < ms * 8; i++)
		vox_take(v, (int16_t)(i % 2 ? size : -size), level, is_held_off, 8000);
}

static void test_vox(void) {
	struct vox v;

	vox_begin(&v);
	vox_feed(&v, 20, 3000, 5, 0);
	expect(!vox_is_keyed(&v), "the noise alone does not key it");
	vox_feed(&v, 400, 10, 5, 0);
	expect(!vox_is_keyed(&v), "a click of 10 ms does not key it");
	vox_feed(&v, 20, 500, 5, 0);
	vox_feed(&v, 400, 100, 5, 0);
	expect(vox_is_keyed(&v), "a voice of 100 ms keys it");
	vox_feed(&v, 20, 800, 5, 0);
	expect(vox_is_keyed(&v), "a gap of 800 ms between words holds it");
	vox_feed(&v, 20, 1500, 5, 0);
	expect(!vox_is_keyed(&v), "1.5 s quiet lets it go");
	vox_feed(&v, 400, 200, VOX_OFF, 0);
	expect(!vox_is_keyed(&v), "off, a voice does not key it");
	vox_feed(&v, 400, 200, 5, 1);
	expect(!vox_is_keyed(&v), "held off, a voice does not key it");
	vox_begin(&v);
	vox_feed(&v, 20, 3000, 1, 0);
	vox_feed(&v, 120, 200, 1, 0);
	expect(!vox_is_keyed(&v), "at 1, a quiet voice does not key it");
	vox_begin(&v);
	vox_feed(&v, 20, 3000, 10, 0);
	vox_feed(&v, 120, 200, 10, 0);
	expect(vox_is_keyed(&v), "at 10, the same quiet voice keys it");
}

int main(void) {
	telephone_open();
	playback_open();
	test_ulaw();
	test_down();
	test_playback();
	test_duty();
	test_buttons();
	test_dial();
	test_entry();
	test_keyboard();
	test_morse();
	test_text();
	test_known();
	test_contacts();
	test_heard();
	test_speech();
	test_cookie();
	test_stretch();
	test_guest();
	test_local_packet();
	test_call_hz();
	test_listen_fill();
	test_gsm_packet();
	test_gsm_coder();
	test_receipt();
	test_battery();
	test_vox();
	if (failures == 0)
		printf("test_units: all passed\n");
	return failures;
}
