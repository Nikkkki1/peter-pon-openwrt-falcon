/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_register.h"
#include "drv_onu_pon_load.h"
#include "ifxos_memory_alloc.h"	/* gtc_dump's per-call BWmap buffer */
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/jiffies.h>



int optic_ll_tx_fifo_set(const uint16_t delay_enable,
			 const uint16_t delay_disable,
			 const uint16_t size_fifo );
int optic_ll_tx_fifo_get(uint16_t *delay_enable,
			 uint16_t *delay_disable,
			 uint16_t *size_fifo );
int optic_ll_tx_laserdelay_set(const uint8_t bitdelay );
int optic_ll_gtc_dsdly_get(uint8_t *dsdly );
int optic_ll_tx_laserdelay_get(uint8_t *bitdelay );

#define MAX_PLOAM_TX_FIFO 128

struct ploam_fifo_entry {
	uint32_t data[3];
	uint8_t repeat_factor;
};

static struct ploam_fifo_entry tx_fifo[MAX_PLOAM_TX_FIFO];

static uint8_t tx_num = 0;
static uint8_t rx_num = 0;
static uint8_t tx_full = 0;

static bool ploam_tx_left;

static uint32_t gtc_usstat_shadow, gtc_usestat_shadow, gtc_dscntrstat_shadow;

static uint32_t gtc_usstat_rd(void)
{
	const uint32_t val = gtc_r32(upstr_gtc_usstat);

	gtc_usstat_shadow |= val;
	return val;
}

static uint32_t gtc_usestat_rd(void)
{
	const uint32_t val = gtc_r32(upstr_gtc_usestat);

	gtc_usestat_shadow |= val;
	return val;
}

static uint32_t gtc_dscntrstat_rd(void)
{
	const uint32_t val = gtc_r32(downstr_gtc_dscntrstat);

	gtc_dscntrstat_shadow |= val;
	return val;
}

void gtc_ll_latch_note(const unsigned long addr, const uint32_t val)
{
	if (gtc == NULL)
		return;

	if (addr == (unsigned long)&gtc->upstr_gtc_usstat)
		gtc_usstat_shadow |= val;
	else if (addr == (unsigned long)&gtc->upstr_gtc_usestat)
		gtc_usestat_shadow |= val;
	else if (addr == (unsigned long)&gtc->downstr_gtc_dscntrstat)
		gtc_dscntrstat_shadow |= val;
}

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup PLOAM_INTERNAL
   @{
*/

int gtc_ll_init(struct ploam_context *ploam_ctx,
		const struct gtc_init_data *param)
{
	volatile uint32_t val;
	uint32_t i;
	struct gtc_dgasp_msg dgasp;

	/** Laser timing: Laser enable start extension */
	uint8_t laser_en_start_ext = param->laser_en_start_ext;	/* 0 */

	/** Laser timing: Laser enable end extension */
	uint8_t laser_en_end_ext = param->laser_en_end_ext;	/* 8 */

	/** Laser timing: Laser timing offset */
	uint8_t laser_offset = param->laser_offset;	/* 0 */

	/** Laser timing: Laser-off minimum timing gap */
	/*uint8_t laser_gap = param->laser_gap;*/

	/** Digital Loss of Signal (DLOS) initialization */
	/*struct gtc_dlos_mode dlos = param->dlos;*/

	/** Enable module clock, release reset. This is mandatory before
	    accessing module's registers. All GTC related activations
	    ar in the optic driver.
	*/

	/* Disable upstream data transmission */
	gtc_w32(GTC_USCON_LOCKDIS, upstr_gtc_uscon);

	gtc_w32_mask(0, GTC_USCON_PLSUD_MASK &
		     (0x5555 << GTC_USCON_PLSUD_OFFSET), upstr_gtc_uscon);

	/* FEC set to automatic operation */
	gtc_w32_mask(0, GTC_USTEST_USFEC_AUTO, upstr_gtc_ustest);
	gtc_w32_mask(0, GTC_DSCON_1_DSFEC_AUTO, downstr_gtc_dscon_1);

	/* DLOS - set the loss of signal detection parameters
	   - GTC_DLOS.THR = 0x013000
	   - GTC_DLOS.WIN = 125 (0b001)
	   - GTC_DLOS.INV = ZERO (0b0) */
	gtc_w32(0x013000 /** \todo | GTC_DLOS_WIN_125*/ , downstr_gtc_dlos);

	/* Signal Fail detection - set the thresholds to the default
	   value of 10E-5/10E-6 */
	/* Signal Degrade detection: - set the thresholds to the default
	   value of 10E-9/10E-10 */
	ploam_ctx->sf_threshold = 5;
	ploam_ctx->sd_threshold = 9;
	gtc_threshold_set(5, 9);

	gtc_w32(0, downstr_gtc_berrintv);

	/* Downstream synchronization - set the parameters of the
	   synchronization state machines
	   - GTC_SCON.M1 = 0b010
	   - GTC_SCON.M2 = 0b010
	   - GTC_SCON.N1 = 0b010
	   - GTC_SCON.N2 = 0b010 */
	gtc_w32((0x2 << 10) | (0x2 << 7) | (0x2 << 3) | (0x2),
		downstr_gtc_scon);

	onu_pon_load_before_pid_write();
	val = gtc_r32(downstr_gtc_dstest_1);
	val &= ~GTC_DSTEST_1_PID_SEL_MASK;
	gtc_w32(val | GTC_DSTEST_1_PID_STB_INIT, downstr_gtc_dstest_1);
	i = 0;
	while (gtc_r32(downstr_gtc_dstest_2) & GTC_DSTEST_2_SW_RAM_BUSY) {
		i++;
		if (i > 100000) {
			ONU_DEBUG_ERR("PLOAM port id flush failed "
				      "(GTC_DSTEST_2_SW_RAM_BUSY_BUSY)");
			break;
		}
	}
	gtc_w32(val, downstr_gtc_dstest_1);

	ploam_ctx->sn_mode = false;
	gtc_ploam_flush();

	/* GTC ID - set the default ONU ID value ("unused") */
	gtc_w32(0xFE, downstr_gtc_id);

	/* Disable all interrupts
	   GTC_DSIMASK_1 = 0x0000 0000
	   GTC_USIMASK_1 = 0x0000 0000 */
	gtc_w32(0x00, downstr_gtc_dsimask_1);
	gtc_w32(0x00, upstr_gtc_usimask);

	/* Clear all interrupt status registers
	   - GTC_DSISTAT_1 = 0xFFFF FFFF
	   - GTC_USISTAT = 0xFFFF FFFF */
	gtc_ll_alarm_latch_reset();
	gtc_w32(0xFFFFFFFF, downstr_gtc_dsistat_1);
	gtc_w32(0xFFFFFFFF, upstr_gtc_usistat);

	/* Clear the counter status register
	   - GTC_DSCNTRSTAT = 0xFFFF FFFF */
	gtc_w32(0xFFFFFFFF, downstr_gtc_dscntrstat);

	gtc_w32(0x000000A2, upstr_gtc_rtime_3);

	val = gtc_usestat_rd();
	val = gtc_usstat_rd();

	/* Laser timing control - adjust the laser timing according to the
	   application's hardware reqirements
	   - GTC_LASER.LPO_GAP = laser_gap
	   - GTC_LASER.OFFS    = laser_offset
	   - GTC_LASER.EXTE    = laser_en_end_ext
	   - GTC_LASER.EXTS    = laser_en_start_ext */
	gtc_w32_mask((GTC_LASER_LE_EXTS_MASK | GTC_LASER_LE_EXTE_MASK |
		      GTC_LASER_LPU_OFFS_MASK),
		     (GTC_LASER_LE_EXTS_MASK &
		      (laser_en_start_ext << GTC_LASER_LE_EXTS_OFFSET)) |
		     (GTC_LASER_LE_EXTE_MASK &
		      (laser_en_end_ext << GTC_LASER_LE_EXTE_OFFSET)) |
		     (GTC_LASER_LPU_OFFS_MASK &
		      (laser_offset << GTC_LASER_LPU_OFFS_OFFSET)),
		     upstr_gtc_laser);

	/*gtc_w32_mask(0, GTC_LASER_LPO_DIS, upstr_gtc_laser); */

	/* Disable all upstream test modes
	   - GTC_USTEST = 0x0008 007F */
	/*gtc_w32(0x0048007F | GTC_USTEST_PLOAMU_AUTO, upstr_gtc_ustest); */
	/*gtc_w32(0x0008007F | GTC_USTEST_PLOAMU_AUTO, upstr_gtc_ustest); */
	gtc_w32(0x0008007F | GTC_USTEST_PLSU_REQE, upstr_gtc_ustest);

	/* Start offset
	   - GTC_START_OFFSET = 0x0000 0008
	   (44 bit preamble + 20 bit delimiter = 64 bit = 8 byte)
	   - Clear all Allocation IDs
	   - GTC_TCONT_0..31 = 0x0000 00FF */

	gtc_random_delay_set(ploam_ctx->rand_delay);

	ploam_ctx->sstart_min = 0xFFFF;
	ploam_ctx->offset_curr = 0;
	ploam_ctx->offset_corr = 0;

	ploam_ctx->usimask = GTC_USIMASK_TRACE | GTC_USIMASK_MINSST |
	    GTC_USIMASK_RANGE | GTC_USIMASK_EMPTY | GTC_USIMASK_REQE;
	gtc_w32(ploam_ctx->usimask, upstr_gtc_usimask);

	ploam_ctx->bwmmask = GTC_BWMMASK_TCOVLP | GTC_BWMMASK_PLOGAP | GTC_BWMMASK_STOP;
	gtc_w32(ploam_ctx->bwmmask, upstr_gtc_bwmmask);

	ploam_ctx->dsimask = GTC_DSIMASK_1_RXDAT | GTC_DSIMASK_1_GTCLOF |
	    GTC_DSIMASK_1_GTCLSF | GTC_DSIMASK_1_DLOS |
	    GTC_DSIMASK_1_SF;

	gtc_w32(ploam_ctx->dsimask, downstr_gtc_dsimask_1);

	/* enable automatic dying gasp notification */
	memset(&dgasp, 0x00, sizeof(dgasp));
	dgasp.dying_gasp_enable = 1;	/* D65c rename: was dying_gasp_auto */
	/* gtc_dying_gasp_message_set(&dgasp); */

	return 0;
}

int gtc_ploam_flush(void)
{
	/* PLOAMu transmit buffer - clear all pending messages (if any)
	   - GTC_MTX_CTRL.FLUSH = FLUSH (0b1) */
	gtc_w32_mask(0, GTC_MTX_CTRL_FLUSH | GTC_MTX_CTRL_REPEAT_MASK,
		     upstr_gtc_mtx_ctrl);

	gtc_w32_mask(GTC_MTX_CTRL_FLUSH | GTC_MTX_CTRL_REPEAT_MASK, 0,
		     upstr_gtc_mtx_ctrl);

	tx_num = 0;
	rx_num = 0;
	tx_full = 0;

	return 0;
}

union ploam_msg_u {
	struct ploam_msg msg;
	struct {
		uint32_t data0;
		uint32_t data1;
		uint32_t data2;
	} data;
};

int gtc_ploam_rd(struct ploam_msg *msg_curr, struct ploam_msg *msg_prev,
		 uint8_t *ds_repeat_count, uint8_t ignore_rx_loss)
{
	uint32_t reg;
	union ploam_msg_u dest;
	union ploam_msg_u prev;

	/*
	   - onu_id     : GTC_MRX_1.ONUID
	   This value is equal to the assigned ONU ID or equal to the
	   broadcast ONU ID (0xFF), other messages are not accepted.
	   - msg_id : GTC_MRX_1.MESID
	   Identification code of the specific message.
	   All codes are accepted, no plausibility or error check is done.
	   - data[0]   : GTC_MRX_1.MB0
	   - data[1]   : GTC_MRX_1.MB1
	   - data[2]   : GTC_MRX_2.MB2
	   - data[3]   : GTC_MRX_2.MB3
	   - data[4]   : GTC_MRX_2.MB4
	   - data[5]   : GTC_MRX_2.MB5
	   - data[6]   : GTC_MRX_3.MB6
	   - data[7]   : GTC_MRX_3.MB7
	   - data[8]   : GTC_MRX_3.MB8
	   - data[9]   : GTC_MRX_3.MB9
	   Data value(s) that have been received, the contents format
	   depends on the message type. */
	/* while FIFO is not empty */
	reg = gtc_r32(downstr_gtc_dsstat_1);

	if ((reg & GTC_DSSTAT_1_RXDAT) == 0) {
		ONU_DEBUG_ERR("PLOAM Rx - No data?! ");
		return -2;
	}

	if (reg & GTC_DSSTAT_1_RXOFL) {
		ONU_DEBUG_ERR("PLOAM Rx - message lost");
		if (!ignore_rx_loss)
			return -3;
	}

	/* read PLOAMd */
	/* GTC_MRX_3 .. 1 */
	dest.data.data0 = gtc_r32(downstr_gtc_mrx_1);
	dest.data.data1 = gtc_r32(downstr_gtc_mrx_2);
	dest.data.data2 = gtc_r32(downstr_gtc_mrx_3);
	if (msg_curr)
		*msg_curr = dest.msg;

	/* ONU_DEBUG_ERR("PLOAM Rx: message %d", msg_curr->msg_id); */

	if (msg_prev && ds_repeat_count) {
		prev.msg = *msg_prev;

		if ((dest.data.data0 == prev.data.data0) &&
		    (dest.data.data1 == prev.data.data1) &&
		    (dest.data.data2 == prev.data.data2)) {
			/* ONU_DEBUG_MSG("PLOAM Rx: message %d - repeated",
			   msg_curr->msg_id); */
			*ds_repeat_count = *ds_repeat_count + 1;
		} else {
			*ds_repeat_count = 0;
		}
	}

#if defined(ONU_SIMULATION)
	/* clear fifo after read the last register */
	gtc_w32_mask(GTC_DSSTAT_1_RXDAT, 0, downstr_gtc_dsstat_1);
	gtc_w32_mask(GTC_DSISTAT_1_RXDAT, 0, downstr_gtc_dsistat_1);

	/* clear GTC_MRX_1 .. 3 registers */
	gtc_w32(0, downstr_gtc_mrx_1);
	gtc_w32(0, downstr_gtc_mrx_2);
	gtc_w32(0, downstr_gtc_mrx_3);
#endif

	if ((dest.msg.onu_id == 0xFF) ||
	    (dest.msg.onu_id == gtc_r32(downstr_gtc_id))) {
		ONU_DEBUG_MSG("PLOAM RX - %08x %08x %08x",
			      dest.data.data0,
			      dest.data.data1,
			      dest.data.data2);
		return 0;
	}

	ONU_DEBUG_ERR("PLOAM Read error: wrong ONU ID %x", dest.msg.onu_id);

	return -1;
}

int gtc_ploam_wr(union ploam_up_msg *msg, uint8_t repeat_factor)
{
	int ret = 0;
	uint8_t i;

	if (msg == NULL) {
		if (rx_num == tx_num)
			ploam_tx_left = true;
		tx_full = 0;
		while (rx_num != tx_num) {
			ONU_DEBUG_MSG("PLOAM TX - %08x %08x %08x",
				      tx_fifo[rx_num].data[0],
				      tx_fifo[rx_num].data[1],
				      tx_fifo[rx_num].data[2]);
			gtc_w32(tx_fifo[rx_num].data[2], upstr_gtc_mtx_3);
			gtc_w32(tx_fifo[rx_num].data[1], upstr_gtc_mtx_2);
			gtc_w32(tx_fifo[rx_num].data[0], upstr_gtc_mtx_1);
			gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK,
				     tx_fifo[rx_num].repeat_factor,
				     upstr_gtc_mtx_ctrl);
			rx_num++;
			if (rx_num >= MAX_PLOAM_TX_FIFO)
				rx_num = 0;
			if (gtc_r32(upstr_gtc_usistat) &
						      (GTC_USISTAT_TXFUL_INT)) {
				gtc_w32(GTC_USISTAT_TXFUL_INT,
					upstr_gtc_usistat);
				tx_full = 1;
				return 0;
			}
		}
		return 0;
	}

	if (tx_full || (rx_num != tx_num)) {
		i = tx_num;
		/* add to fifo & leave */
		tx_fifo[i].data[2] = msg->data[2];
		tx_fifo[i].data[1] = msg->data[1];
		tx_fifo[i].data[0] = msg->data[0];
		tx_fifo[i].repeat_factor = repeat_factor;
		i++;
		if (i >= MAX_PLOAM_TX_FIFO)
			i = 0;
		if (i == rx_num) {
			ONU_DEBUG_ERR("Can't send PLOAMu, TXFIFO full");
			ret = -1;
			goto err;
		}
		tx_num = i;
		return 0;
	}

	ONU_DEBUG_MSG("PLOAM TX - %08x %08x %08x",
		      msg->data[0],
		      msg->data[1],
		      msg->data[2]);
	gtc_w32(msg->data[2], upstr_gtc_mtx_3);
	gtc_w32(msg->data[1], upstr_gtc_mtx_2);
	gtc_w32(msg->data[0], upstr_gtc_mtx_1);
	gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK, repeat_factor,
		     upstr_gtc_mtx_ctrl);

	if (gtc_r32(upstr_gtc_usistat) & (GTC_USISTAT_TXFUL_INT)) {
		gtc_w32(GTC_USISTAT_TXFUL_INT, upstr_gtc_usistat);
		tx_full = 1;
		return 0;
	}

	return 0;

