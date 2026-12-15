/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_resource_gpe.h"	/* ONU_GPE_LLT_NIL */
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_iqm.h"
#include <linux/unaligned.h>

extern onu_lock_t ictrlc_lock;
extern onu_lock_t octrlc_lock;
extern onu_lock_t link_lock;

#define ONU_RAM_PACKET_BUFFER_OFFSET \
				(sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK)

#define MAX_LENGTH_CHECK 256

static const uint32_t link_port[3] = { 	0,
					ONU_LINK0_SIZE/4,
					(2*ONU_LINK0_SIZE)/4
};

static const uint32_t ictrlc_port[2] = {0, ONU_ICTRLC0_SIZE/4};

/* Fields of "Enqueue Request 0 Parameter Register 1" */
/** Tail LSA
    The logical SSB address of the second PDU segment */
#define NLSA_MASK 0x7FFF0000
/** field offset */
#define NLSA_OFFSET 16
/** PDU Type
    The PDU type is provided by SDMAx as a basic HW classification */
#define PDUT_MASK 0x00007000
/** field offset */
#define PDUT_OFFSET 12

/* Fields of "Enqueue Request 0 Parameter Register 2" */
/** GEM Port Index
    The GEM Port Index is mapped from the GEM Port Identifier in ICTRLG */
#define GPIX_MASK 0x00FF0000
/** field offset */
#define GPIX_OFFSET 16
/** PDU Length
    The PDU Length in Bytes */
#define PLEN_MASK 0x0000FFFF
/** field offset */
#define PLEN_OFFSET 0

/* Fields of "Enqueue Request 0 Parameter Register 3" */
/** Tail LSA
    The logical SSB address of the stored PDU tail */
#define TLSA_MASK 0x7FFF0000
/** field offset */
#define TLSA_OFFSET 16
/** Head LSA
    The logical SSB address of the stored PDU head */
#define HLSA_MASK 0x00007FFF
/** field offset */
#define HLSA_OFFSET 0

/* Fields of Deliver Request Parameter */
/** QOSL
    The logical SSB address of the stored PDU tail */
#define QOSL_MASK 0x7FFF0000
/** field offset */
#define QOSL_OFFSET 16
/** IPN
    Ingress Port Number */
#define IPN_MASK 0x00000F00
/** field offset */
#define IPN_OFFSET 8
/** COL
    Color code */
#define COL_MASK 0x03000000
/** field offset */
#define COL_OFFSET 24
/** CMD
    Command code to the TMU */
#define CMD_MASK 0x0C000000
/** field offset */
#define CMD_OFFSET 26
/** QID
    Defines the target egress queue */
#define QID_MASK 0x00FF0000
/** field offset */
#define QID_OFFSET 16

/* Fields of Schedule Request 0 Parameter Register 1*/
/** Egress Port Number
*/
#define SRQST_EPN_MASK 0x0000007F
/** field offset */
#define SRQST_EPN_OFFSET 0
/** Command Code
    Identifies the command to be performed.
	0x0 ER Enqueue Request (do nor use)
	0x1 SR Schedule Request (use this)
	0x2 BR Backlog Request (do not use)
	0x3 NOP reserved (do not use)
*/
/* Fields of Schedule Request 0 Parameter Register 2*/
#define SRQST_CMD_MASK 0x000C0000
/** field offset */
#define SRQST_CMD_OFFSET 18
/** Source Identifier
    Identifies the OCTRLC as the source of the command.
	53 OCTRLC send the request command from the OCTRLC
*/
#define SRQST_SRC_MASK 0x03F00000
/** field offset */
#define SRQST_SRC_OFFSET 20
/** Destination Identifier
    Identifies the TMU as the destination.
	57 TMU send the request command to the TMU
*/
#define SRQST_DST_MASK 0xFC000000
/** field offset */
#define SRQST_DST_OFFSET 26

/* Fields of Schedule Respond 0 Parameter Register 1*/
/** Segment Count
    Given in number of SSB segments.
*/
#define SRSND_SEGL_MASK 0x000003FF
/** field offset */
#define SRSND_SEGL_OFFSET 0
/** PDU Type
    Defines the type of data packet:
	0x0 ETH Ethernet
	0x1 IP Internet Protocol
	0x2 MPLS MPLS
	0x3 OMCI OMCI
	0x4 RES4 Reserved
	0x5 RES5 Reserved
	0x6 RES6 Reserved
	0x7 CMD Command
*/
#define SRSND_PDUT_MASK 0x0000E000
/** field offset */
#define SRSND_PDUT_OFFSET 13

/* Fields of Schedule Respond 0 Parameter Register 2*/
/** Header Length
    Given in number of bytes.
*/
#define SRSND_HDRL_MASK 0x000000FF
/** field offset */
#define SRSND_HDRL_OFFSET 0
/** Offset Value
    Given in number of bytes.
*/
#define SRSND_OFFS_MASK 0x0000FF00
/** field offset */
#define SRSND_OFFS_OFFSET 8

/* Fields of Schedule Respond 0 Parameter Register 3*/
/** Head Logical Segment Address
    LSA of the first segment that is used to hold the packet data.
*/
#define SRSND_HLSA_MASK 0x00007FFF
/** field offset */
#define SRSND_HLSA_OFFSET 0
/** Tail Logical Segment Address
    LSA of the last segment that is used to hold the packet data.
*/
#define SRSND_TLSA_MASK 0x7FFF0000
/** field offset */
#define SRSND_TLSA_OFFSET 16
/* Fields of Schedule Respond 0 Parameter Register 4*/
/** Body Length
    Given in number of bytes.
*/
#define SRSND_BDYL_MASK 0x0000FFFF
/** field offset */
#define SRSND_BDYL_OFFSET 0

#define REQ_C		(1 << 29)
#define RVAL(val, name) (((val) << name##_OFFSET) & name##_MASK)

