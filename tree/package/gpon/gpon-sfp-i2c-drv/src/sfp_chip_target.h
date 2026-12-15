/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef SFP_CHIP_TARGET_H
#define SFP_CHIP_TARGET_H

#define SFP_CT_PAGE		8	/* the chip's write page (hp_chip_write's HP_W_PAGE) */
#define SFP_CT_PAGES_MAX	11	/* pages per write at most (hp_chip_write's HP_W_PAGES_MAX): 1-11 */

enum sfp_ct_verdict {
	SFP_CT_SAME = 0,	/* equal to the copy */
	SFP_CT_FIELDS,		/* admitted: the vendor fields and the checksums */
	SFP_CT_TEST255,		/* admitted: byte 255 alone */
	SFP_CT_BAD_BYTE,	/* refused: a byte outside the fields differs */
	SFP_CT_BAD_ID,		/* refused: bytes 0-1 are not 0x03 0x04 */
	SFP_CT_BAD_CC_BASE,	/* refused: byte 63 is not the sum of bytes 0-62 */
	SFP_CT_BAD_CC_EXT,	/* refused: byte 95 is not the sum of bytes 64-94 */
	SFP_CT_TOO_MANY,	/* refused: more than SFP_CT_PAGES_MAX pages differ */
	SFP_CT_REPAIR,		/* admitted: a copy with a wrong checksum, any byte of 8-95 (last: the others keep their values) */
};

/* the bytes a FIELDS target may change */
static inline int sfp_ct_field(unsigned int i)
{
	return i == 12 || (i >= 20 && i <= 35) || (i >= 37 && i <= 59) || i == 63 || (i >= 68 && i <= 91) || i == 95;
}

static inline unsigned char sfp_ct_sum(const unsigned char *b, unsigned int from, unsigned int to)
{
	unsigned int i, s = 0;

	for (i = from; i <= to; i++)
		s += b[i];
	return (unsigned char)s;
}

/* the bytes a REPAIR target may change: the eleven pages 8-95 */
static inline int sfp_ct_repair_byte(unsigned int i)
{
	return i >= 8 && i <= 95;
}

/* the copy holds a module's data (bytes 0-1 = 0x03 0x04; never judged by its checksums) */
static inline int sfp_ct_copy_valid(const unsigned char *copy)
{
	return copy[0] == 0x03 && copy[1] == 0x04;
}

static inline int sfp_ct_admit(const unsigned char *copy, const unsigned char *target, unsigned char *allow)
{
	unsigned int i, n = 0, last = 0, pages = 0;
	int repair;

	for (i = 0; i < 32; i++)
		allow[i] = 0;
	for (i = 0; i < 256; i++)
		if (copy[i] != target[i]) {
			n++;
			last = i;
		}
	if (!n)
		return SFP_CT_SAME;
	if (n == 1 && last == 255) {
		allow[31] = 0x80;
		return SFP_CT_TEST255;
	}
	/* the copy's own checksums decide which rule judges the target */
	repair = copy[63] != sfp_ct_sum(copy, 0, 62) || copy[95] != sfp_ct_sum(copy, 64, 94);
	for (i = 0; i < 256; i++)
		if (copy[i] != target[i] && !(repair ? sfp_ct_repair_byte(i) : sfp_ct_field(i)))
			return SFP_CT_BAD_BYTE;
	if (target[0] != 0x03 || target[1] != 0x04)
		return SFP_CT_BAD_ID;
	if (target[63] != sfp_ct_sum(target, 0, 62))
		return SFP_CT_BAD_CC_BASE;
	if (target[95] != sfp_ct_sum(target, 64, 94))
		return SFP_CT_BAD_CC_EXT;
	for (i = 0; i < 256; i += SFP_CT_PAGE) {
		unsigned int k;

		for (k = i; k < i + SFP_CT_PAGE; k++)
			if (copy[k] != target[k]) {
				pages++;
				break;
			}
	}
	/* both rules keep inside bytes 8-95 = pages 1-11: eleven pages at most, so this cannot fire today; it stays as the limit the
	 * write routine enforces too */
	if (pages > SFP_CT_PAGES_MAX)
		return SFP_CT_TOO_MANY;
	for (i = 0; i < 256; i++)
		if (repair ? sfp_ct_repair_byte(i) : sfp_ct_field(i))
			allow[i >> 3] |= (unsigned char)(1u << (i & 7));
	return repair ? SFP_CT_REPAIR : SFP_CT_FIELDS;
}

#endif
