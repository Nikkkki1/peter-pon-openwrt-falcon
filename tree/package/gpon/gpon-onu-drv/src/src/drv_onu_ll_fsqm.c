/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_resource_gpe.h"	/* ONU_GPE_LLT_NIL */
#include "drv_onu_us_pause.h"
#include "drv_onu_fsqm_pause.h"

#define HEAD_TAIL_SUPERVISION

#ifdef HEAD_TAIL_SUPERVISION
static uint16_t initial_tail;
static uint16_t initial_head;
static uint16_t fsqm_llt_min;
#endif

static bool fsqm_init_done=0;

static uint32_t fsqm_pool;
static uint32_t fsqm_pause_thr[2];	/* [0] FSQT1 (assert), [1] FSQT3 (release), as written */
_Static_assert(offsetof(struct onu_reg_fsqm, fsqt1) == FSQM_PAUSE_REG_ASSERT, "FSQT1 is the pause_1 assert threshold");
_Static_assert(offsetof(struct onu_reg_fsqm, fsqt3) == FSQM_PAUSE_REG_RELEASE, "FSQT3 is the pause_1 release threshold");

STATIC void fsqm_basic_init(void);
STATIC void fsqm_llt_init(struct fsq *p_fsq);

#define FSQM_PEAK_STEP_MIN	32	/* segments (x ONU_GPE_BUFFER_SEGMENT_SIZE 64 B = 2 KiB) */
#define FSQM_PEAK_IRQ_CAP	64	/* > the <= 52 genuine edges one arming can produce */
#define FSQM_PEAK_UNCONF_MAX	4	/* consecutive edges with OFSC already back >= threshold */
#define FSQM_PEAK_IRNEN_BASE	0x1111000
static DEFINE_SPINLOCK(fsqm_peak_lock);
static struct fsqm_peak fsqm_peak;
static uint32_t fsqm_peak_unconf_run;

