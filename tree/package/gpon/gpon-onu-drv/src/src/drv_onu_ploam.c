/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "ifxos_time.h"
#include "drv_onu_api.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_timer.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_ictrll.h"

extern int gem_port_remove(const uint16_t gem_port_id);
extern int gpe_dbg_channel_activate(struct onu_control *ctrl);
extern int gpe_dbg_channel_deactivate(struct onu_control *ctrl);
void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
				enum ploam_state new_state);
STATIC void ploam_fsm_cleanup(struct ploam_context *ploam_ctx);
int optic_ll_tx_laserdelay_set ( const uint8_t bitdelay );
int optic_powerlevel_set ( const uint8_t powerlevel );
int optic_powerlevel_get ( uint8_t *powerlevel );
int goi_lts_trigger ( void );
int optic_tx_enable (bool enable);	/* returns the backend's status */
struct tod_sync_shadow;
int tod_reload_update(const struct tod_sync_shadow *src, const uint32_t eqd_us_bits);

#include <linux/workqueue.h>
#include <linux/moduleparam.h>
#include <linux/sysfs.h>
#include <linux/seq_file.h>
#include <linux/jiffies.h>
#include <gpon_island.h>

STATIC bool sn_pl_on;		/* the switch (module parameter sn_power_cycling, written on the island) */
STATIC bool sn_pl_pending;	/* a step the IRQ path requested and the work item has not made yet */
STATIC bool sn_pl_moved;	/* the cycling, not the OLT, chose the level the optic was last given */
STATIC void sn_pl_work_fn(struct work_struct *w);
STATIC DECLARE_WORK(sn_pl_work, sn_pl_work_fn);

/* the IRQ path's half: no optic call, no index store */
STATIC void sn_pl_step_request(void)
{
	sn_pl_pending = true;
	(void)queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &sn_pl_work);
}

/* the step itself, in a work item on the island (the vendor's order: index, optic, print) */
STATIC void sn_pl_work_fn(struct work_struct *w)
{
	struct ploam_context *ploam_ctx = &onu_control[0].ploam_ctx;

	(void)w;
	gpon_island_assert("onu sn_power_cycling");
	if (!sn_pl_pending)
		return;
	sn_pl_pending = false;
	if (!sn_pl_on || ploam_ctx->curr_state != PLOAM_STATE_O3 ||
	    ploam_ctx->onu_id != ONU_ID_VALUE_BROADCAST)
		return;
	ploam_ctx->powerlevel = (uint8_t)((ploam_ctx->powerlevel + 1U) % 3U);
	sn_pl_moved = true;
	(void)optic_powerlevel_set(ploam_ctx->powerlevel);
	ONU_DEBUG_MSG("new power level %d", ploam_ctx->powerlevel);
}

/* before an OLT-commanded optic call: the optic stops being at a level of the cycling's choosing */
STATIC INLINE void sn_pl_olt_level(void)
{
	if (sn_pl_moved)
		sn_pl_moved = false;
}

STATIC long sn_pl_apply(void *arg)
{
	sn_pl_on = *(const bool *)arg;
	if (!sn_pl_on)
		sn_pl_pending = false;	/* a queued step is dropped; the optic keeps its level until the next Upstream_Overhead */
	return 0;
}

STATIC int sn_power_cycling_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int r = kstrtobool(val, &on);

	(void)kp;
	if (r)
		return r;
	return (int)gpon_island_call(sn_pl_apply, &on, "onu sn_power_cycling");
}

STATIC int sn_power_cycling_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%u\n", sn_pl_on ? 1U : 0U);
}

static const struct kernel_param_ops sn_power_cycling_ops = {
	.set = sn_power_cycling_set,
	.get = sn_power_cycling_get,
};
module_param_cb(sn_power_cycling, &sn_power_cycling_ops, NULL, 0644);
MODULE_PARM_DESC(sn_power_cycling,
	"While the OLT has not given the ONU an ONU-ID, step the launch power (full, -3 dB, -6 dB) every N serial number "
	"responses, N = the serial number request threshold (10 by default): 0 (default, off) or 1");

/* onu_exit: no step left queued (reload safety) */
void ploam_sn_pl_exit(void)
{
	sn_pl_on = false;
	sn_pl_pending = false;
	cancel_work_sync(&sn_pl_work);
}

#include "drv_onu_ploam_pl.h"
#include "drv_onu_o1.h"

STATIC bool pl_keep0;	/* the switch: false = olt (the default), true = normal; written on the island */

STATIC long pl_keep0_apply(void *arg)
{
	struct ploam_context *ploam_ctx = &onu_control[0].ploam_ctx;
	uint8_t in_force = 0;

	pl_keep0 = *(const bool *)arg;
	if (!pl_keep0)
		return 0;
	sn_pl_pending = false;		/* a discovery step requested before the switch is not made */
	if (optic_powerlevel_get(&in_force) != 0)
		in_force = 0;
	if (ploam_pl_keep0_on(ploam_ctx->powerlevel, in_force, &ploam_ctx->powerlevel) != PLOAM_PL_NO_CALL) {
		sn_pl_olt_level();	/* the optic's level is no longer the discovery stepping's */
		(void)optic_powerlevel_set(0);
		ONU_DEBUG_MSG("power level 0 (power_level normal; was %u in force)", in_force);
	}
	return 0;
}

STATIC int power_level_set(const char *val, const struct kernel_param *kp)
{
	bool keep0;

	(void)kp;
	if (sysfs_streq(val, "olt"))
		keep0 = false;
	else if (sysfs_streq(val, "normal"))
		keep0 = true;
	else
		return -EINVAL;
	return (int)gpon_island_call(pl_keep0_apply, &keep0, "onu power_level");
}

STATIC int power_level_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", pl_keep0 ? "normal" : "olt");
}

