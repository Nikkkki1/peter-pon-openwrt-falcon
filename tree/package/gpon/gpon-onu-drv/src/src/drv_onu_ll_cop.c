/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_gpe_tables.h"
#include "drv_onu_tse_config.h"
#include "drv_onu_tse.h"
#include "drv_onu_ethertypes.h"
#include "drv_onu_gpe_tables_api.h"
/* the default-off COP trace ring */
#include <linux/vmalloc.h>
#include <linux/seq_file.h>
#include <linux/jiffies.h>
#include <linux/moduleparam.h>
#include <gpon_island.h>

/* =============================================================================
 * Global
 * ========================================================================== */
extern onu_lock_t cop_lock;

/* macro function used for message length alignment */
#define cop_round_up(x) (((x)+1) & ~1)

static const uint32_t port[3] = { 0, ONU_LINK0_SIZE/4, (2*ONU_LINK0_SIZE)/4};

#ifdef INCLUDE_COP_DEBUG
/* helper variable for COP code RAM during trace mode */
uint16_t code_ram[ONU_GPE_NUMBER_OF_COP][256];
#endif
/* COP timestamp value */
uint8_t timestamp_now = 0;
/* microcode version string container for dump functions */
char mc_version_string[ONU_GPE_NUMBER_OF_COP][256];
/* COP interface container for tool chain loader */
tse_interface_t tse_interface[ONU_GPE_COP_LABEL_MAX];
/* mapping structure for all COP microcode labels */
labelmapping_t labelmapping[ONU_GPE_ALL_COP_LABEL_MAX];

#ifdef INCLUDE_COP_DEBUG
/* synchronization flag during COP trace mode */
static uint32_t block_debug_read = 0;
/* control for COP debug mode */
uint32_t cop_debugmode[ONU_GPE_NUMBER_OF_COP];
/* strings for dump functions */
static const char *cop_str[32] = {
	"[TSE0] ",
	"[TSE1] ",
	"[TSE2] ",
	"[TSE3] ",
	"[TSE4] ",
	"[TSE5] ",
	"[?] ",
	"[?] ",

	"[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ",
	"[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ",
	"[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[TBM ] ","[LOOP] "
};
#endif

uint32_t onu_gpe_cop_entrysize[] = {
	32,
	64,
	128,
	256
};

uint32_t onu_gpe_cop_keysize[] = {
	0,
	16,
	32,
	64,
	96,
	128,
	144,
	160
};

uint32_t cop_table_size_get(uint32_t cop_id, uint32_t table_id)
{
	uint32_t global_id;

	global_id = cop_id*8 + table_id;

	/* This function is used to get the maximum message length, but
	 * HASH table sizes can not be derived directly from configuration
	 * structure, because table size is larger than configuration.
	 *
	 * A message for HASH tables need size of entry and key length!
	 * */
	if (cop_tbl_cfg[global_id].type == ONU_GPE_COP_HASH)
		return ((cop_tbl_cfg[global_id].entry_width +
				 cop_tbl_cfg[global_id].key_len) / 8) / 4;
	else
		return (cop_tbl_cfg[global_id].entry_width / 8) / 4;
}

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_GPE_INTERNAL
   @{
*/

/* =============================================================================
 * Initialization and Configuration
 * ========================================================================== */
enum cop_errorcode cop_code_set(struct onu_device *p_dev)
{
	struct onu_control *ctrl = p_dev->ctrl;
	tse_loader_t loader;
	uint16_t cop_id;
	uint32_t label_idx;
	char names_buffer[ONU_GPE_COP_NAMES_BUF_SIZE];

	/* handle structure of images for COP loader */
	const char* tse_images[ONU_GPE_NUMBER_OF_COPWMC] = {
			"tse0.bin",
			"tse1.bin",
			"tse2.bin",
			"tse3.bin",
			"tse4.bin",
			"tse5.bin"
	};

	/* initialize COP loader interface structure */
	for (label_idx = 0; label_idx < ONU_GPE_COP_LABEL_MAX; label_idx++) {
		tse_interface[label_idx].id = 0;
		tse_interface[label_idx].addr = 0;
		tse_interface[label_idx].name = names_buffer;
	}

	/* initialize mapping interface structure */
	for (label_idx = 0; label_idx < ONU_GPE_ALL_COP_LABEL_MAX; label_idx++) {
		labelmapping[label_idx].cop_id = 0;
		labelmapping[label_idx].func_addr = 0;
		labelmapping[label_idx].label_name[0] = '\0';
		labelmapping[label_idx].tag = 0;
	}

	/* activate clock */
	sys_gpe_hw_activate_or_reboot(	SYS_GPE_ACT_COP7_SET |
					SYS_GPE_ACT_COP6_SET |
					SYS_GPE_ACT_COP5_SET |
					SYS_GPE_ACT_COP4_SET |
					SYS_GPE_ACT_COP3_SET |
					SYS_GPE_ACT_COP2_SET |
					SYS_GPE_ACT_COP1_SET |
					SYS_GPE_ACT_COP0_SET);

	for (cop_id = 0; cop_id < ONU_GPE_NUMBER_OF_COPWMC; cop_id++) {

		if (onu_microcode_load(ctrl, tse_images[cop_id]) != 0)
			return (enum cop_errorcode)ONU_STATUS_FW_LOAD_ERR;

		/* initialize the COP loader structure */
		loader.tse = cop_id;
		loader.pbuffer = mc_version_string[cop_id];
		loader.NamesBufLen = sizeof(names_buffer);
		loader.names_buffer = &names_buffer[0];
		loader.BufLen = sizeof(names_buffer);
		loader.image = (char *)&ctrl->cop_microcode_bin[0];
		loader.image_len = ctrl->cop_microcode_len;
		loader.tse_if = &(tse_interface[0]);
		loader.data_init = 0;
		label_idx = 0;
		if (tse_load(&loader) > 0)
			return COP_INIT_ERR;

#ifdef ONU_COP_USE_COP_LOADER_RAM_INIT
		if (!loader.data_init)
			return COP_INIT_ERR;
#endif

		/* map the physical address of microcode function pointers to
		   logical IDs */
    while (label_idx < ONU_GPE_COP_LABEL_MAX &&
           tse_interface[label_idx].id != 0) {
      const uint16_t _lid = tse_interface[label_idx].id;

      if (_lid >= ONU_GPE_ALL_COP_LABEL_MAX) {
        label_idx++;
        continue;
      }

      labelmapping[_lid].cop_id = cop_id;
      labelmapping[_lid].func_addr = tse_interface[label_idx].addr >> 1;
      strcpy(labelmapping[_lid].label_name, tse_interface[label_idx].name);

      label_idx++;
    }
	}

	labelmapping[1].tag  = 2;  labelmapping[3].tag  = 2;  labelmapping[4].tag  = 2;
	labelmapping[5].tag  = 2;  labelmapping[6].tag  = 2;  labelmapping[7].tag  = 2;
	labelmapping[12].tag = 2;  labelmapping[15].tag = 2;  labelmapping[16].tag = 2;
	labelmapping[19].tag = 2;  labelmapping[20].tag = 2;  labelmapping[21].tag = 2;
	labelmapping[22].tag = 2;  labelmapping[23].tag = 2;  labelmapping[24].tag = 2;
	labelmapping[2].tag  = 4;  labelmapping[8].tag  = 4;  labelmapping[10].tag = 4;
	labelmapping[13].tag = 4;  labelmapping[14].tag = 4;  labelmapping[25].tag = 4;
	labelmapping[9].tag  = 6;

	return COP_STATUS_OK;
}

/** cop_cfg_set Hardware Programming Details
   Each of the hardware accelerators (coprocessors) is configured individually.
*/
enum cop_errorcode cop_cfg_set(void)
{
	enum cop_errorcode errorcode;
	enum onu_errorcode onuerrorcode;
	struct gpe_table_entry 	entry;
	struct gpe_ext_vlan_custom extvlancustom;
	uint16_t cop_id;
	uint32_t index;

	entry.id = 0; /* Table 0 accesses the register table */
	for (cop_id = 0; cop_id < ONU_GPE_NUMBER_OF_COPWMC; cop_id++) {
#ifdef INCLUDE_COP_DEBUG
		cop_debugmode[cop_id] = 0;
#endif

		entry.index = (uintptr_t)COPLINK_COP_GLOBAL2;
		entry.instance = (uint8_t)cop_id;
		entry.data.message.data[0] = TID_CPU32 << 16;

		/* set the TRACE_ID for debugging mode */
		errorcode = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);

		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;

		if (is_falcon_chip_a2x()) {
			entry.index = (uintptr_t)COPLINK_COP_GLOBAL5;
			entry.instance = (uint8_t)cop_id;
			entry.data.message.data[0] = 0xf1000003;

			/* disable compatibility mode */
			errorcode = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);

			if (errorcode != COP_STATUS_SUCCESS)
				return errorcode;
		}
	}

	/*
	 * 2nd part
	 * DRAM initialization:
	 *
	 * ARRAY,VARRAY, HASHES: initialize everything to zero
	 * LIST: only valid bit to zero, and only end bit to 1 in every entry
	 * LLIST: everything to zero, but create linked list, last entry has
	 * end=1,
	 * 		  start of list into AUX field
	 */

	errorcode = cop_table_init(0, COP_TABLE_CFG_SIZE);
	if (errorcode != COP_STATUS_SUCCESS)
		return errorcode;

	for (index = 0;
		index < cop_tbl_cfg[ONU_GPE_LEARNING_LIMITATION_TABLE_ID].size;
		index++) {

		entry.id	= (ONU_GPE_LEARNING_LIMITATION_TABLE_ID % 8);
		entry.index	= index;
		entry.instance	= ONU_GPE_LEARNING_LIMITATION_TABLE_COP_ID;

		entry.data.message.data[0] = 0xFFFF0000;

		errorcode = cop_table_entry_write(&entry, LINKC1_WRITE);

		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;
	}

	/* Set ExtVLAN custom match parameters according to G988.4 */
	memset(&extvlancustom, 0, sizeof(extvlancustom));
	extvlancustom.defrule = 1;
	extvlancustom.tpid = ONU_ETHERTYPE_CVLAN;
	extvlancustom.ety1 = ONU_ETHERTYPE_IPV4;
	extvlancustom.ety2 = ONU_ETHERTYPE_PPPOE_DISC;
	extvlancustom.ety3 = ONU_ETHERTYPE_ARP;
	extvlancustom.ety4 = ONU_ETHERTYPE_IPV6;
	/* extvlancustom.ety5 = 0; */
	onuerrorcode = gpe_ext_vlan_custom_set(NULL, &extvlancustom);
	if (onuerrorcode != ONU_STATUS_OK)
		return COP_STATUS_ERR;

	return COP_STATUS_OK;
}