err:
	ONU_DEBUG_ERR("PLOAM TX(%d) - %08x %08x %08x", repeat_factor,
		      msg->data[0], msg->data[1], msg->data[2]);

	return ret;
}

/** Hand a message to the transmitter so that gtc_ploam_left() says when it has gone.

    An "empty" that is already pending belongs to an earlier message: it is dropped here, unless it is still needed to queue
    what waits in tx_fifo. Runs without sleeping on the drivers' CPU, so the interrupt's thread cannot come in between.
*/
int gtc_ploam_last_wr(union ploam_up_msg *msg)
{
	ploam_tx_left = false;
	if (!tx_full && rx_num == tx_num)
		gtc_w32(GTC_USISTAT_EMPTY_INT, upstr_gtc_usistat);

	return ploam_msg_send(NULL, msg, 1);
}

/** Has everything handed to the transmitter left its message buffer? */
bool gtc_ploam_left(void)
{
	return READ_ONCE(ploam_tx_left);
}

int gtc_no_message_set(union ploam_up_msg *msg)
{
	gtc_w32(msg->data[2], upstr_gtc_mtx_3);
	gtc_w32(msg->data[1], upstr_gtc_mtx_2);
	gtc_w32(msg->data[0], upstr_gtc_mtx_1);
	gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK | GTC_MTX_CTRL_NM_WR, GTC_MTX_CTRL_NM_WR,
		     upstr_gtc_mtx_ctrl);
	gtc_w32_mask(GTC_MTX_CTRL_NM_WR, 0, upstr_gtc_mtx_ctrl);

	return 0;
}

int gtc_dying_gasp_message_set(const struct gtc_dgasp_msg *msg)
{
	gtc_w32(msg->dying_gasp_msg[8], upstr_gtc_mtx_3);
	gtc_w32(msg->dying_gasp_msg[4], upstr_gtc_mtx_2);
	gtc_w32(msg->dying_gasp_msg[0], upstr_gtc_mtx_1);
	gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK | GTC_MTX_CTRL_DG_WR, GTC_MTX_CTRL_DG_WR,
		     upstr_gtc_mtx_ctrl);
	gtc_w32_mask(GTC_MTX_CTRL_DG_WR, 0, upstr_gtc_mtx_ctrl);

	if (msg->dying_gasp_enable != 0)
		gtc_w32_mask(0, GTC_USCON_EN_DG_EN, upstr_gtc_uscon);
	else
		gtc_w32_mask(GTC_USCON_EN_DG_EN, 0, upstr_gtc_uscon);

	return 0;
}

/** Configure ONU ID. The value is checked against
    PLOAM_ID_VALUE_ASSIGNABLE define.
*/
int gtc_onu_id_set(const uint32_t onu_id)
{
	/*if (onu_id > PLOAM_ID_VALUE_ASSIGNABLE) {
	   ONU_DEBUG_ERR("invalid onu_id=0x%x", onu_id));
	   return -1;
	   } */

	ONU_DEBUG_MSG("onu_id = 0x%x", onu_id);

	/* onu_id
	   This variable defined the ONU's ID. The related hardware register
	   GTC_ID accepts an 8-bit value on bit positions 7:0. */
	gtc_w32(onu_id, downstr_gtc_id);

	return 0;
}