static const struct kernel_param_ops power_level_ops = {
	.set = power_level_set,
	.get = power_level_get,
};
module_param_cb(power_level, &power_level_ops, NULL, 0644);
MODULE_PARM_DESC(power_level,
	"What the OLT's transmit power-level requests do: olt (default: applied, as the original firmware) or normal (not applied: "
	"the laser stays at full power)");

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup PLOAM_INTERNAL
   @{
*/

/**
   Compare own serial number with given

   \return true if equal
   \return false otherwise
*/
STATIC int onu_sn_equal(const uint8_t *sn1, const uint8_t *sn2)
{
	return memcmp(sn1, sn2, PLOAM_FIELD_SN_LEN) == 0 ? true : false;
}

#ifdef __KERNEL__
onu_lock_t ploam_tx_lock = { 0 };
#else
STATIC onu_lock_t ploam_tx_lock;
#endif

STATIC uint8_t ploam_key_index;

int ploam_msg_send(struct ploam_context *ploam_ctx,
		   union ploam_up_msg *msg, const uint8_t repeat)
{
	ulong_t flags = 0;
	int ret;

	(void)ploam_ctx;

	if (msg != NULL)
		onu_ploam_log(ONU_EVENT_PLOAM_US, msg, sizeof(*msg));

	onu_spin_lock_get(&ploam_tx_lock, ONU_LOCK_MODE_NONE, &flags);
	ret = gtc_ploam_wr(msg, repeat);
	onu_spin_lock_release(&ploam_tx_lock, ONU_LOCK_MODE_NONE, flags);

	return ret ? -1 : 0;
}

/**
   Send acknowledge to given message

   \param msg The message to acknowledge

   \return 0
*/
int ploam_ack_send(struct ploam_context *ploam_ctx, union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;

	ONU_DEBUG_MSG("Send ack on msg_id=0x%04x", msg->message.msg_id);

	msg_up.ack.msg_id = PLOAM_UP_ACKNOWLEDGE;
	msg_up.ack.onu_id = ploam_ctx->onu_id;
	msg_up.ack.dm_id = msg->message.msg_id;

	/* copy part of the ds message to the ack bufffer */
	memcpy(msg_up.ack.dm_byte, &msg->message, 9);

	ploam_msg_send(ploam_ctx, &msg_up, 1);

	return 0;
}

int onu_serial_number_send(struct ploam_context *ploam_ctx,
					const uint8_t repeat)
{
	union ploam_up_msg msg_up;
	uint8_t pl_headroom;

	if (sn_pl_on && !pl_keep0 &&
	    ploam_ctx->sn_request_count == ploam_ctx->serial_number_request_threshold)
		sn_pl_step_request();

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.sn.msg_id = PLOAM_UP_SERIAL_NUMBER_ONU;
	msg_up.sn.onu_id = ploam_ctx->onu_id;
	memcpy(&msg_up.sn.vendor_id[0], &ploam_ctx->vendor_sn[0], 4);
	memcpy(&msg_up.sn.vendor_sn[0], &ploam_ctx->vendor_sn[4], 4);
	msg_up.sn.random_delay[0] = (ploam_ctx->rand_delay >> 4) & 0xFF;

	switch (ploam_ctx->powerlevel) {
	case 1:
		pl_headroom = 1;
		break;
	case 2:
		pl_headroom = 0;
		break;
	default:
		pl_headroom = 2;
		break;
	}
	/* GEM supported, power-levelling headroom */
	msg_up.sn.random_delay[1] =
		(ploam_ctx->rand_delay << 4) | 0x04 | pl_headroom;

	ONU_DEBUG_MSG("onu_serial_number_send %02x.%02x.%02x.%02x.%02x.%02x.%02x.%02x",
			 msg_up.sn.vendor_id[0],
			 msg_up.sn.vendor_id[1],
			 msg_up.sn.vendor_id[2],
			 msg_up.sn.vendor_id[3],
			 msg_up.sn.vendor_sn[0],
			 msg_up.sn.vendor_sn[1],
			 msg_up.sn.vendor_sn[2],
			 msg_up.sn.vendor_sn[3] );

	goi_lts_trigger();
	ploam_msg_send(ploam_ctx, &msg_up, repeat);

	return 0;
}

STATIC INLINE uint32_t ploam_start_offset(const struct ploam_context *ploam_ctx,
					  const uint32_t t3_bits)
{
	uint32_t bits = (uint32_t)ploam_ctx->guard_bits + ploam_ctx->t1_bits +
			ploam_ctx->t2_bits + t3_bits + 24;

	if (bits > 1024)	/* gtc_upstream_header_create's own cap */
		bits = 1024;

	return (bits + 24) >> 3;
}

#define SOE_MODE_OFF	0U
#define SOE_MODE_AUTO	1U
#define SOE_MODE_HEADER	2U
#define SOE_MODE_ZERO	3U
#define SOE_PERSIST	3U	/* consecutive COUNTER ticks of evidence (the sums alone span two windows) */

static const char *const soe_mode_word[] = { "off", "auto", "header", "zero" };

STATIC uint8_t soe_mode;		/* the module parameter start_offset_mode; off until the bring-up sets it (= 7.5.1) */
STATIC uint8_t soe_streak;		/* consecutive ticks at which the rule's evidence held */
STATIC uint8_t soe_auto_done;		/* bit v: the rule has set the flag to v (each direction once per module load) */
STATIC bool soe_lost_have;		/* soe_lost_prev holds a sample of this O5 period */
STATIC uint64_t soe_lost_prev;		/* allocations_lost at the previous tick */
STATIC uint64_t soe_streak_lost;	/* allocations lost over the current streak */
/* the last application, for the view */
STATIC struct {
	uint32_t changes;		/* applications made in O5 since the module loaded */
	uint8_t flag, by;		/* the flag applied; the mode that applied it */
	uint16_t offset;		/* START_OFFSET after it, bytes */
	uint32_t early, late;		/* the two sums at that moment */
	uint64_t lost;			/* allocations refused over the ticks of evidence */
	unsigned long when;		/* jiffies */
} soe_last;

/* the flag the O4 Ranging_Time uses: the forced modes pin it here, its one reader, whatever wrote it last */
STATIC INLINE uint8_t ploam_soe_ranging_flag(struct ploam_context *ploam_ctx)
{
	const uint8_t m = READ_ONCE(soe_mode);

	if (m == SOE_MODE_HEADER || m == SOE_MODE_ZERO) {
		const uint8_t want = m == SOE_MODE_HEADER ? 1U : 0U;

		if (ploam_ctx->start_offset_enable != want)
			ploam_ctx->start_offset_enable = want;
	}
	return ploam_ctx->start_offset_enable;
}

/* the flag-dependent block of 7.5.1's O4 Ranging_Time, in O5 (see the block above for what is not run, and why) */
STATIC void ploam_soe_apply(struct ploam_context *ploam_ctx, const uint8_t flag, const uint8_t by,
			    const uint32_t early, const uint32_t late, const uint64_t lost)
{
	uint16_t tmp_off = ploam_ctx->offset_curr;

	ploam_ctx->start_offset_enable = flag;
	if (flag == 0)
		gtc_offset_set(0, &ploam_ctx->offset_curr);
	else
		gtc_offset_set(ploam_start_offset(ploam_ctx, ploam_ctx->t3_ranged_bits),
			       &ploam_ctx->offset_curr);
	ploam_ctx->offset_corr = (int16_t)(tmp_off - ploam_ctx->offset_curr);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay, (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_ll_alarm_latch_reset();
	gtc_ll_bwmstat_set(0xFFFFFFFF);
	ploam_ctx->bwm_early_cur = 0;
	ploam_ctx->bwm_late_cur = 0;
	ploam_ctx->bwm_early_prev = 0;
	ploam_ctx->bwm_late_prev = 0;

	soe_last.changes++;
	soe_last.flag = flag;
	soe_last.by = by;
	soe_last.offset = ploam_ctx->offset_curr;
	soe_last.early = early;
	soe_last.late = late;
	soe_last.lost = lost;
	soe_last.when = jiffies;
	if (by == SOE_MODE_AUTO)
		ONU_DEBUG_ERR("New BWMAP allocation scheme detected (%s), %llu upstream grants refused: start offset %u "
			      "bytes applied in service", flag ? "start=0" : "stop=19439", (unsigned long long)lost,
			      (unsigned int)ploam_ctx->offset_curr);
	else
		ONU_DEBUG_ERR("Start offset %u bytes applied in service (start_offset_mode %s)",
			      (unsigned int)ploam_ctx->offset_curr, soe_mode_word[by]);
}

/* the COUNTER tick (onu_timer_exec, BEFORE the 7.5.1 rotate of the four counters): the rule, or a forced mode's application */
void ploam_start_offset_tick(struct onu_control *ctrl)
{
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	const uint8_t m = READ_ONCE(soe_mode);
	const uint32_t early = ploam_ctx->bwm_early_prev + ploam_ctx->bwm_early_cur;
	const uint32_t late = ploam_ctx->bwm_late_prev + ploam_ctx->bwm_late_cur;
	uint64_t lost;
	uint8_t verdict;
	bool moved;

	gpon_island_assert("onu start_offset_mode");
	if (m == SOE_MODE_OFF)
		return;
	if (m != SOE_MODE_AUTO) {
		const uint8_t want = m == SOE_MODE_HEADER ? 1U : 0U;

		if (ploam_ctx->start_offset_enable == want)
			return;
		if (ploam_ctx->curr_state == PLOAM_STATE_O5)
			ploam_soe_apply(ploam_ctx, want, m, early, late, 0);
		else
			ploam_ctx->start_offset_enable = want;
		return;
	}
	if (ploam_ctx->curr_state != PLOAM_STATE_O5) {
		if (soe_lost_have || soe_streak) {
			soe_lost_have = false;
			soe_streak = 0;
			soe_streak_lost = 0;
		}
		return;
	}
	/* the Deactivate handler's decision at this moment (fsm_o5_deact_onu_id_handle: same sums, same tests, same order) */
	verdict = ploam_ctx->start_offset_enable;
	if (early >= 2)
		verdict = 1;
	if (late >= 2)
		verdict = 0;
	lost = ctrl->gtc_counter[ctrl->current_counter ? 1 : 0][ONU_COUNTER_ACC].allocations_lost;
	moved = soe_lost_have && lost > soe_lost_prev;	/* a smaller value is an interval reset: no evidence this tick */
	if (verdict != ploam_ctx->start_offset_enable && moved && !(soe_auto_done & (1U << verdict))) {
		soe_streak_lost += lost - soe_lost_prev;
		if (++soe_streak >= SOE_PERSIST) {
			soe_auto_done |= (uint8_t)(1U << verdict);
			ploam_soe_apply(ploam_ctx, verdict, SOE_MODE_AUTO, early, late, soe_streak_lost);
			soe_streak = 0;
			soe_streak_lost = 0;
		}
	} else if (soe_streak) {
		soe_streak = 0;
		soe_streak_lost = 0;
	}
	if (!soe_lost_have || lost != soe_lost_prev) {
		soe_lost_prev = lost;
		soe_lost_have = true;
	}
}

STATIC long soe_param_apply(void *arg)
{
	const uint8_t m = *(const uint8_t *)arg;

	if (m != soe_mode) {	/* a new mode starts a new observation, and re-arms the rule's once-per-direction bound */
		soe_mode = m;
		soe_streak = 0;
		soe_streak_lost = 0;
		soe_auto_done = 0;
		soe_lost_have = false;
	}
	return 0;
}

STATIC int start_offset_mode_set(const char *val, const struct kernel_param *kp)
{
	uint8_t m;

	(void)kp;
	for (m = 0; m < ARRAY_SIZE(soe_mode_word); m++)
		if (sysfs_streq(val, soe_mode_word[m]))
			return (int)gpon_island_call(soe_param_apply, &m, "onu start_offset_mode");
	return -EINVAL;
}

STATIC int start_offset_mode_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", soe_mode_word[READ_ONCE(soe_mode) & 3U]);
}

static const struct kernel_param_ops start_offset_mode_ops = {
	.set = start_offset_mode_set,
	.get = start_offset_mode_get,
};
module_param_cb(start_offset_mode, &start_offset_mode_ops, NULL, 0644);
MODULE_PARM_DESC(start_offset_mode,
	"The upstream start offset (the OLT's BW-map scheme): off (default, the original firmware: changed only when the OLT "
	"deactivates the ONU), auto (also applied in service when the OLT's grants are being refused), header or zero (forced)");

/* the view's lines (/proc/driver/onu/gtc_alarm, after the four counters and the flag): plain loads, as every view here */
void ploam_soe_view(struct seq_file *s, const struct onu_control *ctrl)
{
	const uint8_t by = soe_last.by;

	seq_printf(s, "start_offset_mode=%s\nstart_offset_bytes=%u\nallocations_lost=%llu\nstart_offset_streak=%u\n"
		   "start_offset_changes=%u\n", soe_mode_word[READ_ONCE(soe_mode) & 3U],
		   (unsigned int)READ_ONCE(ctrl->ploam_ctx.offset_curr),
		   (unsigned long long)ctrl->gtc_counter[ctrl->current_counter ? 1 : 0][ONU_COUNTER_ACC].allocations_lost,
		   (unsigned int)soe_streak, soe_last.changes);
	if (soe_last.changes)
		seq_printf(s, "start_offset_last=%u\nstart_offset_last_by=%s\nstart_offset_last_bytes=%u\n"
			   "start_offset_last_age_s=%u\nstart_offset_last_early=%u\nstart_offset_last_late=%u\n"
			   "start_offset_last_lost=%llu\n", (unsigned int)soe_last.flag, soe_mode_word[by & 3U],
			   (unsigned int)soe_last.offset, jiffies_to_msecs(jiffies - soe_last.when) / 1000U, soe_last.early,
			   soe_last.late, (unsigned long long)soe_last.lost);
}

STATIC INLINE int onu_rei_send(struct ploam_context *ploam_ctx, const uint32_t val)
{
	union ploam_up_msg msg_up;

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.rei.msg_id = PLOAM_UP_REI;
	msg_up.rei.onu_id = ploam_ctx->onu_id;
	msg_up.rei.err_count[0] = (val >> 24) & 0xFF;
	msg_up.rei.err_count[1] = (val >> 16) & 0xFF;
	msg_up.rei.err_count[2] = (val >> 8) & 0xFF;
	msg_up.rei.err_count[3] = (val >> 0) & 0xFF;
	msg_up.rei.seq_num = ploam_ctx->rei_seq_num++;

	ploam_msg_send(ploam_ctx, &msg_up, 1);

	return 0;
}

/**
   The ONU sets the pre-assigned delay

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o2_us_oh_handle(struct ploam_context *ploam_ctx,
				      union ploam_dn_msg *msg)
{
	ONU_DEBUG_MSG("FSM O2 - creation of Upstream Header");

	ploam_ctx->guard_bits = msg->up_overhead.num_guard_bits;
	ploam_ctx->t1_bits = msg->up_overhead.num_t1_preamble_bits;
	ploam_ctx->t2_bits = msg->up_overhead.num_t2_preamble_bits;
	ploam_ctx->t3_pattern = msg->up_overhead.t3_preamble_pattern;

	{
		const uint32_t oh_bits = (uint32_t)msg->up_overhead.num_guard_bits +
					 msg->up_overhead.num_t1_preamble_bits +
					 msg->up_overhead.num_t2_preamble_bits;

		ploam_ctx->t3_pre_ranged_bits = ploam_ctx->t3_ranged_bits =
		    (oh_bits <= 96 - 24 /* delimiter size */) ?
			(uint16_t)(96 - 24 - oh_bits) : 0;
	}

	ONU_DEBUG_MSG("FSM O2 - t3_pre_ranged_bits %d / t3_ranged_bits %d",
		      ploam_ctx->t3_pre_ranged_bits, ploam_ctx->t3_ranged_bits);

	ploam_ctx->delimiter[0] = msg->up_overhead.delimiter_byte1;
	ploam_ctx->delimiter[1] = msg->up_overhead.delimiter_byte2;
	ploam_ctx->delimiter[2] = msg->up_overhead.delimiter_byte3;

	if (msg->up_overhead.flags & 0x20) {
		ploam_ctx->padelay =
		    msg->up_overhead.eql_delay[0] << 8 | msg->up_overhead.
		    eql_delay[1];
	} else {
		ploam_ctx->padelay = 0;
	}

	ploam_ctx->onu_id = ONU_ID_VALUE_BROADCAST;
	ploam_ctx->omci_port_id = ONU_ID_VALUE_BROADCAST;
	ploam_ctx->rand_delay = onu_random_get(0, 0xF3);
	gtc_random_delay_set(ploam_ctx->rand_delay);
	gtc_preassigned_delay_set(ploam_ctx->padelay);
	optic_ll_tx_laserdelay_set( 0 );
	ploam_ctx->sn_request_count = 0;
	ONU_DEBUG_MSG("FSM O2 using random delay = 0x%x",
		      ploam_ctx->rand_delay);
	ONU_DEBUG_MSG("FSM O2 using pre-assigned delay = 0x%x",
		      ploam_ctx->padelay);

	gtc_ranged_delay_enable(false);

	{
		const int pl = ploam_pl_upstream_overhead(pl_keep0, msg->up_overhead.flags, ploam_ctx->powerlevel,
							  sn_pl_moved, &ploam_ctx->powerlevel);

		if (pl != PLOAM_PL_NO_CALL) {
			sn_pl_olt_level();
			optic_powerlevel_set((uint8_t)pl);
		}
	}
	if (sn_pl_pending)
		sn_pl_pending = false;

	gtc_threshold_set(ploam_ctx->sf_threshold, ploam_ctx->sd_threshold);

	gtc_onu_id_set(0xFF);

	octrlg_tcont_set(OMCI_TCIX, 0xFE);
	gtc_tcont_set(OMCI_TCIX, 0xFE);

	(void)gtc_bip_interval_set(0);
	gtc_bip_value_reset();

	ploam_ctx->offset_curr = 0;
	ploam_ctx->offset_corr = 0;

	gtc_tx_control(false, 1);

	if (gtc_upstream_header_create(ploam_ctx->guard_bits,
				       ploam_ctx->t1_bits,
				       ploam_ctx->t2_bits,
				       ploam_ctx->t3_pre_ranged_bits,
				       ploam_ctx->t3_pattern,
				       ploam_ctx->delimiter) != 0) {
		ONU_DEBUG_ERR("FSM O2 - creation of Upstream Header failed");
		return -1;
	}

	gtc_offset_set(ploam_start_offset(ploam_ctx,
					  ploam_ctx->t3_pre_ranged_bits),
		       &ploam_ctx->offset_curr);

	gtc_delay_adjust(false, 0, (uint32_t)ploam_ctx->offset_curr << 3);

	gtc_ploam_flush();

	gtc_tx_control(true, 1);

	onu_serial_number_send(ploam_ctx, 1);

	ploam_ctx->sn_mode = true;
	onu_timer_start(ONU_TIMER_TO1, ploam_ctx->ploam_timeout_1);
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O3);

	ploam_ctx->alarm &= ~PLOAM_ALARM_DACT;

	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o2_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;
	}

	return 0;
}

