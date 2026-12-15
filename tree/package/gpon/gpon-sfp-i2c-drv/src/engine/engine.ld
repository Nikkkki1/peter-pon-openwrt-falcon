/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_i2c_tc.bin: linked at SFP_TC_LINK (= vpe1_load_addr, KSEG0), entry at +0, struct sfp_tc_hdr at +0x20 (../sfp_i2c_tc.h).
 * The header's build fields are written here; the engine writes the rest. The host copies image_size bytes and zeroes up to
 * mem_size (bss + stack). */
OUTPUT_ARCH(mips)
ENTRY(_start)
SIZEOF_HDR = 156;
SECTIONS
{
	. = 0x83F00000;
	.text : {
		KEEP(*(.text.entry))
		. = 0x20;
		hdr = .;
		LONG(0x53465054)			/* magic 'SFPT' */
		LONG(4)					/* version (sfp_i2c_tc.h SFP_TC_VERSION) */
		LONG(SIZEOF_HDR)
		LONG(0x83F00000)			/* link */
		LONG(__image_end - 0x83F00000)		/* image_size */
		LONG(__mem_end - 0x83F00000)		/* mem_size */
		. = 0x20 + SIZEOF_HDR;
		*(.text .text.*)
	}
	.rodata : { *(.rodata .rodata.*) }
	.data : { *(.data .data.* .sdata .sdata.*) }
	. = ALIGN(4);
	__image_end = .;
	.bss (NOLOAD) : { *(.bss .bss.* .sbss .sbss.* COMMON) }
	. = ALIGN(16);
	. += 0x1C0;
	__stack_top = .;
	__mem_end = .;
	/DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.MIPS.options) *(.comment) *(.note*) *(.pdr) *(.gnu.attributes) *(.eh_frame*) }
}
