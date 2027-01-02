# MIPS host plugins in Python

A plugin is a program that looks like a MIPS system to the MIPS host app. It can be
an instrument, a power supply, a calculation, or anything else you can program. The
host connects to it over TCP, and your control panels use it beside your MIPS systems.

| File | What it is |
|---|---|
| `mips_plugin.py` | The library. Copy it, don't change it. |
| `example_plugin.py` | The template: a simulated heater with a few commands |
| `example_plugin.cfg` | Its control panel |

Needs Python 3.8 or later. There is nothing to install.

Each plugin keeps its own copy of `mips_plugin.py`, so a new version can't break one that
works. The version is near the top of the file and is shown when a plugin starts. The latest
is in [the MIPS_QT6 repository](https://github.com/GordonAnderson/MIPS_QT6/tree/dev/examples/Plugin_Template).

## Try the example

1. In a terminal, in this folder: `python3 example_plugin.py` (Windows: `py example_plugin.py`)
2. In the MIPS host, type `127.0.0.1` in the MIPS host name box and press Connect to MIPS.
3. Tools > Load configuration..., and pick `example_plugin.cfg`.

To use it together with MIPS systems on USB, add `127.0.0.1` to the MIPS TCP/IP list and
check **Search USB and TCP/IP list**, both in Help > Properties. Restart the app, then press
Find MIPS and Connect. This needs a MIPS host version with that check box (revision note 33).

Start the plugin before you connect. The host waits 30 seconds for an address that does
not answer.

## Make your own

1. Copy the three files to a new folder, and rename the example files.
2. Choose a name, such as `PUMP-1`. Put it in `Plugin(...)` and in the `Define` line of the
   cfg file. Use only letters, digits, `-` and `.`. Every connected system needs its own name.
3. Replace the `Heater` class with code for your device.
4. Write your commands:

```python
@plugin.command("GPRES", "Pressure, Torr")
def get_pressure():
    return gauge.read()                 # a number, text, True or False

@plugin.command("SPRES", "Set the pressure, 0 to 10 Torr")
def set_pressure(text):                 # arguments are always text
    gauge.set(plugin.number(text, 0, 10))
```

By custom, commands that read start with G and commands that set start with S.

| Use | For |
|---|---|
| `raise Refused("why")` | Refuse a command. The panel can show why with `GMSG`. |
| `plugin.number(text, low, high)` | Check a number |
| `plugin.boolean(text)` | Check TRUE or FALSE |
| `plugin.note("text")` | Log an event, and make it the `GMSG` message |
| `@plugin.every(0.5)` | Run a function every 0.5 s |
| `plugin.idle()` | Seconds since the last command |
| `plugin.lock` | Hold this in your own threads while you change shared values |

`GNAME`, `GVER`, `GMSG` and `GCMDS` (the list of commands) are already there.

## Things to know

- **Be quick.** The host waits 1 second for a reply and then sends the command again. Read a
  slow device in your own thread, and let the commands return the last value.
- **Commands can come twice**, so a command should be safe to repeat.
- **Put your safety checks in the plugin**, not in the panel. Commands can also come from
  scripts, method files and the terminal.
- **Decide what happens if the host goes quiet.** The example turns its output off after
  30 seconds.
- **System shutdown** turns off check boxes with "enable" in their name, and sets a
  field to the value of a `ShutdownValue` line below it. It changes nothing else.
- **Load method** sends all saved settings, and that can turn things on.
- **Don't use a combo box for a setting that matters.** When a panel opens, the host sends
  the combo box's first choice.
- **Anyone who can reach the port can send commands.** Only this computer can, unless you
  start the plugin with `--host 0.0.0.0`. There is no password.

Two at once: `python3 example_plugin.py --name HEATER-2 --port 2016`, with `127.0.0.1:2016`
in the host's list.

## Other languages

Any language that can open a TCP server will do. Listen on port 2015. The host sends one
command per line, ending in `\n`, with commas between the arguments: `SSETP,50`.

| Reply with | Bytes |
|---|---|
| A value | `0x06`, the text, `\r\n` |
| Done | `0x06`, `\r\n` |
| Refused or unknown command | `0x15`, `?`, `\r\n` |
| Nothing | For an empty line |

Answer `GNAME` with the name and `GVER` with a text that has the word "version" in it. The
host tries some MIPS commands when it connects; refuse the ones you don't have.

If a line `SMOD,LOC` comes together with another command, answer only the other one. MIPS
host versions before revision note 32 need this at a System shutdown.