/**
   The ONU with this serial number sets its ONU-ID and also its Default
   Alloc-ID

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC __always_inline int fsm_o3_assign_onu_id_handle(struct ploam_context *ploam_ctx,
					      union ploam_dn_msg *msg)
{
	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG
		    ("FSM O3 assign ONU-ID message, repeated - ignored");
		return 0;
	}

	ONU_DEBUG_MSG("FSM O3 - received Assign_ONU-ID "
		      "message with ONU-ID = 0x%x",
		      msg->assign_onu_id.assign_onu_id);

	if (onu_sn_equal(ploam_ctx->vendor_sn,
				msg->assign_onu_id.serial_number) == false) {
		ONU_DEBUG_MSG("FSM O3 - received Assign_ONU-ID "
			      "message with wrong serial number");
		return -1;
	}

	/* check received ONU-ID */
	if (msg->assign_onu_id.assign_onu_id > 253) {
		ONU_DEBUG_MSG("FSM O3 - received Assign_ONU-ID "
			      "message with wrong ONU-ID = 0x%x",
			      msg->assign_onu_id.assign_onu_id);
		return -1;
	}

	gtc_ploam_flush();

	ploam_ctx->onu_id = msg->assign_onu_id.assign_onu_id;

	gtc_onu_id_set(ploam_ctx->onu_id);

	ploam_ctx->rand_delay = 0;
	gtc_tx_control(false, 1);
	gtc_random_delay_set(0);
	gtc_tx_control(true, 1);

	onu_serial_number_send(ploam_ctx, 1);

	octrlg_tcont_set(OMCI_TCIX, ploam_ctx->onu_id);
	gtc_tcont_set(OMCI_TCIX, ploam_ctx->onu_id);

	octrlg_w32_table(ploam_ctx->onu_id, gpixtable, OMCI_GPIX);

	gtc_offset_set(ploam_start_offset(ploam_ctx,
					  ploam_ctx->t3_pre_ranged_bits),
		       &ploam_ctx->offset_curr);

	ONU_DEBUG_MSG("FSM O3 assign ONU-ID = 0x%02x", ploam_ctx->onu_id);
	ONU_DEBUG_MSG("FSM O3->O4 received Assign_ONU-ID message");

	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O4);

	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o3_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if (ploam_ctx->ds_msg_repeat)
		return 0;

	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		onu_timer_stop(ONU_TIMER_TO1);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;
	}

	return 0;
}

/**
   The ONU sets the type 3 preamble length.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o3_ext_burst_len_handle(struct ploam_context *ploam_ctx,
					      union ploam_dn_msg *msg)
{
	if (ploam_ctx->ds_msg_repeat)
		return 0;

	ploam_ctx->t3_pre_ranged_bits =
	    msg->extended_burst_len.num_t3_pb_preranged * 8;
	ploam_ctx->t3_ranged_bits =
	    msg->extended_burst_len.num_t3_pb_ranged * 8;

	ONU_DEBUG_MSG("FSM O3 - t3_pre_ranged_bits %d / t3_ranged_bits %d",
		      ploam_ctx->t3_pre_ranged_bits, ploam_ctx->t3_ranged_bits);

	gtc_tx_control(false, 1);

	/* Recalculate upstream header pattern */
	if (gtc_upstream_header_create(ploam_ctx->guard_bits,
				       ploam_ctx->t1_bits,
				       ploam_ctx->t2_bits,
				       ploam_ctx->t3_pre_ranged_bits,
				       ploam_ctx->t3_pattern,
				       ploam_ctx->delimiter) != 0) {

		ONU_DEBUG_ERR("FSM O3 - creation of Upstream Header failed");
		return 0;
	}

	gtc_offset_set(ploam_start_offset(ploam_ctx,
					  ploam_ctx->t3_pre_ranged_bits),
		       &ploam_ctx->offset_curr);

	gtc_delay_adjust(false, 0, (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_tx_control(true, 1);

	return 0;
}

/**
   The ONU fills in the equalization delay register with this value.
   The protection path EqD is not supported.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_rng_time_handle(struct ploam_context *ploam_ctx,
					 union ploam_dn_msg *msg)
{
	uint16_t tmp_off;

	onu_timer_stop(ONU_TIMER_TO1);

	ploam_ctx->ranged_delay = msg->ranging_time.delay[0] << 24 |
	    msg->ranging_time.delay[1] << 16 |
	    msg->ranging_time.delay[2] << 8 | msg->ranging_time.delay[3];

	ploam_ctx->sn_mode = false;
	ONU_DEBUG_MSG("FSM O4 using RangedDelay=0x%x", ploam_ctx->ranged_delay);

	ONU_DEBUG_MSG("FSM O4->O5 enable upstream transmission");

	gtc_tx_control(false, 1);
	if (ploam_ctx->t3_pre_ranged_bits != ploam_ctx->t3_ranged_bits) {

		/* Recalculate upstream header pattern */
		if (gtc_upstream_header_create(ploam_ctx->guard_bits,
					       ploam_ctx->t1_bits,
					       ploam_ctx->t2_bits,
					       ploam_ctx->t3_ranged_bits,
					       ploam_ctx->t3_pattern,
					       ploam_ctx->delimiter) != 0) {

			ONU_DEBUG_ERR
			    ("FSM O4 - creation of Upstream Header failed");
			return -1;
		}
	}

	tmp_off = ploam_ctx->offset_curr;

	if (ploam_soe_ranging_flag(ploam_ctx) == 0) {
		gtc_offset_set(0, &ploam_ctx->offset_curr);
	} else {
		gtc_offset_set(ploam_start_offset(ploam_ctx,
						  ploam_ctx->t3_ranged_bits),
			       &ploam_ctx->offset_curr);
	}

	ploam_ctx->offset_corr = (int16_t)(tmp_off - ploam_ctx->offset_curr);

	gtc_ranged_delay_set(ploam_ctx->ranged_delay);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_ranged_delay_enable(true);

	ONU_DEBUG_MSG("FSM O4 using corrected RangedDelay=%u (offs_corr %d)\n",
		      ploam_ctx->ranged_delay + ((int32_t)ploam_ctx->offset_corr << 3),
		      (int)ploam_ctx->offset_corr);

	gtc_ll_alarm_latch_reset();
	gtc_ll_bwmstat_set(0xFFFFFFFF);
	ploam_ctx->bwm_early_cur = 0;
	ploam_ctx->bwm_late_cur = 0;
	ploam_ctx->bwm_early_prev = 0;
	ploam_ctx->bwm_late_prev = 0;

	gtc_tx_control(true, 0);


	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O5);

	return 0;
}