#ifdef INCLUDE_COP_DEBUG
enum cop_errorcode cop_debug_set(const uint8_t cop_id,
				 uint32_t const trace_enable)
{
	struct gpe_table_entry 	entry;
	enum cop_errorcode errorcode;
	enum onu_errorcode ret;
	uint32_t cnt, data, code_ram_size;
	uint16_t instr;

	/* do not set debug trace twice, HW gets messed up */
	if (trace_enable == true && cop_debugmode[cop_id] == true) {
		block_debug_read = 0;
		return COP_STATUS_OK;
	}

	/* if debugging trace mode is switched on, read out CRAM,
	 * during debug trace mode CRAM access is not possible any more
	 */
	if (trace_enable == true && cop_debugmode[cop_id] == false) {

		entry.instance 	= cop_id;
		entry.index 	= (uintptr_t)COPLINK_COP_GLOBAL1;
		/* do not analyze return value */
		ret		= (enum onu_errorcode)cop_table0_read(&entry);
		data		= entry.data.message.data[0];

		code_ram_size	= (data>>16) & 0xff;

		/* Read COP code memory */
		for (cnt = 0; cnt < code_ram_size; cnt++) {
			entry.index  = (uintptr_t)COPLINK_COP_CRAM + cnt;
			/* do not analyze return value */
			ret	     = (enum onu_errorcode)cop_table0_read(&entry);
			instr        = entry.data.message.data[0] & 0xffff;
			code_ram[cop_id][cnt] = instr;
		}
	}

	/* Declare global registers */
	entry.id	= 0;
	entry.instance 	= cop_id;
	entry.index	= (uintptr_t)COPLINK_COP_GLOBAL2;
	entry.data.message.data[0] = (TID_CPU32 << 16) | trace_enable;

	/* Activate the debug trace mode */
	block_debug_read = true;
	errorcode = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);
	cop_debugmode[cop_id] = trace_enable;

	if (errorcode != COP_STATUS_SUCCESS)
		return errorcode;

	cop_debug_step(1 << cop_id);

	return COP_STATUS_OK;
}
#endif

#ifdef INCLUDE_COP_DEBUG
uint32_t cop_debug_get(const uint8_t cop_id)
{
	return cop_debugmode[cop_id];
}
#endif

#ifdef INCLUDE_COP_DEBUG
void cop_debug_step(const uint32_t cop_id)
{
	pctrl_w32(cop_id, tsestep);
}
#endif

/* The cop_init function is used to initialize the COP hardware.
 * This function should never be called during runtime.
 *
 * It initializes the COP microcode, COP configuration and DRAM.
 */
static uint32_t cop_hw_version[6];

enum cop_errorcode cop_init(struct onu_device *p_dev)
{
	enum cop_errorcode errorcode;
	struct onu_control *ctrl = p_dev->ctrl;

	errorcode = cop_code_set(p_dev);

	if (errorcode == COP_STATUS_OK) {
		struct gpe_table_entry entry;
		uint32_t i;

		memset(&entry, 0, sizeof(entry));
		for (i = 0; i < 6; i++) {
			entry.id = 0;
			entry.instance = i;
			entry.index = (uintptr_t)COPLINK_COP_GLOBAL1;
			(void)cop_table0_read(&entry);
			cop_hw_version[i] = entry.data.message.data[0] >> 28;
			ONU_DEBUG_MSG("[TSE:%1d] HW-Version: %2d", (int)i,
				      (int)cop_hw_version[i]);
		}

		errorcode = cop_cfg_set();
	}

	if (is_falcon_chip_a2x()) {
		/* GPONC-178 Mgmt for LIST type */
		memset(&ctrl->cop_list_info, 0xFF, 8 * 16 * sizeof(uint32_t));
	}

	return errorcode;
}

static enum cop_errorcode cop_table_rows_init(const uint32_t table_id)
{
	struct gpe_table_entry entry;
	const uint32_t type = cop_tbl_cfg[table_id].type;
	const uint32_t words = cop_tbl_cfg[table_id].entry_width >> 5;
	const uint32_t rows = cop_tbl_cfg[table_id].size;
	uint32_t next = cop_tbl_cfg[table_id].base + words;
	enum cop_errorcode errorcode = COP_STATUS_OK;	/* 4f564: rows == 0 returns 0 */
	uint32_t row;

	memset(&entry.data, 0, words * 4);			/* 4f53c */
	entry.hashdata.message.data[0] = 0;

	if (type == ONU_GPE_COP_UNDEF)				/* 4f548 */
		return COP_STATUS_SUCCESS;

	for (row = 0; row != rows; row++) {
		entry.index	= row;
		entry.id	= table_id & 7;
		entry.instance	= (table_id >> 3) & 0xFF;
		if (type == ONU_GPE_COP_LLIST) {
			entry.data.message.data[words - 1] =
				(row == rows - 1) ? 0x40000000U : (next << 16);
		} else if (type == ONU_GPE_COP_BITVECT) {
			return COP_STATUS_ERR;			/* 4f590, 0x10 */
		}
		errorcode = cop_table_entry_write(&entry, LINKC1_WRITE);
		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;
		next += words;
	}

	return errorcode;
}

__attribute__((__noipa__))
enum cop_errorcode cop_table_init(uint32_t from_table_id, uint32_t to_table_id)
{
	enum cop_errorcode errorcode;
	struct gpe_table_entry 	entry;
	uint16_t table_id;
	uint32_t index;
	uint32_t cfg_mismatch = 0;

	if (from_table_id > to_table_id ||
	    from_table_id >= COP_TABLE_CFG_SIZE ||
	    to_table_id > COP_TABLE_CFG_SIZE)
		return COP_INIT_ERR;

