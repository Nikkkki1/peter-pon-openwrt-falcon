# Realtek-based ONTs: Leox LXT-010S-H, Sercomm FG1000R, Technicolor AFM0003TIM, TP-Link XZ005-G6, ERTH MPR 615, Electra G22, Junuo GP87, Ubiquiti Wave Fiber ONU

These ONTs run Realtek's OMCI software. Their firmware carries the tool `omcicli`, with the commands below. **We do not know
yet how to reach their shell.** If you know, say so in the "data from my original ONT" form, without any password.

## On its shell
Before the fibre goes in, turn on the OMCI log. It writes a raw and a parsed log under `/tmp`:
```sh
omcicli set logfile 3
```
Move the fibre to the ONT. Wait 3 minutes after it registers, then copy the log file it wrote under `/tmp`.

These displays are read-only. **`mib get 256` and `mib get 6` print the ONT's serial number.**
```sh
omcicli mib get 256
omcicli mib get 257
omcicli mib get 262
omcicli mib get 263
omcicli mib get 277
omcicli mib get 278
omcicli mib get 11
omcicli mib get 6
```
Save their output as a text file.

## Never run
- `omcicli set fakeok`: it changes what the ONT answers the OLT.
- Any other `omcicli set …` or `mib set …`, `reboot`, or anything that writes the flash.

## Hand it over
Put the fibre back on the module. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick each file.
- What the module reads as OMCI messages is scrubbed of serial numbers, passwords and addresses.
- A text display can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste them into an issue or a chat.
