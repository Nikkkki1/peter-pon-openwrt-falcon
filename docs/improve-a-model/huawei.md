# Huawei (HG8010H, HG8240H, EG8145V5)

**One way is known, seen on one firmware so far (V500R022).** The module asks for nothing by itself yet. If your ONT
has it, this is what helps:

- **The fault-information file.** Some Huawei ONTs can save a fault-information file from their web interface (on the
  maintenance or diagnosis pages). It holds the output of the ONT's own commands, among them a few OMCI entities and a
  short OMCI log. Send the file as it is.
- **The command behind it**, where you have the ONT's console:
  `omcicmd mib show meid <class> instid 65535` prints every instance of one class as the ONT holds it, and
  `omcicmd show log` its last OMCI messages. The classes that make a model: 256, 257, 263, 7, 11, 24, 45, 47, 84, 130,
  134, 171, 262, 268, 277, 278, 280, and Huawei's own 350, 351, 367, 370, 373, 65381. One text file with all of them
  is fine.

If you know another way to see what your ONT answers the OLT (a log, a diagnostic page), say so in the "data from my
original ONT" form. The file holds values of your own unit: hand it over as described below, never in public.

## What we need
The ONT's answers **after its OLT has set it up**, for these values:

| Value | Models | Why we cannot read it from the firmware |
|---|---|---|
| ONU-G traffic management option (256.4), under a Huawei OLT | all three | the OLT's own setting decides it |
| ONT2-G current connectivity mode (257.12) | all three | 0 until the OLT sets it, then the OLT's value |
| PPTP Ethernet UNI max frame size (11.8) | EG8145V5 | read from the LAN ports at run time |
| ANI-G SR indication and GEM block length (263.1, 263.3) | EG8145V5 | the PON chip answers them at run time |
| PPTP Ethernet UNI expected type (11.1), under a Huawei OLT | HG8010H, HG8240H | depends on the type of OLT the ONT keeps |

The best form is a log of the whole registration, with every request and every answer.

## Never
Do not reset the ONT, change its settings or load other firmware to get this data.

## Hand it over
Save what you get as a file. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick the file.
- The module reads pcap / pcapng and plain hex OMCI frames, and removes serial numbers, passwords and addresses.
- Any other file can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste it into an issue or a chat.