STATIC int ssb_octrlc_write(const uint32_t *data);

void ssb_init(void)
{
	link_w32_table(LINK_CTRL_RSR, ctrl, link_port[0]);
	link_w32_table(LINK_CTRL_RSR, ctrl, link_port[1]);
	link_w32_table(LINK_IRNEN_RXR, irnen, link_port[0]);
	link_w32_table(LINK_IRNEN_RXR, irnen, link_port[1]);
	octrlc_w32(OCTRLC_CTRL_RSR | OCTRLC_CTRL_RSX | OCTRLC_CTRL_BMX, ctrl);
}

int ssb_egress_info_read(const uint8_t epn, struct onu_pdu_info *info)
{
	int ret = 0;
	uint8_t cmd = 1, src = 53, dst = 57;
	uint32_t tmp[4] = {0}, cnt = 0, reg;
	unsigned long flags = 0;

	/* reset info values */
	info->len = 0;
	info->segments = 0;
	info->seg_offset = 0;
	info->hlsa = ONU_GPE_LLT_NIL;
	info->tlsa = ONU_GPE_LLT_NIL;

	tmp[0] |= RVAL(epn, SRQST_EPN);
	tmp[1] |= RVAL(cmd, SRQST_CMD);
	tmp[1] |= RVAL(src, SRQST_SRC);
	tmp[1] |= RVAL(dst, SRQST_DST);

	onu_spin_lock_get(&octrlc_lock, ONU_LOCK_MODE_NONE, &flags);

	/* send SCHEDULE_REQUEST */
	ret = ssb_octrlc_write(tmp);
	if (ret != 0)
		goto SSB_EGRESS_INFO_READ_ERROR;

	/* wait SCHEDULE_RESPOND */
	reg = octrlc_r32(len);
	while (((reg & OCTRLC_LEN_PACR_MASK) == 0) && (cnt++ < 3000))
		reg = octrlc_r32(len);
	if (cnt >= 3000) {
		ret = -2;
		goto SSB_EGRESS_INFO_READ_ERROR;
	}
	/* check for SOP */
	if ((octrlc_r32(irnicr) & OCTRLC_IRNEN_SOP) == 0) {
		ONU_DEBUG_ERR("no SOP in equeue");
		ret = -3;
		goto SSB_EGRESS_INFO_READ_ERROR;
	}

	/* read SCHEDULE_RESPOND */
	cnt = 0;
	tmp[cnt++] = octrlc_r32(data0);
	tmp[cnt++] = octrlc_r32(data1);
	/* check for EOP */
	if ((octrlc_r32(irnicr) & OCTRLC_IRNEN_EOP) == 0) {
		ONU_DEBUG_ERR("no EOP in equeue");
		ret = -3;
		goto SSB_EGRESS_INFO_READ_ERROR;
	}
	tmp[cnt++] = octrlc_r32(data0);
	tmp[cnt++] = octrlc_r32(data1);

	onu_spin_lock_release(&octrlc_lock, ONU_LOCK_MODE_NONE, flags);

	/* fill pdu info*/
	info->pdu_type	 = (enum gpe_pdu_type)
			   ((tmp[0] & SRSND_PDUT_MASK) >> SRSND_PDUT_OFFSET);
	info->segments	 =  (tmp[0] & SRSND_SEGL_MASK) >> SRSND_SEGL_OFFSET;
	info->hdr_len	 =  (tmp[1] & SRSND_HDRL_MASK) >> SRSND_HDRL_OFFSET;
	info->bdy_offset =  (tmp[1] & SRSND_OFFS_MASK) >> SRSND_OFFS_OFFSET;
	info->hlsa 	 =  (tmp[2] & SRSND_HLSA_MASK) >> SRSND_HLSA_OFFSET;
	info->tlsa	 =  (tmp[2] & SRSND_TLSA_MASK) >> SRSND_TLSA_OFFSET;
	info->bdy_len	 =  (tmp[3] & SRSND_BDYL_MASK) >> SRSND_BDYL_OFFSET;
	info->len	 =  info->hdr_len + info->bdy_len;
	info->seg_offset =  info->hdr_len ? SBB_SEG_GET(info->hdr_len) : 1;

	if (info->bdy_len && info->segments == 0) {
		info->segments = info->seg_offset +
				 SBB_SEG_GET(info->bdy_len + info->bdy_offset);
	}

	return ret;

SSB_EGRESS_INFO_READ_ERROR:
	onu_spin_lock_release(&octrlc_lock, ONU_LOCK_MODE_NONE, flags);
	return ret;
}

STATIC int link_length_read(const uint8_t idx)
{
	uint32_t reg;
	reg = link_r32_table(len, link_port[idx]);
	return (reg & LINK_LEN_LENR_MASK) >> LINK_LEN_LENR_OFFSET;
}

STATIC void link_data_read(const uint8_t idx, uint32_t *data)
{
	data[0] = link_r32_table(data0, link_port[idx]);
	data[1] = link_r32_table(data1, link_port[idx]);
}

STATIC int link_sop(const uint8_t idx)
{
	return link_r32_table(ctrl, link_port[idx]) & LINK_CTRL_SOP;
}

STATIC int link_eop(const uint8_t idx)
{
	return link_r32_table(ctrl, link_port[idx]) & LINK_CTRL_EOP;
}

void link_data_request(const uint8_t idx)
{
	uint32_t reg;

	if (link_length_read(idx))
		return;

	reg = link_r32_table(ctrl, link_port[idx]);
	link_w32_table(reg | LINK_CTRL_REQ, ctrl, link_port[idx]);
}

int link_fifo_read(const uint8_t idx, uint32_t *pos, const uint32_t max_size, uint32_t *data)
{
	uint32_t i, len, p, scratch[2];
	int ret = -1;

	len = link_length_read(idx);
	if (len == 0)
		return ret;

	for (i = 0; i < len; i++) {
		if (link_sop(idx))
			*pos = 0;
		p = *pos;
		ret = -(link_eop(idx) ^ 1);
		link_data_read(idx, p < max_size ? &data[p] : scratch);
		*pos += 2;
		if (ret == 0)
			break;
	}

	return ret;
}