/** Hardware Programming Details
  - Return the index (tcont_idx) of the T-CONT that has been added
  - If the given value of alloc_id is larger than ONU_GPE_MAX_ALLOCATION_ID,
    an error code is
  - The index values tcont_idx of all configured T-CONTs shall be stored
    and made available to the OMCI software for further configuration of the
    GPE.
*/
int gtc_tcont_set(const uint32_t tcont_idx, const uint32_t alloc_id)
{
	ONU_DEBUG_MSG("set TCONT %d - alloc_id=0x%x\n",
		      tcont_idx, alloc_id);

	if (tcont_idx >= ONU_GPE_MAX_TCONT) {
		ONU_DEBUG_ERR("invalid TCONT index=0x%x", tcont_idx);
		return -1;
	}

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("invalid alloc_id=0x%x", alloc_id);
		return -2;
	}

	gtc_w32(alloc_id | GTC_TCONT_USED, upstr_gtc_tcont[tcont_idx]);

	return 0;
}

int gtc_tcont_alloc_id_add(const uint32_t alloc_id, uint32_t *tcont)
{
	int i;
	uint32_t val;

	ONU_DEBUG_MSG("add alloc_id=0x%x", alloc_id);

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("invalid alloc_id=0x%x", alloc_id);
		return -1;
	}

	for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
		val = gtc_r32(upstr_gtc_tcont[i]);
		if (val & GTC_TCONT_USED)
			continue;

		gtc_w32(alloc_id | GTC_TCONT_USED, upstr_gtc_tcont[i]);
		*tcont = i;
		return 0;
	}

	ONU_DEBUG_ERR("can't add alloc_id=0x%x", alloc_id);

	return -2;
}

int gtc_tcont_alloc_id_find(uint32_t *tcont)
{
	uint8_t i;
	uint32_t val;

	for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
		val = gtc_r32(upstr_gtc_tcont[i]);
		if (val & GTC_TCONT_USED)
			continue;

		*tcont = i;
		return 0;
	}

	return -1;
}

int gtc_tcont_alloc_id_remove(const uint32_t alloc_id)
{
	int i;
	uint32_t val;

	ONU_DEBUG_MSG("remove alloc_id=0x%x", alloc_id);

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("invalid alloc_id=0x%x", alloc_id);
		return -1;
	}
	for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
		val = gtc_r32(upstr_gtc_tcont[i]);
		if ((val & GTC_TCONT_USED) == 0)
			continue;
		if ((val & GTC_TCONT_ALLOCID_MASK) == alloc_id) {
			/* Reset only USED bit here */
			gtc_w32(alloc_id, upstr_gtc_tcont[i]);
			return i;
		}
	}
	ONU_DEBUG_ERR("can't remove alloc_id=0x%x", alloc_id);

	return -2;
}
int gtc_tcont_get(const uint32_t tcont_idx, uint32_t *alloc_id, bool *used)
{
	uint32_t val;
	val = gtc_r32(upstr_gtc_tcont[tcont_idx]);
	*alloc_id = val & GTC_TCONT_ALLOCID_MASK;
	*used = val & GTC_TCONT_USED;
	ONU_DEBUG_MSG("get alloc_id=0x%x", *alloc_id);
	return 0;
}

int gtc_tcont_delete(const uint32_t tcont_idx)
{
	uint32_t val;

	val = gtc_r32(upstr_gtc_tcont[tcont_idx]);
	if ((val & GTC_TCONT_USED) == 0)
		return -1;
	gtc_w32(val & GTC_TCONT_ALLOCID_MASK, upstr_gtc_tcont[tcont_idx]);
	ONU_DEBUG_MSG("Delete alloc_id at TCONT 0x%x", tcont_idx);
	return 0;
}

void gtc_tcont_clean(void)
{
	int i;
	ONU_DEBUG_MSG("Delete all AllocIDs");
	for (i = 0; i < ONU_GPE_MAX_TCONT; i++)
		gtc_w32_mask(GTC_TCONT_USED, 0, upstr_gtc_tcont[i]);
}
int gtc_random_delay_set(const uint32_t delay)
{
	/*ONU_DEBUG_ERR("gtc_random_delay_set %x", delay); */
	gtc_w32_mask(GTC_RTIME_1_RANDEL_MASK,
		     delay << GTC_RTIME_1_RANDEL_OFFSET, upstr_gtc_rtime_1);

	return 0;
}

uint32_t gtc_random_delay_get(void)
{
	return (gtc_r32(upstr_gtc_rtime_1) & GTC_RTIME_1_RANDEL_MASK) >>
	    GTC_RTIME_1_RANDEL_OFFSET;
}

int gtc_ranged_delay_set(const uint32_t delay)
{
	gtc_w32(delay, upstr_gtc_rtime_2);
	return 0;
}

uint32_t gtc_ranged_delay_get(void)
{
	return gtc_r32(upstr_gtc_rtime_2);
}

uint8_t gtc_psync_delay_get(void)
{
	return (uint8_t)(gtc_r32(downstr_gtc_dsdelstat) &
						GTC_DSDELSTAT_PSDEL_MASK);
}

int gtc_ranged_delay_enable(const uint32_t enable)
{
	/*ONU_DEBUG_ERR("gtc_ranged_delay_enable %d", enable); */
	if (!enable)
		gtc_w32_mask(0, GTC_RTIME_1_USE_PRE, upstr_gtc_rtime_1);
	else
		gtc_w32_mask(GTC_RTIME_1_USE_PRE, 0, upstr_gtc_rtime_1);

	return 0;
}

int gtc_ranged_delay_is_enable(void)
{
	return gtc_r32(upstr_gtc_rtime_1) & GTC_RTIME_1_USE_PRE ? false : true;
}

int gtc_preassigned_delay_set(const uint32_t delay)
{
	if (delay > GTC_RTIME_1_PADEL_MASK)
		return -1;

	/*ONU_DEBUG_ERR("gtc_preassigned_delay_set %x", delay); */
	gtc_w32_mask(GTC_RTIME_1_PADEL_MASK, delay, upstr_gtc_rtime_1);

	return 0;
}

uint32_t gtc_preassigned_delay_get(void)
{
	return gtc_r32(upstr_gtc_rtime_1) & GTC_RTIME_1_PADEL_MASK;
}

STATIC void gtc_buffer_bit_set(uint8_t *buf, const uint32_t bit_start,
			       const uint32_t bit_length)
{
	uint32_t byte_pos = bit_start / 8;
	uint32_t bit_pos = bit_start % 8;
	uint8_t i, mask = 1 << (bit_pos % 8);

	ONU_DEBUG_MSG("gtc_buffer_bit_set bit_start %d, "
		      "bit_length %d, bit_pos %d",
		      bit_start, bit_length, bit_pos);

	for (i = 0; i < bit_length; i++) {
		buf[byte_pos] |= mask;
		bit_pos++;
		mask = 1 << (bit_pos % 8);
		if (mask == 0x01)
			byte_pos++;
	}
}

STATIC void gtc_buffer_value_set(uint8_t *buf, const uint32_t bit_start,
				 const uint8_t *value, const uint32_t val_len,
				 const uint32_t bit_len)
{
	uint32_t byte_pos = bit_start / 8;
	uint32_t bit_pos = bit_start % 8;
	uint32_t byte_len = bit_len / 8;
	uint32_t repeat = bit_len / val_len;

	if (bit_pos)
		ONU_DEBUG_ERR("gtc_buffer_value_set - Invalid start position");

	ONU_DEBUG_MSG("gtc_buffer_value_set bit_start %d, byte_pos %d, "
		      "bit_pos %d, byte_len %d, repeat %d, val0 %d",
		      bit_start, byte_pos, bit_pos, byte_len, repeat, value[0]);

	if (repeat > 1)
		memset(&buf[byte_pos], value[0], repeat);
	else
		memcpy(&buf[byte_pos], &value[0], byte_len);
}

uint8_t gtc_upstream_header_len_get(void)
{
	/* FIXME: A21 has other mask (>uint8!) */
	return (uint8_t)((gtc_r32(upstr_gtc_ushdl) & GTC_USHDL_LEN_MASK) >>
							GTC_USHDL_LEN_OFFSET);
}

int gtc_upstream_header_create(const uint32_t guard_bits,
			       const uint32_t t1_bits,
			       const uint32_t t2_bits,
			       const uint32_t t3_bits,
			       const uint8_t t3_pattern,
			       const uint8_t delimiter[3])
{
	uint32_t i, pos = 0;
	uint32_t header[32];
	uint32_t t3_bits_override = t3_bits;

	ONU_DEBUG_MSG("gtc_upstream_header_create using guard_bits=%d, "
		      "t1_bits=%d, t2_bits=%d, t3_bits=%d, "
		      "t3_pattern=0x%08x, delimiter=%02x %02x %02x",
		      guard_bits,
		      t1_bits, t2_bits, t3_bits,
		      t3_pattern, delimiter[0], delimiter[1], delimiter[2]);

	if (guard_bits + t1_bits + t2_bits + t3_bits == 0) {
		ONU_DEBUG_MSG("GTC_UpstreamHeaderCreate - Invalid parameter");
		return -1;
	}

	if (guard_bits + t1_bits + t2_bits + t3_bits + 24 > 1024) {
		t3_bits_override = 1024 - guard_bits - t1_bits - t2_bits - 24;
		ONU_DEBUG_MSG("GTC_UpstreamHeaderCreate - set t3 bits to %d",
							      t3_bits_override);
	}

	memset(&header[0], 0x00, sizeof(header));

	/* BufferBitClear(header, pos, guard_bits);
	pos += guard_bits; */
	if (t1_bits) {
		gtc_buffer_bit_set((uint8_t *)&header[0], pos, t1_bits);
		pos += t1_bits;
	}
	if (t2_bits) {
		/*BufferBitClear(header, pos, t2_bits); */
		pos += t2_bits;
	}
	if (t3_bits_override) {
		gtc_buffer_value_set((uint8_t *)&header[0], pos, &t3_pattern,
				     8, t3_bits_override);
		pos += t3_bits_override;
	}
	gtc_buffer_value_set((uint8_t *)&header[0], pos, delimiter, 24, 24);
	pos += 24;

	gtc_w32(0, upstr_gtc_ushdrc_ad);
	for (i = 0; i < 32; i++)
		gtc_w32(header[i], upstr_gtc_ushdrc_wd);

	/* FIXME: different mask for A21! */
	gtc_w32(pos / 8, upstr_gtc_ushdl);

	return 0;
}

void gtc_offset_set(const uint32_t offset, uint16_t *offset_curr)
{
	uint16_t val = (uint16_t)(offset & 0xFFFF);

	gtc_w32(val, upstr_gtc_start_offset);
	*offset_curr = val;
}