	if (from_table_id == to_table_id)
		to_table_id = from_table_id+1;

	for (table_id = from_table_id; table_id < to_table_id; table_id++) {

		/* do not overwrite COP internal tables, software would try to
		   access them */
		if (cop_tbl_cfg[table_id].type != ONU_GPE_COP_UNDEF) {
			index = (table_id % 8) * 0x4;
			entry.index	= index + 1;
			entry.instance = table_id / 8;
			cop_table0_read(&entry);

			{
				const uint32_t mc_size =
				 (entry.data.message.data[0] & COP_TABLE11_SIZE_MASK) >>
								COP_TABLE11_SIZE_OFFSET;
				const uint32_t mc_base =
				 (entry.data.message.data[0] & COP_TABLE11_BASE_MASK) >>
								COP_TABLE11_BASE_OFFSET;
				const uint32_t tse = table_id / 8, tno = table_id % 8;

				if (cop_tbl_cfg[table_id].type == ONU_GPE_COP_LLIST) {
					struct gpe_table_entry arm;

					memset(&arm, 0, sizeof(arm));
					arm.instance = table_id / 8;
					arm.index = index + 2;
					arm.data.message.data[0] = mc_base | 0x80000000U;
					cop_table_entry_write(&arm, ONU_GPE_COP_TABLE0W);
				}

				if (cop_tbl_cfg[table_id].size != mc_size) {
					ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
						      tse, tno, "size",
						      cop_tbl_cfg[table_id].size, mc_size);
					cfg_mismatch |= 0x10;
				}
				if (cop_tbl_cfg[table_id].base != mc_base) {
					ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
						      tse, tno, "base",
						      cop_tbl_cfg[table_id].base, mc_base);
					cfg_mismatch |= 0x10;
				}
			}

			entry.index	= index;
			entry.instance = table_id / 8;
			cop_table0_read(&entry);

			{
				const uint32_t mc_type =
				 (entry.data.message.data[0] & COP_TABLE10_TYPE_MASK) >>
								COP_TABLE10_TYPE_OFFSET;
				const uint32_t mc_entry = onu_gpe_cop_entrysize[
				   (entry.data.message.data[0] &
				      COP_TABLE10_ENTRY_SIZE_MASK) >>
					 COP_TABLE10_ENTRY_SIZE_OFFSET];
				const uint32_t mc_key = onu_gpe_cop_keysize[
				   (entry.data.message.data[0] &
				      COP_TABLE10_KEY_SIZE_MASK) >>
					 COP_TABLE10_KEY_SIZE_OFFSET];
				const uint32_t tse = table_id / 8, tno = table_id % 8;

				if (cop_tbl_cfg[table_id].type != mc_type) {
					ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
						      tse, table_id & 0xf, "type",
						      cop_tbl_cfg[table_id].type, mc_type);
					cfg_mismatch |= 0x10;
				}
				if (cop_tbl_cfg[table_id].type != ONU_GPE_COP_HASH ||
				    is_falcon_chip_a2x()) {
					if (cop_tbl_cfg[table_id].entry_width != mc_entry) {
						ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
							      tse, tno, "entry",
							      cop_tbl_cfg[table_id].entry_width, mc_entry);
						cfg_mismatch |= 0x10;
					}
					if (cop_tbl_cfg[table_id].key_len != mc_key) {
						ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
							      tse, tno, "key",
							      cop_tbl_cfg[table_id].key_len, mc_key);
						cfg_mismatch |= 0x10;
					}
				}
			}
		}
	}

	if (cfg_mismatch != 0) {
		ONU_DEBUG_ERR("Failed to initialize COP tables!");
		return COP_STATUS_TABLE_CFG_MISMATCH;
	}

	for (table_id = from_table_id; table_id < to_table_id; table_id++) {
		errorcode = cop_table_rows_init(table_id);
		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;
	}

	return COP_STATUS_SUCCESS;
}

/* =============================================================================
 * Level 1 - Physical
 * ========================================================================== */
enum cop_errorcode cop_table0_read(struct gpe_table_entry *entry)
{
	enum cop_errorcode errorcode;
	uint32_t in = entry->id;

	entry->id = 0;

	errorcode = cop_table_entry_read(entry, ONU_GPE_COP_TABLE0R);

	entry->id = in;

	/* FIXME: why not returning errorcode?? */
	return COP_STATUS_OK;
}

/** The cop_message_send function is used to send data from
 *  software via the LINK2 interface to the COP hardware.
 */
#define COP_TRACE_RING_N	1000U
struct cop_trace_entry {
	uint32_t tick;					/* jiffies at capture */
	uint32_t seq;					/* monotonic message number */
	uint8_t  dir;					/* 0 = send, 1 = receive */
	uint8_t  req_len;
	uint8_t  resp_len;
	uint8_t  format;
	uint32_t command[ONU_GPE_COP_CMDSIZE_MAX];	/* 2 words */
	uint32_t data[ONU_GPE_COP_DATASIZE_MAX];	/* 10 words */
};
static struct cop_trace_entry *cop_trace_ring;		/* NULL until first enabled */
static uint32_t cop_trace_head;				/* next slot to write */
static uint32_t cop_trace_count;			/* total messages seen (monotonic) */
bool cop_trace_on;					/* the cop_trace module parameter */

/* Append one COP message. Straight-line, no sleep, no lock: on the CPU0 island it cannot interleave
   with the /proc reader (which only runs when a COP op has yielded), so a diagnostic snapshot is at
   worst slightly stale, never torn. The `on && ring` test makes the OFF path a single branch and is
   also the enable/alloc race guard (cop_trace_apply publishes the ring BEFORE the flag). */
static void cop_trace_record(const struct cop_message *message, uint8_t dir)
{
	struct cop_trace_entry *e;

	if (!cop_trace_on || cop_trace_ring == NULL)
		return;

	e = &cop_trace_ring[cop_trace_head];
	e->tick     = (uint32_t) jiffies;
	e->seq      = cop_trace_count;
	e->dir      = dir;
	e->req_len  = message->request_length;
	e->resp_len = message->response_length;
	e->format   = (uint8_t) message->format;
	memcpy(e->command, message->command, sizeof(e->command));
	memcpy(e->data, message->data, sizeof(e->data));

	cop_trace_head = (cop_trace_head + 1U) % COP_TRACE_RING_N;
	cop_trace_count++;
}

enum cop_errorcode cop_message_send(const struct cop_message *message)
{
	uint32_t i, tmp;
#ifdef ONU_COP_DEBUG_LL
	uint32_t cop_id, cmd;
#endif

	if (message->request_length >
	    (message->format == COP_FRM_FORMAT1 ? 10 : 12))
		return COP_STATUS_ERR;

	/* wait for number of 64 bit words */
	i=0;
	do {
		tmp = link_r32_table(len, port[2]) & LINK_LEN_LENX_MASK;
		if (i >= LINK_TIMEOUT) {
			ONU_DEBUG_ERR(LINK2
				"tx FIFO access timeout, FIFO is full (%u), "
				"(cop_id=%u table_id=%u, index=%u)",
				tmp,
				(message->command[0] >> ONU_GPE_COP_COPID_POS) &
							 ONU_GPE_COP_COPID_MSK,
				(message->command[0] >> ONU_GPE_COP_TABLE_POS) &
							 ONU_GPE_COP_TABLE_MSK,
				(message->command[0] >> ONU_GPE_COP_INDEX_POS) &
							 ONU_GPE_COP_INDEX_MSK);
			return COP_STATUS_TIMEOUT;
		}
		i++;
	} while (tmp < message->request_length/2U);

#ifdef ONU_COP_DEBUG_LL
	cop_id = (message->command[0] >> ONU_GPE_COP_COPID_POS) &
							ONU_GPE_COP_COPID_MSK;
	cmd    = (message->command[0] >> ONU_GPE_COP_CMD_POS) &
							ONU_GPE_COP_CMD_MSK;
#endif