void link_info_read(const uint32_t *data, struct onu_pdu_info *info)
{
	memset(info, 0x00, sizeof(struct onu_pdu_info));
	info->len = (data[3] & IQM_DRP2_PLEN_MASK) >> IQM_DRP2_PLEN_OFFSET;
	info->segments = SBB_SEG_GET(info->len);
	info->hlsa = (data[2] & IQM_DRP3_HLSA_MASK) >> IQM_DRP3_HLSA_OFFSET;
	info->tlsa = (data[2] & IQM_DRP3_TLSA_MASK) >> IQM_DRP3_TLSA_OFFSET;
}

int ssb_ingress_data_read(const struct onu_pdu_info *info, uint8_t *data)
{
	int ret = 0;
	uint32_t lsa, len = info->len, to_copy;
	uint8_t *ptr;
	unsigned long psa;

	if (data == NULL || info->segments == 0 || info->tlsa == ONU_GPE_LLT_NIL
	    || info->hlsa == ONU_GPE_LLT_NIL || info->len == 0) {
		ret = -1;
		goto err;
	}

	ptr = data;
	lsa = info->hlsa;
	do {
		if (len > ONU_GPE_BUFFER_SEGMENT_SIZE)
			to_copy = ONU_GPE_BUFFER_SEGMENT_SIZE;
		else
			to_copy = len;

		psa =
		    ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
		    (lsa * ONU_GPE_BUFFER_SEGMENT_SIZE);

		memcpy(ptr, (const void *)psa, to_copy);
		ptr += to_copy;

		len -= to_copy;
		if (len)
			lsa = fsqm_llt_read(lsa);
	} while (len);

	if (lsa != info->tlsa)
		ONU_DEBUG_ERR("tlsa & lsa not equal");

err:
	fsqm_segment_free(info->tlsa, info->hlsa, info->segments, info->seg_offset);

	return ret;
}

STATIC int ssb_data_read(const uint32_t max_len, uint8_t *data,
			 const uint32_t hlsa, const uint32_t byte_offset,
			 const uint32_t seg_offset)
{
	uint32_t lsa, len = max_len, to_copy, i;
	uint8_t *ptr;
	unsigned long psa;

	ptr = data;
	lsa = hlsa;

	/* skip offset segments*/
	for (i = 0; i < seg_offset; i++)
		lsa = fsqm_llt_read(lsa);

	to_copy = (len > ONU_GPE_BUFFER_SEGMENT_SIZE) ||
		  (ONU_GPE_BUFFER_SEGMENT_SIZE - byte_offset) < len ?
			ONU_GPE_BUFFER_SEGMENT_SIZE - byte_offset : len;
	psa = ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
	      (lsa * ONU_GPE_BUFFER_SEGMENT_SIZE) + byte_offset;

	while (len) {
		memcpy(ptr, (const void *)psa, to_copy);
		ptr += to_copy;

		len -= to_copy;

		to_copy = len > ONU_GPE_BUFFER_SEGMENT_SIZE ?
				ONU_GPE_BUFFER_SEGMENT_SIZE : len;
		if (len)
			lsa = fsqm_llt_read(lsa);

		psa = ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
		      (lsa * ONU_GPE_BUFFER_SEGMENT_SIZE);
	}

	return 0;
}

int ssb_egress_data_read(const struct onu_pdu_info *info, uint8_t *data)
{
	int ret = 0;

	if(info->tlsa == ONU_GPE_LLT_NIL || info->hlsa == ONU_GPE_LLT_NIL)
		return -1;

	if (data == NULL || info->segments == 0 ||
	    info->len == 0 || info->pdu_type != GPE_PDU_TYPE_ETH ||
	    info->hdr_len + info->bdy_offset + info->bdy_len >
	    info->segments * ONU_GPE_BUFFER_SEGMENT_SIZE ||
	    info->bdy_offset > ONU_GPE_BUFFER_SEGMENT_SIZE ||
	    info->seg_offset > info->segments) {
		ret = -1;
		goto err;
	}

	/* read Ethernet packet header*/
	ssb_data_read(info->hdr_len, data, info->hlsa, 0, 0);

	/* read Ethernet packet body*/
	ssb_data_read(info->bdy_len, &data[info->hdr_len], info->hlsa,
		      info->bdy_offset, info->seg_offset);

err:
	fsqm_segment_free(info->tlsa, info->hlsa, info->segments, info->seg_offset);

	return ret;
}

STATIC int ssb_seg_write_hdr_tag(const uint16_t lsa, const uint32_t len,
				 const uint8_t *data, const uint32_t *hdr,
				 const uint32_t tag)
{
	uint8_t *dst;
	int32_t space = ONU_GPE_BUFFER_SEGMENT_SIZE;	/* SIGNED */
	int32_t rest;
	uint32_t hdr_len, consumed = 0;

	dst = (uint8_t *)(ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
			  (uint32_t)(lsa * ONU_GPE_BUFFER_SEGMENT_SIZE));

	if (hdr) {
		hdr_len = get_unaligned_be32(hdr);
		if (hdr_len) {
			memcpy(dst, (const uint8_t *)hdr + 4, hdr_len);
			dst += hdr_len;
			space -= (int32_t)hdr_len;
		}
	}

	if (tag && space >= 16 && len >= 12) {
		memcpy(dst, data, 12);			/* DA + SA */
		put_unaligned_be32(tag, dst + 12);
		dst += 16;
		data += 12;
		space -= 16;
		consumed = 12;
	}

	rest = (int32_t)(len - consumed);
	if (rest > space)
		rest = space;
	if (rest <= 0)
		return (int)consumed;

	memcpy(dst, data, (size_t)rest);

	return (int)(consumed + (uint32_t)rest);
}