extern int optic_tx_enable(bool enable);

int gtc_tx_control_optic(const uint32_t enable)
{
	(void)optic_tx_enable(enable ? true : false);
	return 0;
}

int gtc_tx_control(const uint32_t enable, const uint32_t ploam_request_only)
{
	ONU_DEBUG_MSG("TxEnable - %s", enable ? "on" : "off");

	if (enable) {
		gtc_w32_mask(0, GTC_USCON_USEN_RUN, upstr_gtc_uscon);
		gtc_ploam_request_only_enable(ploam_request_only);
	} else {
		gtc_ploam_request_only_enable(true);
		onu_udelay(1000);
		gtc_w32_mask(GTC_USCON_USEN_RUN, 0, upstr_gtc_uscon);
	}

	return 0;
}

int gtc_tx_is_enable(void)
{
	return gtc_r32(upstr_gtc_uscon) & GTC_USCON_USEN_RUN ? true : false;
}

int gtc_dozing_enable(const uint32_t enable)
{
	if (enable)
		gtc_w32_mask(0, GTC_USCON_DOZE_EN, upstr_gtc_uscon);
	else
		gtc_w32_mask(GTC_USCON_DOZE_EN, 0, upstr_gtc_uscon);

	return 0;
}

int gtc_dozing_is_enable(void)
{
	return gtc_r32(upstr_gtc_uscon) & GTC_USCON_DOZE_EN ? true : false;
}

/** Hardware Programming Details
     This function reads only the downstream GEM port configuration.
     Upstream GEM ports are handled by the GPE_GemPortIdGet function.

     To read the GEM port ID downstream hardware table, the following
     hardware registers are used:
     - GTC_RXPID_ADDR.ADDR  = gem_port_id / 8, selects the internal memory
			      address
     - GTC_RXPID_ADDR.WRITE = RD, we need read access
     - GTC_RXPID_RD.FT_x    = NORM, it's a normal Ethernet payload path or
                              OMCI, it's an OMCI path
     - GTC_RXPID_RD.CR_x    = NO, it's not encrypted or
                              YES, it's encrypted
     - GTC_RXPID_RD.VAL_x   = NO, it's disabled or
                              YES, it's enabled
       x = gem_port_id mod 8
*/
int gtc_port_id_get(const uint16_t port_id, uint32_t *valid,
		    uint32_t *decryption_en)
{
	int ret = 0;
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID)
		return -1;

	gtc_w32(group, downstr_gtc_rxpid_addr);
	gtc_rxpid_rd = onu_pon_load_pid_read(group, gtc_r32(downstr_gtc_rxpid_rd));

	*valid = (gtc_rxpid_rd & (GTC_RXPID_WR_VAL_0_YES << idx)) ?
								true : false;

	*decryption_en = (gtc_rxpid_rd & (GTC_RXPID_WR_CR_0_YES << idx)) ?
								true : false;

	return ret;
}

#define GTC_DSTEST2_WAIT_MAX 100001U

static int gtc_dstest2_wait_ready(void)
{
	uint32_t n = 0;

	while ((gtc_r32(downstr_gtc_dstest_2) &
		GTC_DSTEST_2_SW_RAM_Q_VALID_RDY) == 0) {
		if (++n >= GTC_DSTEST2_WAIT_MAX) {
			ONU_DEBUG_ERR("GTC_DSTEST_2 ready bit stuck after %u reads "
				      "- Port-ID RAM access ABANDONED", n);
			return -1;
		}
	}
	return 0;
}

static int gtc_rxpid_flag_wait(void)
{
	if (gtc_r32(downstr_gtc_dstest_2) & GTC_DSTEST_2_SW_RAM_Q_VALID_RDY)
		return 0;
	return gtc_dstest2_wait_ready() == 0 ? 1 : -1;
}

int gtc_rxpid_row_get(const uint32_t group, uint32_t *val)
{
	int r;

	(void)gtc_r32(downstr_gtc_dstest_2);
	gtc_w32(group, downstr_gtc_rxpid_addr);
	r = gtc_rxpid_flag_wait();
	if (r >= 0)
		*val = gtc_r32(downstr_gtc_rxpid_rd);
	return r;
}

int gtc_rxpid_row_set(const uint32_t group, const uint32_t val, uint32_t *rb)
{
	int r;

	gtc_w32(val, downstr_gtc_rxpid_wr);
	gtc_w32(group | GTC_RXPID_ADDR_WRITE_WR, downstr_gtc_rxpid_addr);
	gtc_w32(group, downstr_gtc_rxpid_addr);
	if (rb == NULL)
		return 0;
	r = gtc_rxpid_flag_wait();
	if (r >= 0)
		*rb = gtc_r32(downstr_gtc_rxpid_rd);
	return r;
}

int gtc_port_id_enable(const uint16_t port_id, const uint32_t act)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	onu_pon_load_before_pid_write();
	gtc_w32(group, downstr_gtc_rxpid_addr);
	if (gtc_dstest2_wait_ready() != 0)
		return -1;

	gtc_rxpid_rd = gtc_r32(downstr_gtc_rxpid_rd);
	if (act == true)
		gtc_rxpid_rd |= (GTC_RXPID_WR_VAL_0_YES << idx);
	else
		gtc_rxpid_rd &= ~(GTC_RXPID_WR_VAL_0_YES << idx);

	gtc_w32(gtc_rxpid_rd, downstr_gtc_rxpid_wr);
	gtc_w32(group | GTC_RXPID_ADDR_WRITE_WR, downstr_gtc_rxpid_addr);
	gtc_w32(group, downstr_gtc_rxpid_addr);
	if (gtc_dstest2_wait_ready() != 0)
		return -1;

	return 0;
}

int gtc_port_id_is_active(const uint16_t port_id, uint32_t *valid)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	gtc_w32(group, downstr_gtc_rxpid_addr);
	gtc_rxpid_rd = onu_pon_load_pid_read(group, gtc_r32(downstr_gtc_rxpid_rd));

	*valid = (gtc_rxpid_rd & (GTC_RXPID_RD_VAL_0_YES << idx)) ?
								true : false;

	return 0;
}

int gtc_port_id_type_set(const uint16_t port_id, const uint8_t type)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	ONU_DEBUG_MSG("set Port-ID type=0x%x", type);

	onu_pon_load_before_pid_write();
	if (gtc_rxpid_row_get(group, &gtc_rxpid_rd) < 0)
		return -1;
	if (gtc_rxpid_row_set(group, (gtc_rxpid_rd & ~(GTC_RXPID_WR_FT_0_MASK << idx)) |
			      (((uint32_t)type & GTC_RXPID_WR_FT_0_MASK) << idx), &gtc_rxpid_rd) < 0)
		return -1;

	return 0;
}

int gtc_port_id_encryption_set(const uint16_t port_id,
			       const uint32_t decryption_en)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	ONU_DEBUG_MSG("Port-ID[%d] decryption: %s", port_id,
		      (decryption_en == true) ? "yes" : "no");

	onu_pon_load_before_pid_write();
	gtc_w32(group, downstr_gtc_rxpid_addr);
	gtc_rxpid_rd = gtc_r32(downstr_gtc_rxpid_rd);

	if (decryption_en == true)
		gtc_w32(gtc_rxpid_rd | (GTC_RXPID_WR_CR_0_YES << idx),
			downstr_gtc_rxpid_wr);
	else
		gtc_w32(gtc_rxpid_rd & ~(GTC_RXPID_WR_CR_0_YES << idx),
			downstr_gtc_rxpid_wr);

	gtc_w32(group | GTC_RXPID_ADDR_WRITE_WR, downstr_gtc_rxpid_addr);

	gtc_w32(group, downstr_gtc_rxpid_addr);

	return 0;
}

int gtc_switching_time_set(const uint32_t frame_cnt)
{
	/* &~0xc0000000 - clear reserved bits */
	gtc_w32(frame_cnt & ~0xc0000000, downstr_aes_key_switch);

	return 0;
}

int gtc_key_set(const uint32_t key1, const uint32_t key2,
		const uint32_t key3, const uint32_t key4)
{
	gtc_w32(key1, downstr_aes_dekey[0]);
	gtc_w32(key2, downstr_aes_dekey[1]);
	gtc_w32(key3, downstr_aes_dekey[2]);
	gtc_w32(key4, downstr_aes_dekey[3]);

	return 0;
}

#define GTC_BERRINTV_MIN 0x00000FFFu
#define GTC_BERRINTV_MAX 0x01FFFFFFu

int gtc_bip_interval_set(const uint32_t err_interval)
{
	/* err_interval
	   This variable defines the BIP error counter update interval in units
	   of 1 ms. The related hardware register GTC_BERRINTV needs a 25-bit
	   value in units of 125E-6 s. Bit positions 31:25 shall be set to
	   zero.
	   If a value larger than 0x0036EE80 = 3600000 ms = 1 h is received,
	   an warning message (value out of range) shall be returned and this
	   maximum value shall be programmed. */
	uint32_t val = err_interval;
	int ret = 0;

	if (err_interval < GTC_BERRINTV_MIN) {
		val = GTC_BERRINTV_MIN;
		ret = -2;
	} else if (err_interval > GTC_BERRINTV_MAX) {
		val = GTC_BERRINTV_MAX;
		ret = -1;
	}

	ONU_DEBUG_MSG("BIP interval = 0x%x", val);
	gtc_w32(val, downstr_gtc_berrintv);
	return ret;
}

void gtc_bip_value_reset(void)
{
	gtc_w32(0, downstr_gtc_berrcnt);
}

void gtc_ll_sw_bwmode_enable(const bool enable)
{
	if (enable)
		gtc_w32_mask(0, GTC_USTEST_BWMOD_SW, upstr_gtc_ustest);
	else
		gtc_w32_mask(GTC_USTEST_BWMOD_SW, 0, upstr_gtc_ustest);
}

struct onu_threshold_value {
	uint32_t window;
	uint32_t detect_fec_off;
	uint32_t detect_fec_on;
	uint32_t clear_fec_off;
	uint32_t clear_fec_on;
};