	{
		const uint32_t off = (message->format == COP_FRM_FORMAT1) ? 1 : 0;
		const uint32_t rlen = message->request_length;

		for (i = 0; i < rlen; i += 2) {
			uint32_t d0, d1;

			if (i == 0) {
				d0 = off ? message->data[0] : message->command[1];
				d1 = message->command[0];
				link_w32_table(rlen == 2 ?
					       (LINK_CTRL_BMX | LINK_CTRL_SOP | LINK_CTRL_EOP) :
					       (LINK_CTRL_BMX | LINK_CTRL_SOP),
					       ctrl, port[2]);
			} else {
				d0 = message->data[off + i - 2];
				d1 = message->data[off + i - 1];
				if (i == rlen - 2)
					link_w32_table(LINK_CTRL_BMX | LINK_CTRL_EOP,
						       ctrl, port[2]);
			}
			link_w32_table(d0, data0, port[2]);
			link_w32_table(d1, data1, port[2]);
		}
	}

#ifdef ONU_COP_DEBUG_LL
	if (cop_debug_get(cop_id) &&
				((cmd & ONU_GPE_COP_EXEC) == ONU_GPE_COP_EXEC))
		cop_debug_step(1 << cop_id);
	/*else if (cop_debug_get(cop_id)) {
		block_debug_read = 0;
	}*/
#endif

	cop_trace_record(message, 0);
	return COP_STATUS_OK;
}

STATIC enum cop_errorcode cop_rx_message(uint32_t *buf, uint8_t *out_len)
{
	uint32_t i = 0, pos = 0, v;

	do {
		v = link_r32_table(len, port[2]);
		if (i >= LINK_TIMEOUT) {
			ONU_DEBUG_MSG(LINK2 "bail out in receive...");
			return COP_STATUS_TIMEOUT;
		}
		i++;
	} while (((v & LINK_LEN_PACR_MASK) >> LINK_LEN_PACR_OFFSET) == 0);

	if (link_fifo_read(2, &pos, ONU_GPE_COP_DATASIZE_MAX, buf) != 0) {
		ONU_DEBUG_ERR(LINK2 "FIFO read failed");
		return COP_STATUS_ERR;
	}

	*out_len = (uint8_t)pos;
	return COP_STATUS_OK;
}

enum cop_errorcode cop_message_receive(struct cop_message *message)
{
	uint32_t rx[ONU_GPE_COP_DATASIZE_MAX];
	uint32_t i, n, cop_id, retries = 0;
	uint8_t len;
	enum cop_errorcode ret;

	for (;;) {
		ret = cop_rx_message(rx, &len);
		if (ret != COP_STATUS_OK)
			return ret;

		cop_id = (rx[1] >> ONU_GPE_COP_COPID_POS) &
						ONU_GPE_COP_COPID_MSK;
		if (((rx[1] >> ONU_GPE_COP_TID_POS) & ONU_GPE_COP_TID_MSK) !=
								TID_CPU32)
			break;

		/* a 0x7e TRACE record: print it, let the stepped COP run on, fetch the next frame.
		   The pctrl write is the load-bearing half -- without it the COP waits forever. */
#ifdef INCLUDE_COP_DEBUG
		cop_debug_trace_print(rx);
#endif
		pctrl_w32(1 << cop_id, tsestep);

		if (++retries >= LINK_TIMEOUT)
			return COP_STATUS_TIMEOUT;
	}

	if (len < 2) {
		ONU_DEBUG_ERR(LINK2 "wrong packet length %u", len);
		return COP_STATUS_ERR;
	}
	if (len >= 11) {
		len = 10;
		n = 8;
	} else {
		n = len - 2;
	}

	message->response_length = len;
	message->command[0] = rx[1];
	if (len == 2) {
		message->data[0] = rx[0];
	} else {
		message->command[1] = rx[0];
		for (i = 0; i < n; i += 2) {
			message->data[i + 0] = rx[2 + i];
			message->data[i + 1] = rx[3 + i];
		}
	}

#ifdef INCLUDE_COP_DEBUG
	if (cop_debug_get(cop_id) == 1) {
		if (block_debug_read) {
			block_debug_read = 0;
		} else {
			pctrl_w32(1 << cop_id, tsestep);
			ret = cop_rx_message(rx, &len);
			if (ret != COP_STATUS_OK)
				return ret;
			if (((rx[1] >> ONU_GPE_COP_TID_POS) &
						ONU_GPE_COP_TID_MSK) != TID_CPU32)
				return COP_STATUS_ERR;
			cop_debug_trace_print(rx);
		}
	}
#endif

	cop_trace_record(message, 1);
	return COP_STATUS_OK;
}

void cop_trace_proc_dump(struct seq_file *s)
{
	uint32_t total, head, n, i, idx, j;

	if (cop_trace_ring == NULL) {
		seq_printf(s, "cop_trace: off (no ring allocated); set the cop_trace module parameter to 1\n");
		return;
	}
	total = cop_trace_count;
	head  = cop_trace_head;
	n = (total < COP_TRACE_RING_N) ? total : COP_TRACE_RING_N;
	seq_printf(s, "cop_trace: %s, %u message(s) total, showing %u (ring %u)\n",
		   cop_trace_on ? "on" : "off (frozen)", total, n, COP_TRACE_RING_N);
	for (i = 0; i < n; i++) {
		const struct cop_trace_entry *e;

		idx = (total < COP_TRACE_RING_N) ? i : (head + i) % COP_TRACE_RING_N;
		e = &cop_trace_ring[idx];
		seq_printf(s, "%u %c tick=%u req=%u resp=%u fmt=%u cmd=",
			   e->seq, e->dir ? 'R' : 'S', e->tick, e->req_len, e->resp_len, e->format);
		for (j = 0; j < ONU_GPE_COP_CMDSIZE_MAX; j++)
			seq_printf(s, "%08x%s", e->command[j],
				   (j + 1 < ONU_GPE_COP_CMDSIZE_MAX) ? ":" : " data=");
		for (j = 0; j < ONU_GPE_COP_DATASIZE_MAX; j++)
			seq_printf(s, "%08x%s", e->data[j],
				   (j + 1 < ONU_GPE_COP_DATASIZE_MAX) ? ":" : "\n");
	}
}

/* Allocate the ring on the first enable and never free it while loaded (freed in onu_exit for reload
   safety); disable just stops recording (keeps the RAM, so a later re-enable has no writer-vs-vfree
   race). Runs on the CPU0 island via gpon_island_call. */
static long cop_trace_apply(void *arg)
{
	bool on = *(bool *)arg;

	if (on && cop_trace_ring == NULL) {
		cop_trace_ring = vmalloc(sizeof(*cop_trace_ring) * COP_TRACE_RING_N);
		if (cop_trace_ring == NULL)
			return -ENOMEM;
		cop_trace_head = 0;
		cop_trace_count = 0;
	}
	cop_trace_on = on && (cop_trace_ring != NULL);
	return 0;
}

void cop_trace_cleanup(void)
{
	cop_trace_on = false;
	if (cop_trace_ring != NULL) {
		vfree(cop_trace_ring);
		cop_trace_ring = NULL;
	}
}

static int cop_trace_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int r = kstrtobool(val, &on);

	if (r)
		return r;
	return (int) gpon_island_call(cop_trace_apply, &on, "onu cop_trace");
}

static int cop_trace_get(char *buf, const struct kernel_param *kp)
{
	return sysfs_emit(buf, "%u\n", cop_trace_on ? 1U : 0U);
}

static const struct kernel_param_ops cop_trace_ops = {
	.set = cop_trace_set,
	.get = cop_trace_get,
};
module_param_cb(cop_trace, &cop_trace_ops, NULL, 0644);
MODULE_PARM_DESC(cop_trace,
	"COP/PE message trace ring for fault reports: 0 (default, no RAM) or 1 (~59 KB, a copy per COP message); read /proc/driver/onu/cop_trace");

#ifdef INCLUDE_COP_DEBUG
/** The cop_poll_debug_receive function is used to poll debug data from
 *  the COP hardware via the LINK2 interface for the software.
 */
