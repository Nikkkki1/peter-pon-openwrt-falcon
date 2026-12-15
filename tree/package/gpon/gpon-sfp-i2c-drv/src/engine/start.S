/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_i2c_tc entry: mod_sfp_i2c points TC2's TCRestart here (SFP_TC_LINK + 0). A stack, then engine_main, which never returns;
 * if it did, park for good. The header follows at SFP_TC_HDR_OFF (engine.ld). */
	.set	noreorder
	.section .text.entry, "ax"
	.globl	_start
_start:
	la	$sp, __stack_top
	jal	engine_main
	nop
1:	wait
	b	1b
	nop