int ssb_data_write(const uint32_t max_len, const uint8_t *data,
		   uint32_t *hlsa, uint32_t *tlsa,
		   const uint32_t *hdr, const uint32_t tag)
{
	uint32_t i, len, segments = 1, total;
	int written, first = 1;
	const uint8_t *ptr;

	ptr = data;
	len = max_len;
	total = max_len;
	if (hdr)
		total += get_unaligned_be32(hdr);
	if (tag)
		total += 4;

	*hlsa = *tlsa = fsqm_segment_alloc();
	if (*tlsa == ONU_GPE_LLT_NIL) {
		return -1;
	}

	do {
		written = ssb_seg_write_hdr_tag((uint16_t)*tlsa, len, ptr,
						first ? hdr : NULL,
						first ? tag : 0);
		first = 0;
		ptr += written;
		len -= (uint32_t)written;

		if (len) {
			i = *tlsa;
			*tlsa = fsqm_segment_alloc();
			if (*tlsa == ONU_GPE_LLT_NIL) {
				fsqm_segment_free((uint16_t)i, (uint16_t)*hlsa, segments, 0);
				return -1;
			}
			fsqm_llt_write(i, *tlsa);
			segments++;
		} else {
			fsqm_llt_write(*tlsa, ONU_GPE_LLT_NIL);
		}

	} while (len);

	return (int)total;
}

static int ssb_link0_write(const uint32_t *data)
{
	const uint32_t idx = 0;
	const uint32_t len = 4;
	int ret = 0;
	uint32_t tmp, i, cnt;
	unsigned long flags = 0;
	unsigned long irqf;

	onu_spin_lock_get(&link_lock, ONU_LOCK_MODE_NONE, &flags);
	local_irq_save(irqf);

	for (i = 0; i < len;) {
		cnt = 0;
		do {
			tmp = link_r32_table(len, link_port[idx]) &
							LINK_LEN_LENX_MASK;
			cnt++;
		} while (tmp == 0 && cnt < 1000);
		if (cnt == 1000) {
			ONU_DEBUG_ERR("[link%d] no free TX link element", idx);
			ret = -1;
			break;
		}
		if (i == 0) {
			tmp = link_r32_table(ctrl, link_port[idx]);
			link_w32_table(tmp | LINK_CTRL_SOP, ctrl,
				       link_port[idx]);
		}
		if (i == len - 2) {
			tmp = link_r32_table(ctrl, link_port[idx]);
			link_w32_table(tmp | LINK_CTRL_EOP, ctrl,
				       link_port[idx]);
		}
		link_w32_table(data[i++], data0, link_port[idx]);
		link_w32_table(data[i++], data1, link_port[idx]);
	}
	local_irq_restore(irqf);

	(onu_spin_lock_release)(&link_lock, ONU_LOCK_MODE_NONE, flags,
				"ssb_link0_write");

	return ret;
}