static uint32_t fsqm_peak_ofsc(void)
{
	return (fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET;
}

/* locked: T4U off and FSQT4 back to 7.5.1's 0 */
static void fsqm_peak_off_locked(const uint32_t state)
{
	fsqm_w32(FSQM_PEAK_IRNEN_BASE, irnen);
	fsqm_w32(0, fsqt4);
	fsqm_peak.threshold = 0;
	fsqm_peak.state = state;
}

/* locked: FSQT4 = one step below min_free, such that OFSC is at or above it when written (else no edge would ever come for
   that level: take the level read and go lower). Each round lowers min_free by >= FSQM_PEAK_STEP_MIN, so the loop ends at
   FLOOR at the latest; the round cap is a second bound. */
static void fsqm_peak_rearm_locked(void)
{
	uint32_t round, step, thr, ofsc;

	for (round = 0; round < FSQM_PEAK_IRQ_CAP; round++) {
		if (fsqm_peak.min_free == 0) {
			fsqm_peak_off_locked(FSQM_PEAK_FLOOR);
			return;
		}
		step = (fsqm_peak.pool - fsqm_peak.min_free) >> 3;
		if (step < FSQM_PEAK_STEP_MIN)
			step = FSQM_PEAK_STEP_MIN;
		thr = fsqm_peak.min_free > step ? fsqm_peak.min_free - step + 1 : 1;
		fsqm_w32(thr & FSQM_FSQT4_FSQT_MASK, fsqt4);
		fsqm_peak.threshold = thr;
		ofsc = fsqm_peak_ofsc();
		if (ofsc >= thr)
			return;
		fsqm_peak.min_free = ofsc;
	}
	fsqm_peak_off_locked(FSQM_PEAK_STOPPED);
}

static noinline void fsqm_peak_arm(void)
{
	unsigned long flags;

	spin_lock_irqsave(&fsqm_peak_lock, flags);
	if (fsqm_peak.state != FSQM_PEAK_USER) {
		fsqm_peak.pool = fsqm_peak_ofsc();
		fsqm_peak.min_free = fsqm_peak.pool;
		fsqm_peak.irqs = 0;
		fsqm_peak.unconfirmed = 0;
		fsqm_peak_unconf_run = 0;
		fsqm_peak.arms++;
		fsqm_peak.state = FSQM_PEAK_ARMED;
		fsqm_peak_rearm_locked();
		if (fsqm_peak.state == FSQM_PEAK_ARMED)
			fsqm_w32(FSQM_PEAK_IRNEN_BASE | FSQM_IRNEN_T4U, irnen);
	}
	spin_unlock_irqrestore(&fsqm_peak_lock, flags);
}

/* fsqm_irq_handle, T4U set (hard IRQ, before the acknowledge) */
static noinline void fsqm_peak_t4u(void)
{
	uint32_t ofsc;

	spin_lock(&fsqm_peak_lock);
	if (fsqm_peak.state == FSQM_PEAK_ARMED) {
		fsqm_peak.irqs++;
		ofsc = fsqm_peak_ofsc();
		if (ofsc >= fsqm_peak.threshold) {
			fsqm_peak.unconfirmed++;
			fsqm_peak_unconf_run++;
			ofsc = fsqm_peak.threshold - 1;	/* the edge proves OFSC <= threshold - 1 (threshold >= 1 while armed) */
		} else {
			fsqm_peak_unconf_run = 0;
		}
		if (ofsc < fsqm_peak.min_free)
			fsqm_peak.min_free = ofsc;
		if (fsqm_peak.irqs > FSQM_PEAK_IRQ_CAP || fsqm_peak_unconf_run >= FSQM_PEAK_UNCONF_MAX)
			fsqm_peak_off_locked(FSQM_PEAK_STOPPED);
		else
			fsqm_peak_rearm_locked();
	}
	spin_unlock(&fsqm_peak_lock);
}

/* fsqm_free_segment_threshold_set (gpe_backpressure_cfg_set): FSQT4 becomes userland's, for the module's lifetime */
static noinline void fsqm_peak_user(void)
{
	unsigned long flags;

	spin_lock_irqsave(&fsqm_peak_lock, flags);
	if (fsqm_peak.state == FSQM_PEAK_ARMED)
		fsqm_w32(FSQM_PEAK_IRNEN_BASE, irnen);
	fsqm_peak.threshold = 0;
	fsqm_peak.state = FSQM_PEAK_USER;
	spin_unlock_irqrestore(&fsqm_peak_lock, flags);
}

void fsqm_peak_get(struct fsqm_peak *out)
{
	unsigned long flags;

	spin_lock_irqsave(&fsqm_peak_lock, flags);
	*out = fsqm_peak;
	spin_unlock_irqrestore(&fsqm_peak_lock, flags);
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_ifsq_read(struct fsq *fsq)
{
	uint32_t reg = 0;

	if (is_falcon_chip_a1x())
		reg = fsqm_r32(ifsq_a1x);

	fsq->head = (reg & FSQM_IFSQ_A1X_HEAD_MASK) >> FSQM_IFSQ_A1X_HEAD_OFFSET;
	fsq->tail = (reg & FSQM_IFSQ_A1X_TAIL_MASK) >> FSQM_IFSQ_A1X_TAIL_OFFSET;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

static void fsqm_ofsq_read(struct fsq *fsq)
{
	uint32_t reg;

	reg = fsqm_r32(ofsq);
	fsq->head = (reg & FSQM_OFSQ_HEAD_MASK) >> FSQM_OFSQ_HEAD_OFFSET;
	fsq->tail = (reg & FSQM_OFSQ_TAIL_MASK) >> FSQM_OFSQ_TAIL_OFFSET;
#ifdef HEAD_TAIL_SUPERVISION
	if (fsq->head > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_ofsq_read: head %x exceeds "
				"(initial head %x)", fsq->head, initial_tail);
	}
	if (fsq->tail < initial_head) {
		ONU_DEBUG_ERR(	"fsqm_ofsq_read: tail %x underrun "
				"(initial tail %x)", fsq->tail, initial_head);
	}
#endif
}

void fsqm_enable(bool act)
{
	fsqm_w32_mask(FSQM_CTRL_ACT_EN, act ? FSQM_CTRL_ACT_EN : 0, ctrl);
}

bool fsqm_is_enabled(void)
{
	if (fsqm_init_done == 0)
		return false;
	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0)
		return false;
	return fsqm_r32(ctrl) & FSQM_CTRL_ACT_EN ? true : false;
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_reset_set(bool res)
{
	fsqm_w32_mask(FSQM_CTRL_RES, res ? FSQM_CTRL_RES : 0, ctrl);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_reset_get(bool *res)
{
	*res = fsqm_r32(ctrl) & FSQM_CTRL_RES ? true : false;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_prio_set(struct fsqm_prio * prio)
{
	uint32_t reg_val;

	if (is_falcon_chip_a1x()) {
		/* Get PRIO register */
		reg_val = fsqm_r32(prio_a1x);

		/* Set Priority number for CPU */
		set_val(reg_val, prio->pcpu, FSQM_PRIO_A1X_PCPU_MASK,
			FSQM_PRIO_A1X_PCPU_OFFSET);
		/* Set Priority number for ICTRL (GPE_IN) */
		set_val(reg_val, prio->pictrl, FSQM_PRIO_A1X_PICTRL_MASK,
			FSQM_PRIO_A1X_PICTRL_OFFSET);
		/* Set Priority number for PCTRL (GPE_KERNEL) */
		set_val(reg_val, prio->ppctrl, FSQM_PRIO_A1X_PPCTRL_MASK,
			FSQM_PRIO_A1X_PPCTRL_OFFSET);
		/* Set Priority number for OCTRL (GPE_OUT) */
		set_val(reg_val, prio->poctrl, FSQM_PRIO_A1X_POCTRL_MASK,
			FSQM_PRIO_A1X_POCTRL_OFFSET);
		/* Set Priority number for IQM (GPE_KERNEL) */
		set_val(reg_val, prio->piqm, FSQM_PRIO_A1X_PIQM_MASK,
			FSQM_PRIO_A1X_PIQM_OFFSET);

		/* Enable/disable round-robin of priorities */
		reg_val |= prio->rr ? FSQM_PRIO_A1X_RR_EN : 0;

		/* Set PRIO register */
		fsqm_w32(reg_val, prio_a1x);
	}
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_prio_get(struct fsqm_prio * prio)
{
	uint32_t reg_val;

	/* Get PRIO register */
	if (is_falcon_chip_a1x())
		reg_val = fsqm_r32(prio_a1x);
	else
		reg_val = 0;

	prio->pcpu = get_val(reg_val, FSQM_PRIO_A1X_PCPU_MASK,
			     FSQM_PRIO_A1X_PCPU_OFFSET);
	prio->pictrl = get_val(reg_val, FSQM_PRIO_A1X_PICTRL_MASK,
			       FSQM_PRIO_A1X_PICTRL_OFFSET);
	prio->ppctrl = get_val(reg_val, FSQM_PRIO_A1X_PPCTRL_MASK,
			       FSQM_PRIO_A1X_PPCTRL_OFFSET);
	prio->poctrl = get_val(reg_val, FSQM_PRIO_A1X_POCTRL_MASK,
			       FSQM_PRIO_A1X_POCTRL_OFFSET);
	prio->piqm = get_val(reg_val, FSQM_PRIO_A1X_PIQM_MASK,
			     FSQM_PRIO_A1X_PIQM_OFFSET);

	prio->rr = reg_val & FSQM_PRIO_A1X_RR ? 1 : 0;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

/**
   Init FSQM
*/
void fsqm_init(struct fsq *p_fsq)
{
	uint32_t tail_max;

	tail_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE);
	tail_max -= (sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
			ONU_GPE_BUFFER_SEGMENT_SIZE;
	if (p_fsq->tail > tail_max)
		p_fsq->tail = tail_max;

	if (p_fsq->head == 0 && p_fsq->tail == 0) {
		ONU_DEBUG_MSG("fsqm_init: Max. values used");
		p_fsq->head = 0;
		p_fsq->tail = tail_max;
	} else {
		ONU_DEBUG_MSG(	"fsqm_init: User values used "
				"(head=0x%04x, tail=0x%04x)",
					p_fsq->head, p_fsq->tail);
	}

	fsqm_llt_min = p_fsq->head;

	/*
	  Enable module clock, release reset. This is mandatory before
	  accessing module's registers.
	*/
	sys_gpe_hw_activate_or_reboot(SYS_GPE_ACT_FSQM_SET);

	if ((p_fsq->tail > ONU_GPE_LLT_MAX) || (p_fsq->tail > tail_max)) {
		p_fsq->tail = tail_max;
		ONU_DEBUG_WRN("fsqm_init: tail reduced to max val (0x%04x)",
			p_fsq->tail);
	}

	/* point to the last usable entry */
	p_fsq->tail--;
	fsqm_pool = p_fsq->tail >= p_fsq->head ? (uint32_t)(p_fsq->tail - p_fsq->head) + 1U : 0U;

	/*
	   - SW reset brings module into defined HW state
	   - initializes all registers
	   - builds linked list
	   - and then activates FSQM
	 */
	fsqm_w32_mask(0, FSQM_CTRL_RES_EN, ctrl);
	fsqm_w32_mask(FSQM_CTRL_RES_EN, 0, ctrl);

	fsqm_basic_init();
	fsqm_llt_init(p_fsq);

	fsqm_w32_mask(0, 0x1, io_buf_rd);
	fsqm_w32_mask(0, 0x0, io_buf_wr);

	fsqm_w32(0x1111000, irnen);

	/*fsqm_w32_mask(0, FSQM_CTRL_ACT_EN, ctrl);*/

	fsqm_init_done = true;

	fsqm_peak_arm();

	fsqm_pause_thr[0] = fsqm_pause_thr[1] = 0;
	onu_us_pause_fsqm_ready();
}

void fsqm_pause_write(const bool on, const uint32_t thr_assert, const uint32_t thr_release)
{
	struct fsqm_pause_write w[2];
	unsigned int i;

	fsqm_pause_writes(on, thr_assert & FSQM_FSQT1_FSQT_MASK, thr_release & FSQM_FSQT3_FSQT_MASK, w);
	for (i = 0; i < 2; i++) {
		if (w[i].reg == FSQM_PAUSE_REG_ASSERT) {
			fsqm_w32(w[i].val, fsqt1);
			fsqm_pause_thr[0] = w[i].val;
		} else {
			fsqm_w32(w[i].val, fsqt3);
			fsqm_pause_thr[1] = w[i].val;
		}
	}
}

/* the pool (0 before the first fsqm_init), the pair as written and as read back, the free count now (OFSC only: never the
   output queue's head at +0x60000, whose read takes a segment — fsqm_segment_alloc) */
void fsqm_pause_state(struct fsqm_pause_state *out)
{
	out->ready = fsqm_init_done;
	out->pool = fsqm_pool;
	out->thr_assert = fsqm_pause_thr[0];
	out->thr_release = fsqm_pause_thr[1];
	out->rd_assert = fsqm_init_done ? (fsqm_r32(fsqt1) & FSQM_FSQT1_FSQT_MASK) : 0;
	out->rd_release = fsqm_init_done ? (fsqm_r32(fsqt3) & FSQM_FSQT3_FSQT_MASK) : 0;
	out->free_now = fsqm_init_done ? fsqm_peak_ofsc() : 0;
}

/*
- FSQM deactivated
- IO buffer disabled
- all pause thresholds deasserted
- all interrupts disabled
- same prio for all masters, except CPU (highest prio)
- enable round robin
*/
STATIC void fsqm_basic_init(void)
{
	fsqm_w32(0, ctrl);

	if (is_falcon_chip_a1x()) {
		uint32_t reg;
		reg = 0x0;
		reg |= FSQM_PRIO_A1X_RR_EN;
		reg |= (4 << FSQM_PRIO_A1X_PIQM_OFFSET);
		reg |= (3 << FSQM_PRIO_A1X_POCTRL_OFFSET);
		reg |= (2 << FSQM_PRIO_A1X_PPCTRL_OFFSET);
		reg |= (1 << FSQM_PRIO_A1X_PICTRL_OFFSET);
		reg |= (5 << FSQM_PRIO_A1X_PCPU_OFFSET);
		fsqm_w32(reg, prio_a1x);

		fsqm_w32(0, imq_a1x);
		fsqm_w32(0, ifsc_a1x);
	}

	/* Disable all interrupts */
	fsqm_w32(0, irnen);
	fsqm_w32(0, irnicr);

	fsqm_w32(0, ofsc);
	fsqm_w32(0, fsqt0);
	fsqm_w32(0, fsqt1);
	fsqm_w32(0, fsqt2);
	fsqm_w32(0, fsqt3);
	fsqm_w32(0, fsqt4);
	fsqm_w32(0, omq);
}

/*
   \param nb_of_elements   Number of memory elements that will be put into
                           the initial Free Segment Queue (FSQ).
                           A Linked List Table (LLT) will be built up starting
                           from first_element to last_element.
*/
STATIC void fsqm_llt_init(struct fsq *p_fsq)
{
	uint32_t i = p_fsq->head;
	int wdata;

	while (i < (p_fsq->tail)) {
		wdata = i + 1;
		fsqm_w32(wdata, ram[i]);
		fsqm_w32(RCNT_INIT, rcnt[i]);
		i++;
	}

	fsqm_w32(ONU_GPE_LLT_NIL, ram[i]);
	fsqm_w32(RCNT_INIT, rcnt[i]);

	/* ofsq - is used */
	/* init in queue head & tail */
	wdata = p_fsq->head << FSQM_OFSQ_HEAD_OFFSET;
	wdata |= p_fsq->tail << FSQM_OFSQ_TAIL_OFFSET;
	fsqm_w32(wdata, ofsq);

	/* init in queue counter */
	fsqm_w32((p_fsq->tail - p_fsq->head) + 1, ofsc);

	wdata = p_fsq->head << FSQM_OFSQ_HEAD_OFFSET;
	wdata |= p_fsq->tail << FSQM_OFSQ_TAIL_OFFSET;
	fsqm_w32(wdata, lsarng);

	if (is_falcon_chip_a1x()) {
		/* ifsq - is not used */
		/* init out queue head & tail */
		wdata = ONU_GPE_LLT_NIL << FSQM_IFSQ_A1X_HEAD_OFFSET;
		wdata |= ONU_GPE_LLT_NIL << FSQM_IFSQ_A1X_TAIL_OFFSET;
		fsqm_w32(wdata, ifsq_a1x);

		/* init out queue counter */
		fsqm_w32(0, ifsc_a1x);
	}

#ifdef HEAD_TAIL_SUPERVISION
	i = fsqm_r32(ofsq);
	initial_head = (i & FSQM_OFSQ_HEAD_MASK) >> FSQM_OFSQ_HEAD_OFFSET;
	initial_tail = (i & FSQM_OFSQ_TAIL_MASK) >> FSQM_OFSQ_TAIL_OFFSET;
#endif
}

uint16_t fsqm_llt_read(const uint16_t idx)
{
	return fsqm_r32(ram[idx]);
}

void fsqm_llt_write(const uint16_t idx, const uint32_t val)
{
	fsqm_w32(val, ram[idx]);
}

void fsqm_free_segment_threshold_set(const uint32_t threshold[5])
{
	fsqm_peak_user();
	fsqm_w32(threshold[0] & FSQM_FSQT0_FSQT_MASK, fsqt0);
	fsqm_w32(threshold[1] & FSQM_FSQT1_FSQT_MASK, fsqt1);
	fsqm_w32(threshold[2] & FSQM_FSQT2_FSQT_MASK, fsqt2);
	fsqm_w32(threshold[3] & FSQM_FSQT3_FSQT_MASK, fsqt3);
	fsqm_w32(threshold[4] & FSQM_FSQT4_FSQT_MASK, fsqt4);
}

void fsqm_free_segment_threshold_get(uint32_t threshold[5])
{
	threshold[0] = fsqm_r32(fsqt0);
	threshold[1] = fsqm_r32(fsqt1);
	threshold[2] = fsqm_r32(fsqt2);
	threshold[3] = fsqm_r32(fsqt3);
	threshold[4] = fsqm_r32(fsqt4);
	if (READ_ONCE(fsqm_peak.state) == FSQM_PEAK_ARMED)
		threshold[4] = 0;
}

uint16_t fsqm_segment_alloc(void)
{
	uint16_t hlsa;

	{
		unsigned int tries;

		hlsa = ONU_GPE_LLT_NIL;
		for (tries = 0; tries < 100u; tries++) {
			hlsa = (fsqm_r32(omq[0]) >> FSQM_OMQ_HLSA_OFFSET)
			    & FSQM_OMQ_HLSA_MASK;
			if (hlsa != ONU_GPE_LLT_NIL)
				break;
		}

		if (hlsa != ONU_GPE_LLT_NIL && tries > 0)
			ONU_DEBUG_ERR("segment allocated with %u retry(ies)",
				      tries);
	}

	if (hlsa == ONU_GPE_LLT_NIL) {
		ONU_DEBUG_ERR("ooops, can't get enough segments");
		return hlsa;
	}

#ifdef HEAD_TAIL_SUPERVISION
	if (hlsa > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_segment_alloc: head %x exceeds "
				"(initial tail %x)", hlsa, initial_tail);
	}
#endif

	fsqm_w32(1, rcnt[hlsa]);

	return hlsa;
}

void fsqm_segment_free(const uint16_t tlsa, const uint16_t hlsa,
						const uint16_t seg_len, const uint16_t hdr_seg_len)
{
	uint16_t header_tlsa = ONU_GPE_LLT_NIL;
	uint16_t body_hlsa = ONU_GPE_LLT_NIL;
	uint16_t body_seg_len = seg_len - hdr_seg_len;
	uint16_t cnt;

	if (tlsa == ONU_GPE_LLT_NIL || hlsa == ONU_GPE_LLT_NIL ||
			seg_len == 0 || body_seg_len == 0)
		return;

#ifdef HEAD_TAIL_SUPERVISION
	if (hlsa > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_segment_free: head %x exceeds "
				"(initial tail %x)", hlsa, initial_tail);
	}
	if (tlsa > initial_tail) {
		ONU_DEBUG_ERR(	"fsqm_segment_free: tail %x exceeds "
				"(initial tail %x)", tlsa, initial_tail);
	}
#endif

	switch (hdr_seg_len) {
		case 0:
		break;
		case 1:
		header_tlsa = hlsa;
		break;
		case 2:
		header_tlsa = fsqm_llt_read(hlsa);
		break;
		default:
		ONU_DEBUG_ERR("fsqm_segment_free: invalid header length %d", header_tlsa);
		break;
	}

	if (header_tlsa != ONU_GPE_LLT_NIL) {
		body_hlsa = fsqm_llt_read(header_tlsa);
		if (body_hlsa != ONU_GPE_LLT_NIL) {
			cnt = fsqm_r32(rcnt_incdec[body_hlsa]) & 0x7;
			if(cnt == 1) {
				if (body_seg_len > 0x4800)
					body_seg_len = 0x4800;
				fsqm_w32((tlsa << FSQM_OMQ_TLSA_OFFSET) | body_hlsa, omq[body_seg_len]);
			}
		}
		fsqm_w32((header_tlsa << FSQM_OMQ_TLSA_OFFSET) | hlsa, omq[hdr_seg_len]);
	} else {
		fsqm_w32((tlsa << FSQM_OMQ_TLSA_OFFSET) | hlsa, omq[seg_len]);
	}
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_enable_set(const uint32_t mask)
{
	fsqm_w32(mask, irnen);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_enable_get(uint32_t *mask)
{
	*mask = fsqm_r32(irnen);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_control_set(const uint32_t ctrl)
{
	fsqm_w32(ctrl, irnicr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_control_get(uint32_t *ctrl)
{
	*ctrl = fsqm_r32(irnicr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_fsqm_interrupt_capture_set(const uint32_t capt)
{
	fsqm_w32(capt, irncr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_fsqm_interrupt_capture_get(uint32_t *capt)
{
	*capt = fsqm_r32(irncr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#if !defined(ONU_LIBRARY)
static bool touched[ONU_GPE_LLT_MAX];

bool fsqm_check(uint32_t len_arg)
{
	uint16_t len = (uint16_t)(len_arg & 0xffffU);
	bool pass;
	uint16_t reg;
	uint16_t cnt;
	struct fsq fsq;
	uint16_t head, tail, next;

	pass = true;

	memset(&touched[0], 0x00, sizeof(touched));

	fsqm_w32_mask(0, FSQM_CTRL_ALLOC_DIS, ctrl);

	reg = fsqm_r32(ofsc);
	if (len == 0) {
		len = reg;
	} else if (reg == len) {
		ONU_DEBUG_WRN("pass: OFSC is back at its expected value");
	} else {
		ONU_DEBUG_WRN(	"error: OFSC is NOT back "
				"at its original length = %d", reg);
		pass = false;
	}

	/* check: free segment queue is not corrupt
	step through the free segment queue, starting from the head LSA,
	and follow the next pointers until the tail LSA is reached.
	In an array, mark all LSAs which were touched while stepping through.
	If the FSQ touches the same LSA twice, the FSQ is corrupt. */
	for (cnt = 0; cnt < ONU_GPE_LLT_MAX; cnt++)
		touched[cnt] = false;

	fsqm_ofsq_read(&fsq);	/* get head LSA */
	head = fsq.head;
	tail = fsq.tail;
	ONU_DEBUG_WRN("start with head: 0x%x tail: 0x%x", head, tail);
	if (head < ONU_GPE_LLT_MAX)
		touched[head] = true;

	for (cnt = 0; cnt < (len-1); cnt++) {
		next =  fsqm_llt_read(head);
		ONU_DEBUG_WRN("[%5d] llt addr: 0x%04x llt data: 0x%04x",
				cnt, head, next);
		/* ONU_DEBUG_MSG("info: cnt: %d", cnt); */

		if (next == ONU_GPE_LLT_NIL) {
			ONU_DEBUG_ERR(	"[%5d] warning: LLT end received too early "
					"(NIL value detected)", cnt);
			head = next;
			pass = false;
			cnt++;
			break;
		}

		if (next == tail && cnt != (len-2)) {
			ONU_DEBUG_ERR(	"[%5d] warning: TAIL received (too early) "
					"(tail = 0x%04x)", cnt, next);
			head = next;
			pass = false;
			cnt++;
			break;
		}

		if (next >= ONU_GPE_LLT_MAX) {
			ONU_DEBUG_ERR(	"[%5d] warning: LLT next pointer out of "
					"range 0x0..0x47ff is 0x04%x", cnt, next);
			head = next;
			pass = false;
			cnt++;
			break;
		}

		if (touched[next] == false) {
			/*ONU_DEBUG_WRN("pass: FSQ check next LSA: 0x%x", next);*/
			touched[next] = true;
		} else {
			ONU_DEBUG_ERR("error: FSQ touches the same LSA twice, "
				      "the FSQ is corrupt");
			pass = false;
		}

		head = next;
	}

	next =  fsqm_llt_read(head);
	ONU_DEBUG_WRN("[%5d] llt addr: 0x%04x llt data: 0x%04x", cnt, head,
								 next);

	tail = fsq.tail;
	if (tail == head) {
		ONU_DEBUG_WRN("pass: FSQ tail LSA is equal to last next LSA!");
	} else {
		ONU_DEBUG_ERR("[%5d] error: FSQ tail LSA: 0x%x does not match last "
			      "next LSA: 0x%x", cnt, tail, head);
		pass =false;
	}

	fsqm_w32_mask(FSQM_CTRL_ALLOC_DIS, 0, ctrl);

	return pass;
}
#endif /* ONU_LIBRARY */

#if defined(INCLUDE_DUMP)

void fsqm_dump(struct seq_file *s)
{
	uint32_t llt_max;

	llt_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE) -
			((sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
						   ONU_GPE_BUFFER_SEGMENT_SIZE);

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0) {
		seq_printf(s, "fsqm not activated\n");
		return;
	}

#define dump_reg(reg) \
	seq_printf(s, "%-14s = 0x%08x\n", # reg, fsqm_r32(reg))

	dump_reg(ctrl);
	seq_printf(s, "%-14s = 0x%08x\n", "llt_min", (uint32_t)fsqm_llt_min);
	seq_printf(s, "%-14s = 0x%08x\n", "llt_max", llt_max);
	if (is_falcon_chip_a1x()) {
		dump_reg(prio_a1x);
	}
	dump_reg(ofsq);
	dump_reg(ofsc);
	dump_reg(fsqt0);
	dump_reg(fsqt1);
	dump_reg(fsqt2);
	dump_reg(fsqt3);
	dump_reg(fsqt4);
	dump_reg(irnicr);
#undef dump_reg
}

int fsqm_llt(struct seq_file *s, int pos)
{
	uint32_t llt_max;
	int ret;

	llt_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE) -
			((sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
						   ONU_GPE_BUFFER_SEGMENT_SIZE);

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0) {
		seq_printf(s, "fsqm not activated\n");
		return -1;
	}

	ret = 0; seq_printf(s, "0x%08x (0x%04x): "
			 "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x "
			 "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x "
			 "0x%08x 0x%08x\n",
				 (unsigned int)&fsqm->ram[pos],
				 (unsigned int)pos,
				 fsqm_r32(ram[pos +  0]),
				 fsqm_r32(ram[pos +  1]),
				 fsqm_r32(ram[pos +  2]),
				 fsqm_r32(ram[pos +  3]),
				 fsqm_r32(ram[pos +  4]),
				 fsqm_r32(ram[pos +  5]),
				 fsqm_r32(ram[pos +  6]),
				 fsqm_r32(ram[pos +  7]),
				 fsqm_r32(ram[pos +  8]),
				 fsqm_r32(ram[pos +  9]),
				 fsqm_r32(ram[pos + 10]),
				 fsqm_r32(ram[pos + 11]),
				 fsqm_r32(ram[pos + 12]),
				 fsqm_r32(ram[pos + 13]),
				 fsqm_r32(ram[pos + 14]),
				 fsqm_r32(ram[pos + 15]));
	if (ret != 0)
		return pos;

	if (pos + 16 >= (int)llt_max)
		return -1;
	else
		return pos + 16;
}

int fsqm_rcnt(struct seq_file *s, int pos)
{
	uint32_t llt_max;
	int ret;

	llt_max = (ONU_SBS0RAM_SIZE / ONU_GPE_BUFFER_SEGMENT_SIZE) -
			((sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK) /
						  ONU_GPE_BUFFER_SEGMENT_SIZE);

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET) == 0) {
		seq_printf(s, "fsqm not activated\n");
		return -1;
	}

	ret = 0; seq_printf(s, "0x%08x (0x%04x): "
			 "%2d %2d %2d %2d %2d %2d %2d "
			 "%2d %2d %2d %2d %2d %2d %2d "
			 "%2d %2d\n",
				 (unsigned int)&fsqm->rcnt[pos],
				 (unsigned int)pos,
				 fsqm_r32(rcnt[pos +  0]),
				 fsqm_r32(rcnt[pos +  1]),
				 fsqm_r32(rcnt[pos +  2]),
				 fsqm_r32(rcnt[pos +  3]),
				 fsqm_r32(rcnt[pos +  4]),
				 fsqm_r32(rcnt[pos +  5]),
				 fsqm_r32(rcnt[pos +  6]),
				 fsqm_r32(rcnt[pos +  7]),
				 fsqm_r32(rcnt[pos +  8]),
				 fsqm_r32(rcnt[pos +  9]),
				 fsqm_r32(rcnt[pos + 10]),
				 fsqm_r32(rcnt[pos + 11]),
				 fsqm_r32(rcnt[pos + 12]),
				 fsqm_r32(rcnt[pos + 13]),
				 fsqm_r32(rcnt[pos + 14]),
				 fsqm_r32(rcnt[pos + 15]));
	if (ret != 0)
		return pos;

	if (pos + 16 >= (int)llt_max)
		return -1;
	else
		return pos + 16;
}

#endif

void fsqm_irq_handle(uint32_t is_err)
{
	uint32_t val = fsqm_r32(irncr);

	if (is_err && val != FSQM_IRNCR_T4U)
		ONU_DEBUG_ERR("FSQM Error (0x%08X): %s%s%s%s", val,
			      (val & (1u << 24)) ? "ALLNIL " : "",
			      (val & (1u << 20)) ? "FROVLO " : "",
			      (val & (1u << 16)) ? "FRMEM " : "",
			      (val & (1u << 12)) ? "ACCMEM " : "");

	if (val & FSQM_IRNCR_T4U)
		fsqm_peak_t4u();

	fsqm_w32(val, irncr);
}
