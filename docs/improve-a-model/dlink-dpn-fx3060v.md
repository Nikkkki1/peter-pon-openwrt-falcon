# D-Link DPN-FX3060V

**What helps most:** the gateway's own OMCI log of a registration, or its own display of the entities the OLT reads.

**The ways in that we know:**
- **Its web page.** Log in as the gateway's administrator and open `http://<the gateway's address>/omci_info.asp`. It shows
  the vendor ID, software versions, OMCC version, traffic management option, equipment ID and ONT version. Save the page.
- **Its shell.** We know the commands below, but **we do not know yet how to reach the gateway's shell**. If you know, say
  so in the "data from my original ONT" form, without any password.

## On its shell
Before the fibre goes in, turn on the OMCI log. It writes a raw and a parsed log under `/tmp`:
```sh
omcicli set logfile 3
```
Move the fibre to the gateway. Wait 3 minutes after it registers, then copy the log file it wrote under `/tmp`.

These displays are read-only. **`mib get 256` and `mib get 6` print the gateway's serial number.**
```sh
omcicli mib get 256
omcicli mib get 257
omcicli mib get 262
omcicli mib get 277
omcicli mib get 6
```
Save their output as a text file.

## Never run
- `omcicli set fakeok`: it changes what the gateway answers the OLT.
- Any other `omcicli set …` or `mib set …`, `reboot`, or anything that writes the flash.

## Hand it over
Put the fibre back on the module. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick each file.
- What the module reads as OMCI messages is scrubbed of serial numbers, passwords and addresses.
- A text display or a saved page can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste them into an issue or a chat.