STATIC int ssb_ictrlc_write(const uint8_t idx, const uint32_t len,
			    const uint32_t *data)
{
	int ret = 0;
	uint32_t tmp, i, cnt;
	unsigned long flags = 0;
	unsigned long irqf;

	if (idx > 1 || len < 2 || len % 2)
		return -1;

	onu_spin_lock_get(&ictrlc_lock, ONU_LOCK_MODE_NONE, &flags);
	local_irq_save(irqf);

	for (i = 0; i < len;) {
		cnt = 0;
		do {
			tmp = ictrlc_r32_table(len, ictrlc_port[idx]) &
							ICTRLC_LEN_LENX_MASK;
			cnt++;
		} while (tmp == 0 && cnt < 1000);

		if (cnt == 1000) {
			ONU_DEBUG_ERR(	"[ictrlc%d] no free TX link element",
					idx);
			ret = -1;
			break;
		}
		if (i == 0)
			ictrlc_w32_table_mask(	0, ICTRLC_CTRL_SOP, ctrl,
						ictrlc_port[idx]);
		if (i == len - 2)
			ictrlc_w32_table_mask(	0, ICTRLC_CTRL_EOP, ctrl,
						ictrlc_port[idx]);

		ictrlc_w32_table(data[i++], data0, ictrlc_port[idx]);
		ictrlc_w32_table(data[i++], data1, ictrlc_port[idx]);
	}
	local_irq_restore(irqf);

	onu_spin_lock_release(&ictrlc_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

STATIC int ssb_octrlc_write(const uint32_t *data)
{
	uint32_t tmp, cnt;

	octrlc_w32(OCTRLC_CTRL_RSR | OCTRLC_CTRL_RSX | OCTRLC_CTRL_BMX, ctrl);

	cnt = 0;
	do {
		tmp = octrlc_r32(len) & OCTRLC_LEN_LENX_MASK;
		cnt++;
	} while (tmp == 0 && cnt < 1000);
	if (cnt == 1000) {
		ONU_DEBUG_ERR("[octrlc] no free TX link element");
		return -1;
	}
	octrlc_w32_mask(0, OCTRLC_CTRL_SOP | OCTRLC_CTRL_EOP, ctrl);
	octrlc_w32(data[0], data0);
	octrlc_w32(data[1], data1);
	octrlc_w32(0, ctrl);

	return 0;
}

/*  OMCI data is sent by writing the data into a segment of the shared buffer
    (SSB). The buffer segment address is then handed over to the Egress Queue
    Manager (TMU).
    The egress queue number is defined by
    n = ONU_GPE_EGRESS_QUEUE_OMCI if only a single queue is used or by
    n = ONU_GPE_EGRESS_QUEUE_OMCI_LOW and n = ONU_GPE_EGRESS_QUEUE_OMCI_HIGH
    if separate queues are used for high and low priority OMCI messages.

    Hardware Programming Details
    - Get a free segment of the SSB from the FSQM
      Logical Segment Address = FSQM.OMQ.LSA
    - Write the OMCI data to the SSB segment
    - Send an enqueue command to the TMU
*/
/*
	QOSL = 48D
(OMCI payload length, including CRC field)
PDUT = 1 (OMCI)
IPN = 7 (ingress port number is dont care)
TICK = 0 (no ticketing is performed on the OMCI traffic)
R = 0 (no re-sequencing)
U = 0 (no calendar update)
C = 1 (send command to TMU)
CMD = 1 (unicast)
COL = 1 (green)
PLEN = 44D (OMCI data length in SSB for short OMCI, not including the CRC;
in case of longer OMCI messages according to the actual length)
TLSA = logical segment number of the last OMCI data segment in the SSB
HLSA = logical segment number of the first OMCI data segment in the SSB
(for short OMCI messages TLSA and HLSA are equal)
This message is then sent to the Link 1 Interface according
	*/
int ssb_equeue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag)
{
	int ret = 0;
	uint32_t hlsa, tlsa, total;
	uint32_t tmp[4] = {0,0,0,0};
	uint32_t qosl;
	const uint32_t ipn = 7;
	const uint32_t col = 1;
	const uint32_t cmd = 1;
	const uint32_t gpix = (uint32_t)gem_port_index;

	ret = ssb_data_write(plen, data, &hlsa, &tlsa, hdr, tag);

	if (ret < 0)
		return ret;

	total = (uint32_t)ret;
	qosl = total + 4;

	ONU_DEBUG_MSG("ssb_equeue_write: hlsa %x tlsa %x plength %d tag %x",
		      hlsa, tlsa, (int)total, tag);

	tmp[0] |= RVAL(ipn, IPN);
	tmp[0] |= RVAL(pdu_type, PDUT);
	tmp[0] |= RVAL(qosl, QOSL);
	tmp[1] |= RVAL(qid, QID);
	tmp[2] |= RVAL(hlsa, HLSA);
	tmp[2] |= RVAL(tlsa, TLSA);
	tmp[3] |= RVAL(total, PLEN);
	tmp[3] |= RVAL(gpix, GPIX);
	tmp[3] |= RVAL(col, COL);
	tmp[3] |= RVAL(cmd, CMD);
	tmp[3] |= REQ_C;

	ret = ssb_link0_write(tmp);
	if (ret != 0)
		fsqm_segment_free((uint16_t)tlsa, (uint16_t)hlsa,
				  SBB_SEG_GET(total), 0);

	return ret;
}

/**
    QID
        - Ingress queue of CPU for data in upstream direction (to the OLT)
	  ONU_GPE_INGRESS_QUEUE_CPU_US (4)
        - Ingress queue of CPU for data in downstream direction (to the LAN
          ports) ONU_GPE_INGRESS_QUEUE_CPU_DS (8)

*/
int ssb_iqueue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag)
{
	int ret = 0;
	uint8_t ictrlc_idx;
	uint32_t hlsa, tlsa, total;
	uint32_t gpix = gem_port_index;
	uint32_t tmp[4] = {0};

	if (pdu_type != GPE_PDU_TYPE_ETH)
		return -1;

	if (qid == ONU_GPE_INGRESS_QUEUE_CPU_US) {
		ictrlc_idx = 0;
	} else if (qid == ONU_GPE_INGRESS_QUEUE_CPU_DS) {
		ictrlc_idx = 1;
	} else {
		return -1;
	}

	if (iqm_is_backpressure_asserted(qid)) {
		ONU_DEBUG_ERR(	"ssb_iqueue_write: can't write ingress queue "
				"BP asserted");
		return -1;
	}

	ret = ssb_data_write(plen, data, &hlsa, &tlsa, hdr, tag);
	if (ret < 0)
		return ret;

	total = (uint32_t)ret;

	ONU_DEBUG_MSG("ssb_iqueue_write: hlsa %x tlsa %x", hlsa, tlsa);

	tmp[0] |= RVAL(pdu_type, PDUT);
	/* Set Head and Tail, NLSA field set to 0 by default*/
	tmp[2] |= RVAL(hlsa, HLSA);
	tmp[2] |= RVAL(tlsa, TLSA);
	tmp[3] |= RVAL(total, PLEN);
	tmp[3] |= RVAL(gpix, GPIX);

	/* Send ENQUEUE_REQUEST message*/
	ret = ssb_ictrlc_write(ictrlc_idx, 4, tmp);
	if (ret != 0) {
		fsqm_segment_free((uint16_t)tlsa, (uint16_t)hlsa,
				  SBB_SEG_GET(total), 0);
		return ret;
	}

	return 0;
}

int ssb_cmd_write(const uint16_t lsa, const uint32_t len, const uint8_t *cmd)
{
	int ret = 0;
	uint32_t tmp[4] = {0};

	if (len > ONU_GPE_BUFFER_SEGMENT_SIZE || lsa == ONU_GPE_LLT_NIL || !cmd)
		return -1;

	if (iqm_is_backpressure_asserted(ONU_GPE_INGRESS_QUEUE_CPU_DS)) {
		ONU_DEBUG_ERR(	"ssb_cmd_write: can't write ingress queue "
				"BP asserted");
		return -1;
	}

	if (ssb_seg_write_hdr_tag(lsa, len, cmd, NULL, 0) != (int)len)
		return -1;

	tmp[0] |= RVAL(GPE_PDU_TYPE_CMD, PDUT);
	tmp[2] |= RVAL((uint32_t)lsa, HLSA);
	tmp[2] |= RVAL((uint32_t)lsa, TLSA);
	tmp[3] |= RVAL(len, PLEN);
	tmp[3] |= RVAL(0xFF, GPIX);

	/* Send ENQUEUE_REQUEST message*/
	ret = ssb_ictrlc_write(1, 4, tmp);
	if (ret != 0)
		return ret;

	return ret;
}

