# PT Inovação ONT7-SFU (BroadLight): capture the OMCI log

**What you get:** every OMCI message the OLT sent the ONT, and every answer, from the moment the fibre goes in.

**What you need:**
- A USB serial adapter, connected to the ONT's console (`ttyS0`).
- A terminal program set to 115200 baud, 8 data bits, no parity, 1 stop bit, no flow control. Enter must send CR.
- The ONT's root password. It is not published here.
- About 10 minutes. Your internet is down while the fibre is on the original ONT.

**Good to know:**
- Open the serial port once and keep it open. Some adapters (CH340) stop sending after the port is closed and reopened.
- Let the ONT boot to Linux. You do not need to stop the boot loader.
- The log lives in RAM only. A reboot clears it and turns logging off.

## Steps
1. Power the original ONT **without the fibre**, and log in as `root`.
2. Turn the log on. Run this **once**. It must print `Enable Log`:
   ```sh
   cd /ptin_B/bin
   ./buga 0 100
   ```
3. Move the fibre from the module to the original ONT. Wait until the console shows `Standby -> Operational`, then wait
   3 more minutes.
4. Print the log, and save **everything** from the line `#0` to the line `Bye bye buga!!!!` as a text file:
   ```sh
   cd /ptin_B/bin
   ./buga 0 913
   ```
5. Optional, and read-only: `./buga 0 918`, `./buga 0 919` and `./buga 0 920` show the ONT's ONT-G, ONT2-G and ANI-G.
   **They print the ONT's serial number and identity.** Save them as a second file: the module seals that one.

## Never run
| Command | What it does |
|---|---|
| `./buga 0 100` a second time | turns the log off: the next messages are lost |
| `./buga 0 924` | erases the log |
| `./buga 0 923` | reboots the ONT |
| `./buga 0 150` | sends a made-up OMCI message |
| `./buga 0 20`, `./buga 0 21` | write memory |

## Hand it over
Put the fibre back on the module. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick the file.
- The module reads the log as OMCI messages and removes serial numbers, passwords and addresses before sending it.
- A file it cannot read can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste the console text into an issue or a chat.
