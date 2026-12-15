# ZTE (F601, F6600P)

**We do not know yet how to get OMCI data out of a ZTE ONT.** No command is known, so the module asks for nothing
yet. This page exists to say what we need. If you know a way to see what your ONT answers the OLT (a console, a log,
a diagnostic page), say so in the "data from my original ONT" form, with no password and no serial number.

## What we need
- The ONT's OMCI log of a registration: every request of the OLT and every answer, from the moment the fibre goes in.
- If there is no log: the ONT's own display of its entities after it is registered, especially the PPTP Ethernet UNIs (11),
  the T-CONTs (262) and the priority queues (277).

## Never
Do not reset the ONT, change its settings or load other firmware to get this data.

## Hand it over
Save what you get as a file. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick the file.
- The module reads pcap / pcapng and plain hex OMCI frames, and removes serial numbers, passwords and addresses.
- Any other file can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste it into an issue or a chat.