STATIC struct onu_threshold_value threshold_value[8] = {
	{0x0014, 0xF300, 0xE3C1, 0x184D, 0x16C6},
	{0x003F, 0x4C8C, 0x47BE, 0x07A8, 0x072D},
	{0x03FF, 0x7C4B, 0x747F, 0x0C6E, 0x0BA6},
	{0x0FFF, 0x31C1, 0x2EA2, 0x04FA, 0x04AA},
	{0xFFFF, 0x4FA0, 0x4AA1, 0x07F6, 0x0777},
	{0xFFFF, 0x07F6, 0x0777, 0x00CC, 0x00BF},
	{0xFFFF, 0x00CC, 0x00BF, 0x0014, 0x0013},
	{0xFFFF, 0x0014, 0x0013, 0x0002, 0x0002}
};

int gtc_threshold_set(const uint8_t sf_thrhld, const uint8_t sd_thrhld)
{
	uint32_t detect, clear, interval;
	uint32_t fec_enable =
	    gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_DSFEC ? true : false;
	if (sf_thrhld < 2 || sf_thrhld > 9)
		return -1;

	if (sd_thrhld < 2 || sd_thrhld > 9)
		return -1;

	interval = threshold_value[sf_thrhld - 2].window;
	if (fec_enable) {
		detect = threshold_value[sf_thrhld - 2].detect_fec_on;
		clear = threshold_value[sf_thrhld - 2].clear_fec_on;
	} else {
		detect = threshold_value[sf_thrhld - 2].detect_fec_off;
		clear = threshold_value[sf_thrhld - 2].clear_fec_off;
	}

	gtc_w32(interval, downstr_gtc_sfwin);
	gtc_w32(((clear << GTC_SFTHR_CLEAR_OFFSET) & GTC_SFTHR_CLEAR_MASK) |
		(detect & GTC_SFTHR_DETECT_MASK), downstr_gtc_sfthr);

	/*
	   - sd_thrhld
	   This variable defines the error threshold that is used to declare
	   and to clear a Signal Degrade alarm.
	   There are two hardware values to be configured, one holds an upper
	   threshold to declare the alarm and another holds a lower threshold
	   to release the alarm. Furthermore an observation window size needs
	   to be defined.
	   GTC_SDWIN.WSIZE: Observation window size in multiples of 125E-6 s.
	   For the default value of 10E-9 use 0xFFFF (8.19 s).
	   GTC_SDTHR.DETECT: Minimum number of BIP errors within the
	   observation window to declare SD alarm.
	   For the default value of 10E-9 use 0x0014 if
	   downstream FEC is disabled and 0x013 if FEC
	   is enabled.
	   GTC_SDTHR.CLEAR: Maximum number of BIP errors within the observation
	   window to clear SD alarm.
	   For the default value of 10E-10 use 0x0002
	   (regardless of downstream FEC). */
	interval = threshold_value[sd_thrhld - 2].window;
	if (fec_enable) {
		detect = threshold_value[sd_thrhld - 2].detect_fec_on;
		clear = threshold_value[sd_thrhld - 2].clear_fec_on;
	} else {
		detect = threshold_value[sd_thrhld - 2].detect_fec_off;
		clear = threshold_value[sd_thrhld - 2].clear_fec_off;
	}

	gtc_w32(interval, downstr_gtc_sdwin);
	gtc_w32(((clear << GTC_SDTHR_CLEAR_OFFSET) & GTC_SDTHR_CLEAR_MASK) |
		(detect & GTC_SDTHR_DETECT_MASK), downstr_gtc_sdthr);

	return 0;
}


int gtc_pma_dsdly_get(void)
{
	uint8_t dsdly = 0;

	(void)optic_ll_gtc_dsdly_get(&dsdly);

	return (dsdly == 3) ? -4 : ((int)dsdly << 2);
}

uint32_t gtc_onu_resp_time_ds_bit_get(void)
{
	uint16_t tx_fifo = 0;
	uint8_t dsdly = 0, laser_bitdelay = 0;
	uint32_t psdel, rtime_2, start_offset, rtime_3, sum;
	uint32_t dsdly_adj;

	psdel = gtc_r32(downstr_gtc_dsdelstat) & GTC_DSDELSTAT_PSDEL_MASK;

	(void)optic_ll_gtc_dsdly_get(&dsdly);
	(void)optic_ll_tx_fifo_get(NULL, NULL, &tx_fifo);
	(void)optic_ll_tx_laserdelay_get(&laser_bitdelay);

	rtime_2      = gtc_r32(upstr_gtc_rtime_2);
	start_offset = gtc_r32(upstr_gtc_start_offset);
	rtime_3      = gtc_r32(upstr_gtc_rtime_3);

	dsdly_adj = (dsdly == 3) ? (uint32_t)-4 : ((uint32_t)dsdly << 2);

	sum  = (uint32_t)laser_bitdelay + (uint32_t)tx_fifo;
	sum += dsdly_adj;
	sum -= (rtime_2 & 0x3);
	sum += ((rtime_3 << 5) + start_offset) << 3;

	return (32u - psdel) + 2u * sum;
}

uint32_t gtc_onu_resp_time_ns_get(void)
{
	uint32_t ds_bits = gtc_onu_resp_time_ds_bit_get();

	/* 100000 ns == 248832 downstream bits at 2.48832 Gbit/s */
	return (uint32_t)onu_i64div((int64_t)((uint64_t)ds_bits * 100000u), 248832u);
}

void gtc_ll_status_get(struct gtc_status *param)
{
	uint32_t stat = gtc_r32(downstr_gtc_dsstat_1);
	const uint32_t usstat = gtc_usstat_rd();

	param->onu_response_time = gtc_onu_resp_time_ns_get();

	param->us_fec_enable =
	    usstat & GTC_USSTAT_USFEC ? true : false;
	param->ds_fec_enable = stat & GTC_DSSTAT_1_DSFEC ? true : false;
	param->ds_ploam_waiting = stat & GTC_DSSTAT_1_RXDAT ? true : false;

	switch (stat & GTC_DSSTAT_1_STATE_MASK) {
		/* (default) searching for preamble. */
	case 0:		/* GTC_DSSTAT_1_STATE_HUNT */
		param->ds_state = GPON_STATE_HUNT;
		break;
		/*  initial preamble(s) found. */
	case GTC_DSSTAT_1_STATE_PSYNC:
		param->ds_state = GPON_STATE_PRESYNC;
		break;
		/* reserved, this value is not used. */
	case GTC_DSSTAT_1_STATE_RES:
		/* synchronous state. */
	case GTC_DSSTAT_1_STATE_SYNC:
		param->ds_state = GPON_STATE_SYNC;
		break;
	}

	switch (gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_SFSTATE_MASK) {
		/* (default) searching for preamble. */
	case 0:		/* GTC_DSSTAT_1_SFSTATE_SF_HUNT */
		param->ds_sf_state = GPON_SF_STATE_HUNT;
		break;
		/*  initial preamble(s) found. */
	case GTC_DSSTAT_1_SFSTATE_SF_PSYNC:
		param->ds_sf_state = GPON_SF_STATE_PRESYNC;
		break;
		/* reserved, this value is not used. */
	case GTC_DSSTAT_1_SFSTATE_RES:
		/* synchronous state. */
	case GTC_DSSTAT_1_SFSTATE_SF_SYNC:
		param->ds_sf_state = GPON_SF_STATE_SYNC;
		break;
	}

	param->onu_id = gtc_r32(downstr_gtc_id);
	/* PLOAMd message waiting in buffer */
	param->ds_ploam_waiting =
	    (stat & GTC_DSSTAT_1_RXDAT_DATA) ? true : false;
	/* PLOAMd message buffer overflow */
	param->ds_ploam_overflow = (stat & GTC_DSSTAT_1_RXOFL) ? true : false;

	param->gtc_ds_delay = gtc_psync_delay_get();
}

void gtc_ploam_request_only_enable(const uint32_t enable)
{
	if (enable)
		gtc_w32_mask(GTC_RTIME_1_O5_POST, 0, upstr_gtc_rtime_1);
	else
		gtc_w32_mask(0, GTC_RTIME_1_O5_POST, upstr_gtc_rtime_1);
}

uint32_t gtc_bip_value_get(void)
{
	return gtc_r32(downstr_gtc_berrcnt);
}

uint32_t gtc_trace_enabled(void)
{
	return (gtc_r32(upstr_gtc_bwmt_ctrl) & GTC_BWMT_CTRL_TRACE_EN) ?
		true : false;
}

/** Enable / disable downstream GTC interrupts
*/
void gtc_downstream_imask_set(const uint32_t dsimask)
{
	gtc_w32(dsimask, downstr_gtc_dsimask_1);
}

uint32_t gtc_ll_bwmap_flags_get(const uint8_t idx)
{
	if (idx >= 0x20)
		return 0;

	return gtc_r32(upstr_gtc_bwmaprh[idx]) & 0xFFF;
}

void gtc_delay_adjust(uint32_t reset, uint32_t ranged_delay, uint32_t tod_off)
{
	uint16_t delay_enable = 0;
	uint16_t delay_disable = 0;
	uint16_t size_fifo = 0;
	uint8_t bitdelay = 0;

	/* 7.5.1 uses a flat mean; the 4.5.0 A12/a2x split is gone (4f). */
	const uint32_t size_fifo_mean = 0x800;

	if (optic_ll_tx_fifo_get(&delay_enable, &delay_disable,
				 &size_fifo ) != 0)
		return;

	if (reset) {
		size_fifo = (uint16_t)size_fifo_mean;
	} else {
		uint32_t psdel;
		uint8_t dsdly = 0;
		int32_t adj;

		/* psdel is a bit value */
		psdel = gtc_r32(downstr_gtc_dsdelstat) &
						       GTC_DSDELSTAT_PSDEL_MASK;

		optic_ll_gtc_dsdly_get(&dsdly);

		if (dsdly == 3)
			adj = -4;
		else
			adj = (int32_t)(int8_t)(uint8_t)(dsdly << 2);

		size_fifo = (uint16_t)((size_fifo_mean - tod_off +
					(psdel >> 1) - adj) & 0xFFFF);

		ONU_DEBUG_WRN("dsdly %d, psdel %u, size_fifo %u, offset_corr %u",
			      adj, psdel, (uint32_t)size_fifo, tod_off);
		ONU_DEBUG_WRN("bitdif %d", (int)(size_fifo & 0x3));

		bitdelay = (uint8_t)((ranged_delay & 0x3) + (size_fifo & 0x3));

		ONU_DEBUG_WRN("laser_bdel in register %u, ranged delay %u (%u)",
			      (uint32_t)bitdelay, ranged_delay, ranged_delay & 0x3);
		ONU_DEBUG_WRN("laser_bdel register %u, size_fifo %u",
			      (uint32_t)bitdelay, (uint32_t)size_fifo);
	}

	/* nibble calculation is done inside function */
	optic_ll_tx_fifo_set(delay_enable, delay_disable, size_fifo);
	optic_ll_tx_laserdelay_set(bitdelay);
}