/**
   The ONU with this ONU-ID switches off the laser; the ONU-ID, OMCI
   Port-ID, and all Alloc-ID, assignments are discarded. ONU moves to the
   Standby state.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_deact_onu_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	(void)msg;
	onu_timer_stop(ONU_TIMER_TO1);
	ONU_DEBUG_WRN("FSM O4->O2 received Deactivate_ONUID message");
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
	ploam_ctx->alarm |= PLOAM_ALARM_DACT;
	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		onu_timer_stop(ONU_TIMER_TO1);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;

	}

	return 0;
}

/**
   ONU adjusts its transmitted power level accordingly.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_change_pwr_lvl_handle(struct ploam_context *ploam_ctx,
					       union ploam_dn_msg *msg)
{
	int pl;

	if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_INCREASE) {
		ONU_DEBUG_MSG("FSM O4 increasing power level");
	} else if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_DECREASE) {
		ONU_DEBUG_MSG("FSM O4 decreasing power level");
	} else {
		ONU_DEBUG_WRN("FSM O4 no action (CPL ctrl=0x%04x)",
			      msg->chg_pow_lvl.ctrl);
		return 0;
	}

	pl = ploam_pl_change_power_level(pl_keep0, msg->chg_pow_lvl.ctrl, ploam_ctx->powerlevel, &ploam_ctx->powerlevel);
	if (pl == PLOAM_PL_NO_CALL) {
		ONU_DEBUG_MSG("FSM O4 power level request not applied (power_level normal)");
		return 0;
	}

	sn_pl_olt_level();
	optic_powerlevel_set ( (uint8_t)pl );

	return 0;
}

/**
   The ONU fills in the equalization delay register with this value.
   The protection path EqD is not supported.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_rng_time_handle(struct ploam_context *ploam_ctx,
					 union ploam_dn_msg *msg)
{
	uint32_t eqd = msg->ranging_time.delay[0] << 24 |
	    msg->ranging_time.delay[1] << 16 |
	    msg->ranging_time.delay[2] << 8 | msg->ranging_time.delay[3];

	ploam_ctx->ranged_delay = eqd;

	ONU_DEBUG_MSG("FSM O5 using RangedDelay=0x%x",
		      eqd + ((int32_t)ploam_ctx->offset_corr << 3));

	gtc_ranged_delay_set(ploam_ctx->ranged_delay);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_ranged_delay_enable(true);

	tod_reload_update(NULL, ploam_ctx->ranged_delay);

	ONU_DEBUG_MSG("FSM O5 received Ranging_Time message");
	return 0;
}

/**
   The ONU with this ONU-ID switches off the laser; the ONU-ID, OMCI
   Port-ID, and all Alloc-ID, assignments are discarded. ONU moves to the
   Standby state.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_deact_onu_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	(void)msg;
	ONU_DEBUG_MSG("FSM O5->O2 received Deactivate_ONUID message");

	if (ploam_ctx->bwm_early_prev + ploam_ctx->bwm_early_cur >= 2) {
		ploam_ctx->start_offset_enable = 1;
		ONU_DEBUG_ERR("New BWMAP allocation scheme detected (start=0). "
			      "ONU switched to the new one.");
	}
	if (ploam_ctx->bwm_late_prev + ploam_ctx->bwm_late_cur >= 2) {
		ploam_ctx->start_offset_enable = 0;
		ONU_DEBUG_ERR("New BWMAP allocation scheme detected (stop=19439). "
			      "ONU switched to the new one.");
	}

	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
	ploam_ctx->alarm |= PLOAM_ALARM_DACT;
	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;

	}

	return 0;
}

/**
   Mark/Unmark this channel as encrypted.  Send 1 acknowledge after each
   correctly received message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_encr_port_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	ONU_DEBUG_MSG("FSM O5 received Encrypted_Port-ID message");

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat)
		return 0;

	/* ignore message with ctrl b==0 (xxxxxxba) */
	if ((msg->enc_portid.ctrl & 0x02) == 0) {
		ONU_DEBUG_WRN("FSM O5 Encrypted_Port-ID message is ignored");
		return 0;
	}

	ONU_DEBUG_MSG("FSM O5 %s Port-ID=0x%03x",
		      (msg->enc_portid.ctrl &
		       PLOAM_ENC_CTRL_ENABLE) ? "encrypt" : "decrypt",
		      (msg->enc_portid.port_id[0] << 8 |
		       msg->enc_portid.port_id[1]) >> 4);

	if (gtc_port_id_encryption_set((msg->enc_portid.port_id[0] << 8 |
					msg->enc_portid.port_id[1]) >> 4,
				       (msg->enc_portid.ctrl &
					PLOAM_ENC_CTRL_ENABLE) ? true :
				       false) != 0) {

		ONU_DEBUG_ERR("FSM O5 - encrypt/decrypt Port-ID failed");
		return -1;
	}

	return 0;
}

/**
   Send the password message 3 times.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_req_pwd_handle(struct ploam_context *ploam_ctx,
					union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;

	(void)msg;

	ONU_DEBUG_MSG("FSM O5 received Request_password message");

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.password.msg_id = PLOAM_UP_PASSWORD;
	msg_up.password.onu_id = ploam_ctx->onu_id;

	memcpy(&msg_up.password.data[0], &ploam_ctx->password[0],
	       PLOAM_FIELD_PASSWORD_LEN);

	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	return 0;
}

/**
   Send 1 acknowledge after each correctly received message. The ONU shall
   respond to the bandwidth allocations with the specified Alloc- ID. Until
   a T-CONT is properly mapped to the Alloc-ID, the idle GEM frames shall
   be sent.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_assign_alloc_id_handle(struct ploam_context *ploam_ctx,
						union ploam_dn_msg *msg)
{
	uint16_t alloc_id;
	uint32_t repn, pepn;
	uint32_t tcont;

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG
		    ("FSM O5 assign Alloc-ID message, repeated - ignored");
		return 0;
	}

	alloc_id = (msg->assign_alloc_id.alloc_id[0] << 8 |
		    msg->assign_alloc_id.alloc_id[1]) >> 4;

	ONU_DEBUG_MSG("FSM O5 - received Alloc-ID = 0x%03x, type %x", alloc_id,
		      msg->assign_alloc_id.type);

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("FSM O5 - received Alloc-ID = 0x%03x invalid",
			      alloc_id);
		return -1;
	}
	if(alloc_id == 0xff || alloc_id == 0xffff)
		return 0;

	switch (msg->assign_alloc_id.type) {
	case 0x01:
		/* 0x01 = GEM-encapsulated payload (Assign) */
		if (alloc_id == ploam_ctx->onu_id) {
			ONU_DEBUG_MSG("FSM O5 - set OMCI alloc ID");
			if (octrlg_tcont_set(OMCI_TCIX, alloc_id) != 0) {
				ONU_DEBUG_ERR
				    ("FSM O5 - can't assign Alloc-ID "
				     "(== ONU-ID)");
				return -1;
			}

			if (gtc_tcont_set(OMCI_TCIX, alloc_id) != 0) {
				ONU_DEBUG_ERR
				    ("FSM O5 - can't assign Alloc-ID "
				     "(== ONU-ID)");
				return -1;
			}

			ONU_DEBUG_MSG
			    ("FSM O5 - assign Alloc-ID = 0x%03x / "
			     "Tcont Idx 0x%03x (OMCI)", alloc_id, OMCI_TCIX);

		} else {
			uint32_t tmp = 0xffff;
			bool used;
			for (tcont=0; tcont<ONU_GPE_MAX_TCONT; tcont++) {
				if (gtc_tcont_get(tcont, &tmp, &used) == 0) {
					if (tmp != alloc_id)
						continue;
					if (octrlg_tcont_get(tcont,
							     &tmp) != 0) {
						tmp = 0xffff;
					}
					break;
				}
			}

			if (tmp == alloc_id) {
				ONU_DEBUG_ERR_INFO("FSM O5 - re-use Alloc-Id 0x%03x /"
				" Tcont Idx 0x%03x", alloc_id, tcont);
			} else {
				if (gtc_tcont_alloc_id_find(&tcont) != 0) {
					ONU_DEBUG_ERR(
					      "FSM O5 - can't find free TCONT");
					return -1;
				}
				if (octrlg_tcont_set(tcont, alloc_id) != 0) {
					ONU_DEBUG_ERR(
					      "FSM O5 - can't assign Alloc-ID");
					return -1;
				}
				if (gtc_tcont_set(tcont, alloc_id) != 0) {
					ONU_DEBUG_ERR(
					      "FSM O5 - can't assign Alloc-ID");
					return -1;
				}
				ONU_DEBUG_MSG(
				         "FSM O5 - assign Alloc-ID = 0x%03x / "
					 "Tcont Idx 0x%03x", alloc_id, tcont);
				if (octrlg_epn_get(tcont, &repn, &pepn) != 0)
					break;
				if (repn == 127)
					break;
				gpe_enqueue_enable(ploam_ctx->ctrl, repn, true);
			}
		}
		break;

	/* 0xff = De-assign this Alloc-ID */
	case 0xff:
		ONU_DEBUG_MSG("FSM O5 - remove traffic alloc ID %d", alloc_id);
		if (alloc_id == ploam_ctx->onu_id)
			break;
		if (octrlg_tcont_alloc_id_get(alloc_id, &tcont) != 0)
			break;
		ONU_DEBUG_MSG("FSM O5 - TCONT index %d", tcont);
		if (octrlg_epn_get(tcont, &repn, &pepn) != 0)
			break;
		if (repn == 127)
			break;
		gpe_enqueue_enable(ploam_ctx->ctrl, repn, false);
		gtc_tcont_alloc_id_remove(alloc_id);
		octrlg_tcont_alloc_id_delete(alloc_id);
		break;
	default:
		ONU_DEBUG_ERR("FSM O5 - Alloc-ID with type field = 0x%02x",
			      msg->assign_alloc_id.type);
		return -1;
	}

	return 0;
}

