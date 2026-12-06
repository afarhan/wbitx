// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// settings.c — what the talkie keeps across power-ups, in the ESP32's NVS.
//
// One struct, settings, read whole at power-up and written whole whenever a
// verb changes any of it; the verbs are few and typed by a person, so the
// writing is seldom. Each field has a key of its own in the namespace
// "talkie", so that a field added later finds the others where they were.
// A field never written keeps its default.
//
// The WiFi networks joined, up to SETTINGS_KNOWN with their keys (known.c),
// are kept under "kssid0", "kpass0" and so on, NVS's keys being fifteen
// characters at most. The contacts, up to SETTINGS_CONTACTS callsigns
// (contacts.c), are kept under "contact0" and on.
//
// The cookie is kept here, and its stretch beside it with what it was made
// for, "<callsign> <cookie>", so that the stretch is not done again at
// every power-up; service.c does it again when the two no longer match.
// Whether the callsign is registered, an account's, is kept as "registered";
// a talkie from before there were guests has none, and is taken to be
// registered if it has a callsign, as every such talkie had to be.
//
// Writing to the flash holds up the speaker's timer for a moment; a verb
// typed in the middle of an over may click.

#include <stdio.h>
#include <string.h>

#include "nvs.h"

#include "settings.h"

#define NAMESPACE "talkie"
#define KEY_ROOM 16

struct settings settings;

static void text_get(nvs_handle_t handle, const char *key, char *value, size_t room) {
	size_t length = room;

	if (nvs_get_str(handle, key, value, &length) != ESP_OK)
		return;
	value[room - 1] = 0;
}

static void number_get(nvs_handle_t handle, const char *key, uint32_t *value) {
	uint32_t got;

	if (nvs_get_u32(handle, key, &got) == ESP_OK)
		*value = got;
}

void settings_load(void) {
	nvs_handle_t handle;
	char key[KEY_ROOM];
	int i;

	memset(&settings, 0, sizeof(settings));
	settings_targets();
	snprintf(settings.host, sizeof(settings.host), "%s", SETTINGS_DEFAULT_HOST);
	settings.port = SETTINGS_DEFAULT_PORT;
	settings.volume = SETTINGS_DEFAULT_VOLUME;
	settings.mic = SETTINGS_DEFAULT_MIC;
	settings.is_gate = SETTINGS_DEFAULT_GATE;
	settings.wpm = SETTINGS_DEFAULT_WPM;
	settings.sidetone = SETTINGS_DEFAULT_SIDETONE;
	settings.cw_volume = SETTINGS_DEFAULT_SIDETONE;
	settings.is_voip_online = 1;
	settings.is_visible = 1;
	if (nvs_open(NAMESPACE, NVS_READONLY, &handle) != ESP_OK)
		return;
	text_get(handle, "ssid", settings.ssid, sizeof(settings.ssid));
	text_get(handle, "password", settings.password, sizeof(settings.password));
	text_get(handle, "callsign", settings.callsign, sizeof(settings.callsign));
	text_get(handle, "grid", settings.grid, sizeof(settings.grid));
	text_get(handle, "host", settings.host, sizeof(settings.host));
	// everything is wbitx.net now, the author's of 2026-12-05: the same
	// service, on the same address, by its new name
	if (!strcmp(settings.host, SETTINGS_OLD_HOST))
		snprintf(settings.host, sizeof(settings.host), "%s", SETTINGS_DEFAULT_HOST);
	number_get(handle, "port", &settings.port);
	number_get(handle, "hz", &settings.hz);
	text_get(handle, "cookie", settings.cookie, sizeof(settings.cookie));
	text_get(handle, "stretched", settings.stretched, sizeof(settings.stretched));
	text_get(handle, "stretched_for", settings.stretched_for, sizeof(settings.stretched_for));
	number_get(handle, "voip", &settings.is_voip_online);
	number_get(handle, "visible", &settings.is_visible);
	settings.is_registered = UINT32_MAX;
	number_get(handle, "registered", &settings.is_registered);
	if (settings.is_registered == UINT32_MAX)
		settings.is_registered = settings.callsign[0] != 0;
	number_get(handle, "volume", &settings.volume);
	number_get(handle, "mic", &settings.mic);
	number_get(handle, "vox", &settings.is_gate);
	number_get(handle, "vox_level", &settings.vox);
	number_get(handle, "headset", &settings.is_headset);
	number_get(handle, "white", &settings.is_white);
	number_get(handle, "morse_typing", &settings.is_morse_typing);
	// Local (ESP-NOW) is no longer offered on the menu, the author's word
	// of 17 November 2026; one left in it from before starts on the
	// internet, as there is no way back on the talkie. The verb LINK
	// still sets it until the next start, for the bench.
	settings.is_local = 0;
	number_get(handle, "wpm", &settings.wpm);
	number_get(handle, "sidetone", &settings.sidetone);
	if (settings.sidetone > SETTINGS_SIDETONE_MOST)
		settings.sidetone = SETTINGS_SIDETONE_MOST;
	number_get(handle, "cw_volume", &settings.cw_volume);
	if (settings.cw_volume > SETTINGS_SIDETONE_MOST)
		settings.cw_volume = SETTINGS_SIDETONE_MOST;
	number_get(handle, "batt_offset", (uint32_t *)&settings.battery_offset_mv);
	for (i = 0; i < SETTINGS_KNOWN; i++) {
		snprintf(key, sizeof(key), "kssid%d", i);
		text_get(handle, key, settings.known_ssid[i], sizeof(settings.known_ssid[i]));
		snprintf(key, sizeof(key), "kpass%d", i);
		text_get(handle, key, settings.known_password[i], sizeof(settings.known_password[i]));
	}
	for (i = 0; i < SETTINGS_CONTACTS; i++) {
		snprintf(key, sizeof(key), "contact%d", i);
		text_get(handle, key, settings.contacts[i], sizeof(settings.contacts[i]));
	}
	for (i = 0; i < SETTINGS_SLOTS; i++) {
		snprintf(key, sizeof(key), "slot%d", i);
		number_get(handle, key, &settings.slot_hz[i]);
	}
	number_get(handle, "target", &settings.target);
	number_get(handle, "slots_quiet", &settings.slots_quiet);
	number_get(handle, "calls_quiet", &settings.contacts_quiet);
	number_get(handle, "calls_blocked", &settings.contacts_blocked);
	nvs_close(handle);
	settings_targets();
}

