# Skyworth (GN630V, SK-G7220) and MitraStar (GPT-2742GX4X5v6)

**Skyworth GN630V and SK-G7220:** the ONT's OMCI program can save every OMCI message to a file. The commands below run on
the ONT's shell. **We do not know yet how to reach that shell.** If you know, say so in the "data from my original ONT"
form, without any password.

**MitraStar GPT-2742GX4X5v6:** we do not know any way to get its OMCI data yet. This page exists to say what we need: its
OMCI log of a registration (every request and every answer), or its own display of its entities.

## Skyworth: on its shell
1. Make the OMCI program save every message to a file:
   ```sh
   omci set pkt_save2file_mode 1
   omci set pkt_save2file_en 1
   ```
2. Pull the fibre out and plug it back in. Wait until the ONT is registered, then wait 2 more minutes.
3. Copy the files it wrote:
   ```sh
   ls /tmp/omci*.pcapng
   ```
4. Optional, read-only: dump every entity the ONT holds, with its values, and save it as a text file. **It prints the ONT's
   serial number.**
   ```sh
   omci show pkt
   ```

## Never run
- Other `omci set …` commands, and `omci test …`.
- `reboot`, or anything that writes the flash.

## Hand it over
Put the fibre back on the module. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick each file.
- The module reads the `.pcapng` files as OMCI messages and removes serial numbers, passwords and addresses.
- The text dump can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste them into an issue or a chat.