/**
   Send the Encryption Key message three times.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_req_key_handle(struct ploam_context *ploam_ctx,
					union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;
	const bool repeat = (ploam_ctx->ds_msg_repeat != 0);

	(void)msg;

	ONU_DEBUG_MSG("FSM O5 received Request_Key message");

	if (!repeat)
		gtc_key_switching_time_invalidate();

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.encrypt_key.msg_id = PLOAM_UP_ENCRYPTION_KEY;
	msg_up.encrypt_key.onu_id = ploam_ctx->onu_id;
	msg_up.encrypt_key.key_index = repeat ? (uint8_t)(ploam_key_index - 1) :
						ploam_key_index++;

	msg_up.encrypt_key.frag_index = 0;

	if (!repeat)
		onu_random_bytes_get(ploam_ctx->aes_key, sizeof(ploam_ctx->aes_key));

	msg_up.encrypt_key.key[3] = ploam_ctx->aes_key[0] & 0xFF;
	msg_up.encrypt_key.key[2] = (ploam_ctx->aes_key[0] >> 8) & 0xFF;
	msg_up.encrypt_key.key[1] = (ploam_ctx->aes_key[0] >> 16) & 0xFF;
	msg_up.encrypt_key.key[0] = (ploam_ctx->aes_key[0] >> 24) & 0xFF;
	msg_up.encrypt_key.key[7] = ploam_ctx->aes_key[1] & 0xFF;
	msg_up.encrypt_key.key[6] = (ploam_ctx->aes_key[1] >> 8) & 0xFF;
	msg_up.encrypt_key.key[5] = (ploam_ctx->aes_key[1] >> 16) & 0xFF;
	msg_up.encrypt_key.key[4] = (ploam_ctx->aes_key[1] >> 24) & 0xFF;

	msg_up.encrypt_key.frag_index = 0;

	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	msg_up.encrypt_key.key[3] = ploam_ctx->aes_key[2] & 0xFF;
	msg_up.encrypt_key.key[2] = (ploam_ctx->aes_key[2] >> 8) & 0xFF;
	msg_up.encrypt_key.key[1] = (ploam_ctx->aes_key[2] >> 16) & 0xFF;
	msg_up.encrypt_key.key[0] = (ploam_ctx->aes_key[2] >> 24) & 0xFF;
	msg_up.encrypt_key.key[7] = ploam_ctx->aes_key[3] & 0xFF;
	msg_up.encrypt_key.key[6] = (ploam_ctx->aes_key[3] >> 8) & 0xFF;
	msg_up.encrypt_key.key[5] = (ploam_ctx->aes_key[3] >> 16) & 0xFF;
	msg_up.encrypt_key.key[4] = (ploam_ctx->aes_key[3] >> 24) & 0xFF;

	msg_up.encrypt_key.frag_index = 1;

	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);


	return 0;
}

/**
   Logical Management port is assigned with the Port-ID. Send 1 acknowledge
   after each correctly received message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_cfg_port_id_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	int error;

	ONU_DEBUG_MSG("FSM O5 received Configure Port-ID message");

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG(
		      "FSM O5 received Configure Port-ID message, "
		     "repeated - ignored");
		return 0;
	}

	if (msg->config_port_id.ctrl & ~0x01) {
		ONU_DEBUG_ERR("FSM O5 - Configure Port-ID with "
			      "ctrl field = 0x%x", msg->config_port_id.ctrl);
		return -1;
	}

	error = 0;
	/* activate */
	if (msg->config_port_id.ctrl & 0x01) {
		/* terminate old OMCI connection if any */
		if (ploam_ctx->omci_port_id != ONU_ID_VALUE_BROADCAST)
			error |= gem_port_remove(ploam_ctx->omci_port_id);

		/* set new OMCI connection */
		ploam_ctx->omci_port_id = (msg->config_port_id.port_id[0] << 8 |
					 msg->config_port_id.port_id[1]) >> 4;

		error |= gtc_port_id_type_set(ploam_ctx->omci_port_id,
					 GTC_RXPID_WR_FT_0_OMCI);
		error |= gtc_port_id_enable(ploam_ctx->omci_port_id, true);
		error |= ictrlg_gem_port_set(ploam_ctx->omci_port_id,
					   true,
					   false,
					   OMCI_GPIX,
					   GPE_DIRECTION_BIDIRECTIONAL);
		error |= octrlg_gem_port_set(ploam_ctx->omci_port_id, OMCI_GPIX,
					   GPE_DIRECTION_BIDIRECTIONAL);

		ONU_DEBUG_MSG("FSM O5 set new OMCI connection %d",
			      ploam_ctx->omci_port_id);

		if (gpe_dbg_channel_activate(ploam_ctx->ctrl) != 0)
			ONU_DEBUG_ERR("Debug Channel activate failed");
	} else { /* deactivate */
		ONU_DEBUG_MSG("FSM O5 deactivate OMCI connection");
		if (ploam_ctx->omci_port_id != ONU_ID_VALUE_BROADCAST)
			error |= gem_port_remove(ploam_ctx->omci_port_id);
		OPTIMIZER_HIDE_VAR(error);
		ploam_ctx->omci_port_id = ONU_ID_VALUE_BROADCAST;

		if (gpe_dbg_channel_deactivate(ploam_ctx->ctrl) != 0)
			ONU_DEBUG_ERR("Debug Channel deactivate failed");
	}

	if (error != 0) {
		ONU_DEBUG_ERR("FSM O5 - activate/deactivate Port-ID failed");
		return -1;
	}

	return 0;
}

/**
   PEE Alarm is asserted at the ONU.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_phy_eqpmnt_err_handle(struct ploam_context *ploam_ctx,
					       union ploam_dn_msg *msg)
{
	(void)msg;

	ONU_DEBUG_MSG("FSM O5 received PEE message");

	ploam_ctx->ds_pee = true;
	ploam_ctx->ds_count_pee = 0;

/*
   Set software alarm indication.  Clear after 1 s unless another message
   of this type is received. This information is supposed to be used by
   higher layer application software.
*/

	return 0;
}

/**
   ONU adjusts its transmitted power level accordingly.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_change_pwr_lvl_handle(struct ploam_context *ploam_ctx,
					       union ploam_dn_msg *msg)
{
	int pl;

	if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_INCREASE) {
		ONU_DEBUG_MSG("FSM O5 increasing power level");
	} else if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_DECREASE) {
		ONU_DEBUG_MSG("FSM O5 decreasing power level");
	} else {
		ONU_DEBUG_WRN("FSM O5 no action (CPL ctrl=0x%04x)",
			      msg->chg_pow_lvl.ctrl);
		return 0;
	}

	pl = ploam_pl_change_power_level(pl_keep0, msg->chg_pow_lvl.ctrl, ploam_ctx->powerlevel, &ploam_ctx->powerlevel);
	if (pl == PLOAM_PL_NO_CALL) {
		ONU_DEBUG_MSG("FSM O5 power level request not applied (power_level normal)");
		return 0;
	}

	sn_pl_olt_level();
	optic_powerlevel_set ( (uint8_t)pl );

	return 0;
}

/**
   ONU checks link number, and acts upon APS commands.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int onu_fsm_o5_psthandle(struct ploam_context *ploam_ctx,
				       union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;
	(void)ploam_ctx;

	ONU_DEBUG_MSG("FSM O5 received PST message");

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.pst.msg_id = PLOAM_UP_PST;
	msg_up.pst.onu_id = ploam_ctx->onu_id;
	msg_up.pst.k1_byte = msg->pst.k1_byte;
	msg_up.pst.k2_byte = msg->pst.k2_byte;

	ploam_msg_send(ploam_ctx, &msg_up, 1);

	if (msg->pst.line_num != PLOAM_PST_OWN_LINE_NUM)
		ploam_ctx->alarm |= PLOAM_ALARM_MIS;
	else
		ploam_ctx->alarm &= ~PLOAM_ALARM_MIS;

	return 0;
}

/**
   The ONU starts a timer, and accumulates the downstream errors. An
   acknowledge is sent for each correct message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_ber_interval_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	uint32_t val;

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG(
		     "FSM O5 received BER interval message, "
		     "repeated - ignored");
		return 0;
	}

	val = msg->ber_int.interval[0] << 24 |
	    msg->ber_int.interval[1] << 16 |
	    msg->ber_int.interval[2] << 8 | msg->ber_int.interval[3];

	ONU_DEBUG_MSG("FSM O5 received BER interval message (0x%08x)", val);

	gtc_bip_interval_set(val);

	ploam_ctx->rei_suppress_once = 1;

	ploam_ctx->dsimask |= GTC_DSIMASK_1_BERINTV;

	return 0;
}

/**
   ONU prepares to switch the key at the indicated time. Send 1 acknowledge
   after each correctly received message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_key_switch_time_handle(struct ploam_context *ploam_ctx,
						union ploam_dn_msg *msg)
{
	ONU_DEBUG_MSG("FSM O5 received Key switching Time message");

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat)
		return 0;

	gtc_key_set(ploam_ctx->aes_key[3], ploam_ctx->aes_key[2],
		    ploam_ctx->aes_key[1], ploam_ctx->aes_key[0]);

	gtc_switching_time_set(msg->key_switch_time.frame_counter[0] << 24 |
			       msg->key_switch_time.frame_counter[1] << 16 |
			       msg->key_switch_time.frame_counter[2] << 8 |
			       msg->key_switch_time.frame_counter[3]);

	return 0;
}

/**
   The ONU with this ONU-ID switches off the laser; the ONU-ID, OMCI
   Port-ID, and all Alloc-ID, assignments are discarded. ONU moves to the
   Standby state.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o6_deact_onu_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	(void)msg;

	onu_timer_stop(ONU_TIMER_TO2);
	ONU_DEBUG_MSG("FSM O6->O2 received Deactivate_ONUID message");
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
	ploam_ctx->alarm |= PLOAM_ALARM_DACT;

	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o6_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		onu_timer_stop(ONU_TIMER_TO2);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;

	}

	return 0;
}

/**
   The ONU moves to Ranging state (O4), or to Operation state (O5).

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o6_popup_handle(struct ploam_context *ploam_ctx,
				      union ploam_dn_msg *msg)
{
	/* Broadcast POPUP message (PLOAMd = POPUP; with ONU-ID = 0xFF) is
	   received */
	if (msg->message.onu_id == ONU_ID_VALUE_BROADCAST) {
		onu_timer_stop(ONU_TIMER_TO2);
		onu_timer_start(ONU_TIMER_TO1, ploam_ctx->ploam_timeout_1);
		/* Recalculate upstream header pattern with T3PreRanged */
		if (gtc_upstream_header_create(ploam_ctx->guard_bits,
					       ploam_ctx->t1_bits,
					       ploam_ctx->t2_bits,
					       ploam_ctx->t3_pre_ranged_bits,
					       ploam_ctx->t3_pattern,
					       ploam_ctx->delimiter) != 0) {

			ONU_DEBUG_ERR
			    ("FSM O6 - creation of Upstream Header failed");
			onu_timer_stop(ONU_TIMER_TO1);
			onu_timer_start(ONU_TIMER_TO2, ploam_ctx->ploam_timeout_2);
			return -1;
		}
		ploam_ctx->offset_curr = 0;
		gtc_offset_set(ploam_start_offset(ploam_ctx,
						  ploam_ctx->t3_pre_ranged_bits),
			       &ploam_ctx->offset_curr);
		ploam_ctx->offset_corr = 0;
		gtc_ploam_flush();
		gtc_delay_adjust(false, 0,
				 (uint32_t)ploam_ctx->offset_curr << 3);
		onu_serial_number_send(ploam_ctx, 1);
		gtc_ranged_delay_enable(false);
		gtc_tx_control(true, 1);
		ploam_ctx->sn_mode = true;
		ONU_DEBUG_MSG("FSM O6->O4 received broadcast POPUP message");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O4);
		return 0;
	} else { /* Directed POPUP message (PLOAMd = POPUP;
		    with ONU-ID = ID of ONU) is received */
		onu_timer_stop(ONU_TIMER_TO2);
		gtc_ranged_delay_set(ploam_ctx->ranged_delay);
		gtc_delay_adjust(false, ploam_ctx->ranged_delay,
				 (uint32_t)ploam_ctx->offset_curr << 3);
		gtc_tx_control(true, 0);
		ONU_DEBUG_MSG("FSM O5 enable upstream transmission");
		ONU_DEBUG_MSG("FSM O6->O5 received directed POPUP message");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O5);
		return 0;
	}
}