// the slots and the target made sense of: a slot never set takes its
// default, the first the channel set before there were slots; a target
// that is not a slot or a contact is the first slot; and settings.hz, the room, is the
// target's slot's
void settings_targets(void) {
	static const uint32_t slot_default[SETTINGS_SLOTS] = SETTINGS_DEFAULT_SLOT_HZ;
	int count = 0;
	int i;

	for (i = 0; i < SETTINGS_SLOTS; i++) {
		if (settings.slot_hz[i] == 0)
			settings.slot_hz[i] = i == 0 && settings.hz != 0 ? settings.hz : slot_default[i];
	}
	while (count < SETTINGS_CONTACTS && settings.contacts[count][0] != 0)
		count++;
	if (settings.target >= SETTINGS_SLOTS
			&& (settings.target < SETTINGS_TARGET_CONTACT || settings.target >= SETTINGS_TARGET_CONTACT + (uint32_t)count))
		settings.target = 0;
	if (settings.target < SETTINGS_SLOTS)
		settings.hz = settings.slot_hz[settings.target];
}

// set once wiped: nothing is written again before the restart, or a save
// still due would put back what was wiped
static int is_wiped;

// every key in "talkie" gone, for WIPE and Settings, Wipe: at the next
// power-up each field has its default, as a talkie new from its box has,
// with a new key
void settings_wipe(void) {
	nvs_handle_t handle;

	is_wiped = 1;
	if (nvs_open(NAMESPACE, NVS_READWRITE, &handle) != ESP_OK)
		return;
	nvs_erase_all(handle);
	nvs_commit(handle);
	nvs_close(handle);
}

void settings_save(void) {
	nvs_handle_t handle;
	char key[KEY_ROOM];
	int i;

	if (is_wiped || nvs_open(NAMESPACE, NVS_READWRITE, &handle) != ESP_OK)
		return;
	nvs_set_str(handle, "ssid", settings.ssid);
	nvs_set_str(handle, "password", settings.password);
	nvs_set_str(handle, "callsign", settings.callsign);
	nvs_set_str(handle, "grid", settings.grid);
	nvs_set_str(handle, "host", settings.host);
	nvs_set_u32(handle, "port", settings.port);
	nvs_set_u32(handle, "hz", settings.hz);
	nvs_set_str(handle, "cookie", settings.cookie);
	nvs_set_str(handle, "stretched", settings.stretched);
	nvs_set_str(handle, "stretched_for", settings.stretched_for);
	nvs_set_u32(handle, "voip", settings.is_voip_online);
	nvs_set_u32(handle, "visible", settings.is_visible);
	nvs_set_u32(handle, "registered", settings.is_registered);
	nvs_set_u32(handle, "volume", settings.volume);
	nvs_set_u32(handle, "mic", settings.mic);
	nvs_set_u32(handle, "vox", settings.is_gate);
	nvs_set_u32(handle, "vox_level", settings.vox);
	nvs_set_u32(handle, "headset", settings.is_headset);
	nvs_set_u32(handle, "white", settings.is_white);
	nvs_set_u32(handle, "morse_typing", settings.is_morse_typing);
	nvs_set_u32(handle, "local", settings.is_local);
	nvs_set_u32(handle, "wpm", settings.wpm);
	nvs_set_u32(handle, "sidetone", settings.sidetone);
	nvs_set_u32(handle, "cw_volume", settings.cw_volume);
	nvs_set_u32(handle, "batt_offset", (uint32_t)settings.battery_offset_mv);
	for (i = 0; i < SETTINGS_KNOWN; i++) {
		snprintf(key, sizeof(key), "kssid%d", i);
		nvs_set_str(handle, key, settings.known_ssid[i]);
		snprintf(key, sizeof(key), "kpass%d", i);
		nvs_set_str(handle, key, settings.known_password[i]);
	}
	for (i = 0; i < SETTINGS_CONTACTS; i++) {
		snprintf(key, sizeof(key), "contact%d", i);
		nvs_set_str(handle, key, settings.contacts[i]);
	}
	for (i = 0; i < SETTINGS_SLOTS; i++) {
		snprintf(key, sizeof(key), "slot%d", i);
		nvs_set_u32(handle, key, settings.slot_hz[i]);
	}
	nvs_set_u32(handle, "target", settings.target);
	nvs_set_u32(handle, "slots_quiet", settings.slots_quiet);
	nvs_set_u32(handle, "calls_quiet", settings.contacts_quiet);
	nvs_set_u32(handle, "calls_blocked", settings.contacts_blocked);
	nvs_commit(handle);
	nvs_close(handle);
}