uint32_t gtc_gem_rxbcnt_get(void)
{
	return onu_pon_load_comp_bytes(gtc_r32(downstr_gem_rxbcnt));
}

uint32_t gtc_gem_rxfcnt_get(void)
{
	return onu_pon_load_comp_frames(gtc_r32(downstr_gem_rxfcnt));
}

uint32_t gtc_gem_fuerrcnt_get(void)
{
	return (gtc_r32(downstr_gtc_fuerrcnt) & GTC_FUERRCNT_UERR_MASK) >>
						GTC_FUERRCNT_UERR_OFFSET;
}

#define GTC_RDI_DSSTAT_TRIGGER	GTC_DSSTAT_1_SF

void gtc_refresh_rdi(void)
{
	if ((gtc_r32(downstr_gtc_dsstat_1) & GTC_RDI_DSSTAT_TRIGGER))
		gtc_w32_mask(GTC_USCON_IND5_YES, GTC_USCON_IND5_YES, upstr_gtc_uscon);
	else
		gtc_w32_mask(GTC_USCON_IND5_YES, 0, upstr_gtc_uscon);
}

void gtc_cnt_get(uint32_t *gem_herr_1,
		 uint32_t *gem_herr_2,
		 uint32_t *gem_bwmcerr,
		 uint32_t *gem_bwmuerr,
		 uint32_t *gtc_frcbcnt,
		 uint32_t *gtc_fcerrcnt,
		 uint32_t *gtc_fuerrcnt,
		 uint32_t *gtc_frcnt,
		 uint32_t *gem_rxfcnt,
		 uint32_t *alloc_total,
		 uint32_t *alloc_lost)
{
	*gem_herr_1 = gtc_r32(downstr_gem_herr_1);
	*gem_herr_2 = gtc_r32(downstr_gem_herr_2);
	*gem_bwmcerr = gtc_r32(downstr_gem_bwmcerr);
	*gem_bwmuerr = gtc_r32(downstr_gem_bwmuerr);
	*gtc_frcbcnt = gtc_r32(downstr_gtc_frcbcnt);
	*gtc_fcerrcnt = gtc_r32(downstr_gtc_fcerrcnt);
	*gtc_fuerrcnt = gtc_r32(downstr_gtc_fuerrcnt);
	*gtc_frcnt = gtc_r32(downstr_gtc_frcnt);
	*gem_rxfcnt = onu_pon_load_comp_frames(gtc_r32(downstr_gem_rxfcnt));
	*alloc_total = gtc_r32(upstr_gtc_all_tc);
	*alloc_lost = gtc_r32(upstr_gtc_rej_tc);
}

uint8_t gtc_ll_us_header_cfg_get(uint32_t data[32])
{
	uint32_t i;
	gtc_w32(0, upstr_gtc_ushdrc_ad);

	for (i = 0; i < 32; i++)
		data[i] = gtc_r32(upstr_gtc_ushdrc_rd);

	return gtc_r32(upstr_gtc_ushdl);
}

void gtc_ll_alarm_get(uint32_t *dsstat, uint32_t *dsistat,
		      uint32_t *usstat, uint32_t *usistat)
{
	if (dsstat)
		*dsstat = gtc_r32(downstr_gtc_dsstat_1);
	if (dsistat)
		*dsistat = gtc_r32(downstr_gtc_dsistat_1);

	if (usstat)
		*usstat = gtc_usstat_rd();
	if (usistat)
		*usistat = gtc_r32(upstr_gtc_usistat);
}

void gtc_ll_dsistat_set(uint32_t val)
{
	gtc_w32(val, downstr_gtc_dsistat_1);
}

void gtc_ll_usistat_set(uint32_t val)
{
	gtc_w32(val, upstr_gtc_usistat);
}

static struct {
	uint32_t range;		/* GTC_FRM_RANGE's envelope over the period that just ended */
	unsigned long at;	/* jiffies of that read */
	uint32_t resets;	/* gtc_frm_reset calls since load (0: range / at not set yet) */
} gtc_frm_latch;

void gtc_frm_reset(void)
{
	WRITE_ONCE(gtc_frm_latch.range, onu_pon_load_take_frm_period(gtc_r32(upstr_gtc_frm_range)));
	WRITE_ONCE(gtc_frm_latch.at, jiffies);
	WRITE_ONCE(gtc_frm_latch.resets, gtc_frm_latch.resets + 1U);
	gtc_w32_mask(0, GTC_BWMT_CTRL_RST_MIN | GTC_BWMT_CTRL_RST_MAX,
		     upstr_gtc_bwmt_ctrl);
}

void gtc_us_tx_control(const int enable)
{
	gtc_w32_mask(GTC_USCON_USEN, (enable != 0) ? GTC_USCON_USEN : 0,
		     upstr_gtc_uscon);
}

uint32_t gtc_ll_bwmstat_get(void)
{
	return gtc_r32(upstr_gtc_bwmstat);
}

void gtc_ll_bwmstat_set(uint32_t val)
{
	gtc_w32(val, upstr_gtc_bwmstat);
}

struct gtc_alarm_latch {
	const char *name;	/* gtc_alarm_get's own field name (its usage[] text and reply) */
	uint32_t reg;		/* GTC_ALARM_LATCH_* */
	uint32_t latch;		/* the latch bit(s) in that register */
	uint32_t lvl_mask;	/* DSSTAT_1 bits gtcag tests for the CURRENT value; 0 = the latch is the value */
	uint32_t lvl_val;
};
static const struct gtc_alarm_latch gtc_alarm_latch_tbl[] = {
	{ "sig_fail", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_SF, GTC_DSSTAT_1_SF, GTC_DSSTAT_1_SF },
	{ "sig_degrade", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_SD, GTC_DSSTAT_1_SD, GTC_DSSTAT_1_SD },
	{ "loss_of_signal", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_DLOS, GTC_DSSTAT_1_DLOS, GTC_DSSTAT_1_DLOS },
	{ "loss_of_gem_frame", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GEMLOF, 0, 0 },
	{ "gem_frame_starvation", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GEMSTV, 0, 0 },
	{ "loss_of_gtc_frame", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GTCLOF, GTC_DSSTAT_1_STATE_MASK, 0 },
	{ "loss_of_gtc_superframe", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GTCLSF, GTC_DSSTAT_1_SFSTATE_MASK, 0 },
	{ "ploam_rx_error", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_RXCRCE, GTC_DSSTAT_1_RXCRCE, GTC_DSSTAT_1_RXCRCE },
	{ "ploam_rx_buffer_error", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_RXOFL, GTC_DSSTAT_1_RXOFL, GTC_DSSTAT_1_RXOFL },
	{ "ploam_tx_buffer_error", GTC_ALARM_LATCH_USISTAT, GTC_USISTAT_TXOFL, 0, 0 },
	{ "counter_overflow", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_CNTOFL, 0, 0 },
	{ "plen_warning", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_PLWARN, GTC_DSSTAT_1_PLSTAT_MASK, GTC_DSSTAT_1_PLSTAT_WARN },
	{ "plen_error", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_PLERR, GTC_DSSTAT_1_PLSTAT_MASK, GTC_DSSTAT_1_PLSTAT_ERR },
	{ "loss_of_allocation", GTC_ALARM_LATCH_BWMSTAT, 0xFFFFFFFF, 0, 0 },	/* gtcag reports the whole word */
};
/* index = row of gtc_alarm_latch_tbl (only ever walked by a loop bounded by ARRAY_SIZE of that table) */
static atomic_t gtc_alarm_latch_acks[ARRAY_SIZE(gtc_alarm_latch_tbl)];
static atomic_t gtc_alarm_latch_resets;
static const char *const gtc_bwmstat_bit_name[] = {
	"ovh_sz", "dat_sz", "par_sz", "start", "stop", "min_tc", "plogap", "tcovlp", "no_gem", "swt"
};
static atomic_t gtc_bwmstat_bit_acks[ARRAY_SIZE(gtc_bwmstat_bit_name)];
static atomic_t gtc_usistat_minsst_acks;

/* Called right before an EXISTING acknowledge, with the value that acknowledge writes (W1C: exactly the bits it clears). */
void gtc_ll_alarm_latch_acked(const unsigned int reg, const uint32_t acked)
{
	unsigned int i;

	if (!acked)
		return;
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++)
		if (gtc_alarm_latch_tbl[i].reg == reg && (acked & gtc_alarm_latch_tbl[i].latch))
			atomic_inc(&gtc_alarm_latch_acks[i]);
	if (reg == GTC_ALARM_LATCH_BWMSTAT)
		for (i = 0; i < ARRAY_SIZE(gtc_bwmstat_bit_acks); i++)
			if (acked & (1U << i))
				atomic_inc(&gtc_bwmstat_bit_acks[i]);
	if (reg == GTC_ALARM_LATCH_USISTAT && (acked & GTC_USISTAT_MINSST))
		atomic_inc(&gtc_usistat_minsst_acks);
}

/* Called right before a BLIND clear (an all-ones write with no read in front of it). */
void gtc_ll_alarm_latch_reset(void)
{
	atomic_inc(&gtc_alarm_latch_resets);
}

void gtc_ploam_rd_flush(void)
{
	uint32_t guard = 0;

	while (gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_RXDAT) {
		(void)gtc_r32(downstr_gtc_mrx_1);
		(void)gtc_r32(downstr_gtc_mrx_2);
		(void)gtc_r32(downstr_gtc_mrx_3);
		if (++guard > 2U * MAX_PLOAM_TX_FIFO) {
			ONU_DEBUG_ERR("PLOAM Rx flush did not drain (RXDAT stuck)");
			break;
		}
	}
}

void gtc_key_switching_time_invalidate(void)
{
	gtc_w32((gtc_r32(downstr_gtc_sfcnt) - 1) & 0x3FFFFFFF,
		downstr_aes_key_switch);
}

void gtc_ll_cfg_get(uint32_t *berrintv)
{
	*berrintv = gtc_r32(downstr_gtc_berrintv);
}

static uint32_t gtc_rogue_rpt_encode(const uint32_t rpt)
{
	switch (rpt) {
	case 1:  return 0x1;
	case 2:  return 0x4;
	case 3:  return 0x7;
	default: return 0x1;	/* unreachable: gtc_cfg_set range-checks {1,2,3} first */
	}
}