STATIC INLINE int fsm_o6_swift_popup_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	(void)msg;

	if (ploam_ctx->event & (PLOAM_LOS | PLOAM_LOF))
		return 0;

	onu_timer_stop(ONU_TIMER_TO2);
	gtc_ranged_delay_set(ploam_ctx->ranged_delay);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_tx_control(true, 0);
	ONU_DEBUG_MSG("FSM O6->O5 received swift POPUP message");
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O5);

	return 0;
}

/**
   Enable option: Moves the ONU to the Standby state. The ONU restarts the
   activation process, as specified in Clause 10.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o7_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((msg->disable_sn.ctrl == PLOAM_DSN_ENABLE_ONE &&
	     onu_sn_equal(ploam_ctx->vendor_sn,
				      msg->disable_sn.serial_number) == true)
	    || (msg->disable_sn.ctrl == PLOAM_DSN_ENABLE_ALL)) {
		gtc_tx_control_optic(1);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);

		ploam_ctx->alarm &= ~PLOAM_ALARM_DIS;
		return 0;
	}

	ONU_DEBUG_MSG("FSM O7 "
		      "received Disable_Serial_Number message with "
		      "Disable or SN doesn't match");
	return -1;
}

/**
   Incorrect message handler for O5 state

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1
*/
STATIC INLINE int fsm_o5_incorrect_msg_handle(struct ploam_context *ploam_ctx,
					      union ploam_dn_msg *msg)
{
	(void)ploam_ctx;
	(void)msg;

	return -1;
}

#define PSM_EVENT_SLEEP_ALLOW_ON            0x20
#define PSM_EVENT_SLEEP_ALLOW_OFF           0x40

STATIC INLINE int fsm_o5_sleep_allow_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	const char *state_str;
	uint32_t event;

	(void)ploam_ctx;

	state_str = msg->message.content[0] ? "ON" : "OFF";

	ONU_DEBUG_MSG("FSM O5 received Sleep Allow (%s) message", state_str);

	event = msg->message.content[0] ? PSM_EVENT_SLEEP_ALLOW_ON
				       : PSM_EVENT_SLEEP_ALLOW_OFF;

	if (psm_event_set(event) != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("PLOAM failed to set PSM SA%s event", state_str);
	}

	return 0;
}

STATIC INLINE int fsm_o5_rng_adj(struct ploam_context *ploam_ctx,
				 union ploam_dn_msg *msg)
{
	uint32_t adj, cur;

	if (msg->ranging_adj.onu_id != 0xFF)
		ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat)
		return 0;

	adj = (uint32_t)msg->ranging_adj.delay[0] << 24 |
	      (uint32_t)msg->ranging_adj.delay[1] << 16 |
	      (uint32_t)msg->ranging_adj.delay[2] << 8 |
	      (uint32_t)msg->ranging_adj.delay[3];

	cur = gtc_ranged_delay_get();

	if (msg->ranging_adj.direction & 0x2)
		gtc_ranged_delay_set(cur < adj ? 0 : cur - adj);
	else
		gtc_ranged_delay_set(cur + adj);

	gtc_delay_adjust(false, adj + ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);

	ploam_ctx->ranged_delay += adj;
	tod_reload_update(NULL, ploam_ctx->ranged_delay);

	ONU_DEBUG_MSG("FSM O5 Ranging Adjustment: old EqD 0x%x, new EqD 0x%x",
		      cur, gtc_ranged_delay_get());

	return 0;
}

/**
   PON-ID message received.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_pon_id_handle(struct ploam_context *ploam_ctx,
				    union ploam_dn_msg *msg)
{
	memcpy(&ploam_ctx->pon_id, &msg->pon_id, sizeof(struct ploam_dn_pon_id));
	return 0;
}

/**
   O5 state PLOAMd Handler definition
*/
typedef int (*ploam_handler_t) (struct ploam_context *ploam_ctx,
				union ploam_dn_msg *msg);

/**
   O5 state PLOAMd Handler array
*/
static const ploam_handler_t ploam_o5_handlers[0x18 + 1] = {
	/* 0x00 .. 0x03 not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	/* 0x04 */
	fsm_o5_rng_time_handle,
	/* 0x05 */
	fsm_o5_deact_onu_id_handle,
	/* 0x06 */
	fsm_o5_dis_ser_num_handle,
	/* 0x07 not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	/* 0x08 */
	fsm_o5_encr_port_id_handle,
	/* 0x09 */
	fsm_o5_req_pwd_handle,
	/* 0x0a */
	fsm_o5_assign_alloc_id_handle,
	/* 0x0b not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	/* 0x0c not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	/* 0x0d */
	fsm_o5_req_key_handle,
	/* 0x0e */
	fsm_o5_cfg_port_id_handle,
	/* 0x0f */
	fsm_o5_phy_eqpmnt_err_handle,
	/* 0x10 */
	fsm_o5_change_pwr_lvl_handle,
	/* 0x11 */
	onu_fsm_o5_psthandle,
	/* 0x12 */
	fsm_o5_ber_interval_handle,
	/* 0x13 */
	fsm_o5_key_switch_time_handle,
	/* 0x14 not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,


	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	fsm_o5_rng_adj,
	fsm_o5_sleep_allow_handle
};

STATIC int fsm_o0(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o1(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o2(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o3(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o4(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o5(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o6(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o7(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);

/**
   The Finite State Machine Handler definition.
*/
typedef int (*onu_fsm_handler_t) (struct ploam_context *ploam_ctx,
				  union ploam_dn_msg *msg);

/**
   Finite State Machine Handler array.
*/
STATIC onu_fsm_handler_t ploam_fsm_handler[8] = {
	fsm_o0, fsm_o1, fsm_o2, fsm_o3, fsm_o4, fsm_o5, fsm_o6, fsm_o7
};

/**
   ONU Power Up Handler.
   In case that last operational state (before powerdown) was equal O7
   then goto state O7 else to state O1.
   \see 10.2.4 ONU Functional Transitions
*/
STATIC int fsm_o0(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	if (ploam_ctx->emergency_stop_state) {
		gtc_delay_adjust(true, 0, 0);
		ONU_DEBUG_WRN("FSM O0->O7 prev state was O7");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);
	} else {
		ONU_DEBUG_MSG("FSM O0->O1 prev state was not O7");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
	}

	return 0;
}

/**
   Initial State Handler.
   ONU is switched on and is waiting for downstream frames.
*/
STATIC int fsm_o1(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	/* kill the timer for safety reason */
	onu_timer_stop(ONU_TIMER_TO1);
	onu_timer_stop(ONU_TIMER_TO2);

	gtc_delay_adjust(true, 0, 0);

	/* ONU achieves PSync synchronization */
	if (ploam_ctx->event & PLOAM_GTC_FRAME_SYNC) {
		ploam_ctx->event &=
		    ~(PLOAM_GTC_FRAME_SYNC | PLOAM_LOS | PLOAM_LOF);
		ONU_DEBUG_MSG("FSM O1->O2 achieved PSync");

		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
		return 0;
	}

	ONU_DEBUG_MSG("FSM O1 - no sync yet");

	return -1;
}

