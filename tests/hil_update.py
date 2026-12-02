#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
hil_update.py — UPDATE GITHUB tried on real talkies, in each state they can
be put in from the console, to see that it never restarts, wedges or holds
the loop up.

    tests/hil_update.py --fresh /dev/ttyACM0 --enrolled /dev/ttyACM1
    tests/hil_update.py --fresh /dev/ttyACM0 --only fresh_idle --repeat 5

A talkie with no callsign is the fresh one; it is given the callsign
TEST_CALL for the states of a callsign not yet added at my.sbitx.net, and
has none again at the end. The enrolled one is a talkie added at
my.sbitx.net and online; its SERVER, VOIP, LINK, RADIO, FREQ and PTT are
changed for some states and put back as STATUS first said them. A state
the talkie is not in (no port given for it) is skipped.

Each try sends UPDATE GITHUB and, while it runs, MEMORY every PING_S: how
late the answers come is how long the loop was held. It fails on
  a restart (the ROM's banner, a watchdog or a panic),
  no outcome (UP TO DATE, FAILED, or TAKING IT) in OUTCOME_S,
  no answer to STATUS in ANSWER_S afterwards (wedged),
  an outcome the state should not give (EXPECT below),
and reports, without failing, the loop held longest and the least heap.

The logger, tools/talkie_log.py, lets the ports go while logs/PAUSE is
there, as for make upload. Opening a port starts the talkie again (the C3's
USB, even with DTR and RTS low), so each port is opened once, at the start.
Everything said is kept in logs/hil-<date>.log.
"""

import argparse
import os
import random
import re
import sys
import threading
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
LOGS = os.path.join(HERE, "..", "logs")
PAUSE = os.path.join(LOGS, "PAUSE")
TEST_CALL = "N0CALL"
TEST_FREQ = "28999000"            # a room nobody is in, for the PTT
DEAD_SERVER = "192.0.2.1 8081"   # TEST-NET-1: never answers
PING_S = 0.5
OUTCOME_S = 90
ANSWER_S = 5
READY_S = 25
WIFI_S = 30
HELD_WARN_MS = 1000

OUTCOME = re.compile(r"UPDATE: GITHUB HAS .*UP TO DATE|UPDATE FROM GITHUB FAILED: .*"
                     r"|UPDATE: GITHUB HAS .*TAKING IT|UPDATE: .*BUSY.*")
RESTART = re.compile(r"ESP-ROM:|rst:0x|task_wdt|Guru Meditation|abort\(\)|Rebooting|WIFITALKIE READY")
MEMORY = re.compile(r"MEMORY HEAP FREE (\d+) LEAST (\d+) LARGEST (\d+)")


class Talkie:
    """one talkie's port: lines as they come, with when"""

    def __init__(self, device, name, log):
        self.name = name
        self.log = log
        self.lines = []          # (seconds, text)
        self.lock = threading.Lock()
        self.port = serial.Serial()
        self.port.port = device
        self.port.baudrate = 115200
        self.port.timeout = 0.1
        self.port.dtr = False
        self.port.rts = False
        self.port.open()
        self.is_running = True
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.thread.start()

    def read(self):
        rest = b""
        while self.is_running:
            try:
                got = self.port.read(4096)
            except serial.SerialException:
                time.sleep(0.2)
                continue
            rest += got
            while b"\n" in rest:
                line, rest = rest.split(b"\n", 1)
                text = line.decode(errors="replace").rstrip("\r")
                now = time.time()
                with self.lock:
                    self.lines.append((now, text))
                self.log.write("%.3f %s < %s\n" % (now, self.name, text))
                self.log.flush()

    def mark(self):
        with self.lock:
            return len(self.lines)

    def since(self, mark):
        with self.lock:
            return list(self.lines[mark:])

    def send(self, verb):
        self.log.write("%.3f %s > %s\n" % (time.time(), self.name, verb))
        self.log.flush()
        self.port.write((verb + "\r\n").encode())
        self.port.flush()

    def wait(self, pattern, seconds, mark=None):
        """the first line from mark matching pattern, or None in seconds"""
        if mark is None:
            mark = self.mark()
        rule = re.compile(pattern)
        end = time.time() + seconds
        while time.time() < end:
            for when, text in self.since(mark):
                if rule.search(text):
                    return text
            time.sleep(0.05)
        return None

    def ask(self, verb, pattern, seconds=ANSWER_S):
        mark = self.mark()
        self.send(verb)
        return self.wait(pattern, seconds, mark)

    def close(self):
        self.is_running = False
        self.thread.join(1)
        self.port.close()


def ready(talkie):
    """the talkie started (the port's opening restarts it) and on the WiFi"""
    talkie.wait(r"WIFITALKIE READY", READY_S, 0)
    return talkie.wait(r"WIFI UP", WIFI_S, 0) is not None


def status(talkie):
    """what STATUS says of the settings this test changes"""
    said = {}
    mark = talkie.mark()
    talkie.send("STATUS")
    talkie.wait(r"^SERVICE ", ANSWER_S, mark)
    time.sleep(0.5)
    for when, text in talkie.since(mark):
        found = re.match(r"CALL +(\S*) +GRID +(\S*) +FREQ (\d+)", text)
        if found:
            said["call"], said["freq"] = found.group(1), found.group(3)
        found = re.match(r"SERVER (\S+) (\d+)", text)
        if found:
            said["server"] = "%s %s" % found.groups()
        found = re.match(r"LINK (\S+)", text)
        if found:
            said["link"] = found.group(1)
    return said


def flap(talkie, times):
    """RADIO OFF and ON at moments of chance, with enrol's TLS out every 5 s"""
    for i in range(times):
        time.sleep(random.uniform(0, 6))
        talkie.send("RADIO OFF")
        time.sleep(random.uniform(0.5, 3))
        talkie.send("RADIO ON")
        talkie.wait(r"WIFI UP", WIFI_S)


def try_update(talkie, expect, is_twice=False, began=None, is_radio_cut=False):
    """one UPDATE GITHUB: its outcome, the loop held longest, the least heap,
    what went wrong; a restart is looked for from began, the state's setting up"""
    wrong = []
    mark = talkie.mark()
    if began is None:
        began = mark
    talkie.send("UPDATE GITHUB")
    if is_radio_cut:             # the radio off while it is at work
        time.sleep(random.uniform(0.3, 3))
        talkie.send("RADIO OFF")
    if is_twice:                 # a second while the first is at work: one outcome only
        time.sleep(0.3)
        talkie.send("UPDATE GITHUB")
    sent = []                    # when each MEMORY was sent
    outcome = None
    end = time.time() + OUTCOME_S
    while time.time() < end and outcome is None:
        sent.append(time.time())
        talkie.send("MEMORY")
        time.sleep(PING_S)
        for when, text in talkie.since(mark):
            if OUTCOME.search(text):
                outcome = text
            if RESTART.search(text):
                wrong.append("RESTARTED: " + text)
        if wrong:
            break
    time.sleep(1)
    answers = [when for when, text in talkie.since(mark) if MEMORY.search(text)]
    held_ms = 0
    for i, asked in enumerate(sent[:len(answers)]):
        held_ms = max(held_ms, int((answers[i] - asked) * 1000))
    if len(answers) < len(sent) - 2:
        held_ms = max(held_ms, int((time.time() - sent[len(answers)]) * 1000))
    least = [int(MEMORY.search(text).group(2)) for when, text in talkie.since(mark) if MEMORY.search(text)]
    if outcome is None and not wrong:
        wrong.append("NO OUTCOME IN %d S" % OUTCOME_S)
    if outcome is not None and expect and not re.search(expect, outcome):
        wrong.append("OUTCOME NOT %s: %s" % (expect, outcome))
    if is_twice:
        time.sleep(3)
        outcomes = [text for when, text in talkie.since(mark) if OUTCOME.search(text)]
        if len(outcomes) > 1:
            wrong.append("%d OUTCOMES FOR ONE UPDATE" % len(outcomes))
    if talkie.ask("STATUS", r"^SERVICE ") is None:
        wrong.append("WEDGED: NO ANSWER TO STATUS")
    for when, text in talkie.since(began):
        if RESTART.search(text) and ("RESTARTED: " + text) not in wrong:
            wrong.append("RESTARTED: " + text)
    return outcome, held_ms, (min(least) if least else None), wrong


# the states: name, which talkie, verbs to put it there, seconds to settle,
# verbs to put it back, the outcome it must give (a pattern, or None)
def states(original):
    back_freq = "FREQ %s" % original.get("freq", "")
    back_server = "SERVER %s" % original.get("server", "my.sbitx.net 8081")
    back_link = "LINK %s" % original.get("link", "INTERNET")
    up_to_date = r"UP TO DATE|TAKING IT"
    return [
        ("fresh_idle", "fresh", [], 3, [], up_to_date),
        # local: the talkie leaves the access point for ESP-NOW, so no internet
        ("fresh_local", "fresh", ["LINK LOCAL"], 5, ["LINK INTERNET"], r"NO WIFI"),
        ("fresh_twice", "fresh", [], 3, [], up_to_date),
        ("fresh_no_wifi", "fresh", ["RADIO OFF"], 3, ["RADIO ON"], r"NO WIFI"),
        # the radio off and on while enrol's TLS is out: it must not panic
        ("fresh_radio_flap", "fresh", [], 0, [], up_to_date),
        ("fresh_radio_cut", "fresh", [], 3, ["RADIO ON"], None),
        ("call_stretching", "fresh", ["CALL " + TEST_CALL], 0, [], up_to_date),
        ("call_unregistered", "fresh", ["CALL " + TEST_CALL], 40, [], up_to_date),
        ("call_dead_server", "fresh", ["CALL " + TEST_CALL, "SERVER " + DEAD_SERVER], 20,
            ["SERVER my.sbitx.net 8081"], up_to_date),
        ("enrolled_online", "enrolled", [], 5, [], up_to_date),
        ("enrolled_ptt", "enrolled", ["FREQ " + TEST_FREQ, "PTT ON"], 3,
            ["PTT OFF", back_freq], up_to_date),
        ("enrolled_voip_off", "enrolled", ["VOIP OFFLINE"], 3, ["VOIP ONLINE"], up_to_date),
        ("enrolled_dead_server", "enrolled", ["SERVER " + DEAD_SERVER], 20, [back_server], up_to_date),
        ("enrolled_local", "enrolled", ["LINK LOCAL"], 5, [back_link], r"NO WIFI"),
        ("enrolled_no_wifi", "enrolled", ["RADIO OFF"], 3, ["RADIO ON"], r"NO WIFI"),
        ("enrolled_radio_cut", "enrolled", [], 3, ["RADIO ON"], None),
        # the radio off and on while the line and the VoIP are up or being made
        ("enrolled_radio_flap", "enrolled", [], 0, [], up_to_date),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    parser.add_argument("--fresh", help="the port of a talkie with no callsign")
    parser.add_argument("--enrolled", help="the port of a talkie added at my.sbitx.net")
    parser.add_argument("--only", action="append", help="only these states")
    parser.add_argument("--repeat", type=int, default=2, help="tries in each state")
    args = parser.parse_args()
    os.makedirs(LOGS, exist_ok=True)
    log = open(os.path.join(LOGS, "hil-%s.log" % time.strftime("%Y-%m-%d")), "a")
    log.write("%.3f ---- %s\n" % (time.time(), " ".join(sys.argv)))
    open(PAUSE, "w").close()
    time.sleep(1.5)
    talkies = {}
    originals = {}
    results = []
    try:
        for role, device in (("fresh", args.fresh), ("enrolled", args.enrolled)):
            if device:
                talkies[role] = Talkie(device, role, log)
        for role, talkie in talkies.items():
            if not ready(talkie):
                print("%s: NOT ON THE WIFI" % role)
            originals[role] = status(talkie)
            print("%s: %s" % (role, originals[role]))
        if "fresh" in originals and originals["fresh"].get("call"):
            print("the fresh talkie has a callsign, %s: not fresh" % originals["fresh"]["call"])
            return 2
        for name, role, setup, settle, teardown, expect in states(originals.get("enrolled", {})):
            if role not in talkies or (args.only and name not in args.only):
                continue
            talkie = talkies[role]
            for attempt in range(args.repeat):
                began = talkie.mark()
                if name.endswith("_flap"):
                    flap(talkie, 6)
                for verb in setup:
                    talkie.send(verb)
                    time.sleep(0.3)
                time.sleep(settle + random.uniform(0, 5))
                outcome, held_ms, least, wrong = try_update(talkie, expect, name.endswith("_twice"),
                                                           began, name.endswith("_radio_cut"))
                for verb in teardown:
                    talkie.send(verb)
                    time.sleep(0.3)
                if "RADIO ON" in teardown or any(w.startswith("RESTARTED") for w in wrong):
                    talkie.wait(r"WIFI UP", WIFI_S)
                verdict = "FAIL" if wrong else "pass"
                results.append((name, verdict))
                print("%-22s %d  %s  held %5d ms  least %6s  %s%s" % (
                    name, attempt + 1, verdict, held_ms, least, outcome or "-",
                    ("  " + "; ".join(wrong)) if wrong else ""))
                sys.stdout.flush()
                time.sleep(2)
    finally:
        for role, talkie in talkies.items():
            said = originals.get(role, {})
            if role == "fresh" and said.get("call"):
                talkie.close()   # not fresh, so not run: left as it was
                continue
            if role == "fresh":
                talkie.send("CALL")
                talkie.send("SERVER my.sbitx.net 8081")
                talkie.send("LINK INTERNET")
            else:
                talkie.send("PTT OFF")
                if said.get("freq"):
                    talkie.send("FREQ " + said["freq"])
                if said.get("server"):
                    talkie.send("SERVER " + said["server"])
                if said.get("link"):
                    talkie.send("LINK " + said["link"])
                talkie.send("VOIP ONLINE")
            talkie.send("RADIO ON")
            time.sleep(1)
            after = status(talkie)
            print("%s after: %s" % (role, after))
            talkie.close()
        if os.path.exists(PAUSE):
            os.remove(PAUSE)
        log.close()
    failed = [name for name, verdict in results if verdict == "FAIL"]
    print("%d tries, %d failed%s" % (len(results), len(failed),
          (": " + ", ".join(sorted(set(failed)))) if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
