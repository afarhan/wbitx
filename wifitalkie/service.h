// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// service.h — the talkie's line to my.sbitx.net. See service.c.

#pragma once

#include <stdint.h>

#include "auth.h"

// the protocol to the service this talkie speaks (PROTOCOL.md), and the
// one a service that says none speaks
#define SERVICE_PROTOCOL 2
#define SERVICE_PROTOCOL_OLDEST 1

#ifdef __cplusplus
extern "C" {
#endif

void service_open(void);
void service_poll(long now);
void service_restart(void);
void service_new_key(void);
void service_describe(char *text, int room);
void service_brief(char *text, int room);
void service_code(char shown[AUTH_COOKIE_SHOWN_ROOM]);
int service_is_online(void);
int service_send_word(const char *to, int wpm, const char *word);
int service_is_guest(void);
int service_has_presence(void);
int service_present(uint32_t khz, char *names, int room);
int service_is_call_online(const char *call);
int service_is_claim_refused(void);
const char *service_name(void);
int service_is_dialing(void);
void service_drop(void);

#ifdef __cplusplus
}
#endif
