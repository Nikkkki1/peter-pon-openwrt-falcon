/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCI_CLI_H
#define OMCI_CLI_H

#define OMCI_CLI_OBJECT    "omcid"
#define OMCI_CLI_METHOD    "cli"
#define OMCI_CLI_LINE_MAX  63999u
/* a page of text: under ubus's 1 MiB message (UBUS_MAX_MSGLEN) with room, mib.dump's default page size */
#define OMCI_CLI_PAGE      (256u * 1024u)
/* the whole reply omcid builds (the FIFO server's reply buffer: the largest measured reply, `mda` of the PPTP MIB, is 245,922 B) */
#define OMCI_CLI_REPLY_CAP (4u << 20)
#define OMCI_CLI_HOLD_MS   30000u

#endif