static uint32_t gtc_rogue_rpt_decode(const uint32_t raw)
{
	if (raw < 4)
		return 1;
	if (raw == 7)
		return 3;
	return 2;
}

void gtc_rogue_set(const uint32_t msg_id_usrst, const uint32_t msg_rpt_usrst,
                  const uint32_t msg_id_rst, const uint32_t msg_rpt_rst,
                  const uint32_t msg_enable)
{
	uint32_t val = msg_id_usrst & GTC_RST_ROGUE_MSG_USRST_MASK;

	val |= ((gtc_rogue_rpt_encode(msg_rpt_usrst) << GTC_RST_ROGUE_RPT_USRST_OFFSET)
		& GTC_RST_ROGUE_RPT_USRST_MASK);
	val |= ((msg_id_rst << GTC_RST_ROGUE_MSG_RST_OFFSET) & GTC_RST_ROGUE_MSG_RST_MASK);
	val |= ((gtc_rogue_rpt_encode(msg_rpt_rst) << GTC_RST_ROGUE_RPT_RST_OFFSET)
		& GTC_RST_ROGUE_RPT_RST_MASK);
	if(msg_enable)
		val |= GTC_RST_ROGUE_EN;
	gtc_w32(val, downstr_gtc_rst_rogue);
}

void gtc_rogue_get(uint32_t *msg_id_usrst, uint32_t *msg_rpt_usrst,
                  uint32_t *msg_id_rst, uint32_t *msg_rpt_rst,
                  uint32_t *msg_enable)
{
	uint32_t val;
	val = gtc_r32(downstr_gtc_rst_rogue);
	*msg_id_usrst = val & GTC_RST_ROGUE_MSG_USRST_MASK;
	*msg_rpt_usrst = gtc_rogue_rpt_decode(
		(val & GTC_RST_ROGUE_RPT_USRST_MASK) >> GTC_RST_ROGUE_RPT_USRST_OFFSET);
	*msg_id_rst = (val & GTC_RST_ROGUE_MSG_RST_MASK) >> GTC_RST_ROGUE_MSG_RST_OFFSET;
	*msg_rpt_rst = gtc_rogue_rpt_decode(
		(val & GTC_RST_ROGUE_RPT_RST_MASK) >> GTC_RST_ROGUE_RPT_RST_OFFSET);
	if(val & GTC_RST_ROGUE_EN)
		*msg_enable = true;
	else
		*msg_enable = false;
}


#if defined(INCLUDE_DUMP)

#ifdef INCLUDE_DEBUG_SUPPORT
struct bwm_entry {
	uint32_t addr, read, ptr;
};

#define MAX_BWM_ENTRIES 1024
#endif

static uint32_t gtc_latch_take(uint32_t *shadow, const bool clear)
{
	const uint32_t val = *shadow;

	if (clear)
		*shadow = 0;
	return val;
}

static __always_inline void gtc_dump_view(struct seq_file *s, const bool clear)
{
	uint32_t i = 0;
	uint32_t addr, read, ptr;

	seq_printf(s, "gtc_dsstat_1,"
			"gtc_dsdelstat,"
			"gtc_dlos,"
			"gtc_sfwin\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsstat_1));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsdelstat));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dlos));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_sfwin));

	seq_printf(s, "gtc_sdwin,"
			"gtc_sfthr,"
			"gtc_sdthr,"
			"gtc_berrintv\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_sdwin));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_sfthr));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_sdthr));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_berrintv));

	seq_printf(s, "gtc_gemstintv,"
			"gtc_pltout,"
			"gem_rstat,"
			"gtc_dstest_1\n");
	seq_printf(s, "%08x", gtc_r32(downstr_gtc_gemstintv));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_pltout));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_rstat));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_dstest_1));

	seq_printf(s, "gtc_dstest_2,"
			"gtc_scon,"
			"gtc_dscon_1,"
			"gtc_sfcnt\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dstest_2));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_scon));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dscon_1));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_sfcnt));

	seq_printf(s, "aes_dekey[0],"
			"aes_dekey[1],"
			"aes_dekey[2],"
			"aes_dekey[3]\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_aes_dekey[0]));
	seq_printf(s, "%08x,", gtc_r32(downstr_aes_dekey[1]));
	seq_printf(s, "%08x,", gtc_r32(downstr_aes_dekey[2]));
	seq_printf(s, "%08x\n", gtc_r32(downstr_aes_dekey[3]));

	seq_printf(s, "gtc_id,"
			"gtc_dsistat_1,"
			"gtc_dsimask_1,"
			"gtc_dscntrstat\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_id));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsistat_1));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsimask_1));
	(void)gtc_dscntrstat_rd();
	seq_printf(s, "%08x\n", gtc_latch_take(&gtc_dscntrstat_shadow, clear));

	seq_printf(s, "gtc_berrcnt,"
			"gem_herr_1,"
			"gem_herr_2,"
			"gem_bwmcerr\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_berrcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_herr_1));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_herr_2));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gem_bwmcerr));

	seq_printf(s, "gem_bwmuerr,"
			"gem_rxfcnt,"
			"gem_rxbcnt,"
			"gtc_fcerrcnt\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_bwmuerr));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_rxfcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_rxbcnt));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_fcerrcnt));

	seq_printf(s, "gtc_fuerrcnt,"
			"gtc_frcnt,"
			"gtc_frcbcnt,"
			"gtc_rst_rogue\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_fuerrcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_frcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_frcbcnt));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_rst_rogue));

	seq_printf(s, "gtc_rtime_1,"
			"gtc_rtime_2,"
			"gtc_rtime_3,"
			"gtc_usstat\n");
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_rtime_1));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_rtime_2));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_rtime_3));
	(void)gtc_usstat_rd();
	seq_printf(s, "%08x\n", gtc_latch_take(&gtc_usstat_shadow, clear));

	seq_printf(s, "gtc_usestat,"
			"gtc_uscon,"
			"gtc_ushdl,"
			"gtc_usistat,"
			"gtc_usimask\n");
	(void)gtc_usestat_rd();
	seq_printf(s, "%08x,", gtc_latch_take(&gtc_usestat_shadow, clear));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_uscon));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_ushdl));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_usistat));
	seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_usimask));

	seq_printf(s, "gtc_laser,"
			"gtc_ustest,"
			"gtc_usfetch,"
			"gtc_start_offset\n");
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_laser));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_ustest));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_usfetch));
	seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_start_offset));

	seq_printf(s, "gtc_frm_range,"
			"gtc_all_tc,"
			"gtc_rej_tc\n");
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_frm_range));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_all_tc));
	seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_rej_tc));

#ifdef INCLUDE_DEBUG_SUPPORT
	seq_printf(s, "upstr_gtc_bwmaprh, upstr_gtc_bwmaprl\n");
	for (i = 0; i < 32; i++) {
		seq_printf(s, "%08x-", gtc_r32(upstr_gtc_bwmaprh[i]));
		seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_bwmaprl[i]));
	}

	if (!clear) {
		addr = gtc_r32(upstr_gtc_bwmb_ad) & GTC_BWMB_AD_ADDR_MASK;
		ptr = gtc_r32(upstr_gtc_bwmptr_act) & GTC_BWMPTR_ACT_RD_MASK;
		seq_printf(s, "bwmap not drained here (bwmb_ad %03x, bwmptr_act %03x): "
			   "read /proc/driver/onu/gtc_clear\n", addr, ptr);
		return;
	}

	{
	struct bwm_entry *bwm_entries =
		IFXOS_MemAlloc(MAX_BWM_ENTRIES * sizeof(struct bwm_entry));
	uint32_t bwm_len = 0;

	addr = gtc_r32(upstr_gtc_bwmb_ad) & GTC_BWMB_AD_ADDR_MASK;
	ptr = gtc_r32(upstr_gtc_bwmptr_act) & GTC_BWMPTR_ACT_RD_MASK;

	if (bwm_entries == NULL)
		return;

	if (addr != ptr) {
		seq_printf(s, "bwmap dump\n");
		/* new data available, read first into buffer */
		while (addr != ptr) {
			read = gtc_r32(upstr_gtc_bwmb_rd);
			bwm_entries[bwm_len].addr = addr;
			bwm_entries[bwm_len].ptr = ptr;
			bwm_entries[bwm_len].read = read;
			addr = gtc_r32(upstr_gtc_bwmb_ad) &
			    GTC_BWMB_AD_ADDR_MASK;
			ptr = gtc_r32(upstr_gtc_bwmptr_act) &
			    GTC_BWMPTR_ACT_RD_MASK;
			bwm_len++;
			if (bwm_len >= MAX_BWM_ENTRIES)
				break;
		}
	}

	for (i = 0; i < bwm_len; i++)
		seq_printf(s, "%08x %08x %08x\n", bwm_entries[i].addr,
						  bwm_entries[i].ptr,
						  bwm_entries[i].read);

	IFXOS_MemFree(bwm_entries);
	}
#endif
}

void gtc_dump(struct seq_file *s)
{
	gtc_dump_view(s, false);
}

void gtc_dump_clear(struct seq_file *s)
{
	gtc_dump_view(s, true);
}

static void gtc_ll_frm_range_get(struct gtc_frm_range *r)
{
	r->resets = READ_ONCE(gtc_frm_latch.resets);
	r->last = READ_ONCE(gtc_frm_latch.range);
	r->last_age_ms = r->resets ? jiffies_to_msecs(jiffies - READ_ONCE(gtc_frm_latch.at)) : 0U;
	r->now = gtc_r32(upstr_gtc_frm_range);
}