void cop_debug_server(const uint32_t stepcnt, const uint32_t cop_mask)
{
	uint32_t i, len, msglen, thread_id, pc, cop_id, eop, loopcnt, table_id,
		 index, cnt, data[10];
	char opcode[256];


	for (cnt = 1; cnt <= stepcnt; cnt++) {
		/* wait for any packet */
		msglen=0;
		do {
			/* wait for data */
			loopcnt = 0;
			do {
				len = link_r32_table(len, port[2]);
				if (loopcnt >= LINK_TIMEOUT) {
					ONU_DEBUG_MSG(LINK2
						      "bail out in receive...");
					return;
				}
				loopcnt++;

			} while (((len & LINK_LEN_LENR_MASK)
						>> LINK_LEN_LENR_OFFSET) < 1);

			/* check for last data */
			eop = (link_r32_table(ctrl, port[2]) & LINK_CTRL_EOP) != 0;

			if (msglen + 2 <= ARRAY_SIZE(data)) {
				data[msglen+0] = link_r32_table(data0, port[2]);
				data[msglen+1] = link_r32_table(data1, port[2]);
				msglen+=2;
			} else {
				(void)link_r32_table(data0, port[2]);
				(void)link_r32_table(data1, port[2]);
			}
		} while (eop==0); /* more data */

		cop_id    = ((data[1] >> ONU_GPE_COP_COPID_POS) &
							ONU_GPE_COP_COPID_MSK);
		thread_id = ((data[1] >> ONU_GPE_COP_TID_POS) &
							ONU_GPE_COP_TID_MSK);

		if (thread_id == TID_CPU32) {

			pc = ((data[0] >> ONU_GPE_COP_DBGPC_POS) &
							ONU_GPE_COP_DBGPC_MSK);

			if (cop_id >= ONU_GPE_NUMBER_OF_COP)
				continue;

			cop_debug_disassembly(code_ram[cop_id][pc], opcode,
					      sizeof(opcode));

			ONU_DEBUG_MSG(
					"%s COP:   %1d  TID:  0x%2x",
					cop_str[cop_id],
					cop_id,
					thread_id
					);

			ONU_DEBUG_MSG("%s PC:    %03x      %04x  %s", cop_str[cop_id], pc, code_ram[cop_id][pc & 0xFF], opcode);
			ONU_DEBUG_MSG(
					"%s TABLE: %3d  PREV: %3d   RES1: %1d   OFF:  %1d",
					cop_str[cop_id],
					((data[1] >> ONU_GPE_COP_TABLE_POS) & ONU_GPE_COP_TABLE_MSK),
					((data[0] >> ONU_GPE_COP_DBGPREV_POS) & ONU_GPE_COP_DBGPREV_MSK),
					((data[1] >> ONU_GPE_COP_RESULT_POS) & ONU_GPE_COP_RESULT_MSK),
					((data[1] >> ONU_GPE_COP_DBGOFF_POS) & ONU_GPE_COP_DBGOFF_MSK)
					);

			ONU_DEBUG_MSG(
					"%s INDEX: %3d  NEXT: %3d   RES2: %1d   ERR:  %1d",
					cop_str[cop_id],
					((data[1] >> ONU_GPE_COP_INDEX_POS) & ONU_GPE_COP_INDEX_MSK),
					((data[0] >> ONU_GPE_COP_DBGNEXT_POS) & ONU_GPE_COP_DBGNEXT_MSK),
					((data[0] >> ONU_GPE_COP_DBGRES2_POS) & ONU_GPE_COP_DBGRES2_MSK),
					((data[0] >> ONU_GPE_COP_DBGERR_POS) & ONU_GPE_COP_DBGERR_MSK)
			);

			ONU_DEBUG_MSG("%s DATA:  %08x.%08x.%08x.%08x.%08x.%08x.%08x.%08x",
					cop_str[cop_id],
					data[9], data[8], data[7], data[6], data[5], data[4], data[3], data[2]);

			ONU_DEBUG_MSG("");

			cop_debug_step(1 << cop_id);
		} else if (thread_id == TID_CPU31) {
			/** ASCII print for PE should be placed here if required */
		} else {

			if ((cop_id > 0 && cop_id <= 5) && (cop_id & cop_mask)) {
				table_id = ((data[1] >> ONU_GPE_COP_TABLE_POS) &
						ONU_GPE_COP_TABLE_MSK);
				index = ((data[1] >> ONU_GPE_COP_INDEX_POS) &
						ONU_GPE_COP_INDEX_MSK);

				ONU_DEBUG_MSG(LINK2
					"rec     %08x (cop_id=%d table_id=%d, "
					"index=%d, error=%d, result=%d)",
					   data[1], cop_id, table_id, index,
					   (data[1] >> ONU_GPE_COP_ERR_POS) &
							    ONU_GPE_COP_ERR_MSK,
					   (data[1] >> ONU_GPE_COP_RESULT_POS) &
							ONU_GPE_COP_RESULT_MSK);
				ONU_DEBUG_MSG(LINK2 "rec     %08x ", data[0]);

				/* other words */
				for (i=2; i < msglen; i+=2) {
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+0]);
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+1]);
				}
			} else { /* TBM or other COP */
				for (i=0; i < msglen; i+=2) {
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+0]);
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+1]);
				}
			}
		}
	}
}
#endif

#ifdef INCLUDE_COP_DEBUG
void cop_debug_trace_print(const uint32_t *rec)
{
	static int16_t last_pc[32] = { [0 ... 31] = -1 };
	uint32_t pc, cop_id;
	char opcode[256];

	cop_id = (rec[1] >> ONU_GPE_COP_COPID_POS) & ONU_GPE_COP_COPID_MSK;
	pc = (rec[0] >> ONU_GPE_COP_DBGPC_POS) & ONU_GPE_COP_DBGPC_MSK;

	if (last_pc[cop_id] == (int16_t)pc) {
		last_pc[cop_id] = -1;
		ONU_DEBUG_MSG("message skipped");
		return;
	}
	last_pc[cop_id] = (int16_t)pc;

	if (cop_id >= ONU_GPE_NUMBER_OF_COP)
		return;

	cop_debug_disassembly(code_ram[cop_id][pc], opcode, sizeof(opcode));

	ONU_DEBUG_MSG("%s PC:    %03x      %04x  %s", cop_str[cop_id], pc,
		      code_ram[cop_id][pc & 0xFF], opcode);
	ONU_DEBUG_MSG("%s TABLE: %3d  PREV: %3d   RES1: %1d   OFF:  %1d",
		      cop_str[cop_id],
		      (rec[1] >> ONU_GPE_COP_TABLE_POS) & ONU_GPE_COP_TABLE_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGPREV_POS) & ONU_GPE_COP_DBGPREV_MSK,
		      (rec[1] >> ONU_GPE_COP_RESULT_POS) & ONU_GPE_COP_RESULT_MSK,
		      (rec[1] >> ONU_GPE_COP_DBGOFF_POS) & ONU_GPE_COP_DBGOFF_MSK);
	ONU_DEBUG_MSG("%s INDEX: %3d  NEXT: %3d   RES2: %1d   ERR:  %1d",
		      cop_str[cop_id],
		      (rec[1] >> ONU_GPE_COP_INDEX_POS) & ONU_GPE_COP_INDEX_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGNEXT_POS) & ONU_GPE_COP_DBGNEXT_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGRES2_POS) & ONU_GPE_COP_DBGRES2_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGERR_POS) & ONU_GPE_COP_DBGERR_MSK);
	ONU_DEBUG_MSG("%s DATA:  %08x.%08x.%08x.%08x.%08x.%08x.%08x.%08x",
		      cop_str[cop_id],
		      rec[9], rec[8], rec[7], rec[6], rec[5], rec[4], rec[3], rec[2]);
	ONU_DEBUG_MSG("");
}
#endif