STATIC void fsm_los_lof_print(struct ploam_context *ploam_ctx)
{
	if (ploam_ctx->event & PLOAM_LOS)
		ONU_DEBUG_WRN("FSM detected LOS");
	if (ploam_ctx->event & PLOAM_LOF)
		ONU_DEBUG_WRN("FSM detected LOF");
}

/**
   Standby State Handler.
   ONU waits for network parameters.
*/
STATIC int fsm_o2(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	if (msg != NULL) {
		switch (msg->message.msg_id) {

		case PLOAM_DN_UPSTREAM_OVERHEAD:
			return fsm_o2_us_oh_handle(ploam_ctx,
						   (union ploam_dn_msg *)
							msg);

		case PLOAM_DN_DISABLE_SERIAL_NUM:
			return fsm_o2_dis_ser_num_handle(ploam_ctx,
							 (union ploam_dn_msg *)
							    msg);
			return 0;

		case PLOAM_DN_NO_MESSAGE:
			ONU_DEBUG_MSG("FSM O3 PLOAM_DN_NO_MESSAGE ignored");
			return 0;

		case PLOAM_DN_DEACTIVE_ONU_ID:
			ONU_DEBUG_MSG
			    ("FSM O2 PLOAM_DN_DEACTIVE_ONU_ID ignored");
			return 0;

		default:
			ONU_DEBUG_MSG("FSM O2: message id %x not handled",
				      msg->message.msg_id);
		}
	}

	return 0;
}

/**
   Serial Number State Handler.
   ONU waits for Serial Number Request.
*/
STATIC int fsm_o3(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	/* ONU detects LOS or LOF */
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		onu_timer_stop(ONU_TIMER_TO1);
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	/* Timer TO1 expires */
	if (ploam_ctx->event & PLOAM_TO1_EXPIRED) {
		ONU_DEBUG_MSG("FSM O3->O2 TO1 expired");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
		ploam_ctx->event &= ~PLOAM_TO1_EXPIRED;
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
	}

	if (msg != NULL) {

		if (msg->message.msg_id == PLOAM_DN_EXTENDED_BURST_LEN)
			fsm_o3_ext_burst_len_handle(ploam_ctx,
						    (union ploam_dn_msg*)
							msg);
		else if (msg->message.msg_id == PLOAM_DN_ASSIGN_ONU_ID)
			fsm_o3_assign_onu_id_handle(ploam_ctx,
						    (union ploam_dn_msg *)
							msg);
		else if (msg->message.msg_id ==
			   PLOAM_DN_DISABLE_SERIAL_NUM)
			fsm_o3_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
		else if (msg->message.msg_id ==
			   PLOAM_DN_UPSTREAM_OVERHEAD) {
			ONU_DEBUG_MSG
			    ("FSM O3 PLOAM_DN_UPSTREAM_OVERHEAD ignored");
		} else if (msg->message.msg_id == PLOAM_DN_NO_MESSAGE)
			ONU_DEBUG_MSG("FSM O3 PLOAM_DN_NO_MESSAGE ignored");
	}

	return 0;
}

/**
   Ranging State Handler.
   ONU waits for Ranging Request.
*/
STATIC int fsm_o4(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	/* ONU detects LOS or LOF */
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		onu_timer_stop(ONU_TIMER_TO1);
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	/* Timer TO1 expires */
	if (ploam_ctx->event & PLOAM_TO1_EXPIRED) {
		ONU_DEBUG_MSG("FSM O4->O2 TO1 expired");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
		ploam_ctx->event &= ~PLOAM_TO1_EXPIRED;
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O4 REI");
		gtc_refresh_rdi();
	}

	/* PLOAMd message received */
	if (msg != NULL) {

		switch (msg->message.msg_id) {
			/* The ONU receives a Change_Power_Level message */
		case PLOAM_DN_CHANGE_POWER_LEVEL:
			fsm_o4_change_pwr_lvl_handle(ploam_ctx,
						    (union ploam_dn_msg *)
							msg);
			break;

		/* The ONU receives its Equalization Delay
		   (PLOAMd = Ranging_Time) */
		case PLOAM_DN_RANGING_TIME:
			ploam_ctx->sn_mode = false;
			gtc_ploam_flush();
			fsm_o4_rng_time_handle(ploam_ctx,
					       (union ploam_dn_msg *)
							msg);
			break;

		/* The ONU receives Deactivation message
		   (PLOAMd = Deactivate_ONUID) */
		case PLOAM_DN_DEACTIVE_ONU_ID:
			fsm_o4_deact_onu_id_handle(ploam_ctx,
						   (union ploam_dn_msg *)
							msg);
			break;

		/* The ONU receives Disable message
		   (PLOAMd = Disable_Serial_Number) with Disable */
		case PLOAM_DN_DISABLE_SERIAL_NUM:
			fsm_o4_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
			break;

		case PLOAM_DN_ASSIGN_ONU_ID:
			ONU_DEBUG_MSG("FSM O4 PLOAM_DN_ASSIGN_ONU_ID ignored");
			break;

		case 0x17:
			ONU_DEBUG_MSG("FSM O4 PLOAM_DN_RANGING_ADJUSTMENT ignored");
			break;

		default:
			ONU_DEBUG_WRN("FSM O4 PLOAM msg %x ignored",
				      msg->message.msg_id);
			break;
		}
	}

	return 0;
}

/**
   Operation State Handler.
   ONU receives and transmits data.
*/
STATIC int fsm_o5(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm &= ~PLOAM_ALARM_SUF;

	/* ONU detects LOS or LOF */
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		gtc_tx_control(false, 1);
		onu_timer_start(ONU_TIMER_TO2, ploam_ctx->ploam_timeout_2);
		onu_timer_start(ONU_TIMER_TO0, 10);
		ONU_DEBUG_MSG("FSM O5 disable upstream transmission");
		ploam_ctx->sync_latch = 0;
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O6);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O5 REI");
		gtc_refresh_rdi();
		{
			const uint32_t bip = gtc_bip_value_get();

			if (ploam_ctx->rei_suppress_once) {
				ploam_ctx->rei_suppress_once = 0;
			} else {
				onu_rei_send(ploam_ctx, bip);
			}
		}
	}

	/* PLOAMd message received */
	if (msg != NULL) {

      /** The ONU received:
         - Change_Power_Level message
         - its Equalization Delay (PLOAMd = Ranging_Time)
         - Deactivation message (PLOAMd = Deactivate_ONUID)
         - Encrypted_Port-ID message
         - Request_password message
         - Assign_Alloc-ID message
         - Request_Key message
         - Configure Port-ID message
         - PEE message
         - PST message
         - BER interval message
         - Key switching Time message
         - Disable message (PLOAMd = Disable_Serial_Number) with Disable */

		ONU_DEBUG_MSG("FSM O5 received message %d",
			      msg->message.msg_id);
		if (msg->message.msg_id >= 1
		    && msg->message.msg_id <= 0x18) {
			ploam_o5_handlers[msg->message.msg_id](ploam_ctx,
				msg);
		}
	}

	return 0;
}

/**
   POPUP State Handler.
   ONU asserts LOS/LOF.
*/
STATIC int fsm_o6(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	ploam_ctx->alarm &= ~PLOAM_ALARM_SUF;

	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF)
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		/* nothing to do - we are already in state 6 */

	/* Timer TO2 expires */
	if (ploam_ctx->event & PLOAM_TO2_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_TO2_EXPIRED;
		{
			unsigned long irqf;

			local_irq_save(irqf);
			ploam_ctx->ds_ring_cons = ploam_ctx->ds_ring_prod;
			local_irq_restore(irqf);
		}
		ONU_DEBUG_MSG("FSM O6->O1 TO2 expired");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O6 REI");
		gtc_refresh_rdi();
	}

	/* PLOAMd message received */
	if (msg != NULL) {
		ploam_ctx->sync_latch = 0;

		/* The ONU receives Deactivation message
		   (PLOAMd = Deactivate_ONUID) */
		if (msg->message.msg_id == PLOAM_DN_DEACTIVE_ONU_ID) {
			fsm_o6_deact_onu_id_handle(ploam_ctx,
						   (union ploam_dn_msg *)
							msg);
		}

		/* POPUP message (PLOAMd = POPUP with ONU-ID = 0xFF)
		   is received */
		if (msg->message.msg_id == PLOAM_DN_POPUP) {
			fsm_o6_popup_handle(ploam_ctx,
					    (union ploam_dn_msg *)
							msg);
		}

		/* The ONU receives Disable message
		   (PLOAMd = Disable_Serial_Number) with Disable */
		if (msg->message.msg_id == PLOAM_DN_DISABLE_SERIAL_NUM) {
			fsm_o6_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
		}

		if (msg->message.msg_id == PLOAM_DN_SWIFT_POPUP) {
			fsm_o6_swift_popup_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
		}
	}

	return 0;
}

/**
   Emergency Stop State Handler.
   ONU stops transmitting data in U/S until enabled by OLT.
*/
STATIC int fsm_o7(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		/* nothing to do - we are already in state 7 */
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O7 REI");
	}

	/* PLOAMd message received */
	if (msg != NULL) {


		/* The ONU receives Disable message
		   (PLOAMd = Disable_Serial_Number) with Enable */
		if (msg->message.msg_id == PLOAM_DN_DISABLE_SERIAL_NUM)
			fsm_o7_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
	}

	if (ploam_ctx->event)
		ONU_DEBUG_ERR("FSM O7 state handle failed %x",
			      ploam_ctx->event);

	return 0;
}

int ploam_context_init(void *onu_ctrl)
{
	struct onu_control *ctrl = (struct onu_control *)onu_ctrl;

	memset(&ctrl->ploam_ctx, 0x00, sizeof(struct ploam_context));
	ctrl->ploam_ctx.ctrl = ctrl;


	if (onu_fifo_init(&ctrl->nfc_fifo, "irq", ONU_FIFO_SIZE_IRQ) != 0)
		return -1;

	ctrl->nfc_fifo.mask = 0xFFFFFFFF;

	ctrl->ploam_ctx.onu_id = ONU_ID_VALUE_BROADCAST;
	ctrl->ploam_ctx.omci_port_id = ONU_ID_VALUE_BROADCAST;

	ctrl->ploam_ctx.rand_delay = onu_random_get(0, 0xF3);
	gtc_random_delay_set(ctrl->ploam_ctx.rand_delay);

	ctrl->ploam_ctx.ploam_timeout_1 = ONU_DEFAULT_TIMER_TO1_VALUE;
	ctrl->ploam_ctx.ploam_timeout_2 = ONU_DEFAULT_TIMER_TO2_VALUE;

	ctrl->ploam_ctx.previous_state = PLOAM_STATE_O0;
	ctrl->ploam_ctx.curr_state = PLOAM_STATE_O0;

	return 0;
}