void gtc_ll_alarm_view(struct seq_file *s, const uint32_t ploam_alarm)
{
	struct gtc_frm_range frm;
	uint32_t ds, dsi, usi, bwm, word, cur, any;
	unsigned int i;

	if (gtc == NULL)
		return;
	ds = gtc_r32(downstr_gtc_dsstat_1);
	dsi = gtc_r32(downstr_gtc_dsistat_1);
	usi = gtc_r32(upstr_gtc_usistat);
	bwm = gtc_r32(upstr_gtc_bwmstat);

	/* gtcag's summary: the OR of the 14 hardware fields and the five PLOAM alarms (drv_onu_gtc.c gtc_alarm_get) */
	any = ploam_alarm & (PLOAM_ALARM_DIS | PLOAM_ALARM_DACT | PLOAM_ALARM_MIS | PLOAM_ALARM_MEM | PLOAM_ALARM_SUF);
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++) {
		const struct gtc_alarm_latch *t = &gtc_alarm_latch_tbl[i];

		word = t->reg == GTC_ALARM_LATCH_DSISTAT ? dsi : t->reg == GTC_ALARM_LATCH_USISTAT ? usi : bwm;
		any |= t->lvl_mask ? ((ds & t->lvl_mask) == t->lvl_val) : (word & t->latch);
	}

	seq_printf(s, "dsstat_1=0x%08x\ndsistat_1=0x%08x\nusistat=0x%08x\nbwmstat=0x%08x\nalarm=%u\n",
		   ds, dsi, usi, bwm, any ? 1U : 0U);
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++) {
		const struct gtc_alarm_latch *t = &gtc_alarm_latch_tbl[i];

		word = t->reg == GTC_ALARM_LATCH_DSISTAT ? dsi : t->reg == GTC_ALARM_LATCH_USISTAT ? usi : bwm;
		if (t->lvl_mask)
			cur = (ds & t->lvl_mask) == t->lvl_val ? 1U : 0U;
		else if (t->reg == GTC_ALARM_LATCH_BWMSTAT)
			cur = word;	/* gtcag: loss_of_allocation = the BWMSTAT word */
		else
			cur = (word & t->latch) ? 1U : 0U;
		if (t->reg == GTC_ALARM_LATCH_BWMSTAT)	/* gtcag's order: physical_equipment_error (never written) first */
			seq_printf(s, "physical_equipment_error=0\n");
		seq_printf(s, "%s=%u\n", t->name, cur);
	}
	seq_printf(s, "ploam_dis=%u\nploam_dact=%u\nploam_mis=%u\nploam_mem=%u\nploam_suf=%u\n",
		   (ploam_alarm & PLOAM_ALARM_DIS) ? 1U : 0U, (ploam_alarm & PLOAM_ALARM_DACT) ? 1U : 0U,
		   (ploam_alarm & PLOAM_ALARM_MIS) ? 1U : 0U, (ploam_alarm & PLOAM_ALARM_MEM) ? 1U : 0U,
		   (ploam_alarm & PLOAM_ALARM_SUF) ? 1U : 0U);
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++) {
		const struct gtc_alarm_latch *t = &gtc_alarm_latch_tbl[i];

		word = t->reg == GTC_ALARM_LATCH_DSISTAT ? dsi : t->reg == GTC_ALARM_LATCH_USISTAT ? usi : bwm;
		seq_printf(s, "%s_latch=%u\n%s_acks=%u\n", t->name, (word & t->latch) ? 1U : 0U,
			   t->name, (uint32_t)atomic_read(&gtc_alarm_latch_acks[i]));
	}
	seq_printf(s, "latch_resets=%u\n", (uint32_t)atomic_read(&gtc_alarm_latch_resets));
	for (i = 0; i < ARRAY_SIZE(gtc_bwmstat_bit_acks); i++)
		seq_printf(s, "bwmstat_%s_acks=%u\n", gtc_bwmstat_bit_name[i],
			   (uint32_t)atomic_read(&gtc_bwmstat_bit_acks[i]));
	seq_printf(s, "usistat_minsst_acks=%u\n", (uint32_t)atomic_read(&gtc_usistat_minsst_acks));
	gtc_ll_frm_range_get(&frm);
	seq_printf(s, "frm_range_resets=%u\n", frm.resets);
	if (frm.resets)
		seq_printf(s, "frm_range_last=0x%08x\nfrm_range_last_age_ms=%u\n", frm.last, frm.last_age_ms);
	seq_printf(s, "frm_range_now=0x%08x\n", frm.now);
}

#define GTC_TCG_SAMPLES		64	/* bytes_per_s = bytes / 64 samples x 8000 frames/s = bytes x 125 */
#define GTC_TCG_BPS_MUL		125
#define GTC_TCG_SLEEP_MIN_US	1000	/* random phase against the 125-us frame */
#define GTC_TCG_SLEEP_MAX_US	2000
#define GTC_TCG_IDS		24	/* record rows: worst-case output 24 x 175 B + a 184-B header = 4,384 B, one seq_file
					   pass in its first PAGE_SIZE buffer (16 KiB here; on 4 KiB pages seq_read would run the
					   whole sampling again with an 8 KiB buffer) */
#define GTC_TCG_NO_SLOT		32	/* "not in GTC_TCONT" */
#define GTC_TCG_SSTOP_LIMIT	0x4bf0	/* a 19,440-byte frame: byte index 0..0x4bef */
#define GTC_TCG_N		32	/* BWMAPRH/RL and GTC_TCONT entries */

struct gtc_tcg_rec {
	uint32_t alloc, slot, hits, bytes, idx_mask, flags_or;
	uint32_t sstart_min, sstart_max, sstop_min, sstop_max;	/* over the hits; set on the first hit */
};

struct gtc_tcg {
	struct gtc_tcg_rec rec[GTC_TCG_IDS];
	uint32_t n_rec;
	uint32_t tc0[GTC_TCG_N], tc1[GTC_TCG_N];	/* GTC_TCONT at the window's start / end */
	uint32_t prh[GTC_TCG_N], prl[GTC_TCG_N];	/* the previous sample, per entry */
};

/* the record of `alloc' (slot = its GTC_TCONT slot or GTC_TCG_NO_SLOT), added while there is room; NULL = full */
static struct gtc_tcg_rec *gtc_tcg_rec_get(struct gtc_tcg *t, const uint32_t alloc, const uint32_t slot)
{
	uint32_t i;

	for (i = 0; i < t->n_rec; i++)
		if (t->rec[i].alloc == alloc)
			return &t->rec[i];
	if (t->n_rec >= GTC_TCG_IDS)
		return NULL;
	t->rec[t->n_rec].alloc = alloc;
	t->rec[t->n_rec].slot = slot;
	return &t->rec[t->n_rec++];
}

void gtc_ll_tcont_grant_view(struct seq_file *s)
{
	struct gtc_tcg *t;
	struct gtc_tcg_rec *r;
	uint32_t n, i, rh, rl, sstart, sstop, used = 0, changed = 0;
	uint32_t nonzero = 0, torn = 0, invalid = 0, repeat = 0, dropped = 0;
	ktime_t t0, t1;

	if (gtc == NULL)
		return;
	t = IFXOS_MemAlloc(sizeof(*t));
	if (t == NULL) {
		seq_printf(s, "samples=0\n");
		return;
	}
	memset(t, 0, sizeof(*t));

	for (i = 0; i < GTC_TCG_N; i++) {
		t->tc0[i] = gtc_r32(upstr_gtc_tcont[i]);
		if (t->tc0[i] & GTC_TCONT_USED) {
			used |= 1U << i;
			(void)gtc_tcg_rec_get(t, t->tc0[i] & GTC_TCONT_ALLOCID_MASK, i);
		}
	}

	t0 = ktime_get();
	for (n = 0; n < GTC_TCG_SAMPLES; n++) {
		if (n)
			usleep_range(GTC_TCG_SLEEP_MIN_US, GTC_TCG_SLEEP_MAX_US);
		for (i = 0; i < GTC_TCG_N; i++) {
			rh = gtc_r32(upstr_gtc_bwmaprh[i]);
			rl = gtc_r32(upstr_gtc_bwmaprl[i]);
			if (gtc_r32(upstr_gtc_bwmaprh[i]) != rh) {	/* a hardware update fell between the reads */
				torn++;
				continue;
			}
			if (rh == 0 && rl == 0)
				continue;
			nonzero++;
			if (n && rh == t->prh[i] && rl == t->prl[i])
				repeat++;
			t->prh[i] = rh;
			t->prl[i] = rl;
			sstart = (rl & GTC_BWMAPRL_SSTART_MASK) >> GTC_BWMAPRL_SSTART_OFFSET;
			sstop = (rl & GTC_BWMAPRL_SSTOP_MASK) >> GTC_BWMAPRL_SSTOP_OFFSET;
			if (sstop < sstart || sstop >= GTC_TCG_SSTOP_LIMIT) {
				invalid++;
				continue;
			}
			r = gtc_tcg_rec_get(t, (rh & GTC_BWMAPRH_ALLOCID_MASK) >> GTC_BWMAPRH_ALLOCID_OFFSET,
					    GTC_TCG_NO_SLOT);
			if (r == NULL) {
				dropped++;
				continue;
			}
			if (r->hits == 0) {	/* the first hit: no range yet */
				r->sstart_min = r->sstart_max = sstart;
				r->sstop_min = r->sstop_max = sstop;
			} else {
				if (sstart < r->sstart_min)
					r->sstart_min = sstart;
				if (sstart > r->sstart_max)
					r->sstart_max = sstart;
				if (sstop < r->sstop_min)
					r->sstop_min = sstop;
				if (sstop > r->sstop_max)
					r->sstop_max = sstop;
			}
			r->hits++;
			r->bytes += sstop - sstart + 1;
			r->idx_mask |= 1U << i;
			r->flags_or |= rh & GTC_BWMAPRH_FLAGS_MASK;
		}
	}
	t1 = ktime_get();

	for (i = 0; i < GTC_TCG_N; i++) {
		t->tc1[i] = gtc_r32(upstr_gtc_tcont[i]);
		if (t->tc1[i] != t->tc0[i])
			changed = 1;
	}

	seq_printf(s, "samples=%u\nwindow_ns=%llu\nentries_nonzero=%u\nentries_torn=%u\nentries_invalid=%u\n"
		   "entries_repeat=%u\nids_dropped=%u\ntcont_used=0x%08x\ntcont_changed=%u\nids=%u\n",
		   GTC_TCG_SAMPLES, (unsigned long long)ktime_to_ns(ktime_sub(t1, t0)), nonzero, torn, invalid,
		   repeat, dropped, used, changed, t->n_rec);
	for (i = 0; i < t->n_rec; i++) {
		r = &t->rec[i];
		seq_printf(s, "alloc=%u slot=%u omcc=%u hits=%u bytes=%u bytes_per_s=%llu idx_mask=0x%08x flags_or=0x%03x",
			   r->alloc, r->slot, r->slot == GTC_TCG_N - 1 ? 1U : 0U, r->hits, r->bytes,
			   (unsigned long long)r->bytes * GTC_TCG_BPS_MUL, r->idx_mask, r->flags_or);
		if (r->hits)	/* a record seen only in GTC_TCONT has no range */
			seq_printf(s, " sstart_min=%u sstart_max=%u sstop_min=%u sstop_max=%u",
				   r->sstart_min, r->sstart_max, r->sstop_min, r->sstop_max);
		seq_printf(s, "\n");
	}
	IFXOS_MemFree(t);
}

#endif

/*! @} */

/*! @} */