#ifdef INCLUDE_COP_DEBUG
void cop_debug_disassembly(uint16_t instr, char *opcode, uint32_t len)
{
	static const char *command_s[] = {
		"read", "clear", "write", "count",
		"searchr", "searchr", "searchr", "searchr",
		"search", "remove", "add", "searchw",
		"settab", "settab", "settab", "settab"
	};

	static const char *cc_s[] = {
		"[0]        ",
		"           ",
		"[!res1]    ",
		"[res1]     ",
		"[!err]     ",
		"[err]      ",
		"[!res1|err]",
		"[res1&err] ",
		"[eq8]      ",
		"[ne8]      ",
		"[lt16]     ",
		"[first]    ",
		"[last]     ",
		"[aged]     ",
		"[!res2]    ",
		"[res2]     "
	};

	static const char *not_s[] = {
		"!",
		""
	};

	static const char *reg_s[] = {
		"%index",
		"%data1"
	};

	static const char *bitop_s[] = {
		"mov", /* clr */
		"mov", /* set */
		"not",
		"mov",
		"and",
		"or",
		"xor",
		"xorn"
	};

	static const unsigned char off_s[] = {
		0,
		64,
		128,
		192
	};

	static const short len_s[] = {
		32,
		64,
		128,
		256
	};

	static const signed char cv_s[] = {
		 0,
		 0,
		 1,
		-1
	};

	static const char *mov_s[] = {
		"%index, %data1.16",
		"%index, %data1.48",
		"%index, %data1.112",
		"%index, %data1.239",
		"%index, %data1",
		"%index, %next",
		"%index, %prev_src",
		"%index, %aux",

		"%prev, %data1.16",
		"",
		"",
		"",
		"",
		"",
		"",
		"",

		"%data1.16, %index",
		"%data1.16, %index_ptr",
		"or", /* special case is covered */
		"%data1, %data2",
		"",
		"",
		"",
		"",

		"%data2.16, %index",
		"",
		"%data2, %data1",
		"shift", /* special case is covered */
		"",
		"",
		"",
		"",

		"%key_mask, %data1",
		"",
		"",
		"",
		"",
		"",
		"",
		"",

		"",
		"",
		"%key, %data1",
		"",
		"",
		"",
		"",
		"",

		"%res2, %res1",
		"",
		"",
		"",
		"",
		"",
		"",
		"",

		"",
		"",
		"",
		"",
		"",
		"",
		"",
		""
	};

	bool op = true;
	opcode[0] = '\0';

	if (instr == 0x0000) {
		sprintf(opcode, "\t\tnop");
	} else if ((instr & 0xFFF8)== 30720+(4<<3)) {
		sprintf(opcode, "\t\tnow");
	} else if ((instr & 0xFFF8)== 30720+(1<<3)) {
		sprintf(opcode, "\t\ttag");
	} else if ((instr & 0xFFF8)== 30720+(2<<3)) {
		sprintf(opcode, "\t\ttreat");
	} else if ((instr & 0xFFF8) == 0x7240) {
		sprintf(opcode, "\t\tor\t%%data1, %%data2");
	} else if ((instr & 0xFFE0) == 0x7360) {
		sprintf(opcode, "\t\tshift\t%%data2, %d",
			((instr>>3) & 0x3)*32+32);
	} else if ((instr>>13) == 0 && ((instr>>7) & 0xF) != 0) {
		sprintf(opcode, "%s\tgoto\t0x%x", cc_s[(instr >> 7) & 0xF],
			instr & 0x7F);
	} else if ((instr>>13) == 1) {
		sprintf(opcode, "[%sdata1.%d]\tgoto\t0x%x",
				not_s[(instr>>12) & 1],
				(instr>>7) & 0x1f, instr & 0x7F);
	} else if ((instr>>13) == 2) {
		sprintf(opcode, "\t\tmov\t%s, 0x%x", reg_s[(instr>>12) & 1],
			(instr>>3) & 0x1FF);
	} else if (((instr>>11) & 0x1F) == 0xC) {
		sprintf(opcode, "\t\tmov\t%%err, 0x%x", (instr>>3) & 0x7);
	} else if (((instr>>11) & 0x1F) == 0xD) {
		if (((instr>>8) & 0x7) <= 1)
			sprintf(opcode, "\t\t%s\t%%res1, %d",
			bitop_s[(instr>>8) & 0x7], (instr>>8) & 0x1);
		else if (((instr>>8) & 0x7) == 2)
			sprintf(opcode, "\t\t%s\t%%res1",
						bitop_s[(instr>>8) & 0x7]);
		else
			sprintf(opcode, "\t\t%s\t%%res1, %%data1.%d",
			bitop_s[(instr>>8) & 0x7], (instr>>3) & 0x1F);
	} else if (((instr>>11) & 0x1F) == 0xE) {
		sprintf(opcode, "\t\tmov\t%s", mov_s[(instr>>5) & 0x3F]);
	} else if (instr & 0x8000) {
		sprintf(opcode, "\t\t%s\t%d", command_s[(instr>>11) & 0xF],
			(instr>>3) & 0xf);
		switch(((instr>>11) & 0xf)) {
		case 0x1: /* BIT */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d", 1<<((instr>>7) & 0xF));
			break;

		case 0x3: /* CV */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d", cv_s[(instr>>7) & 0x3]);
			break;

		case 0x0:
		case 0x2:
		case 0x4:
		case 0xB: /* OFF, LEN */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d, %d", off_s[(instr>>9) & 0x3],
				len_s[(instr>>7) & 0x3]);
			break;

		case 0xA: /* OV */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d", ((instr>>9) & 0x1));
			break;
		
		case 0xC: /* set table */
		case 0x9: /* remove */
		case 0x8: /* search */
			break;

		default:
			opcode[0] = '\0';
			op = false;
			break;
		}
	}
	else {
		opcode[0] = '\0';
		op = false;
	}

	opcode += strlen(opcode);

	if ((((instr>>14) & 0x3) !=0) || (((instr>>14) & 0x3)==0 &&
		(instr>>7) & 0xF) == 0) {

		if ((instr & 0x7) != 0 && op==true) {
			sprintf(opcode, " || ");
			opcode += strlen(opcode);
		} else if (strlen(opcode) == 0) {
			sprintf(opcode, "\t\t");
			opcode += strlen(opcode);
		}

		switch (instr & 0x7) {
		case 1:
			sprintf(opcode, "return");
			break;
		case 4:
			sprintf(opcode, "return  32");
			break;
		case 5:
			sprintf(opcode, "return  64");
			break;
		case 6:
			sprintf(opcode, "return  128");
			break;
		case 7:
			sprintf(opcode, "return  256");
			break;
		default:
			/*sprintf(opcode, "");*/
			opcode[0] = '\0';
			break;
		}
	}
}
#endif

/** The cop_message function is used to handle the communication
 *  between software and COP hardware.
 *  A communication consists of command and response.
 *  A command is send to COP and its success is checked.
 *  The response is checked also, error codes are delivered
 *  to upper driver layers.
 */
enum cop_errorcode cop_message(struct cop_message *message)
{
	enum cop_errorcode errorcode;
	uint32_t header;
	unsigned long flags = 0;

	/* 1) send LINK C1 command request */

	/* check for unaligned send commands, only 64bits allowed */

	if (message->request_length & 0x1)
		return COP_STATUS_ERR;

	onu_spin_lock_get(&cop_lock, ONU_LOCK_MODE_BH, &flags);
	errorcode = cop_message_send(message);
	if (errorcode != COP_STATUS_OK) {
		ONU_DEBUG_ERR(LINK2 "send failed, return is %i", errorcode);
		goto COP_MESSAGE_ERROR;
	}

	/* 2) receive LINK C1 command response */

	errorcode = cop_message_receive(message);
	if (errorcode != COP_STATUS_OK) {
		ONU_DEBUG_ERR(LINK2 "receive failed, return is %i", errorcode);
		goto COP_MESSAGE_ERROR;
	}

	header = message->command[0];

	/* get result and error bit field */
	errorcode = ((header & (LINKC2_RES_MASK | LINKC2_ERR_MASK)) >>
		     LINKC2_ERR_OFFSET);

	/* if there is an error, result bit is irrelevant,
	   just the error counts */
	if ((errorcode & 0x7) != 0)
		errorcode = errorcode & 0x7;

COP_MESSAGE_ERROR:
	onu_spin_lock_release(&cop_lock, ONU_LOCK_MODE_BH, flags);

	return errorcode;
}

/* ========================================================================
 * Level 2 - Data Link
 * ======================================================================== */

enum cop_errorcode cop_table_entry_write(struct gpe_table_entry *entry,
					 uint32_t command)
{
	return cop_table_entry_write_masked(entry, command, 0xFFFFFFFF);
}

