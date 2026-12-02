#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Ashhar Farhan
"""
talkie_log.py — every talkie plugged into the laptop, its console kept open
and written down, all the time.

    tools/talkie_log.py                 logs/talkie-<date>.log, until stopped

The user's, 2026-11-29: keep the port open whenever a talkie is plugged
in, record everything, and when each is plugged in and out, each line with
its time. A talkie plugged into a laptop that has not its port open has
nobody to read its console; this keeps somebody reading.

Each line is the date and time to the millisecond, the port and the
talkie's USB serial number (its MAC), and what it said. A port is opened as
tools/talkie.py opens it, DTR and RTS low, so opening it does not reset the
talkie. While logs/PAUSE is there the ports are let go: `make upload`
makes it while esptool has the port, and takes it away after.

Needs pyserial.
"""

import datetime
import glob
import os
import time

import serial
from serial.tools import list_ports

HERE = os.path.dirname(os.path.abspath(__file__))
LOGS = os.path.join(HERE, "..", "logs")
PAUSE = os.path.join(LOGS, "PAUSE")
LOOK_EVERY_S = 0.5
BAUD = 115200


def stamp():
    return datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S.%f")[:-3]


def write(text):
    name = os.path.join(LOGS, "talkie-%s.log" % datetime.date.today().isoformat())
    with open(name, "a") as log:
        log.write("%s %s\n" % (stamp(), text))


def serial_numbers():
    return {each.device: each.serial_number or "?" for each in list_ports.comports()}


def open_port(device):
    port = serial.Serial()
    port.port = device
    port.baudrate = BAUD
    port.timeout = 0
    port.dtr = False
    port.rts = False
    port.open()
    return port


def main():
    os.makedirs(LOGS, exist_ok=True)
    write("LOGGER STARTED")
    opened = {}       # device: (port, its serial number, what came short of a line)
    refused = {}      # device: why it last would not open
    is_paused = False
    while True:
        if os.path.exists(PAUSE) != is_paused:
            is_paused = not is_paused
            write("LOGGER PAUSED, THE PORTS LET GO (FLASHING)" if is_paused else "LOGGER RESUMED")
            if is_paused:
                for device, (port, number, _) in opened.items():
                    port.close()
                opened.clear()
        present = {} if is_paused else {
            device: number for device, number in serial_numbers().items()
            if device in glob.glob("/dev/ttyACM*")}
        for device in list(opened):
            if device not in present:
                port, number, _ = opened.pop(device)
                port.close()
                write("%s %s UNPLUGGED" % (device, number))
        for device, number in present.items():
            if device in opened:
                continue
            try:
                opened[device] = (open_port(device), number, b"")
                write("%s %s PLUGGED IN" % (device, number))
            except (OSError, serial.SerialException) as why:
                # a sleeping talkie's port: said once, not every half second
                if refused.get(device) != str(why):
                    write("%s %s WOULD NOT OPEN: %s" % (device, number, why))
                    refused[device] = str(why)
                continue
            refused.pop(device, None)
        for device in list(opened):
            port, number, rest = opened[device]
            try:
                got = port.read(4096)
            except (OSError, serial.SerialException):
                port.close()
                del opened[device]
                write("%s %s UNPLUGGED" % (device, number))
                continue
            rest += got
            *lines, rest = rest.split(b"\n")
            for line in lines:
                line = line.rstrip(b"\r").decode(errors="replace")
                if line:
                    write("%s %s %s" % (device, number, line))
            opened[device] = (port, number, rest)
        time.sleep(0.05 if opened else LOOK_EVERY_S)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        write("LOGGER STOPPED")
