#!/usr/bin/env python3
"""
example_plugin.py - a template for your own MIPS host plugin.

It controls a small heater that exists only in this file. Replace the Heater
class with code that talks to your device, and change the commands to suit it.

Run:   python3 example_plugin.py
Then open example_plugin.cfg in the MIPS host, see README.md.
"""
from mips_plugin import Plugin, Refused

# Name that control panels use, title and version
plugin = Plugin("HEATER", "Example plugin", "1.0 Jan 2, 2027")


# ---- 1. Your device. This one is simulated. --------------------------------------
class Heater:
    def __init__(self):
        self.temperature = 25.0
        self.setpoint = 50.0
        self.on = False
        self.fast = False

    def update(self, seconds):
        target = self.setpoint if self.on else 25.0
        self.temperature += (target - self.temperature) * seconds / (2 if self.fast else 10)


heater = Heater()


# ---- 2. Runs all the time, here 10 times a second ---------------------------------
@plugin.every(0.1)
def update():
    heater.update(0.1)
    # Turn off if the host has gone quiet. Remove this if your device should stay on.
    if heater.on and plugin.idle() > 30:
        heater.on = False
        plugin.note("Output off: no commands for 30 s")


# ---- 3. Commands. Get commands start with G, set commands with S. -------------------
@plugin.command("GTEMP", "Temperature, C")
def get_temperature():
    return round(heater.temperature, 1)


@plugin.command("GSETP", "Setpoint, C")
def get_setpoint():
    return heater.setpoint


@plugin.command("SSETP", "Set the setpoint, 0 to 150 C")
def set_setpoint(text):
    heater.setpoint = plugin.number(text, 0, 150)   # refused if it is out of range


@plugin.command("GOUT", "Output, TRUE or FALSE")
def get_output():
    return heater.on


@plugin.command("SOUT", "Turn the output on or off, TRUE or FALSE")
def set_output(text):
    on = plugin.boolean(text)
    if on and heater.setpoint > 100 and not heater.fast:
        raise Refused("Select Fast before heating above 100 C")     # your own rules
    heater.on = on
    plugin.note("Output on" if on else "Output off")


@plugin.command("GMODE", "SLOW or FAST")
def get_mode():
    return "FAST" if heater.fast else "SLOW"


@plugin.command("SMODE", "Set the mode, SLOW or FAST")
def set_mode(text):
    if text.upper() not in ("SLOW", "FAST"):
        raise Refused(f"'{text}' is not SLOW or FAST")
    heater.fast = text.upper() == "FAST"


@plugin.command("SCOOL", "Output off and back to 25 C at once")
def cool():
    heater.on, heater.temperature = False, 25.0


if __name__ == "__main__":
    plugin.run()