enum cop_errorcode cop_table_entry_write_masked(struct gpe_table_entry *entry,
						uint32_t command,
						uint32_t mask)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint16_t wordsize;
	uint32_t *srcdatapnt;
	uint32_t tabletype;
	uint32_t expected;

	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;

	(void)command;
	wordsize = cop_table_size_get(entry->instance, entry->id);

	if (tabletype == ONU_GPE_COP_HASH)
		wordsize = 1;

	/* data */
	if (wordsize == 1) { /* optimization for 32 bit values */
		message.request_length = LINKC1_HEADER_SIZE + 1;
		message.command[1]     = 0;
		message.format         = COP_FRM_FORMAT1;
	} else {
		message.request_length = cop_round_up(LINKC1_HEADER_SIZE +
						  wordsize);
		message.command[1]     = mask;
		message.format	       = COP_FRM_FORMAT2;
	}


	if (tabletype == ONU_GPE_COP_HASH)
		srcdatapnt = (uint32_t *)&(entry->hashdata);
	else
		srcdatapnt = (uint32_t *)&(entry->data);

	memcpy(&message.data[0], srcdatapnt, wordsize*4);

	/* command */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_WRITE    << LINKC1_CMD_OFFSET;
	command |= entry->index    << LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0             << LINKC1_OFF_OFFSET;
	command |= entry->id       << LINKC1_TABLE_OFFSET;
	command |= TID_CPU33       << LINKC1_TID_OFFSET;
	command |= entry->instance << LINKC1_COPID_OFFSET;
	message.command[0] = command; /* high word */

	expected = LINKC2_HEADER_SIZE;

	/* communication */
	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


enum cop_errorcode cop_table_entry_read(struct gpe_table_entry *entry,
					uint32_t command)
{
	/* 0:32, 1:64, 2:128, 3:256 */
	static const signed char wordsize_to_len[] = { -1, 0, 1, 2,  2, 3, 3, 3,  3};
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint16_t wordsize;
	uint32_t expected;

	memset(&message, 0, sizeof(message));

	/* configuration */
	if (command == ONU_GPE_COP_TABLE0R) {
		if (entry->instance < COP_TABLE_CFG_SIZE / 8 && entry->id < 8)
			wordsize = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width >> 5;
		else
			wordsize = 1;
	} else {
		wordsize = cop_table_size_get(entry->instance, entry->id);

		if (cop_tbl_cfg[entry->instance*8 + entry->id].type ==
							ONU_GPE_COP_HASH)
			wordsize = 1;
	}

	/* data */
	message.format = COP_FRM_FORMAT1;
	if (wordsize == 1) /* optimization for 32 bit values */
		expected = LINKC2_HEADER_SIZE;
	else
		expected = cop_round_up(LINKC2_HEADER_SIZE +
			wordsize);

	message.request_length = LINKC1_HEADER_SIZE + 1;

	/* command */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_READ 		<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;
	message.data[0] = (uint32_t)wordsize_to_len[wordsize] << LINKC1_LEN_OFFSET;

	/* communication */
	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/* data	*/
	memcpy(&(entry->data.message.data[0]), &message.data[0], wordsize*4);

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/* The cop_table_entry_add function is used to add any COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_add(	struct gpe_table_entry *entry,
					const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, expected;
	uint32_t key_words, start, datawords, wordsize, tabletype;
	uint32_t *srcdatapnt;

	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			tabletype,
			cop_tbl_cfg[entry->instance*8 + entry->id].entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len + 16) / 32;

	message.format = COP_FRM_FORMAT1;

	command  = LINKC1_ADD    	<< LINKC1_CMD_OFFSET;
	if (entry->nil)
		command |= 1u		<< LINKC1_NIL_OFFSET;
	else
		command |= (entry->index & LINKC1_INDEX_MSK) << LINKC1_INDEX_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	if ((key_len & ~0x80u) == 16) {
		start = key_words;
		message.data[key_words-1] &= 0xffff;
	} else if (key_len == 96) {
		start = key_words+1;
	} else {
		start = key_words+1;
		message.data[key_words] = 0;
	}

	datawords = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width >> 5;

	if (tabletype == ONU_GPE_COP_HASH) {
		srcdatapnt = &(entry->hashdata.message.data[0]);
		wordsize = 1;
		if (key_len == 128) {
			message.request_length = (key_words + 5) & ~1u;
		} else {
			message.request_length = (key_words + 3) & ~1u;
			if (key_len == 32)
				start = key_words;
		}
	} else {
		wordsize = datawords - key_words;
		if (wordsize != 0) {
			message.request_length = (datawords + 2) & ~1u;
		} else if (key_len == 32 &&
			   (tabletype == ONU_GPE_COP_LLIST ||
			    tabletype == ONU_GPE_COP_LIST)) {
			ONU_DEBUG_MSG(COP "using bugfix for errata no2");
			message.data[2] = 0;
			message.request_length = 4;
			wordsize = 1;
			start = 1;
			key_words = 0;
		} else if (key_len == 16) {
			message.data[2] = 0;
			message.request_length = 4;
			wordsize = 1;
			start = 1;
			key_words = 1;
		} else {
			message.request_length = (key_words + 2) & ~1u;
		}
		srcdatapnt = &(entry->data.message.data[key_words]);
	}

	if (wordsize != 0)
		memcpy(&message.data[start], srcdatapnt, wordsize*4);

	if ((key_len & ~0x80u) == 16)
		message.data[start] &= 0xffff0000;


	expected = LINKC2_HEADER_SIZE;
	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;
	entry->nil = (message.command[0] >> LINKC1_NIL_OFFSET ) &
			LINKC1_NIL_MSK;

	return errorcode;
}


/* The cop_table_entry_delete function is used to delete any COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_delete(struct gpe_table_entry *entry,
					  const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, key_words, entry_width, bugfilling = 0;
	uint32_t expected;

	memset(&message, 0, sizeof(message));

	entry_width = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			cop_tbl_cfg[entry->instance*8 + entry->id].type,
			entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	/* command */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_REMOVE 	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144)
		message.data[key_words-1] &= 0xffff;
	else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		 key_len == 128 || key_len == 160)
		message.data[key_words] = 0;

#ifdef ONU_COP_BUGFIX
	if ( entry_width == 32 &&
		 key_len == 32 &&
		(cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LLIST ||
		 cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LIST) ) { /* bugfix for errata no2 */
		message.data[1] = message.data[0];
		message.data[2] = 0;
		bugfilling = 2;

		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	message.request_length  = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					   bugfilling);
	expected = LINKC2_HEADER_SIZE;

	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;
	entry->nil = (message.command[0] >> LINKC1_NIL_OFFSET ) &
			LINKC1_NIL_MSK;

	return errorcode;
}


/* The cop_table_entry_search function is used to search for a COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_search(struct gpe_table_entry *entry,
					  const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, key_words, entry_width, bugfilling = 0;
	uint32_t expected;

	memset(&message, 0, sizeof(message));

	entry_width = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			cop_tbl_cfg[entry->instance*8 + entry->id].type,
			entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	/* command */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_SEARCH 	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144)
		message.data[key_words-1] &= 0xffff;
	else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		 key_len == 128 || key_len == 160 )
		message.data[key_words] = 0;

#ifdef ONU_COP_BUGFIX
	if (entry_width == 32 &&
		key_len == 32 &&
		(cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LLIST ||
		 cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LIST) ) { /* bugfix for errata no2 */
		message.data[1] = message.data[0];
		message.data[2] = 0;
		bugfilling = 2;

		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	message.request_length  = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					   bugfilling);
	expected = LINKC2_HEADER_SIZE;

	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/* The cop_table_entry_searchr function is used to search read
 * for a COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_searchr(struct gpe_table_entry *entry,
					   const uint32_t key_len)
{
	/* 0:32, 1:64, 2:128, 3:256 */
	static const signed char wordsize_to_len[] = { -1, 0, 1, 2,  2, 3, 3, 3,  3};
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, wordsize, key_words, tabletype, bugfilling = 0;
	uint32_t expected;

	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			tabletype,
			cop_tbl_cfg[entry->instance*8 + entry->id].entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */
	wordsize = cop_table_size_get(entry->instance, entry->id);

	if (tabletype == ONU_GPE_COP_HASH)
		wordsize = key_words;

	message.format = COP_FRM_FORMAT1;

	/* command */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = ((LINKC1_SEARCHR << 2 ) +
		    wordsize_to_len[wordsize]) << LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144)
		message.data[key_words-1] &= 0xffff;
	else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		   key_len == 128 || key_len == 160 )
		message.data[key_words] = 0;

