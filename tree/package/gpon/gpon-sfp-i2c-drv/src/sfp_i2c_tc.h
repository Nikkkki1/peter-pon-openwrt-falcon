/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef SFP_I2C_TC_H
#define SFP_I2C_TC_H

#define SFP_TC_FW_NAME		"sfp_i2c_tc.bin"
#define SFP_TC_LINK		0x83F00000u	/* = vpe1_load_addr on our cmdline; the host refuses any other */
#define SFP_TC_WINDOW		0x4000u
#define SFP_TC_HDR_OFF		0x20u
#define SFP_TC_MAGIC		0x53465054u	/* 'SFPT' */
#define SFP_TC_VERSION		4u
#define SFP_TC_TC		2		/* the thread context */
#define SFP_TC_VPE		1		/* UP: the VPE it is bound to, its own. SMP: the VPE whose ICU carries GPIO1 (CPU0's),
						 * shared with that Linux CPU — mod_sfp_i2c reads it off the ICUs */

/* engine states (hdr.state) — the SMP handshake reads them: a Linux CPU sharing the VPE takes the same interrupt,
 * masks the pin, and unmasks it again only while it reads IDLE */
#define SFP_TC_ST_BOOT		0	/* not started yet (the host zeroed the header) */
#define SFP_TC_ST_IDLE		1	/* about to re-arm the pin and WAIT (published before the re-arm) */
#define SFP_TC_ST_BUSY		2	/* awake: looking at the bus or following a transaction (published right after WAIT) */
#define SFP_TC_LISTEN		0x80u
#define SFP_TC_OFF		0xFFu
#define SFP_TC_FOREIGN_OFF	2u	/* foreign ACKs IN A ROW that turn a LISTEN bank OFF */

struct sfp_tc_hdr {
	/* written by the build */
	u32 magic;		/* SFP_TC_MAGIC */
	u32 version;		/* SFP_TC_VERSION */
	u32 hdr_size;		/* sizeof(struct sfp_tc_hdr) */
	u32 link;		/* SFP_TC_LINK — the address the image runs at */
	u32 image_size;		/* bytes the host copies (the file) */
	u32 mem_size;		/* bytes the engine uses from link: image + bss + stack (the host zeroes past the file) */
	/* written by the engine */
	u32 state;		/* SFP_TC_ST_* */
	u32 seq;		/* +1 after every counter update — the host re-reads until two reads agree */
	u32 wakes;		/* WAIT returns */
	u32 starts;		/* START conditions followed */
	u32 txn;		/* address bytes that matched one of the two banks */
	u32 nomatch;		/* address bytes for someone else (seen whole, from the START) */
	u32 rd_bytes;
	u32 wr_bytes;
	u32 timeouts;		/* a bus edge that never came (the transaction was abandoned) */
	u32 joined_late;	/* START already past when the engine looked (join.h, bit-7 alignment) */
	u32 refused;		/* entered too late to decode the address byte: the host saw a NAK (a miss) */
	u32 busy_ticks;		/* Count ticks (CPU/2) spent following transactions */
	u32 busy_max;		/* the longest one */
	u32 isa0write;
	u32 wp_refused;		/* host data bytes whose change wp[] blocked, in whole or in part */
	/* the engine engages only on its own bus — an SDA fall of its line or a START phase on it */
	u32 strays;		/* wakes with no SDA fall of ours pending and no START phase: another interrupt of the shared VPE */
	u32 clock_only;		/* of those, wakes that found the bus busy: a clock moving without our START (someone else's traffic,
				 * ignored) — non-zero on a host whose cages share SCL */
	u32 bit7_joins;		/* of joined_late, the joins entered in bit 7's HIGH phase (a first look after t_HD;STA + t_LOW) */
	/* a bank serves its address only where no other device answers it. Per bank (0 = A0h, 1 = A2h): */
	u32 foreign_ack[2];	/* LISTEN: whole address bytes ACKed by another device (the second in a row turns the bank OFF) */
	u32 listen_free[2];	/* LISTEN: address bytes nobody ACKed (the bank then serves) */
	u32 listen_undecided[2];	/* LISTEN: samples that decided nothing (a hold, mixed reads, a late join that saw an ACK) */
	u32 contention[2];	/* SERVING: transactions in which a 1 released in step read back 0 (another device driving): the
				 * engine stops driving and LISTENS again */
	u32 held;
	u32 bank[2];		/* what each bank answers now: its address, 0x80 | it (LISTEN), 0xFF (OFF) */
	u32 aways;		/* gaps between two looks longer than the engine's own code allows: TC2 held */
	u32 away_peak;		/* the longest such gap */
	u32 margin_min;		/* the smallest margin a gap NOT counted as away left under its allowance (0xFFFFFFFF = none yet);
				 * near 0 on a unit = the allowance is tight for this SoC */
	u32 rd_cut;		/* bytes of a READ the engine gave up inside, after it had ACKed the address (a bus edge that never
				 * came): SDA released, so the router clocked the rest of that byte as 1s — a status byte read so
				 * shows TX_FAULT and RX_LOS set (A2h 110 = 0xFF). Counted on the abandon path only; each is also one
				 * of `timeouts` */
};

#endif