/*
   see header
*/
int ploam_context_free(void *onu_ctrl)
{
	struct onu_control *ctrl = (struct onu_control *)onu_ctrl;

	onu_fifo_delete(&ctrl->nfc_fifo);
	return 0;
}

STATIC INLINE void ploam_ds_ring_consume(struct ploam_context *ploam_ctx)
{
	unsigned long irqf;

	local_irq_save(irqf);
	if (ploam_ctx->ds_ring_prod != ploam_ctx->ds_ring_cons)
		ploam_ctx->ds_ring_cons =
		    (uint8_t)((ploam_ctx->ds_ring_cons + 1) & PLOAM_DS_RING_MASK);
	local_irq_restore(irqf);
}

int ploam_fsm(struct ploam_context *ploam_ctx)
{
	int ret;
	enum ploam_state old_state;
	union ploam_dn_msg *msg;
	uint8_t slot = 0;

	for (;;) {
		if (ploam_ctx->ds_ring_prod == ploam_ctx->ds_ring_cons) {
			msg = NULL;
		} else {
			slot = (uint8_t)((ploam_ctx->ds_ring_cons + 1)
					 & PLOAM_DS_RING_MASK);
			msg = (union ploam_dn_msg *)&ploam_ctx->ds_ring[slot];
		}

		old_state = ploam_ctx->curr_state;

		if (msg == NULL) {
			ret = ploam_fsm_handler[ploam_ctx->curr_state]
							(ploam_ctx, NULL);
		} else {
			onu_ploam_log(ONU_EVENT_PLOAM_DS, msg,
				      sizeof(struct ploam_msg));

			if (msg->message.msg_id == PLOAM_DN_PON_ID) {
				fsm_pon_id_handle(ploam_ctx, msg);
				ploam_ds_ring_consume(ploam_ctx);
				if (ploam_ctx->ds_ring_prod ==
				    ploam_ctx->ds_ring_cons &&
				    ploam_ctx->event == 0)
					return 0;
				continue;
			}

			if ((uint32_t)(msg->message.msg_id - 1) >= 23)
				ploam_ctx->alarm |= PLOAM_ALARM_MEM;

			ploam_ctx->ds_msg_repeat =
					ploam_ctx->ds_ring_repeat[slot];

			ret = ploam_fsm_handler[ploam_ctx->curr_state]
							(ploam_ctx, msg);

			ploam_ds_ring_consume(ploam_ctx);
		}

		if (ret != 0) {
			if (ploam_ctx->event)
				ONU_DEBUG_ERR("FSM O%d state handle failed %x",
					      old_state, ploam_ctx->event);
			return PLOAM_FSM_ERROR;
		}

		if (old_state != ploam_ctx->curr_state) {
			ONU_DEBUG_MSG("PLOAM_FSM_STATE_CHANGED from %d to %d",
				      old_state, ploam_ctx->curr_state);

			if (ploam_ctx->event == 0)
				return PLOAM_FSM_STATE_CHANGED;

			ONU_DEBUG_ERR("ploam_fsm: event not handled - %x "
				      "in state %d",
				      ploam_ctx->event, old_state);
			ploam_ctx->event = 0;
			return PLOAM_FSM_STATE_CHANGED |
			       PLOAM_FSM_ERROR_EVENT_NOT_HANDLED;
		}

		if (ploam_ctx->ds_ring_prod == ploam_ctx->ds_ring_cons &&
		    ploam_ctx->event == 0)
			return 0;
	}
}

STATIC void ploam_fsm_cleanup(struct ploam_context *ploam_ctx)
{
	int i, cnt=0;
	int tcont_ret[ONU_GPE_MAX_TCONT];
	bool forceO0 = gtc_trace_enabled();
	uint32_t repn, pepn;

	{
		unsigned long irqf;

		local_irq_save(irqf);
		ploam_ctx->ds_ring_cons = ploam_ctx->ds_ring_prod;
		local_irq_restore(irqf);
	}
	ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
	ploam_ctx->dsimask &= ~GTC_DSIMASK_1_BERINTV;

	(void)gtc_bip_interval_set(0);
	gtc_bip_value_reset();
	gtc_ll_sw_bwmode_enable(false);

	if (forceO0 == false) {
		/* don't disable the framer to keep the trace data valid */
		gtc_tx_control(false, 1);
	}

	if (ploam_ctx->curr_state == PLOAM_STATE_O1 ||
			ploam_ctx->curr_state == PLOAM_STATE_O2) {
		for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
			tcont_ret[i] = gtc_tcont_delete(i);
			if (tcont_ret[i])
				continue;
			cnt++;
			if (octrlg_epn_get(i, &repn, &pepn) != 0)
				continue;
			if (repn == 127)
				continue;
			gpe_enqueue_enable(ploam_ctx->ctrl, repn, false);
		}
		if(cnt) {
			onu_udelay(5000);
			for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
				if (tcont_ret[i])
					continue;
				octrlg_tcont_delete(i);
			}
		}
		if (ploam_ctx->omci_port_id != ONU_ID_VALUE_BROADCAST)
			gem_port_remove(ploam_ctx->omci_port_id);
	}
	if (forceO0 == true) {
		if (ploam_ctx->previous_state != PLOAM_STATE_O0)
			ONU_DEBUG_ERR("forced O0 state because of trace stop");
		ploam_ctx->curr_state = PLOAM_STATE_O0;
	}
	ploam_ctx->sn_mode = false;
	gtc_ploam_flush();

	ploam_ctx->alarm |= PLOAM_ALARM_SUF;
}

void link_data_request(const uint8_t idx);

/* noinline: else the compiler puts the two tests at its head into every caller and the rest into a function of another name */
noinline void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
			 enum ploam_state new_state)
{
	bool fast;
	if ((unsigned int)new_state >= ARRAY_SIZE(ploam_fsm_handler))
		return;

	ONU_DEBUG_MSG("FSM: state %d -> %d", ploam_ctx->curr_state, new_state);

	if (new_state && new_state == ploam_ctx->curr_state) {
		ONU_DEBUG_WRN
		    ("ploam_fsm_state_set: ERROR current state is already %d",
		     new_state);
		return;
	}
	ploam_ctx->previous_state = ploam_ctx->curr_state;
	ploam_ctx->curr_state = new_state;
	ploam_ctx->elapsed_msec = IFXOS_ElapsedTimeMSecGet(0);
	onu_o1_state(&onu_o1, ploam_ctx->previous_state, new_state, (uint32_t)jiffies, HZ);

	if ((ploam_ctx->curr_state == PLOAM_STATE_O5 &&
		ploam_ctx->previous_state != PLOAM_STATE_O5) ||
	    (ploam_ctx->curr_state != PLOAM_STATE_O5 &&
		ploam_ctx->previous_state == PLOAM_STATE_O5))
		ploam_ctx->o5_change_elapsed_sec = onu_elapsed_time_sec_get(0);

	switch (ploam_ctx->curr_state) {
	case PLOAM_STATE_O5:
		link_data_request(1);
		break;
	case PLOAM_STATE_O7:
		gtc_tx_control_optic(0);
		gtc_tx_control(false, 1);
		ploam_ctx->sn_mode = false;
		gtc_ploam_flush();
		break;
	case PLOAM_STATE_O1:
		onu_timer_stop(ONU_TIMER_TO0);
		fast = onu_o1_fast(&onu_o1, (uint32_t)jiffies, HZ);
		onu_timer_start(ONU_TIMER_TO0, fast ? ONU_O1_LOOK_MS : ONU_TIMER_SYNC_VALUE);
		onu_o1_note_enter(fast);
		ploam_ctx->sync_latch = 0;
		fallthrough;
	case PLOAM_STATE_O0:
	case PLOAM_STATE_O2:
		ploam_fsm_cleanup(ploam_ctx);
		break;
	default:
		break;
	}
}

enum onu_errorcode ploam_state_get(struct onu_device *p_dev,
				   struct ploam_state_data_get *param)
{
	param->curr_state = p_dev->ploam_ctx->curr_state;
	param->previous_state = p_dev->ploam_ctx->previous_state;
	param->elapsed_msec = p_dev->ploam_ctx->elapsed_msec;
	return ONU_STATUS_OK;
}

enum onu_errorcode ploam_state_set(struct onu_device *p_dev,
				   const struct ploam_state_data_set *param)
{
	ploam_fsm_state_set(p_dev->ploam_ctx, param->state);
	return ONU_STATUS_OK;
}

enum onu_errorcode ploam_ds_extract(struct onu_device *p_dev,
				    struct ploam_message *param)
{
	(void)p_dev;
	(void)param;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode ploam_us_insert(struct onu_device *p_dev,
				   const struct ploam_message *param)
{
	(void)p_dev;
	(void)param;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode ploam_us_extract(struct onu_device *p_dev,
				    struct ploam_message *param)
{
	(void)p_dev;
	(void)param;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode ploam_init (struct onu_device *p_dev)
{
	struct onu_control* p_ctrl = (struct onu_control*)p_dev->ctrl;

	if (ploam_context_init(p_ctrl) != 0) {
		ONU_DEBUG_ERR("can't init PLOAM context");
		return ONU_STATUS_ERR;
	}
#ifndef ONU_LIBRARY
	event_queue_init(p_ctrl);
	p_ctrl->run_worker = true;
	if (IFXOS_ThreadInit(&p_ctrl->worker_ctx,
			     "onu",
			     onu_worker_thread,
			     ONU_WORKER_THREAD_STACK_SIZE,
			     ONU_WORKER_THREAD_PRIO,
			     (ulong_t) p_ctrl,
			     0) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("can't start worker thread");
		return ONU_STATUS_ERR;
	}
#endif /* ONU_LIBRARY */
	return ONU_STATUS_OK;
}

/*! @} */

/*! @} */