/** The OMCI messages can be received either directly from the OMCI ingress
    queue (before SCE processing) or from one or two egress queues (one per
    OMCI priority, after SCE processing).

    The first revision of this function supports only default-size OMCI messages
    (48 byte).
    \todo larger OMCI message support shall be added later if needed

    Note: The raw data format is different in ingress and egress queues.

    Hardware Programming Details - Read from Egress Queue
    - Send a "schedule request" command to the TMU, with the given egress
      port number, either
      - ONU_GPE_EGRESS_QUEUE_OMCI or
      - ONU_GPE_EGRESS_QUEUE_OMCI_LOW or
      - ONU_GPE_EGRESS_QUEUE_OMCI_HIGH
      The "request identifier" is set to "CPU", the coprocessor identifier is
      set to "TMU", the command code is "schedule request".
    - Read the corresponding "schedule response"
      The response request delivers
      - SEGL: number of 64-byte data segments; shall be 2 for 48-byte OMCI
        (1 header segment and one tail segment), else return an error code.
      - HLSA: Logical segment address of the header segment; this is a pointer
        to a segment within the SSB (Shared Segment Buffer).
      - TLSA: Logical segment address of the tail segment
      - HDRL: Header length; we need to distinguish if HDRL =< 64 (then we have
        a single header segment) or if HDRL > 64 (then we have multiple header
        segments.
      - OFFS: Offset; this defines the number of bytes that must be skipped in
        the segment that follows the (last) header segment. We need a case check
        here, if OFFS > 64 we have more than one segment to skip.
      - PDUT: PDU type, must be OMCI, else return an error code

      Other return values are of no interest here and shall be ignored.
    - Read the data segments from the SSB.
    - Free the data segments by writing to
      FSQM.IMQ.TLSA = TLSA
      FSQM.IMQ.HLSA = HLSA
      t.b.d.        = SEGL
    - Reassemble the data segments and return the message in nOMCI_Message[]
      according to the description in chapter
      "OMCI Data Reception  Default Size" of the UMPR.
*/
#if 0
int ssb_equeue_read(const uint8_t qid, const uint32_t max_len, uint8_t *data,
		    uint32_t *ret_len)
{
	int ret = -1;
	(void)qid;

	memset(data, 0, max_len);
	*ret_len = 0;

	return ret;
}
#endif


#include "drv_onu_abi751.h"	/* onu_ssb_check prototype (ABI row 21) */
#include "ifxos_time.h"	/* IFXOS_MSecSleep — the march sleeps 5..205 ms between passes */
#include "drv_onu_reg_base.h"	/* ONU_SBS0RAM_BASE, ONU_SBS0CTRL_BASE */

static uint32_t ssb_seg_status[ONU_GPE_LLT_MAX];
static uint8_t  ssb_failed_segments;	/* "failed segments found" (wraps at 256, as the vendor's does) */
static uint8_t  ssb_failed_words;	/* "failed words found" */
static uint8_t  ssb_fixed_rar;		/* "segments fixed - RAR" */
static uint16_t ssb_fixed_hold;		/* "segments fixed - hold" */
static uint16_t ssb_checked_once;	/* segments whose counter ever reached 1 */
static uint16_t ssb_last_segment;	/* the /proc listing's window anchor */

struct ssb_test_record {
	uint32_t psa;		/* +0x00 segment address in SBS0RAM (KSEG1) */
	uint32_t sig[16];	/* +0x04 first mismatch signature per word: pattern ^ readback */
	uint8_t mask_hi;	/* +0x44 failed-word bitmap, high byte */
	uint8_t mask_lo;	/* +0x45 failed-word bitmap, low byte */
} __attribute__((packed));

static inline uint16_t ssb_rec_mask(const struct ssb_test_record *rec)
{
	return (uint16_t)((rec->mask_hi << 8) | rec->mask_lo);
}

static uint32_t ssb_segment_psa(const uint32_t seg)
{
	uint32_t base = sbs0ctrl_r32(bar1);

	return ONU_SBS0RAM_BASE + (seg << 6) + (base & 0x00078000);
}

static int ssb_segm_test(const uint32_t seg, const uint32_t pattern,
			 struct ssb_test_record *rec)
{
	volatile uint32_t *psa, *p;
	uint32_t sleep_ms = 5, new_sig = 0, w, v, mask;
	unsigned int pass;

	if (seg == ONU_GPE_LLT_NIL)
		return -1;
	psa = (volatile uint32_t *)ssb_segment_psa(seg);
	rec->psa = (uint32_t)psa;
	ONU_DEBUG_MSG("SSB test buffer #%d psa=%p", seg, psa);
	for (;;) {
		for (p = psa; p != psa + 16; p++)
			*p = pattern;
		IFXOS_MSecSleep(sleep_ms);
		for (pass = 5; pass != 0; pass = (pass - 1) & 0xffff) {
			for (w = 0; w < 16; w++) {
				v = psa[w];
				if (pattern == v)
					continue;
				mask = (uint32_t)(ssb_rec_mask(rec) | (1u << w)) & 0xffff;
				rec->mask_hi = (uint8_t)(mask >> 8);
				rec->mask_lo = (uint8_t)mask;
				if (rec->sig[w] != 0)
					continue;
				new_sig++;
				rec->sig[w] = pattern ^ psa[w];
			}
		}
		sleep_ms += 0x32;	/* 5, 55, 105, 155, 205 — then 255 terminates: 5 write passes */
		if (sleep_ms == 0xff)
			break;
	}
	return (int)new_sig;
}

static void ssb_segm_stat_update(const struct ssb_test_record *rec, const uint8_t n_failed,
				 const uint32_t seg)
{
	ssb_failed_words = (uint8_t)(ssb_failed_words + n_failed);
	ssb_failed_segments++;
	if (seg < ONU_GPE_LLT_MAX)	/* ours: the vendor's driver has no bound here; a segment past the table skips the status update */
		ssb_seg_status[seg] = (ssb_seg_status[seg] & 0xffff0000u) | ssb_rec_mask(rec);
}