#ifdef ONU_COP_BUGFIX
	if (wordsize == 1 &&
		 key_len == 32 &&
		(tabletype == ONU_GPE_COP_LLIST ||
		 tabletype == ONU_GPE_COP_LIST) ) { /* bugfix for errata no2 */
		message.data[1] = message.data[0];
		message.data[2] = 0;
		bugfilling = 2;

		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	message.request_length  = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					   bugfilling);
	if (wordsize <= 1)
		expected = LINKC2_HEADER_SIZE;
	else
		expected = cop_round_up(LINKC2_HEADER_SIZE +
						   wordsize);

	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/* data	*/
	memcpy(&(entry->data.message.data[0]), &message.data[0], wordsize*4);

	if (message.response_length > LINKC2_HEADER_SIZE)
		timestamp_now = (message.command[1] >>
					LINKC2_TIMESTAMP_OFFSET) &
						LINKC2_TIMESTAMP_MASK;

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET) &
						LINKC1_INDEX_MSK;

	return errorcode;
}


/* The cop_table_entry_searchw function is used to search write
 * for a COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_searchw(struct gpe_table_entry *entry,
					   const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, key_words, start, wordsize, offset, entry_width,
		 key_align, filling = 0;
	uint32_t expected;

	memset(&message, 0, sizeof(message));

	entry_width = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			cop_tbl_cfg[entry->instance*8 + entry->id].type,
			entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	if ((entry_width == 256 && (key_len == 128 || key_len == 160)) ||
	    (entry_width == 32  && (key_len == 128 || key_len == 160)) )
		/* consider HASH cases as well */
		offset = 2;
	else
		offset = 0;

	/* command */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_SEARCHW  	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	command |= offset 		<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]),
		key_words * 4);

	/* optional masking of incomplete key words */
	key_align = 0;
	if (key_len == 16 ) {
		start = key_words + 1;
		message.data[key_words-1] &= 0xffff;
		message.data[2] = 0;
		filling = 1;
	} else if (key_len == 0) {
		start = key_words + 1;
	} else if (key_len == 32) {
		start = key_words;
	} else if (key_len == 64 || key_len == 128) {
		start = key_words + 1;
		message.data[key_words] = 0;
	} else if (key_len == 160) {
		start = key_words + 1;
		message.data[key_words] = message.data[key_words-1];
		key_align = 1;
	} else {
		start = key_words + 1;
	}

	/* data */
	wordsize = cop_table_size_get(entry->instance, entry->id);

#ifdef ONU_COP_BUGFIX
	if (wordsize == 1 && key_len == 32) { /* bugfix for errata no2 */
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	/* this case needs special treatment for 64bit alignment,
	   but it is NOT the same as the bugfix above,
	   therefore coded separately */
	if (wordsize == 1 && key_len == 16) {
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
	}

	/* this is true for all commands using an offset */
	message.request_length = cop_round_up(
					LINKC1_HEADER_SIZE +
					wordsize +
						((key_words + wordsize) > 8 ?
						      0 : key_words + filling));

	expected = LINKC2_HEADER_SIZE;


	memcpy(	&message.data[start], &(entry->data.message.data[0+2 *
		offset + key_align]),
		(wordsize-2*offset-key_align)*4);

	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}

enum cop_errorcode cop_table_entry_exec(struct gpe_table_entry *entry,
					const uint32_t key_len,
					const uint32_t instruction_id)
{
	enum cop_errorcode errorcode = COP_STATUS_SUCCESS;
	struct cop_message message;
	uint32_t command;
	uint32_t expected;
	uint32_t key_words, start, wordsize, tabletype, filling = 0;

	if (entry->instance >= ONU_GPE_NUMBER_OF_COPWMC) {
		ONU_DEBUG_ERR("Invalid COP ID %u on cop_exec()", entry->instance);
		return (enum cop_errorcode)-5;
	}
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	uint32_t * srcdatapnt;
	uint32_t instruction;

#ifdef ONU_COP_BUGFIX
	/* GPONSW-869*, workaround for deleted end bit from freelist bug in TSE Version 1 */
	uint32_t *pdata;
	struct gpe_table_entry cnt_entry;
	enum cop_errorcode ret;
	uint32_t Counter=0;

	pdata =&cnt_entry.data.message.data[0];
	if((is_falcon_chip_a1x())&&(instruction_id ==IF_FWD_ADD)){
		cnt_entry.id = 0x0;
		cnt_entry.instance 	= 1;
		cnt_entry.index = COPLINK_COP_TABLE22;
		ret = cop_table0_read(&cnt_entry);

		if(ret != COP_STATUS_OK){
			ONU_DEBUG_ERR("[TSE%1d] error: HW Counter get Failed !",entry->instance);
			return COP_STATUS_ERR;
		}
		Counter = (pdata[0] & COP_TABLE12_ENTRY_COUNTER_MASK)>>COP_TABLE12_ENTRY_COUNTER_OFFSET;

		if(Counter > (ONU_GPE_SHORT_FWD_TABLE_MAC_SIZE - ONU_GPE_SHORT_FWD_TABLE_SAFETY_MARGIN)){
			return COP_STATUS_OUT_OF_MEMORY;
		}
	}
#endif



	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;
	instruction = labelmapping[instruction_id].func_addr;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i, instruction %i",
			tabletype,
			cop_tbl_cfg[entry->instance*8 + entry->id].entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size,
			instruction);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	/* command */
	command  = LINKC1_EXEC    	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	command |= 0x0 				<< LINKC1_OFF_OFFSET;
	command |= instruction		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	if(key_words)
		memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144) {
		start = key_words;
		message.data[key_words-1] &= 0xffff;
	} else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		   key_len == 128 || key_len == 160 ) {
		start = key_words+1;
		message.data[key_words] = 0;
	} else {
		start = key_words+1;
	}

	/* data */
	wordsize = cop_table_size_get(entry->instance, entry->id);
	wordsize = wordsize - key_words;

	if (tabletype == ONU_GPE_COP_HASH)
		wordsize = 1;

	/* Extended VLAN table handling */
	if (entry->instance == ONU_GPE_COP_EXT &&
	    entry->id == GPE_TABLE_ID(ONU_GPE_EXTENDED_VLAN_TABLE_ID))
		wordsize = 0;


#ifdef ONU_COP_BUGFIX

	if ( wordsize == 0 &&
		 key_len == 32 &&
		 (tabletype == ONU_GPE_COP_LLIST ||
		  tabletype == ONU_GPE_COP_LIST) ) { /* bugfix for errata no2*/
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
		wordsize = 1;
		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}


#endif

	/* this case needs special treatment for 64bit alignment,
	   but it is NOT the same as the bugfix above,
	   therefore coded separately */
	if (wordsize == 0 && key_len == 16) {
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
		wordsize = 1;
	}

	message.request_length = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					  wordsize + filling);

	expected = labelmapping[instruction_id].tag;

	if (tabletype == ONU_GPE_COP_HASH)
		srcdatapnt = &(entry->hashdata.message.data[0]);
	else
		srcdatapnt = &(entry->data.message.data[key_words]);

	if (start > ONU_GPE_COP_DATASIZE_MAX ||
	    wordsize > ONU_GPE_COP_DATASIZE_MAX - start)
		return (enum cop_errorcode)-5;

	memcpy(	&message.data[start], srcdatapnt, wordsize*4);

	if (key_len == 16 || key_len == 144 )
		message.data[start] &= 0xffff0000;

#ifdef ONU_COP_BUGFIX
	if (instruction_id == IF_FID_REMOVE) {
		ONU_DEBUG_MSG(COP "using bugfix for errata no10");
		message.data[1] = entry->data.message.data[2];
	}
#endif

	errorcode = cop_message(&message);

	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/* data	*/
	if (entry->instance == ONU_GPE_COP_EXT &&
	    entry->id == GPE_TABLE_ID(ONU_GPE_EXTENDED_VLAN_TABLE_ID))
		/* Extended VLAN table handling */
		wordsize = 4;

	if (instruction_id == IF_FID_GET_PREVIOUS ||
	    instruction_id == IF_FID_LOOKUP ||
	    instruction_id == 25) {
		wordsize = 2;
	}

	memcpy(&(entry->data.message.data[0]), &message.data[0], wordsize * 4);

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/*! @} */

/*! @} */
