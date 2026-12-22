# Improve an ONT model

The module presents itself to the OLT as the ONT model you picked. GPON > ONT Profile shows how well the module knows that
model, and what would make it better.

**What a contribution is:** data taken from your ORIGINAL ONT, the one your operator installed. Usually that is the log of
what the OLT asked it and what it answered.

**How it travels:** as a FILE, through the module's own form and nothing else: "Send data from my original ONT…"
([where the form is](#where-the-form-is)).
- A file the module can read as OMCI messages is scrubbed first: serial numbers, passwords, LOIDs and addresses are removed.
- Any other file can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.
- When the module has internet access, it posts the report itself, under your GitHub sign-in. When it has none, you finish
  in your browser: "Download the file", then "Open on GitHub" (everything is filled in), drag the file into the issue's text
  box and submit the issue. The issue and the file are public.

Never paste the output into an issue, a chat or a private message.

| Original ONT | Page |
|---|---|
| PT Inovação ONT7-SFU (BroadLight) | [ptin-ont7.md](ptin-ont7.md) |
| D-Link DPN-FX3060V | [dlink-dpn-fx3060v.md](dlink-dpn-fx3060v.md) |
| Nokia G-010G-D | [nokia-g010g-d.md](nokia-g010g-d.md) |
| Skyworth GN630V, SK-G7220 · MitraStar GPT-2742GX4X5v6 | [skyworth-mitrastar.md](skyworth-mitrastar.md) |
| Realtek-based: Leox LXT-010S-H, Sercomm FG1000R, Technicolor AFM0003TIM, TP-Link XZ005-G6, ERTH MPR 615, Electra G22, Junuo GP87, Ubiquiti Wave Fiber ONU | [realtek.md](realtek.md) |
| Huawei (HG8010H, HG8240H, EG8145V5) | [huawei.md](huawei.md) (one way known, on one firmware) |
| ZTE (F601, F6600P) | [zte.md](zte.md) (no command known yet) |

If the module says that it works on your line, that helps too: "Report that it works on my line…", in the same two places.

## Where the form is

- GPON > ONT Profile > "Help improve this model": the two buttons, with what is still wanted for your model. ONT Profile is
  an expert page. If the GPON menu does not list it, turn on "Expert mode" on GPON > ONU Configuration.
- GPON > PON Logger > "Report to the project": the same form, in both modes. Choose "Data from my original ONT" or "It works
  on my line". Use it when ONT Profile shows no "Help improve this model".

Both need the module to run as a named model. If your original ONT is not among the models, the two choices are greyed
out: open a "Data from my original ONT" issue in this repository, say which ONT it is and how you can get into it, and keep
the file until the project asks for it.

## Giving the module internet access

Not needed: the report works without it. If you want the module to post by itself, it needs two things:

1. On the router: give it an address on the module's management network, and allow that network out to the internet.
2. On the module: Network › Interfaces › LCT › Edit. Set that router address as the IPv4 gateway, and under Advanced
   Settings a DNS server (for example, the same address).

The report form says what is missing now (a default route, a name server, or an answer from GitHub) and has a "Check
again" button.