void ssb_segm_tst_rslt_print(const struct ssb_test_record *rec)
{
	uint32_t w;

	ONU_DEBUG_ERR("SSB test - failed segment found");
	ONU_DEBUG_ERR("    segment address:  0x%08X", rec->psa);
	ONU_DEBUG_ERR("    failed words positions:  0x%04x", ssb_rec_mask(rec));
	for (w = 0; w < 16; w++)
		ONU_DEBUG_ERR("    word at address 0x%08X: 0x%08X", rec->psa + 4 * w, rec->sig[w]);
}

void get_slices_addresses(const struct ssb_test_record *rec, uint32_t *out, uint8_t *count)
{
	uint32_t i, mask = ssb_rec_mask(rec);
	uint8_t n = 0;

	for (i = 0; i < 4; i++) {
		if (((mask >> (4 * i)) & 0xf) == 0)
			continue;
		out[n] = 0x00020000u | ((i + (rec->psa >> 4)) & 0x1ffff);
		ONU_DEBUG_ERR("calculated RAR value: 0x%08x", out[n]);
		n = (uint8_t)(n + 1);
	}
	*count = n;
}

static int ssb_segm_rar_retire(const struct ssb_test_record *rec)
{
	uint32_t rar[9], slices[4];
	uint32_t k, i = 0;
	uint8_t count, free_slots = 9, placed;

	get_slices_addresses(rec, slices, &count);
	ssb_rar_get(rar);
	for (k = 0; k < 9; k++)
		if (rar[k] != 0)
			free_slots = (uint8_t)(free_slots - 1);
	if (free_slots < count)
		return 2;
	for (placed = 0; placed != count; placed = (uint8_t)(placed + 1)) {
		/* `i < 9` is ours; it never ends the scan in a reachable state (free_slots >= count was checked) */
		while (i < 9 && rar[i] != 0)
			i = (i + 1) & 0xff;
		if (i < 9)
			rar[i] = slices[placed];
	}
	ssb_rar_set(rar);
	return 0;
}

int ssb_segm_test_range(uint32_t seg_count, const uint32_t pattern, uint32_t *masks,
			uint32_t *addrs, const uint32_t ring)
{
	uint32_t patterns[6] = { 0xFFFFFFFF, 0x00000000, 0x55555555, 0xAAAAAAAA,
				 0x33333333, 0xCCCCCCCC };
	struct ssb_test_record rec;
	uint32_t failed = 0, i = 0, seg = 0;
	unsigned int p;
	int r, rr;

	seg_count &= 0xff;
	rec.psa = 0;
	ONU_DEBUG_MSG("SSB test for %d segments START", seg_count);
	while (i != seg_count) {
		seg = fsqm_segment_alloc();
		if (seg == ONU_GPE_LLT_NIL) {
			ONU_DEBUG_ERR("SSB test - no free segment");
			return -1;
		}
		memset(&rec, 0, sizeof(rec));
retest:
		ONU_DEBUG_MSG("SSB segment #%d under test", seg);
		if (pattern != 0) {
			r = ssb_segm_test(seg, pattern, &rec);
		} else {
			r = 0;
			for (p = 0; p < 6; p++) {
				r = ssb_segm_test(seg, patterns[p], &rec);
				if (r != 0)
					break;
			}
		}
		if (r != 0) {
			failed++;
			if ((r & 0xff) != 0)
				ssb_segm_stat_update(&rec, (uint8_t)(r & 0xff), seg);
			ssb_segm_tst_rslt_print(&rec);
		}
		if (seg < ONU_GPE_LLT_MAX) {	/* ours: the vendor's driver has no bound here; a segment past the table skips the status update */
			uint32_t w = ssb_seg_status[seg];
			uint32_t cnt = ((w >> 18) + 1) & 0x3fff;

			w = (w & ~(0x3fffu << 18)) | (cnt << 18);
			ssb_seg_status[seg] = w;
			if (cnt == 1)
				ssb_checked_once++;
		}
		ssb_last_segment = (uint16_t)seg;
		if (r == 0) {
			fsqm_segment_free(seg, seg, 1, 0);
		} else {
			rr = ssb_segm_rar_retire(&rec);
			if (rr != 0) {
				ONU_DEBUG_ERR("   -faulty segment #%d not released", seg);
				if (seg < ONU_GPE_LLT_MAX)
					ssb_seg_status[seg] |= 1u << 16;	/* hold */
				ssb_fixed_hold++;
			} else {
				ONU_DEBUG_ERR("SSB segment #%d under repeated check", seg);
				if (seg < ONU_GPE_LLT_MAX)
					ssb_seg_status[seg] |= 1u << 17;	/* repaired using RAR */
				ssb_fixed_rar++;
				goto retest;
			}
		}
		addrs[i % ring] = rec.psa;
		masks[i % ring] = ssb_rec_mask(&rec);
		i++;
	}
	ONU_DEBUG_MSG("Last checked segment #%d (0x%08X): %p", seg, rec.psa, (void *)rec.psa);
	return (int)failed;
}

enum onu_errorcode onu_ssb_check(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *param_in = (const uint32_t *)in;
	uint32_t *param_out = (uint32_t *)out;
	uint32_t masks[8] = { 0 }, addrs[8] = { 0 };
	uint32_t seg_num, pattern;
	unsigned int k;
	int r;

	(void)p_dev;
	ONU_DEBUG_MSG("SSB check start for %d segments", param_in[0]);
	seg_num = param_in[0];
	pattern = param_in[1];
	r = ssb_segm_test_range(seg_num & 0xff, pattern, masks, addrs, 8);
	if (r != 0)
		ONU_DEBUG_WRN("SSB check found %d memory errors", r);
	else
		ONU_DEBUG_MSG("SSB check found no errors");
	param_out[0] = (uint32_t)r;
	for (k = 0; k < 8; k++) {
		param_out[1 + k] = masks[k];
		param_out[9 + k] = addrs[k];
	}
	return (enum onu_errorcode)0;
}

#if defined(INCLUDE_DUMP)


void ssb_rar_dump(struct seq_file *s)
{
	uint32_t rar[9];

	ssb_rar_get(rar);
	seq_printf(s, "\nRAR overview\n\n");
	seq_printf(s, "         0        1        2        3        4        5        6        7        8\n");
	seq_printf(s, "RAR: %08X %08X %08X %08X %08X %08X %08X %08X %08X\n\n",
		   rar[0], rar[1], rar[2], rar[3], rar[4], rar[5], rar[6], rar[7], rar[8]);
}

void ssb_errors_dump(struct seq_file *s)
{
	int not_checked = ONU_GPE_LLT_MAX - ssb_checked_once;

	seq_printf(s, "\nSSB CHECK ERRORS\n\n");
	seq_printf(s, "    segments not yet checked:   %d (%d%%)\n", not_checked,
		   (not_checked * 100) / ONU_GPE_LLT_MAX);
	seq_printf(s, "    failed segments found:      %d\n", ssb_failed_segments);
	seq_printf(s, "    failed words found:         %d\n", ssb_failed_words);
	seq_printf(s, "    segments fixed - RAR:       %d\n", ssb_fixed_rar);
	seq_printf(s, "    segments fixed - hold:      %d\n", ssb_fixed_hold);
}

void ssb_checked_dump(struct seq_file *s)
{
	uint16_t seg = (uint16_t)((ssb_last_segment >> 10) << 10);
	uint16_t end = (uint16_t)(((ssb_last_segment >> 10) + 1) << 10);

	seq_printf(s, "\nONLY CHECKED SSB SEGMENTS INFORMATION\n\n");
	if (end > ONU_GPE_LLT_MAX)
		end = ONU_GPE_LLT_MAX;
	for (; seg < end; seg++) {
		uint32_t w = ssb_seg_status[seg];
		uint32_t cnt = w >> 18;
		uint32_t psa;
		const char *err, *st;

		if (cnt == 0)
			continue;
		psa = ssb_segment_psa(seg);
		err = (w & 0xffff) ? "-> with ERROR" : "";
		st = (w & (1u << 16)) ? " - hold" :
		     (w & (1u << 17)) ? " - repaired using RAR and released" : "";
		seq_printf(s, "seg. #%05d (0x%08X): checked %5dx: %s  %s\n", seg, psa, cnt, err, st);
	}
	ssb_errors_dump(s);
	ssb_rar_dump(s);
}

void ssb_statistics_dump(struct seq_file *s)
{
	uint32_t seg;

	seq_printf(s, "\nALL SSB SEGMENTS CHECK INFORMATION\n\n");
	seq_printf(s, "            +000 +040 +080 +0C0 +100 +140 +180 +1C0 +200 +240 +280 +2C0 +300 +340 +380 +3C0 ");
	for (seg = 0; seg < ONU_GPE_LLT_MAX; seg++) {
		uint32_t w = ssb_seg_status[seg];

		if ((seg & 0xf) == 0) {
			seq_printf(s, "\n");
			seq_printf(s, "0x%08X  ", ssb_segment_psa(seg));
		}
		if (w & (1u << 16))
			seq_printf(s, "hold ");
		else if (w & (1u << 17))
			seq_printf(s, " RAR ");
		else
			seq_printf(s, "%4d ", w >> 18);
	}
	seq_printf(s, "\n");
	ssb_errors_dump(s);
	ssb_rar_dump(s);
}

extern int g_p;

void ssb_dump(struct seq_file *s)
{
	uint32_t i, k, psa;

	/*g_p = 1; */
	seq_printf(s, "link\n");
	seq_printf(s, "ctrl:  ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(ctrl, link_port[i]));
	}
	seq_printf(s, "\nirnen:   ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(irnen, link_port[i]));
	}
	seq_printf(s, "\nirnicr:  ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(irnicr, link_port[i]));
	}
	seq_printf(s, "\nirncr:   ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(irncr, link_port[i]));
	}
	seq_printf(s, "\nlen:     ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(len, link_port[i]));
	}
	seq_printf(s, "\nlsa table\n");
	for (i = 0; i < 128; i++) {
		psa =
		    ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
		    (i * ONU_GPE_BUFFER_SEGMENT_SIZE);
		seq_printf(s, "%08x:  ", psa);
		for (k = 0; k < 16 && i < 128; k++, i++) {
			psa =
			    ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
			    (i * ONU_GPE_BUFFER_SEGMENT_SIZE);
			seq_printf(s, "%08x ", reg_r32((void *)psa));
		}
		seq_printf(s, "\n");
	}
}

#endif

int ssb_rar_get(uint32_t *out)
{
	unsigned int i;

	for (i = 0; i < 9; i++)
		out[i] = onu_register_read((uint8_t *)sbs0red + i * 8);

	return 0;
}

int ssb_rar_set(const uint32_t *in)
{
	unsigned int i;

	for (i = 0; i < 9; i++) {
		void *reg = (uint8_t *)sbs0red + i * 8;
		uint32_t r = onu_register_read(reg);

		if (in[i] != 0) {
			/* install the 17-bit data, preserve the upper bits */
			onu_register_write(reg, (r & 0xFFFE0000) | (in[i] & 0x0001FFFF));
			/* re-read, then set the valid strobe (bit 17) */
			r = onu_register_read(reg);
			onu_register_write(reg, r | 0x00020000);
		} else {
			/* clear the valid strobe only */
			onu_register_write(reg, r & 0xFFFDFFFF);
		}
	}

	return 0;
}
