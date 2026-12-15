/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_gpe.c
   This is the Packet Engine program file, used for Lantiq's FALCON GPON Modem
   driver.
*/

#if (defined (LINUX) && !defined(ONU_SIMULATION) && defined(__KERNEL__))
#  include <linux/kernel.h>
#  include <linux/uaccess.h>
#endif

#include "drv_onu_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_resource_gpe.h"
#include "drv_onu_register.h"
#include "drv_onu_timer.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_abi751.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_tse_config.h"
#include "drv_onu_tse.h"
#include "drv_onu_ethertypes.h"

#include "drv_onu_register.h"

extern onu_lock_t mailbox_lock;
extern tse_interface_t tse_interface[ONU_GPE_COP_LABEL_MAX];
extern labelmapping_t labelmapping[ONU_GPE_ALL_COP_LABEL_MAX];

extern uint8_t timestamp_now;
static uint16_t prescale = 0;
extern uint8_t raw_mode;

/** Maximum ID for HW table */
uint32_t gpe_hw_table_id_max[ONU_GPE_NUMBER_OF_COPWMC] = {
		0x06, /* cop0 FID  (was 0x00 -> ALL FID tables rejected) */
		0x0c, /* cop1 FWD / learning-limitation */
		0x15, /* cop2 TAG / counter */
		0x1d, /* cop3 MAC-filter */
		0x24, /* cop4 MSF (US_GEM_PORT / counter / long-fwd-hash) */
		0x2e  /* cop5 EXT (extended-VLAN-treatment) */
};

#define ONU_COP_BUGFIX
#define ONU_COP_FLIP_DUMPS

#define UNUSED_PARAM_DEV (void)p_dev
#define UNUSED_PARAM (void)param

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_GPE_INTERNAL
   @{
*/

/** Convert hardware coprocessor status to error code

   \param[in] st    Hardware coprocessor status
   \param[in] entry Table entry which will contain COP status as a result
*/
static INLINE enum onu_errorcode
cop_to_onu_errorcode(enum cop_errorcode st,
		     struct gpe_table_entry *entry)
{
	entry->result = st;

	if ((st & ~COP_STATUS_SUCCESS) == 0)
		return ONU_STATUS_OK;

	return (enum onu_errorcode)(-4000 - (int)st);
}

/** Convert SCE status to error code

   \param[in] st SCE status
*/
static INLINE enum onu_errorcode sce_to_onu_errorcode(int st)
{
	switch (st) {
	case PE_STATUS_OK:
		return ONU_STATUS_OK;

		break;

	default:
		return (enum onu_errorcode) - (5000 + (int) st);

		break;
	}
}

static enum onu_errorcode sce_pe_table_init(struct onu_control *ctrl,
					    const uint32_t table_id)
{
	struct sce_fw_pe_message msg;
	uint32_t idx, pe_idx;
	uint32_t table_size;
	enum pe_errorcode ret;

	memset(msg.message, 0, sizeof(msg.message));

	if (pe_tbl_cfg[table_id].type == ONU_GPE_COP_UNDEF ||
	    pe_tbl_cfg[table_id].type == ONU_GPE_COP_STRUCT)
		return ONU_STATUS_OK;

	msg.table_id = table_id;
	msg.entry_width = pe_tbl_cfg[table_id].entry_width / 32;
	table_size = pe_tbl_cfg[table_id].size;

	if (msg.entry_width == 0)
		msg.entry_width = 1;

	switch (pe_tbl_cfg[table_id].type) {
	case ONU_GPE_COP_BITVECT:
	case ONU_GPE_COP_ARRAY:
	case ONU_GPE_COP_VARRAY:
		msg.message[0] = 0;
		break;

	case ONU_GPE_COP_LIST:
		msg.message[0] = (1 << 30);
		break;

	case ONU_GPE_COP_LLIST:
	case ONU_GPE_COP_HASH:
	case ONU_GPE_COP_UNDEF:
		/* not handled; return error */
		return GPE_STATUS_NO_SUPPORT;
	};

	for (idx = 0; idx < table_size; idx++) {
		msg.table_idx = idx;

		for (pe_idx = 0; pe_idx < ctrl->num_pe; pe_idx++) {
			if (!is_pe_table_supported(pe_idx,
					&(ctrl->pe_fw[pe_idx]), table_id))
				continue;

			msg.pe_index = pe_idx;
			ret = sce_fw_pe_message_send(&msg);
			if (ret != 0)
				return ONU_STATUS_FW_TABLES_INIT_ERR;
		}
	}

	return 0;
}

STATIC enum cop_errorcode cop_list_handle(struct gpe_table_entry *param,
		struct gpe_table_entry *entry,
		struct onu_control *ctrl,
		uint32_t cmd)
{
	uint32_t bitpos, wordpos, slot, nil, nwords;
	uint32_t *ptmp, *pTableTmp;
	enum cop_errorcode cop_ret;
	struct gpe_table_entry table;
	uint32_t list_ctrl;
	bool end_of_loop = false;
	bool end_of_list = false;

	if ((param->index >> ONU_GPE_LIST_NIL_SHIFTFACTOR) >= 16)
		return COP_STATUS_INVALID_INDEX;

	/* get NIL bit position in the corresponding word */
	bitpos = param->index % ONU_GPE_LIST_NIL_WORDSIZE;
	/* get corresponding word for actual index */
	wordpos = param->index >> ONU_GPE_LIST_NIL_SHIFTFACTOR;

	switch (param->id) {
	case ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE_ID:	slot = 0; break;	/* 34 */
	case ONU_GPE_MAC_FILTER_TABLE_ID:		slot = 1; break;	/* 19 */
	case ONU_GPE_ETHERTYPE_FILTER_TABLE_ID:		slot = 2; break;	/* 3 */
	case ONU_GPE_VLAN_TABLE_ID:			slot = 3; break;	/* 18 */
	case ONU_GPE_ACL_FILTER_LANE0_TABLE_ID:		slot = 4; break;	/* 45 */
	case ONU_GPE_ACL_FILTER_LANE1_TABLE_ID:		slot = 5; break;	/* 20 */
	case ONU_GPE_ACL_FILTER_LANE2_TABLE_ID:		slot = 6; break;	/* 28 */
	case ONU_GPE_ACL_FILTER_LANE3_TABLE_ID:		slot = 7; break;	/* 4 */
	default:
		ONU_DEBUG_ERR("COP LIST error "
			      "(table id %d, "
			      "instance %d, "
			      "cmd 0x%08x\n",
			      param->id,
			      param->instance,
			      cmd);

		return COP_STATUS_INVALID_INDEX;
	}
	nwords = cop_tbl_cfg[param->id].entry_width >> 5;
	pTableTmp = &(table.data.message.data[nwords - 1]);
	ptmp = &(ctrl->cop_list_info[slot][wordpos]);

	/* get the corresponding NIL bit position */
	nil = (ctrl->cop_list_info[slot][wordpos] >> bitpos) & 0x1;

	if(cmd == ONU_GPE_COP_ADD) {
		/* sequence for protection of subsequent list */
		table.id = param->id;
		table.index = param->index;

		while(!end_of_loop &&
			table.index < cop_tbl_cfg[param->id].size) {
			cop_ret = (enum cop_errorcode)gpe_table_entry_intresp(ctrl, &table, ONU_GPE_COP_READ);

#ifdef ONU_COP_DEBUG_LL
			ONU_DEBUG_MSG("index: %d, table: 0x%08x", table.index, *pTableTmp);
#endif
			/* get VALID and END ctrl bits from command response
			 * VALID = 31....1
			 * END = 30 ....0
			 * */
			if(cop_ret)
				return cop_ret;

			list_ctrl = ((*pTableTmp) >> 30) & 0x3;

			if(end_of_list) {
				end_of_loop = true;
				if(list_ctrl == 2 || list_ctrl == 3)
					return COP_STATUS_OUT_OF_MEMORY;
			}
#ifdef ONU_COP_DEBUG_LL
			ONU_DEBUG_MSG("valid: %d, end %d", (list_ctrl&0x2) >> 1, list_ctrl&0x1);
#endif
			switch(list_ctrl) {
				case 0:/*  not VALID, no END -> empty entry or empty list */
					end_of_loop = true;
					break;
				case 1: /* not VALID, END bit set -> ignore */
					table.index++;
					break;
				case 2: /* VALID, no END -> get next entry */
					table.index++;
					break;
				case 3: /* VALID, END -> end of list found */
					table.index++;
					end_of_list = true;
					break;
			}
		}

		if (nil && nwords < 4 && (entry->index % (4 / nwords)) != 0)
			return COP_STATUS_LIST_INDEX_ALIGN;

		entry->nil = nil;
		cop_ret = cop_table_entry_add(entry,
				cop_tbl_cfg[param->id].key_len);
	}
	else /* ONU_GPE_COP_DELETE */
		cop_ret = cop_table_entry_delete(entry,
				cop_tbl_cfg[param->id].key_len);

	if(cop_ret == COP_STATUS_SUCCESS) {
		nil = entry->nil;
		entry->result = 0;

		/* update the NIL bit data structure */
		*ptmp &= ~(1 << bitpos);
		*ptmp |= (nil << bitpos);
	}

	return cop_ret;
}

/** Hardware Programming Details:

	All tables that are not microcode supported and operate on
	HASH maintained tables need to mimic hardware coprocessor microcode via
	software access.

	Required procedure for ADD:
	1.) first part of table holds the key (see excel)
	2.) key length can be delivered from global struct sce_table_cfg
	3.) read from hash table with key (use SEARCHR command with key)
	4.) If hash entry exists, extract start pointer from response
	5.) then perform add command with idx=startpointer (key, data),
		this will append the new entry to the end of list which starts
		at startpointer
	6.) If hash not exists, get a new element by reading AUX field from
		TABLE0 (config space shows the beginning of free list)
	7.) then idx=auxpointer and perform an add (on the table)
	8.) create hash entry for first element (hash did not exist until now),
		by issuing add command to hash table with key and data for hash
		table (data= has table entry)

	For more detailed information see microcode documentation !
*/
enum onu_errorcode general_add(struct onu_device *p_dev,
				      struct gpe_table_entry *in,
				      uint32_t hash_id,
				      uint32_t table_id)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	uint16_t hash_found;
	uint32_t tbl_pointer, base_pointer, entry_width, tbl_index;
#ifdef ONU_COP_BUGFIX
#endif
	enum onu_errorcode ret;
	enum cop_errorcode cop_ret;

	/* search if HASH exists already */
	entry.id = hash_id;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret && ret != GPE_STATUS_COP_ENTRY_NOT_FOUND)
		return ret;

	if (entry.result == COP_STATUS_SUCCESS) {
		/* if HASH is found, extract start index */
		tbl_index = (entry.data.message.data[0] >> ONU_GPE_COP_NEXT_POS)
							& ONU_GPE_COP_NEXT_MSK;
		hash_found = 1;

		entry.id = table_id;
		entry.index = tbl_index;
		memcpy( &(entry.data.message.data[0]),
			&(in->data.message.data[0]),
			sizeof(entry.data.message));

		ret = TABLE_GET(ctrl, &entry);

		in->index = entry.index;

		if (ret && ret != GPE_STATUS_COP_ENTRY_NOT_FOUND)
			return ret;

		if (entry.result == COP_STATUS_SUCCESS)
			return ONU_STATUS_OK;
	} else {
		/* HASH not found */
		/* read from address config space */
		entry.id = 0;
		entry.instance = GPE_TABLE_COP(table_id);

		entry.index = (table_id & 0x7) * 4 + 2;

		cop_ret = cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

		/* get AUX field from corresponding table and calculate
		   new index */
		if (cop_ret == COP_STATUS_SUCCESS) {
			if (!(entry.data.message.data[0] &
			      (1u << ONU_GPE_COP_VALID_POS)))
				return GPE_STATUS_COP_OUT_OF_MEMORY;

			tbl_pointer = entry.data.message.data[0] &
							   COP_TABLE12_AUX_MASK;
			base_pointer = cop_tbl_cfg[table_id].base;
			entry_width = cop_tbl_cfg[table_id].entry_width / 32;

			/* points to beginning of a new list */
			tbl_index = (tbl_pointer-base_pointer) / entry_width;
		} else {
			return cop_to_onu_errorcode(cop_ret, &entry);
		}

		hash_found = 0;
	}

	/* add FID ASSIGNMENT table entry */
	entry.id = table_id;
	entry.index = tbl_index;
	memcpy( &(entry.data.message.data[0]),
		&(in->data.message.data[0]),
		sizeof(entry.data.message));

	if(is_falcon_chip_a1x() || hash_found) {
		entry.nil = 0;
		ret = gpe_table_entry_add(p_dev, &entry);
	}
	else { /* GPONC-178 */
		ret = gpe_table_entry_nil_add(p_dev, &entry, 1);
	}

	if (ret || entry.result != COP_STATUS_SUCCESS)
		return ret;

	in->index = entry.index;

	if (!hash_found) {
		/* HASH was not found, also HASH needs to be created */

		/* add FID HASH entry */
		entry.id = hash_id;
		entry.index = 0;
		memcpy( &(entry.data.message.data[0]),
			&(in->data.message.data[0]),
			sizeof(entry.data.message));

		entry.hashdata.message.data[0] =
		   (ONU_GPE_COP_VALID_MSK << ONU_GPE_COP_VALID_POS) |
			((tbl_index & ONU_GPE_COP_NEXT_MSK) <<
						ONU_GPE_COP_NEXT_POS);
		entry.nil = 0;
		ret = gpe_table_entry_add(p_dev, &entry);

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;
	}

	return ONU_STATUS_OK;
}

/** Hardware Programming Details:

	All tables that are not microcode supported and operate on
	HASH maintained tables need to mimic hardware coprocessor microcode via
	software access.

    Required procedure for DELETE:
    1.) fetch bucket pointer (index) from hash table with key
    2.) check existence, otherwise exit
    3.) make search, if entry exists, store index
    4.) get next field (address)
    5.) delete entry
	6.) check end field at stored index

	For more detailed information see microcode documentation !
*/
enum onu_errorcode general_delete(struct onu_device *p_dev,
					 struct gpe_table_entry *in,
					 uint32_t hash_id,
					 uint32_t table_id,
					 const uint32_t *rb_expect)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t tbl_idx;
	uint32_t hash_idx;
	uint32_t delete_idx;
	uint32_t next_idx;
	uint32_t next_addr;
	uint32_t end;
	uint32_t pos;

	uint32_t prev_idx;
	uint32_t prev_next_idx;
	uint32_t prev_next_addr;
	uint32_t prev_corr_idx;
	uint32_t prev_corr_flag;
	uint32_t delete_fields;

	/* 1.) fetch bucket pointer (index) from hash table with key */
	entry.id = hash_id;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	/* 2.) check existence, otherwise exit */
	if (entry.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;

	hash_idx = entry.index;
	/* extract start index */
	tbl_idx = (entry.data.message.data[0] >> ONU_GPE_COP_NEXT_POS) &
							   ONU_GPE_COP_NEXT_MSK;

	/* 3.) search read the entry which shall be deleted */
	entry.id = table_id;
	entry.index = tbl_idx;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);

	if (ret) {
		ONU_DEBUG_MSG("Error occoured: %d", ret);
		return ret;
	}

	/* check existence, otherwise exit */
	if (entry.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;

	/* save delete index */
	delete_idx = entry.index;

	/* 4.) get next field (address) and end field */
	/* do low level read to obtain the next address field */
	entry.id = table_id;
	entry.index = delete_idx;

	ret = TABLE_READ(ctrl, &entry);
	/* entry must exist, therefore no check here */

	if (rb_expect &&
	    ((entry.data.message.data[2] >> 21) & 1u) != *rb_expect)
		return GPE_STATUS_CONFIG_MISMATCH;

	pos = (cop_tbl_cfg[table_id].entry_width / 32) - 1;
	next_addr = (entry.data.message.data[pos] >>
				ONU_GPE_COP_NEXT_POS) & ONU_GPE_COP_NEXT_MSK;
	end 	  = (entry.data.message.data[pos] >>
				ONU_GPE_COP_END_POS) & ONU_GPE_COP_END_MSK;

#ifdef ONU_COP_BUGFIX
	delete_fields = entry.data.message.data[pos];
#endif

	entry.id = 0;
	entry.instance = (table_id < 0x40) ? GPE_TABLE_COP(table_id) : 0xff;
	entry.index = (table_id & 0x7) * 4 + 2;
	(void)cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

	/* 5.) delete table entry */
	entry.id = table_id;
	entry.index = tbl_idx;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	if(is_falcon_chip_a1x()) { /* GPONC-81, GPONC-189 */
		if (hash_id == ONU_GPE_FID_HASH_TABLE_ID &&
			table_id == ONU_GPE_FID_ASSIGNMENT_TABLE_ID) {
			ONU_DEBUG_MSG("cop: using bugfix for errata no10");

			entry.index = tbl_idx;
			ret = gpe_table_entry_do(p_dev, &entry, IF_FID_GET_PREVIOUS);
			if (ret)
				return ret;

			prev_next_addr = (entry.data.message.data[pos] >>
					 ONU_GPE_COP_NEXT_POS) & ONU_GPE_COP_NEXT_MSK;
			prev_next_idx = (prev_next_addr - cop_tbl_cfg[table_id].base) /
					(cop_tbl_cfg[table_id].entry_width / 32);

			prev_corr_flag = 0;
			prev_idx = entry.index;
			prev_corr_idx = prev_idx;

			if (tbl_idx != delete_idx) {

				if ((prev_next_idx != delete_idx) &&
							(prev_idx != tbl_idx)) {
					prev_corr_flag = 1;
					prev_corr_idx = prev_idx + 1;
				}

				if ((prev_next_idx == delete_idx) &&
							(prev_idx == tbl_idx)) {
					prev_corr_flag = 1;
					prev_corr_idx = prev_idx;
				}

				if ((prev_next_idx != delete_idx) ||
							(prev_corr_flag == 1)) {
					prev_corr_flag = 1; /* if not set */

					entry.index = prev_corr_idx;
					ret = TABLE_READ(ctrl, &entry);
					if (ret)
						return ret;

					prev_next_addr =
						(entry.data.message.data[pos] >>
							ONU_GPE_COP_NEXT_POS) &
								   ONU_GPE_COP_NEXT_MSK;
					prev_next_idx =
					   (prev_next_addr -
						cop_tbl_cfg[table_id].base) /
						(cop_tbl_cfg[table_id].entry_width /
						   32);

					/* check again the correct previous */
					if (prev_next_idx != delete_idx) {
						/* we need manual fixing (search for previous */
						ONU_DEBUG_MSG("Manual prev search required");
						while (prev_next_idx != delete_idx) {
							entry.index = prev_next_idx;
							ret = TABLE_READ(ctrl, &entry);
							prev_next_addr = (entry.data.message.data[pos] >>
									ONU_GPE_COP_NEXT_POS) &
									ONU_GPE_COP_NEXT_MSK;
							prev_next_idx = (prev_next_addr -
									 cop_tbl_cfg[table_id].base) /
									(cop_tbl_cfg[table_id].entry_width / 32);
						}
						prev_corr_idx = entry.index;
					}
				}
			}

			if (prev_corr_flag == 0) {
				entry.id = table_id;
				entry.index = tbl_idx;
				memcpy(&(entry.data.message.data[0]),
					   &(in->data.message.data[0]),
					   sizeof(entry.data.message));
				ret = gpe_table_entry_delete(p_dev, &entry);
				if (ret)
					return ret;

				if (end && (tbl_idx != delete_idx)) {
					entry.index = prev_idx;
					ret = TABLE_READ(ctrl, &entry);
					if (ret)
						return ret;
					entry.data.message.data[pos] |=
								 (1 << ONU_GPE_COP_END_POS);
					ret = gpe_table_entry_write(p_dev, &entry);
				}

			} else {
				ONU_DEBUG_MSG("cop: using bugfix for errata no10 "
						  "special delete");
				entry.index = delete_idx;
				entry.data.message.data[0] = in->data.message.data[0];
				entry.data.message.data[1] = delete_fields;
				entry.data.message.data[2] =
					(prev_corr_idx & ONU_GPE_COP_NEXT_MSK) <<
								   ONU_GPE_COP_NEXT_POS;
				ret = gpe_table_entry_do(p_dev, &entry, IF_FID_REMOVE);
				if (ret)
					return ret;
			}
		} else { /* LONG FWD table */
			ret = gpe_table_entry_delete(p_dev, &entry);
			if (ret)
				return ret;
		}
	}
	else {
		ret = gpe_table_entry_delete(p_dev, &entry);
		if (ret)
			return ret;
	}

	/* check if delete succeeded */
	if (entry.result != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	/* 6.) check end field at stored index */
	if (tbl_idx == delete_idx) { /* was the entry the first one ? */
		if (end) {
			/* was the entry the only one */
			/* delete also hash entry */
			entry.id = hash_id;
			entry.index = hash_idx;
			memcpy( &(entry.data.message.data[0]),
				&(in->data.message.data[0]),
				sizeof(entry.data.message));
			ret = gpe_table_entry_delete(p_dev, &entry);
			/* check if has delete succeeded */
			if (ret)
				return ret;
		} else {
			/* update start pointer */
			/* calculate index from address
			   formula is: next_idx =
					(next_addr - base_addr) / entry_width */
			next_idx =
			  (next_addr - cop_tbl_cfg[table_id].base) /
			  (cop_tbl_cfg[table_id].entry_width / 32);

			entry.id = hash_id;
			entry.index = hash_idx;

			entry.hashdata.message.data[0] =
			   (ONU_GPE_COP_VALID_MSK << ONU_GPE_COP_VALID_POS) |
				((next_idx & ONU_GPE_COP_NEXT_MSK) <<
							ONU_GPE_COP_NEXT_POS);
			ret = gpe_table_entry_set(p_dev, &entry);
			if (ret)
				return ret;

			/* check if search write succeeded */
			if (entry.result != COP_STATUS_SUCCESS)
				return ONU_STATUS_ERR;
		}
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_cnt_get(struct onu_control *ctrl,
			       struct gpe_table_entry *entry,
			       uint32_t idx)
{
	enum onu_errorcode ret;

	entry->id = ONU_GPE_COUNTER_TABLE_ID;
	entry->instance = 1;
	entry->index = idx;
	ret = TABLE_GET(ctrl, entry);
	if (ret)
		return ret;

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_pe_table_entry_write(const struct pe_fw_info *fw_info,
					    const uint8_t num_pe,
					    const struct gpe_table_entry *entry)
{
	enum pe_errorcode ret;
	struct sce_fw_pe_message msg;
	uint8_t pe_idx;
	uint16_t tmp16;
	uint32_t size_in_bytes = pe_tbl_cfg[entry->id].entry_width / 8;
	uint32_t size = size_in_bytes / 4;
	int shift;
	bool wr = false;

	if (size == 0)
		size = 1;

	msg.table_id = entry->id;
	msg.entry_width = size;

	for (pe_idx = 0; pe_idx < num_pe; pe_idx++)
		if (is_pe_table_supported(pe_idx, &fw_info[pe_idx], entry->id))
			break;

	if (pe_idx >= num_pe)
		return ONU_STATUS_ERR;

	if (size_in_bytes == 1) {
		msg.table_idx = entry->index / 4;
		msg.pe_index = pe_idx;

		ret = sce_fw_pe_message_receive(&msg);
		if (ret != PE_STATUS_OK) {
			ONU_DEBUG_ERR("sce_fw_pe_message_receive err %d",ret);
			return sce_to_onu_errorcode(ret);
		}

		shift = (3 - entry->index % 4) * 8;

		msg.message[0] &= ~(0xFF << shift);
		msg.message[0] |= *(uint8_t *)&entry->data << shift;
	} else if (size_in_bytes == 2) {
		msg.table_idx = entry->index / 2;
		msg.pe_index = pe_idx;

		ret = sce_fw_pe_message_receive(&msg);
		if (ret != PE_STATUS_OK) {
			ONU_DEBUG_ERR("message receive err %d",ret);
			return sce_to_onu_errorcode(ret);
		}

		shift = (1 - entry->index % 2) * 16;
		memcpy(&tmp16, &entry->data, size_in_bytes);
		msg.message[0] &= ~(0xFFFF << shift);
		msg.message[0] |= tmp16 << shift;
	} else if (size_in_bytes < 4) {
		ONU_DEBUG_ERR("PE: WR unsupported table size "
			      "(%u bytes, id %u)!", size_in_bytes, entry->id);

		return ONU_STATUS_ERR;
	} else {
		msg.table_idx = entry->index;
		memcpy(msg.message, &entry->data, msg.entry_width * 4);
	}

	for (pe_idx = 0; pe_idx < num_pe; pe_idx++) {
		/* PE instance selected */
		if (entry->instance & (1 << pe_idx)) {
			if (!is_pe_table_supported(pe_idx, &fw_info[pe_idx],
						   entry->id))
				continue;

			msg.pe_index = pe_idx;

			ret = sce_fw_pe_message_send(&msg);
			if (ret != PE_STATUS_OK) {
				ONU_DEBUG_ERR("sce_fw_pe_message_send error %d",
									   ret);
				return sce_to_onu_errorcode(ret);
			}
			wr = true;
		}
	}

	return wr ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_pe_table_entry_read(const struct pe_fw_info *fw_info,
					   const uint8_t num_pe,
					   struct gpe_table_entry *entry)
{
	enum pe_errorcode ret;
	struct sce_fw_pe_message msg;
	uint8_t pe_idx;
	uint16_t tmp16;
	uint32_t size_in_bytes = pe_tbl_cfg[entry->id].entry_width / 8;
	uint32_t size = size_in_bytes / 4;
	int shift;

	if (size == 0)
		size = 1;

	msg.table_id = entry->id;
	msg.entry_width = size;

	if (size_in_bytes == 1) {
		msg.table_idx = entry->index / 4;
	} else if (size_in_bytes == 2) {
		msg.table_idx = entry->index / 2;
	} else if (size_in_bytes < 4) {
		ONU_DEBUG_ERR("PE: RD unsupported table size "
			      "(%u bytes, id %u)!", size_in_bytes, entry->id);

		return ONU_STATUS_ERR;
	} else {
		msg.table_idx = entry->index;
	}

	for (pe_idx = 0; pe_idx < num_pe; pe_idx++) {
		if (entry->instance & (1 << pe_idx)) {

			if (!is_pe_table_supported(pe_idx, &fw_info[pe_idx],
						   entry->id))
				continue;

			msg.pe_index = pe_idx;

			ret = sce_fw_pe_message_receive(&msg);
			if (ret != PE_STATUS_OK)
				return sce_to_onu_errorcode(ret);

			if (size_in_bytes == 1) {

				shift = (3 - entry->index % 4) * 8;

				*(uint8_t *)&entry->data =
					(uint8_t)(msg.message[0] >> shift);
			} else if (size_in_bytes == 2) {
				shift = (1 - entry->index % 2) * 16;

				tmp16 = (msg.message[0] >> shift) & 0xFFFF;
				memcpy(&entry->data, &tmp16, size_in_bytes);
			} else {
				memcpy(&entry->data, msg.message,
				       msg.entry_width * 4);
			}

			/* return first selected PE data */
			return ONU_STATUS_OK;
		}
	}

	return ONU_STATUS_ERR;
}

/** The gpe_table_entry_set function is used to set an entry of a selected
    configuration table.
*/
/** Hardware Programming Details:

	Do NOT operate with this function on following tables:
	Use dedicated API functions therefore!

	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
	ONU_GPE_SHORT_FWD_HASH_TABLE_ID
	ONU_GPE_LEARNING_LIMITATION_TABLE_ID

	ONU_GPE_FID_ASSIGNMENT_TABLE_ID
	ONU_GPE_FID_HASH_TABLE_ID

	ONU_GPE_VLAN_TABLE_ID
	ONU_GPE_TAGGING_FILTER_TABLE_ID
	ONU_GPE_EXTENDED_VLAN_TABLE_ID
	ONU_GPE_VLAN_RULE_TABLE_ID
	ONU_GPE_VLAN_TREATMENT_TABLE_ID
*/
enum onu_errorcode gpe_table_entry_set(struct onu_device *p_dev,
				       struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* was a raw printk(KERN_ERR) — ours-only RX-chase instrumentation that
	   shipped in every image at unconditional error level. Kept as a diagnostic
	   but now runtime-gated on onu_debug_lvl (ONU_DBG_ERR at init), so it is
	   silent by default and re-enablable without a rebuild. */
	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_SET);
}

/** The gpe_table_entry_add function is used to add an entry to a selected
    configuration table.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_add(struct onu_device *p_dev,
				       struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* see gpe_table_entry_set above — same ours-only instrumentation,
	   same downgrade from raw printk(KERN_ERR) to the gated ONU_DEBUG_MSG. */
	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_ADD);
}

enum onu_errorcode gpe_table_entry_nil_add(struct onu_device *p_dev,
				       struct gpe_table_entry *param,
				       const bool nil)
{
	struct gpe_table_entry entry;
	uint32_t cop_id, table_id;
	enum cop_errorcode cop_ret;

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	entry.id = table_id;
	entry.index = param->index;
	entry.nil = nil;
	memcpy(&entry.data, &param->data, sizeof(entry.data));
	memcpy(&entry.hashdata, &param->hashdata, sizeof(entry.hashdata));

	/* COP table */
	entry.instance = cop_id;

	cop_ret = cop_table_entry_add(&entry, cop_tbl_cfg[param->id].key_len);

	return cop_to_onu_errorcode(cop_ret, param);
}

/** The gpe_table_delete function is used to delete an
	complete table.
*/
/** Hardware Programming Details:
*/
enum onu_errorcode gpe_table_reinit(struct onu_device *p_dev,
				    const struct gpe_reinit_table *reinit_table)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t id;
	enum onu_errorcode ret = ONU_STATUS_OK;

	id = reinit_table->table_id;

	if (GPE_IS_PE_TABLE(id)) {
		if (id - GPE_TABLE_PE_MIN_ID >= sce_table_cfg_size)
			return ONU751_VALUE_RANGE_ERR;
		ret = sce_pe_table_init(ctrl, id - GPE_TABLE_PE_MIN_ID);
	} else {
		if (cop_table_init(id, id) != COP_STATUS_SUCCESS)
			return ONU_STATUS_ERR;
	}

	return ret;
}


/** The gpe_table_entry_delete function is used to delete an
	entry from the selected configuration table.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_delete(struct onu_device *p_dev,
					  struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_DELETE);
}

/** The gpe_table_entry_search function is used to search an
	entry from the selected configuration table.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_search(struct onu_device *p_dev,
					  struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_SEARCH);
}

/** The gpe_table_entry_do function is used to perform a sequence of microcode.
*/
/** Hardware Programming Details:

	The gpe_table_entry_do function shall not be used as an API function.
	It is used internally only if dedicated microcode labels needs to be
	accessed from software driver.
*/
enum onu_errorcode gpe_table_entry_do(struct onu_device *p_dev,
				      struct gpe_table_entry *param,
				      uint32_t instruction_id)
{
	struct gpe_table_entry entry;
	uint32_t cop_id, table_id;
	enum cop_errorcode cop_ret;

	memset(&entry, 0, sizeof(entry));

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	entry.id = table_id;
	entry.instance = cop_id;
	entry.index = param->index;
	entry.nil = 0;
	memcpy(&entry.data, &param->data, sizeof(entry.data));

	cop_ret = cop_table_entry_exec(&entry, cop_tbl_cfg[param->id].key_len,
				       instruction_id);

	param->index = entry.index;
	memcpy(&(param->data.message.data[0]), &(entry.data.message.data[0]),
		sizeof(entry.data.message.data));

	return cop_to_onu_errorcode(cop_ret, param);
}

void gpe_table_raw_swap(const uint32_t *src, void *dst, uint8_t n)
{
	uint32_t tmp[8];
	uint32_t i;

	if (n > 8)
		n = 8;

	for (i = 0; i < 8; i++)
		tmp[i] = 0;

	for (i = 0; i < n; i++)
		tmp[i] = src[n - 1 - i];

	memcpy(dst, tmp, sizeof(tmp));
}

enum onu_errorcode gpe_table_raw_do(struct onu_device *p_dev,
				    const struct gpe_table_raw *in,
				    struct gpe_table_raw *out)
{
#define GPE_TABLE_RAW_IF_LABEL_MAX	26
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if ((in->label_id - 1u) >= (GPE_TABLE_RAW_IF_LABEL_MAX - 1u)) {
		ONU_DEBUG_ASSERT751("gpe_table_raw_do", 924, "in->label_id >= IF_LABEL_MAX || in->label_id == IF_NONE");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (GPE_TABLE_COP(in->id) == ONU_GPE_COP_NONE) {
		ONU_DEBUG_ASSERT751("gpe_table_raw_do", 925, "GPE_TABLE_COP(in->id) == ONU_GPE_COP_NONE");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry, 0, sizeof(entry));
	entry.id    = in->id;
	entry.index = in->index;

	gpe_table_raw_swap(&in->tbl_raw_data[0], &entry.data.message.data[0], 8);

	ret = gpe_table_entry_do(p_dev, &entry, in->label_id);
	if (ret != ONU_STATUS_OK)
		return ret;

	out->id       = entry.id;
	out->index    = entry.index;
	out->label_id = in->label_id;
	gpe_table_raw_swap(&entry.data.message.data[0], &out->tbl_raw_data[0], 8);

	return ONU_STATUS_OK;
#undef GPE_TABLE_RAW_IF_LABEL_MAX
}

/** The gpe_table_entry_write function is used to write an
	entry to a selected configuration table,
	It shall be used for debugging purposes only.
*/
/** Hardware Programming Details:

	The gpe_table_entry_write directly writes to the given table.
*/
enum onu_errorcode gpe_table_entry_write(struct onu_device *p_dev,
					 struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_WRITE);
}

/** The gpe_table_entry_intcmd function is an internal function used by
    gpe_table_entry_set
    gpe_table_entry_add
    gpe_table_entry_delete
    gpe_table_entry_write
    and called with different commands dependent of function.
*/
/** Hardware Programming Details:

	The gpe_table_entry_intcmd is used for all set-like functions.
*/
enum onu_errorcode gpe_table_entry_intcmd(struct onu_control *ctrl,
					  struct gpe_table_entry *param,
					  uint32_t cmd)
{
	struct gpe_table_entry entry;
	uint32_t cop_id, table_id;
	enum onu_errorcode ret;
	enum cop_errorcode cop_ret = 0;
	unsigned long flags = 0;

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	entry.id = table_id;
	entry.index = param->index;
	entry.nil = param->nil;
	memcpy(&entry.data, &param->data, sizeof(entry.data));
	memcpy(&entry.hashdata, &param->hashdata, sizeof(entry.hashdata));

	if (GPE_IS_PE_TABLE(param->id)) {
		/* PE table */
		entry.instance = param->instance;

		if (table_id > ONU_GPE_FW_TABLE_ID_MAX) {
			ONU_DEBUG_ERR("Invalid PE table entry ID %d (max %d)",
				      table_id, ONU_GPE_FW_TABLE_ID_MAX);
			return ONU751_VALUE_RANGE_ERR;
		}

		if (entry.instance & (~ONU_GPE_ALL_PE_MASK)) {
			ONU_DEBUG_ERR(	"Invalid table entry instance %d, "
					"table id %d", 	entry.instance,
							table_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		if (entry.instance != ONU_GPE_ALL_PE_MASK)
			ONU_DEBUG_ERR(	"Possible wrong table entry instance %d, "
					"table id %d", 	entry.instance,
							table_id);

		if (entry.index > pe_tbl_cfg[table_id].size - 1u)
			return ONU751_VALUE_RANGE_ERR;

		if (param->id == ONU_GPE_LAN_PORT_TABLE_ID)
			gpe_lan_exc_policer_row(&entry.data.lan_port);

		onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);
		ret = sce_pe_table_entry_write(ctrl->pe_fw, ctrl->num_pe,
					       &entry);
		(onu_spin_lock_release)(&mailbox_lock, ONU_LOCK_MODE_NONE, flags,
					"pe_entry_cmd");

		return ret;
	} else {
		/* COP table */
		entry.instance = cop_id;

		if (cop_id >= ONU_GPE_NUMBER_OF_COPWMC) {
			ONU_DEBUG_ERR("Invalid COP ID %u", cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		if (table_id > gpe_hw_table_id_max[cop_id]) {
			ONU_DEBUG_ERR("Invalid COP table entry ID, table_id: %d, "
				      "table_id max: %d, cop_id: %d",
				      table_id, gpe_hw_table_id_max[cop_id], cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		/* For documentation of this switch see excel sheet
		   "SCE table access functions.xls"
		*/
		switch (cmd) {
		case ONU_GPE_COP_SET:
			switch (cop_tbl_cfg[param->id].type) {
			case ONU_GPE_COP_ARRAY:
			case ONU_GPE_COP_VARRAY:
			case ONU_GPE_COP_HASH:
				cop_ret = cop_table_entry_write(
						&entry, LINKC1_WRITE);
				break;
			case ONU_GPE_COP_LIST:
			case ONU_GPE_COP_LLIST:
				if (param->id == ONU_GPE_ETHERTYPE_FILTER_TABLE_ID &&
				    cop_table_entry_search(&entry,
						cop_tbl_cfg[param->id].key_len) == COP_STATUS_OK)
					cop_ret = COP_STATUS_END_OF_TABLE;	/* the forced literal 2 */
				else
					cop_ret = cop_table_entry_searchw(&entry,
							cop_tbl_cfg[param->id].key_len);
				break;

			default:
				ONU_DEBUG_ERR("COP type %u error "
					      "(table id %d, "
					      "instance %d, "
					      "cmd 0x%08x\n",
					      cop_tbl_cfg[param->id].type,
					      param->id,
					      param->instance,
					      cmd);

				return GPE_STATUS_COP_ERR;
			}
			break;
		case ONU_GPE_COP_ADD:
			if (cop_tbl_cfg[param->id].type != ONU_GPE_COP_LIST) {
				cop_ret = cop_table_entry_add(&entry,
						cop_tbl_cfg[param->id].key_len);
			}
			else {
				/* GPONC-178 Mgmt for LIST type */
				cop_ret = cop_list_handle(param, &entry, ctrl, cmd);
			}
			break;
		case ONU_GPE_COP_DELETE:
			if (cop_tbl_cfg[param->id].type != ONU_GPE_COP_LIST) {

				/* workaround for GPONSYS-188 / GPONSW-895 */
				if (cop_tbl_cfg[param->id].type == ONU_GPE_COP_HASH) {
					cop_table_entry_search(&entry,
						    cop_tbl_cfg[param->id].key_len);
					/* we always have only 32 bit hash-data*/
					entry.hashdata.message.data[0] = 0x0;
					cop_ret = cop_table_entry_write(&entry, LINKC1_WRITE);
				} else {
					cop_ret = cop_table_entry_delete(&entry,
						    cop_tbl_cfg[param->id].key_len);
					if (cop_ret == COP_STATUS_OK)
						return GPE_STATUS_COP_ENTRY_NOT_FOUND;
				}
			}
			else {
				/* GPONC-178 Mgmt for LIST type */
				cop_ret = cop_list_handle(param, &entry, ctrl, cmd);
				if (cop_ret == COP_STATUS_OK)
					return GPE_STATUS_COP_ENTRY_NOT_FOUND;
			}
			break;
		case ONU_GPE_COP_SEARCH:
			cop_ret = cop_table_entry_search(&entry,
					cop_tbl_cfg[param->id].key_len);
			ONU_DEBUG_MSG("result: %x index:%d",
				      ((uint32_t)cop_ret >> 3) & 1u, entry.index);
			ONU_DEBUG_MSG("cop_ret: %d", cop_ret);
			if (cop_ret == COP_STATUS_OK)
				return GPE_STATUS_COP_ENTRY_NOT_FOUND;
			break;
		case ONU_GPE_COP_WRITE:
			cop_ret = cop_table_entry_write(&entry, LINKC1_WRITE);
			break;
		default:
			ONU_DEBUG_ERR("COP error (table id %d, instance %d, "
				      "cmd 0x%08x\n",	param->id,
							param->instance, cmd);

			return GPE_STATUS_COP_ERR;
		}

		param->index = entry.index;
		param->nil = entry.nil;
		return cop_to_onu_errorcode(cop_ret, param);
	}
}

enum onu_errorcode gpe_table_entry_intcmd_masked(struct onu_control *ctrl,
						 struct gpe_table_entry *param,
						 uint32_t mask)
{
	struct gpe_table_entry entry;
	enum cop_errorcode cop_ret;

	if (GPE_IS_PE_TABLE(param->id)) {
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry, 0, sizeof(entry));
	entry.id       = GPE_TABLE_ID(param->id);
	entry.instance = GPE_TABLE_COP(param->id);
	entry.index    = param->index;
	entry.nil      = param->nil;
	memcpy(&entry.data, &param->data, sizeof(entry.data));
	memcpy(&entry.hashdata, &param->hashdata, sizeof(entry.hashdata));

	cop_ret = cop_table_entry_write_masked(&entry, LINKC1_WRITE, mask);

	param->index = entry.index;

	return cop_to_onu_errorcode(cop_ret, param);
}

/** Hardware Programming Details:

	The gpe_table_entry_read directly reads from the given table.
*/
enum onu_errorcode gpe_table_entry_read(struct onu_device *p_dev,
					const struct gpe_table *in,
					struct gpe_table_entry *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(out, in, sizeof(struct gpe_table));
	out->result = 0;

	return TABLE_READ(ctrl, out);
}

/** The gpe_table_entry_get function is used to get a selected table entry.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_get(struct onu_device *p_dev,
				       const struct gpe_table *in,
				       struct gpe_table_entry *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(out, in, sizeof(struct gpe_table));
	out->result = 0;

	return TABLE_GET(ctrl, out);
}

/** The gpe_table_entry_intresp function is an internal function used by
    gpe_table_entry_get
    gpe_table_entry_read
    and called with different commands dependent of function.
*/
/** Hardware Programming Details:

	The gpe_table_entry_intresp is used for all get-like functions.
*/
enum onu_errorcode gpe_table_entry_intresp(struct onu_control *ctrl,
					   struct gpe_table_entry *param,
					   uint32_t cmd)
{
	uint32_t cop_id, table_id, key_len, orig_id, orig_instance;
	enum onu_errorcode ret;
	enum cop_errorcode cop_ret;
	unsigned long flags = 0;

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	orig_id = param->id;
	orig_instance = param->instance;

	if (GPE_IS_PE_TABLE(param->id)) {
		/* PE table */
		if (table_id > ONU_GPE_FW_TABLE_ID_MAX) {
			ONU_DEBUG_ERR("Invalid PE table entry ID %d (max %d)",
				      table_id, ONU_GPE_FW_TABLE_ID_MAX);
			return ONU751_VALUE_RANGE_ERR;
		}

		if ((param->instance & (~ONU_GPE_ALL_PE_MASK)) &&
		     param->instance != 0xff) {
			ONU_DEBUG_ERR(	"Invalid table entry instance %d, "
					"table id %d", 	param->instance,
							table_id);
			return ONU751_VALUE_RANGE_ERR;
		}


		param->id = table_id;

		onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);
		ret = sce_pe_table_entry_read(ctrl->pe_fw, ctrl->num_pe, param);
		(onu_spin_lock_release)(&mailbox_lock, ONU_LOCK_MODE_NONE, flags,
					"pe_entry_rsp");

		param->id = orig_id;
		if (ret != 0)
			ONU_DEBUG_ERR(	"sce error %d, table ID %d, index %u",
				ret, table_id, param->index);
		return ret;
	} else {
		if (cop_id >= ONU_GPE_NUMBER_OF_COPWMC) {
			ONU_DEBUG_ERR("Invalid COP ID %u", cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		/* COP table */
		if (table_id > gpe_hw_table_id_max[cop_id]) {
			ONU_DEBUG_ERR("Invalid COP table entry ID, table_id: %d, "
				      "table_id max: %d, cop_id: %d",
				      table_id, gpe_hw_table_id_max[cop_id], cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		param->id = table_id;
		param->instance = cop_id;

		/* For documentation of this switch see excel sheet
		   "SCE table access fucntions.xls"
		*/
		switch (cmd) {
		case ONU_GPE_COP_GET:
			switch (cop_tbl_cfg[orig_id].type) {
			case ONU_GPE_COP_ARRAY:
			case ONU_GPE_COP_VARRAY:
				cop_ret = cop_table_entry_read(	param,
								LINKC1_READ);
				break;
			case ONU_GPE_COP_LIST:
			case ONU_GPE_COP_LLIST:
			case ONU_GPE_COP_HASH:
				key_len = cop_tbl_cfg[orig_id].key_len;

				cop_ret = cop_table_entry_searchr(param,
								  key_len);

				if (cop_ret == COP_STATUS_OK) {
					param->id = orig_id;
					param->instance = orig_instance;
					param->result = 0;
					return GPE_STATUS_COP_ENTRY_NOT_FOUND;
				}

				break;

			default:
				ONU_DEBUG_ERR("COP type %u error (table id %d, "
					      "instance %d, cmd 0x%08x\n",
					      cop_tbl_cfg[orig_id].type,
					      param->id, param->instance, cmd);

				return GPE_STATUS_COP_ERR;
			}
			break;
		case ONU_GPE_COP_READ:
			cop_ret = cop_table_entry_read(param, LINKC1_READ);
			break;
		default:
			ONU_DEBUG_ERR("COP error (table id %d, instance %d, "
				      "cmd 0x%08x\n", 	param->id,
							param->instance,
							cmd);

			return GPE_STATUS_COP_ERR;
		}

		param->id = orig_id;
		param->instance = orig_instance;

		return cop_to_onu_errorcode(cop_ret, param);
	}
}


/** Hardware Programming Details
    Input parameter:
    - bridge_index:     Selects one of the bridges.
    Output parameter:
    - learning_discard: Number of learning events that were not
                        successful, either due to learning limitation
                        or because the MAC table was full.

    The number of learning discard events is counted per bridge port. To deliver
    the bridge-related number, the counters of all bridge ports that are
    connected to the bridge must be accumulated.

    The relationship between bridge and bridge ports is held in the
    ONU_GPE_BRIDGE_PORT_TABLE. Scan all valid entries and check the
    given bridge_index against the table entries.

    For faster handling, the software should hold a reference list for each of
    the bridges that holds the associated bridge_port_index values. This table
    must be maintained each time the ONU_GPE_BRIDGE_PORT_TABLE is modified.
    This should be part of the generic table access routine.

    The firmware counters are wrapping around when the maximum counter value is
    reached.
*/
enum onu_errorcode gpe_bridge_cnt_get(struct onu_control *ctrl,
				      const uint32_t bridge_index,
				      struct gpe_cnt_bridge_val *counter)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	struct gpe_bridge_port_index bridgeportindex;
	struct gpe_bridge_port bridgeport;
	uint16_t portidx;

	counter->learning_discard = 0;

	/* search through all bridge ports since currently no
	   faster handling available yet */
	for (portidx = 0; portidx < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; portidx++) {
		bridgeportindex.index = portidx;

		ret = gpe_bridge_port_config_get(ctrl, &bridgeportindex,
						 &bridgeport);
		if (ret)
			return ret;
		/* scan all valid entries and check the
		   given bridge_index against the table entries. */
		if (bridgeport.gpe_bridge_port_tbl.valid &&
		    bridgeport.gpe_bridge_port_tbl.bridge_index ==
								bridge_index) {

			ret = sce_cnt_get(ctrl, &entry,
					  COP_COUNT_BASE_LIM + portidx);
			if (ret)
				return ret;

			/* the counters of all bridge ports that are
			   connected to the bridge must be accumulated */
			counter->learning_discard +=
				entry.data.counter.counter_value;
		}
	}

	return ONU_STATUS_OK;
}

void gpe_bridge_cnt_get_sweep(struct onu_control *ctrl,
			      struct gpe_cnt_bridge_val *counter,
			      enum onu_errorcode *status,
			      struct gpe_bridge_port_snapshot *snap)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	uint8_t *member = snap->member;
	uint16_t portidx;
	uint8_t b;

	for (b = 0; b < ONU_GPE_MAX_BRIDGES; b++) {
		counter[b].learning_discard = 0;
		status[b] = ONU_STATUS_OK;
	}

	for (portidx = 0; portidx < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; portidx++) {
		entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
		entry.index = portidx;
		entry.instance = ONU_GPE_ALL_PE_MASK;
		ret = TABLE_GET(ctrl, &entry);
		if (ret) {
			snap->n_read = portidx;	/* entries [0, portidx) were read */
			for (b = 0; b < ONU_GPE_MAX_BRIDGES; b++)
				status[b] = ret;
			return;
		}
		/* 0xFF matches no bridge: bridge_index is a 3-bit field */
		member[portidx] = entry.data.bridge_port.valid ?
				  (uint8_t)entry.data.bridge_port.bridge_index : 0xFF;
	}
	snap->n_read = ONU_GPE_BRIDGE_PORT_TABLE_SIZE;

	for (b = 0; b < ONU_GPE_MAX_BRIDGES; b++) {
		for (portidx = 0; portidx < ONU_GPE_BRIDGE_PORT_TABLE_SIZE;
		     portidx++) {
			if (member[portidx] != b)
				continue;
			ret = sce_cnt_get(ctrl, &entry,
					  COP_COUNT_BASE_LIM + portidx);
			if (ret) {
				status[b] = ret;
				break;
			}
			counter[b].learning_discard +=
				entry.data.counter.counter_value;
		}
	}
}


/** Hardware Programming Details
    These are the counters that are provided by the SCE firmware
    and bridge port dependent:

	cnt_ibp_good			Ingress Bridge port good count
	cnt_ibp_discard 		Ingress Bridge port discard count
	learning_discard		Bridge port learning entry discard count
	cnt_ebp_good			Egress Bridge port good count
	cnt_ebp_discard			Egress Bridge port discard count
*/
enum onu_errorcode
gpe_bridge_port_cnt_get(struct onu_control *ctrl,
			const uint32_t index,
			struct gpe_cnt_bridge_port_val *out)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	uint32_t idxmax,i;
	uint64_t *dst_addr;

	static const int off[]={
		offsetof(struct gpe_cnt_bridge_port_val,ibp_good),
		offsetof(struct gpe_cnt_bridge_port_val,ibp_discard),
		offsetof(struct gpe_cnt_bridge_port_val,learning_discard),
		offsetof(struct gpe_cnt_bridge_port_val,ebp_good),
		offsetof(struct gpe_cnt_bridge_port_val,ebp_discard)
	};

	static const uint32_t src_addr[]={
		COP_COUNT_BASE_IBP_GOOD,
		COP_COUNT_BASE_IBP_DISCARD,
		COP_COUNT_BASE_LIM,
		COP_COUNT_BASE_EBP_GOOD,
		COP_COUNT_BASE_EBP_DISCARD
	};

	memset(out, 0, sizeof(*out));

	idxmax = sizeof(src_addr) / sizeof(uint32_t);

	/* read cnt_ibp_good */
	for (i = 0; i < idxmax; i++) {
		ret = sce_cnt_get(ctrl, &entry, src_addr[i] + index);
		if (ret)
			return -(i+3);

		dst_addr = (uint64_t*)((uint8_t*)out + off[i]);
		*dst_addr = (uint64_t)entry.data.counter.counter_value;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_lan_cnt_get(struct onu_control *ctrl,
				   const uint8_t uni_idx,
				   struct sce_lan_counter *cnt)
{
	static const struct {
		uint32_t base;		/* COP counter base, 7.5.1 values */
		uint8_t  off;		/* byte offset into struct sce_lan_counter */
	} cop[] = {
		{ COP_COUNT_BASE_UC,        0x10 },	/* rx_uc_frames        */
		{ COP_COUNT_BASE_MC,        0x08 },	/* rx_mc_frames        */
		{ COP_COUNT_BASE_BC,        0x00 },	/* rx_bc_frames        */
		{ COP_COUNT_BASE_PPPOE,     0x18 },	/* rx_non_pppoe_frames */
		{ COP_COUNT_BASE_MC_EGRESS, 0x20 },	/* tx_egruni_mc        */
		{ COP_COUNT_BASE_BC_EGRESS, 0x28 },	/* tx_egruni_bc        */
		{ COP_COUNT_BASE_UC_EGRESS, 0x30 },	/* tx_egruni_uc        */
	};
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	uint8_t i;

	if (uni_idx >= ONU_GPE_MAX_ETH_UNI)
		return ONU_STATUS_ERR;

	memset(cnt, 0, sizeof(struct sce_lan_counter));

	for (i = 0; i < ARRAY_SIZE(cop); i++) {
		ret = sce_cnt_get(ctrl, &entry, cop[i].base + uni_idx);
		if (ret)
			return ret;
		*(uint32_t *)((uint8_t *)cnt + cop[i].off)     = 0;
		*(uint32_t *)((uint8_t *)cnt + cop[i].off + 4) =
			entry.data.counter.counter_value;
	}

	return ONU_STATUS_OK;
}

/** The gpe_bridge_port_cfg_set function is used to configure the
 *  bridge port table and the learning limitation table
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_bridge_port_cfg_set(struct onu_device *p_dev,
					   const struct gpe_bridge_port *param)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (param->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_cfg_set", 1867, "param->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* first write limitation limits */
	entry.id = ONU_GPE_LEARNING_LIMITATION_TABLE_ID;
	entry.index = param->index;
	entry.instance = 0;

	memcpy(&entry.data.learning_limitation,
	       &param->gpe_learning_limitation_tbl,
	       sizeof(entry.data.learning_limitation));

	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret)
		return ret;

	/* second write bridge port itself */
	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.index = param->index;
	entry.instance = ONU_GPE_ALL_PE_MASK;

	memcpy(&entry.data.bridge_port,
	       &param->gpe_bridge_port_tbl,
	       sizeof(entry.data.bridge_port));

	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret)
		return ret;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_port_config_get(struct onu_control *ctrl,
			   const struct gpe_bridge_port_index *in,
			   struct gpe_bridge_port *out)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	out->index = in->index;

	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.index = in->index;
	entry.instance = ONU_GPE_ALL_PE_MASK;

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	memcpy(&out->gpe_bridge_port_tbl,
	       &entry.data.bridge_port,
	       sizeof(entry.data.bridge_port));

	entry.id = ONU_GPE_LEARNING_LIMITATION_TABLE_ID;
	entry.index = in->index;
	entry.instance = 1;

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	memcpy(&out->gpe_learning_limitation_tbl,
	       &entry.data.learning_limitation,
	       sizeof(entry.data.learning_limitation));

	return ONU_STATUS_OK;
}

bool
gpe_bridge_port_valid(struct onu_control *ctrl,
			   const uint32_t index)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.index = index;
	entry.instance = ONU_GPE_ALL_PE_MASK;

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	return entry.data.bridge_port.valid;
}

enum onu_errorcode
gpe_bridge_port_cfg_get(struct onu_device *p_dev,
			const struct gpe_bridge_port_index *in,
			struct gpe_bridge_port *out)
{
	if (in->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_cfg_get", 1961, "in->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	return gpe_bridge_port_config_get(p_dev->ctrl, in, out);
}

/** The gpe_fid_add function is used to add an entry to the FID table.
*/
/** Hardware Programming Details:
    The FID table is not microcode supported.
   	See hardware coprocessor microcode documentation.
*/
static enum onu_errorcode gpe_bridge_port_valid_set(struct onu_device *p_dev, const uint32_t i,
						    const uint32_t v)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memset(&entry, 0, sizeof(entry));
	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3f */
	entry.index = i;
	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;
	entry.data.bridge_port.valid = v & 1;
	return gpe_table_entry_set(p_dev, &entry);
}

enum onu_errorcode gpe_fwd_tables_cleanup(struct onu_device *p_dev)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry entry;
	uint32_t bitmap[3] = { 0, 0, 0 };
	enum onu_errorcode err = ONU_STATUS_OK;
	enum onu_errorcode late = ONU_STATUS_OK;
	enum onu_errorcode ret;
	uint32_t i;
	static const uint32_t cop_ids[7] = { 9, 10, 26, 27, 2, 1, 34 };

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");

	/* STEP 1 — record, then quiesce. */
	for (i = 0; i < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; i++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
		entry.instance = ONU_GPE_ALL_PE_MASK;
		entry.index = i;
		ret = TABLE_GET(ctrl, &entry);
		if (ret) { err = ret; goto restore; }

		if (entry.data.bridge_port.valid) {
			bitmap[i >> 5] |= 1u << (i & 31);
			ret = gpe_bridge_port_valid_set(p_dev, i, 0);
			if (ret) { err = ret; goto restore; }
		}
	}

	for (i = 0; i < 7; i++) {
		enum cop_errorcode crc = cop_table_init(cop_ids[i], cop_ids[i]);

		if (crc == 8)			/* 8 IS SUCCESS */
			continue;
		if (crc == 0)			/* silent early exit, err stays OK */
			goto restore;
		err = (enum onu_errorcode)(-4000 - (int)crc);
		goto restore;
	}

	/* STEP 3 — clear the learning-limitation table. */
	for (i = 0; i < ONU_GPE_LEARNING_LIMITATION_TABLE_SIZE; i++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = ONU_GPE_LEARNING_LIMITATION_TABLE_ID;	/* 11 */
		entry.instance = 1;
		entry.index = i;
		ret = TABLE_READ(ctrl, &entry);			/* cmd 3 */
		if (ret) { err = ret; goto restore; }

		entry.data.message.data[0] &= ~0xFFFFu;
		ret = gpe_table_entry_write(p_dev, &entry);	/* cmd 4 */
		if (ret) { err = ret; goto restore; }
	}

	/* STEP 4 — re-add the default FID; it MUST land at index 0. */
	memset(&entry, 0, sizeof(entry));
	ret = gpe_fid_add(p_dev, &entry);
	if (ret == ONU_STATUS_OK && entry.index != 0)
		ret = (enum onu_errorcode)(-3099);
	if (ret) {
		ONU_DEBUG_ERR("Default FID add failed, ret=%d", ret);
		err = ret;
	}

restore:
	for (i = 0; i < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; i++) {
		if (!(bitmap[i >> 5] & (1u << (i & 31))))
			continue;
		ret = gpe_bridge_port_valid_set(p_dev, i, 1);
		if (ret) { late = ret; break; }
	}

	onu_lock_release(&ctrl->gpe_fwd_lock);
	return err ? err : late;
}

enum onu_errorcode gpe_fid_add(	struct onu_device *p_dev,
				struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memcpy(&(entry.data.message.data[0]), &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	ret = general_add(p_dev, &entry,
			  ONU_GPE_FID_HASH_TABLE_ID,
			  ONU_GPE_FID_ASSIGNMENT_TABLE_ID);
	in->index = entry.index;
	return ret;
}

/** The gpe_fid_delete function is used to delete an entry of the FID table.
*/
/** Hardware Programming Details:
	The FID table is not microcode supported.
	See hardware coprocessor microcode documentation.
*/
enum onu_errorcode gpe_fid_delete(struct onu_device *p_dev,
				  const struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	memcpy(&(entry.data.message.data[0]), &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	return general_delete(p_dev, &entry,
			      ONU_GPE_FID_HASH_TABLE_ID,
			      ONU_GPE_FID_ASSIGNMENT_TABLE_ID,
			      NULL);
}

/** The gpe_fid_get function is used to get an entry of the FID table.
*/
/** Hardware Programming Details:
	The FID table is not microcode supported.
	See hardware coprocessor microcode documentation.
*/
enum onu_errorcode gpe_fid_get(struct onu_device *p_dev,
			       const struct gpe_table_entry *in,
			       struct gpe_table_entry *out)
{
	struct gpe_table_entry entry;
	uint32_t tbl_index;
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;

	/* search if HASH exists */
	entry.id = ONU_GPE_FID_HASH_TABLE_ID;
	entry.index = 0;
	memcpy(&(entry.data.message.data[0]),
	       &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	if (entry.result == COP_STATUS_SUCCESS) {
		/* if HASH is found, extract start index */
		tbl_index = (entry.data.message.data[0] >> ONU_GPE_COP_NEXT_POS)
							& ONU_GPE_COP_NEXT_MSK;
	} else {
		return ONU_STATUS_ERR;
	}

	/* search for table entry */
	entry.id = ONU_GPE_FID_ASSIGNMENT_TABLE_ID;
	entry.index = tbl_index;
	memcpy(&(entry.data.message.data[0]), &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	if (entry.result == COP_STATUS_SUCCESS) {
		/* table entry found, entry exists  */
		memcpy(&(out->data.message.data[0]),
		       &(entry.data.message.data[0]),
		       sizeof(entry.data.fwd_id));
		out->index = entry.index;

		return ONU_STATUS_OK;
	} 

	return GPE_STATUS_NOT_AVAILABLE;
}


/** The gpe_ext_vlan_set function is used to set an entry to the tables:
 	extended_vlan_tbl
	vlan_rule_tbl
	vlan_treatment_tbl
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_set(struct onu_device *p_dev,
				    const struct gpe_ext_vlan *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint16_t vlan, vlan_idx;

	if (param->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_set", 2070, "param->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->max_vlans > ONU_GPE_MAX_VLANS) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_set", 2071, "param->max_vlans > ONU_GPE_MAX_VLANS");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->num_valid_rules > param->max_vlans) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_set", 2072, "param->num_valid_rules > param->max_vlans");
		return ONU751_VALUE_RANGE_ERR;
	}

	{
		uint32_t ew = cop_tbl_cfg[ONU_GPE_VLAN_RULE_TABLE_ID].entry_width / 32;

		if (ew != 0 && ew < 4 &&
		    (param->extended_vlan_tbl.vlan_rule_table_pointer % (4 / ew)) != 0)
			return GPE_STATUS_COP_INDEX_ALIGNMENT;
	}

	if (param->extended_vlan_tbl.vlan_rule_table_pointer >= ONU_GPE_VLAN_RULE_TABLE_SIZE ||
	    (uint32_t)param->extended_vlan_tbl.vlan_rule_table_pointer + param->max_vlans >
							ONU_GPE_VLAN_RULE_TABLE_SIZE)
		return ONU751_VALUE_RANGE_ERR;

	/* 1.) table entry set with idx on extended vlan table */
	entry.id = ONU_GPE_EXTENDED_VLAN_TABLE_ID;
	entry.index = param->index;
	memcpy(&entry.data.extended_vlan, &param->extended_vlan_tbl,
	       sizeof(entry.data.extended_vlan));

	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret || entry.result != COP_STATUS_SUCCESS)
		return ret;

	/* 2.) perform multiple table entry set on VLAN rule and treatment
		table starting with index vlan_table_index and increment */
	entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer;
	for (vlan = 0; vlan < param->max_vlans; vlan++) {
		/* write VLAN rule table */
		entry.id = ONU_GPE_VLAN_RULE_TABLE_ID;

		if (vlan < param->num_valid_rules) {
			memcpy(&entry.data.vlan_rule,
			       &(param->vlan_rule_tbl[vlan]),
			       sizeof(entry.data.vlan_rule));

			entry.data.vlan_rule.valid = 1; /* always valid */
			entry.data.vlan_rule.end = 0;
		} else {
			memset(&entry.data.vlan_rule, 0,
			       sizeof(entry.data.vlan_rule));
		}

		if (vlan >= param->num_valid_rules - 1)
			entry.data.vlan_rule.end = 1;

#ifdef ONU_COP_BUGFIX
		entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer +
			      vlan;
		ret = gpe_table_entry_write(p_dev, &entry);
#else
		ret = gpe_table_entry_add(p_dev, &entry);
#endif

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;

		/* write VLAN treatment table */
		entry.id = ONU_GPE_VLAN_TREATMENT_TABLE_ID;
		entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer;

		if (vlan < param->num_valid_rules) {
			memcpy(&entry.data.vlan_treatment,
			       &(param->vlan_treatment_tbl[vlan]),
			       sizeof(entry.data.vlan_treatment));

			entry.data.vlan_treatment.valid = 1; /* always valid */
		} else {
			memset(&entry.data.vlan_treatment, 0,
			       sizeof(entry.data.vlan_treatment));
		}

#ifdef ONU_COP_BUGFIX
		entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer +
			      vlan;
		ret = gpe_table_entry_write(p_dev, &entry);
#else
		ret = gpe_table_entry_add(p_dev, &entry);
#endif

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;
	}

	entry.id = ONU_GPE_VLAN_RULE_TABLE_ID;
	entry.index ++;
	vlan_idx = 2 - (entry.index & 0x1);
	if (vlan_idx < 2) {
		for (vlan = 0; vlan < vlan_idx; vlan++) {
			entry.data.vlan_rule.valid = 0; /* not valid */
			entry.data.vlan_rule.end = 0;
			ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_WRITE);
			entry.index++;

			if (ret || entry.result != COP_STATUS_SUCCESS)
				return ret;
		}
	}

	/* Store max VLANs track for the specified entry. */
	ctrl->vlan_max_track[param->index] = param->max_vlans;

	return ONU_STATUS_OK;
}

/** The gpe_ext_vlan_get function is used to get an entry from the tables:
 	extended_vlan_tbl
	vlan_rule_tbl
	vlan_treatment_tbl
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_get(struct onu_device *p_dev,
				    const struct gpe_ext_vlan_index *in,
				    struct gpe_ext_vlan *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint16_t vlan;
	uint16_t valid_vlan;
	uint32_t end, valid, max_vlans;
	uint16_t vlan_rule_table_pointer;

	if (in->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_get", 2185, "in->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	max_vlans = ctrl->vlan_max_track[in->index];

	/* 1.) table entry get with idx on extended VLAN table */
	entry.id = ONU_GPE_EXTENDED_VLAN_TABLE_ID;
	entry.index = in->index;
	ret = TABLE_GET(ctrl, &entry);


	if (ret || entry.result != COP_STATUS_SUCCESS)
		return ret;

	memcpy( &out->extended_vlan_tbl, &entry.data.extended_vlan,
		sizeof(entry.data.extended_vlan));

	memset(out->vlan_rule_tbl, 0, sizeof(out->vlan_rule_tbl));
	memset(out->vlan_treatment_tbl, 0, sizeof(out->vlan_treatment_tbl));

	out->num_valid_rules = 0;

	if (entry.data.extended_vlan.valid == 0)
		return ONU_STATUS_OK;

	vlan_rule_table_pointer =
		entry.data.extended_vlan.vlan_rule_table_pointer;

	/* 2.) perform multiple table entry get on VLAN rule and treatment table
	       and check for valid bits, stop at end bit */
	valid_vlan = 0;
	for (vlan = 0; vlan < max_vlans; vlan++) {

		entry.id = ONU_GPE_VLAN_RULE_TABLE_ID;
		entry.index = vlan_rule_table_pointer + vlan;

#ifdef ONU_COP_BUGFIX
		ret = TABLE_READ(ctrl, &entry);
#else
		ret = TABLE_GET(ctrl, &entry);
#endif

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;

		end = entry.data.vlan_rule.end;
		valid = entry.data.vlan_rule.valid;

		/* vlan_rule and vlan_treatment is always in sync */
		if (valid) {

			valid_vlan++;

			memcpy(	&(out->vlan_rule_tbl[vlan]),
				&entry.data.vlan_rule,
				sizeof(entry.data.vlan_rule));

			entry.id = ONU_GPE_VLAN_TREATMENT_TABLE_ID;
			entry.index = vlan_rule_table_pointer + vlan;

#ifdef ONU_COP_BUGFIX
			ret = TABLE_READ(ctrl, &entry);
#else
			ret = TABLE_GET(ctrl, &entry);
#endif

			if (ret || entry.result != COP_STATUS_SUCCESS)
				return ret;

			memcpy(	&(out->vlan_treatment_tbl[vlan]),
				&entry.data.vlan_treatment,
				sizeof(entry.data.vlan_treatment));

			if (end)
				break;
		}
	}

	out->num_valid_rules = valid_vlan;
	out->max_vlans = max_vlans;

	return ONU_STATUS_OK;
}

/** The gpe_ext_vlan_do function is used to perform a microcode sequence
	on the table:
 	extended_vlan_tbl
	vlan_rule_tbl
	vlan_treatment_tbl
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_do(struct onu_device *p_dev,
				   const struct gpe_table_entry *in,
				   struct gpe_table_entry *out)
{
	struct gpe_table_entry entry;
	enum cop_errorcode cop_ret;
	uint32_t cop_id;

	cop_id = GPE_TABLE_COP(ONU_GPE_EXTENDED_VLAN_TABLE_ID),

	entry.id = GPE_TABLE_ID(ONU_GPE_EXTENDED_VLAN_TABLE_ID);
	entry.instance = cop_id;
	entry.index = in->index;
	memcpy(&(entry.data.message.data[0]),
	       &(in->data.message.data[0]),
	       sizeof(entry.data.extended_vlan_in));

	ONU_DEBUG_MSG("[TSE5] SingleTagged:   0x%1x",
			entry.data.extended_vlan_in.SingleTagged);
	ONU_DEBUG_MSG("[TSE5] MultipleTagged: 0x%1x",
			entry.data.extended_vlan_in.MultipleTagged);

	ONU_DEBUG_MSG("[TSE5] rETY:           0x%04x",
			entry.data.extended_vlan_in.rETY);
	ONU_DEBUG_MSG("[TSE5] riPCP:          0x%1x,    riDEI: 0x%1x, "
		      "riVID: 0x%03x, riTPID: 0x%04x",
			entry.data.extended_vlan_in.riPCP,
			entry.data.extended_vlan_in.riDEI,
			entry.data.extended_vlan_in.riVID,
			entry.data.extended_vlan_in.riTPID);
	ONU_DEBUG_MSG("[TSE5] roPCP:          0x%1x,    roDEI: 0x%1x, "
		      "roVID: 0x%03x, roTPID: 0x%04x",
			entry.data.extended_vlan_in.roPCP,
			entry.data.extended_vlan_in.roDEI,
			entry.data.extended_vlan_in.roVID,
			entry.data.extended_vlan_in.roTPID);

	cop_ret = cop_table_entry_exec(&entry, 96, IF_VLAN_TRANSLATE);

	memcpy(	&(out->data.message.data[0]),
			&(entry.data.message.data[0]),
			sizeof(entry.data.extended_vlan_out));

	out->index = entry.index;

	if (cop_ret != COP_STATUS_SUCCESS)
		return cop_to_onu_errorcode(cop_ret, &entry);

	ONU_DEBUG_MSG("[TSE5] DSCP_TablePtr:   0x%1x",
			entry.data.extended_vlan_out.DSCP_TablePointer);
	ONU_DEBUG_MSG("[TSE5] discard:         0x%1x",
			entry.data.extended_vlan_out.discard);

	ONU_DEBUG_MSG("[TSE5] tatag:           0x%1x,       tbtag: 0x%1x,    "
		      "totag: 0x%1x,     titag: 0x%1x",
			entry.data.extended_vlan_out.tatag,
			entry.data.extended_vlan_out.tbtag,
			entry.data.extended_vlan_out.totag,
			entry.data.extended_vlan_out.titag);

	ONU_DEBUG_MSG("[TSE5] tbdscptopcp:  0x%1x",
			entry.data.extended_vlan_out.tbdscptopcp);
	ONU_DEBUG_MSG("[TSE5] tadscptopcp:  0x%1x",
			entry.data.extended_vlan_out.tadscptopcp);

	ONU_DEBUG_MSG("[TSE5] taVID:        0x%03x, taDEI:  0x%1x, "
		      "taPCP: 0x%1x, taTPID: 0x%04x",
			entry.data.extended_vlan_out.taVID,
			entry.data.extended_vlan_out.taDEI,
			entry.data.extended_vlan_out.taPCP,
			entry.data.extended_vlan_out.taTPID);

	ONU_DEBUG_MSG("[TSE5] tbVID:        0x%03x, tbDEI:  0x%1x, "
		      "tbPCP: 0x%1x, tbTPID: 0x%04x",
			entry.data.extended_vlan_out.tbVID,
			entry.data.extended_vlan_out.tbDEI,
			entry.data.extended_vlan_out.tbPCP,
			entry.data.extended_vlan_out.tbTPID);

	return ONU_STATUS_OK;
}

/** The gpe_ext_vlan_cfg_set function is used to configure the custom match.
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_custom_set(struct onu_device *p_dev,
					   const struct gpe_ext_vlan_custom *in)
{
	struct gpe_table_entry entry;
	enum cop_errorcode ret;
	uint32_t reg_cnt, cop_id;
	uint32_t *temp;

	entry.id = 0;

	cop_id = GPE_TABLE_COP(ONU_GPE_EXTENDED_VLAN_TABLE_ID);
	temp = (uint32_t *)in;

	for (reg_cnt = 0; reg_cnt < 8; reg_cnt++) {

		entry.index = (uintptr_t)COPLINK_COP_CUSTOM0 + reg_cnt;
		entry.instance = cop_id;

		memcpy(	&(entry.data.message.data[0]), temp, 4);
		temp++;

		ret = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);

		if (ret != COP_STATUS_SUCCESS)
			return ONU_STATUS_ERR;
	}

	return ONU_STATUS_OK;
}


/** The gpe_ext_vlan_cfg_get function is used to get the
    configuration for the custom match.
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_custom_get(struct onu_device *p_dev,
					   struct gpe_ext_vlan_custom *out)
{
	struct gpe_table_entry entry;
	enum cop_errorcode ret;
	uint32_t reg_cnt, cop_id;
	uint32_t *temp;

	entry.id = 0;

	cop_id = GPE_TABLE_COP(ONU_GPE_EXTENDED_VLAN_TABLE_ID);
	temp = (uint32_t *)out;

	for (reg_cnt = 0; reg_cnt < 8; reg_cnt++) {

		entry.index = (uintptr_t)COPLINK_COP_CUSTOM0 + reg_cnt;
		entry.instance = cop_id;

		ret = cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

		if (ret != COP_STATUS_SUCCESS)
			return ONU_STATUS_ERR;

		memcpy(	temp, &(entry.data.message.data[0]), 4);
		temp++;
	}

	return ONU_STATUS_OK;
}

/** The gpe_short_fwd_add function is used to add
	an entry to the short forwarding table.

	Use this function to add an entry to any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
STATIC enum onu_errorcode gpe_short_fwd_add_nolock(struct onu_device *p_dev,
						   struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_SHORT_FWD_TABLE_MAC_ID;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	return gpe_table_entry_do(p_dev, &entry, IF_FWD_ADD);
}

enum onu_errorcode gpe_short_fwd_add(struct onu_device *p_dev,
				     struct gpe_table_entry *in)
{
	enum onu_errorcode ret;

	_onu_lock_get(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = gpe_short_fwd_add_nolock(p_dev, in);
	onu_lock_release(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock);
	return ret;
}

/** The gpe_short_fwd_delete function is used to delete
	an entry from the short forwarding table.

	Use this function to delete an entry from any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
enum onu_errorcode gpe_short_fwd_delete(struct onu_device *p_dev,
					struct gpe_table_entry *in)
{
	enum onu_errorcode ret;

	_onu_lock_get(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_row_delete(p_dev, in);
	onu_lock_release(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock);
	return ret;
}

/** The gpe_short_fwd_relearn function is used to relearn
	an entry to the short forwarding table.

	Use this function to relearn an entry to any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
enum onu_errorcode gpe_short_fwd_relearn(struct onu_device *p_dev,
					 struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_SHORT_FWD_TABLE_MAC_ID;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	return gpe_table_entry_do(p_dev, &entry, IF_FWD_RELEARN);
}


/** The gpe_short_fwd_forward function is used to forward
	an entry to the short forwarding table.

	Use this function to relearn an entry to any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
enum onu_errorcode gpe_short_fwd_forward(struct onu_device *p_dev,
					 struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_SHORT_FWD_TABLE_MAC_ID;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	return gpe_table_entry_do(p_dev, &entry, IF_FWD_FORWARD);
}


enum onu_errorcode gpe_aging_trigger_set(struct onu_control *ctrl)
{
	uint8_t cmd[SSB_CMD_AGING_SIZE] = {0};

	cmd[0] = (uint8_t)GPE_SCE_CMD_AGING;

	if (ssb_cmd_write(ctrl->gpe_aging_trigger.lsa, sizeof(cmd), cmd) != 0)
		return GPE_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_aging_time_set_debug(struct onu_device *p_dev,
					    const struct sce_aging_time *in)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	enum cop_errorcode cop_ret;
	struct gpe_table_entry entry;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	entry.id = 0;
	entry.instance = ONU_GPE_COP_FWD;
	entry.index = (uintptr_t)COPLINK_COP_GLOBAL3;
	/* Prescale value calculation:
	 *
	 * Formula:
	 * time_tick = aging_time [s] / 128
	 * base_tick = 0.006711 s
	 * prescale_factor = time_tick / base_tick
	 *
	 * Implementation:
	 * time_tick = aging_time / 128
	 * prescale_factor = aging_time / 128 / 0.006711 = aging_time * 1.1641
	 *
	 * Nearest integer with shift:
	 * 1.1641 * 2^8 = 298,0...
	 * prescale_factor = aging_time * 298 >> 8
	 */

	/* check max range: 15,6 [h] * 3600 */
	if (in->aging_time > ONU_GPE_COP_AGE_MAX) {
		ONU_DEBUG_ASSERT751("gpe_aging_time_set_debug", 4228, "in->aging_time > ONU_GPE_COP_AGE_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	ONU_DEBUG_MSG("age time: %u", in->aging_time);

	prescale = (uint16_t)onu_round_div(
				((uint32_t)in->aging_time) *
					ONU_GPE_COP_PSCALE_FAC_SET,
				ONU_GPE_COP_PSCALE_DIV_SET);

	entry.data.message.data[0] = prescale;

	cop_ret = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);
	if (cop_ret != COP_STATUS_SUCCESS)
		return GPE_STATUS_ERR;

#ifdef ONU_COP_BUGFIX
	if (is_falcon_chip_a12()) {
#endif

		if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL) {
			ctrl->gpe_aging_trigger.lsa = fsqm_segment_alloc();
			if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL)
				return GPE_STATUS_ERR;
		}

		ret = gpe_aging_trigger_set(ctrl);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("Aging Process Trigger failed!");
			return ret;
		}

		fsqm_segment_free(ctrl->gpe_aging_trigger.lsa,
				  ctrl->gpe_aging_trigger.lsa, 1, 0);
		ctrl->gpe_aging_trigger.lsa = ONU_GPE_LLT_NIL;

#ifdef ONU_COP_BUGFIX
	}
#endif

	return ONU_STATUS_OK;
}

uint32_t gpe_aging_time_stored;

static enum onu_errorcode gpe_aging_time_modify(struct onu_device *p_dev,
						uint32_t aging_time)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	enum cop_errorcode cop_ret;
	struct gpe_table_entry entry;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	entry.id = 0;
	entry.instance = ONU_GPE_COP_FWD;
	entry.index = (uintptr_t)COPLINK_COP_GLOBAL3;
	/* Prescale value calculation:
	 *
	 * Formula:
	 * time_tick = aging_time [s] / 128
	 * base_tick = 0.006711 s
	 * prescale_factor = time_tick / base_tick
	 *
	 * Implementation:
	 * time_tick = aging_time / 128
	 * prescale_factor = aging_time / 128 / 0.006711 = aging_time * 1.1641
	 *
	 * Nearest integer with shift:
	 * 1.1641 * 2^8 = 298,0...
	 * prescale_factor = aging_time * 298 >> 8
	 */


	prescale = (uint16_t)onu_round_div(
				aging_time * ONU_GPE_COP_PSCALE_FAC_SET,
				ONU_GPE_COP_PSCALE_DIV_SET);

	entry.data.message.data[0] = prescale;

	cop_ret = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);
	if (cop_ret != COP_STATUS_SUCCESS)
		return GPE_STATUS_ERR;

#ifdef ONU_COP_BUGFIX
	if (!is_falcon_chip_a11()) {
#endif
	onu_timer_stop(ONU_TIMER_AGING_TRIG);

	ctrl->gpe_aging_trigger.ttrig = (aging_time * 1000) >> 7;

	if (ctrl->gpe_aging_trigger.ttrig) {
		if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL) {
			ctrl->gpe_aging_trigger.lsa = fsqm_segment_alloc();
			if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL)
				return GPE_STATUS_ERR;
		}

		ret = gpe_aging_trigger_set(ctrl);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("Aging Process Trigger failed!");
			return ret;
		}

		onu_timer_start(ONU_TIMER_AGING_TRIG,
				ctrl->gpe_aging_trigger.ttrig);
	} else {
		fsqm_segment_free(ctrl->gpe_aging_trigger.lsa,
				  ctrl->gpe_aging_trigger.lsa, 1, 0);
		ctrl->gpe_aging_trigger.lsa = ONU_GPE_LLT_NIL;
	}

#ifdef ONU_COP_BUGFIX
	}
#endif

	return ONU_STATUS_OK;
}
enum onu_errorcode gpe_aging_time_set(struct onu_device *p_dev,
				      const struct sce_aging_time *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	/* check max range: 15,6 [h] * 3600 */
	if (in->aging_time > ONU_GPE_COP_AGE_MAX) {
		ONU_DEBUG_ASSERT751("gpe_aging_time_set", 4318, "in->aging_time > ONU_GPE_COP_AGE_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	ONU_DEBUG_MSG("age time: %u", in->aging_time);

	if (gpe_aging_time_stored == in->aging_time)
		return ONU_STATUS_OK;			/* unchanged -> total no-op */

	gpe_aging_time_stored = in->aging_time;

	if (!ctrl->init)
		return ONU_STATUS_OK;			/* deferred; gpellme will drain it */

	return gpe_aging_time_modify(p_dev, in->aging_time);
}

enum onu_errorcode gpe_aging_time_modify_apply(struct onu_device *p_dev, uint32_t aging_time)
{
	return gpe_aging_time_modify(p_dev, aging_time);
}

enum onu_errorcode gpe_aging_time_get(	struct onu_device *p_dev,
					struct sce_aging_time *out)
{

	enum cop_errorcode cop_ret;
	struct gpe_table_entry entry;

	entry.id = 0;
	entry.instance = ONU_GPE_COP_FWD;
	entry.index = (uintptr_t)COPLINK_COP_GLOBAL3;
	/* Prescale value calculation:
	 *
	 * Formula:
	 * first part see set function
	 * => aging_time = time_tick * 128
	 * => aging_time = prescale_factor * base_tick * 128
	 * => aging_time = prescale_factor * 0.85888
	 *
	 * Nearest integer with shift:
	 * 0.859008 * 2^7 = 109,95 ~110
	 * => t_age [s] = prescale_factor * 110 >> 7
	 */
	cop_ret = cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

	if (cop_ret != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	prescale = entry.data.message.data[0];

	out->aging_time = (uint16_t)onu_round_div(
					((uint32_t)prescale) *
						ONU_GPE_COP_PSCALE_FAC_GET,
					ONU_GPE_COP_PSCALE_DIV_GET);

	return ONU_STATUS_OK;
}
enum onu_errorcode gpe_age_get(	struct onu_device *p_dev,
				struct gpe_table_entry *in,
				struct sce_mac_entry_age *out)
{

	enum cop_errorcode cop_ret;
	uint32_t cop_id, table_id, key_len, orig_id, orig_instance;
	uint8_t t_learn;
	uint16_t t_now, time_tick;

	/* aging is supported for MAC unicast short forwarding only */
	if (in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID) {
		ONU_DEBUG_ASSERT751("gpe_age_get", 4380, "in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID");
		return ONU751_VALUE_RANGE_ERR;
	}

	cop_id = GPE_TABLE_COP(in->id);
	table_id = GPE_TABLE_ID(in->id);
	orig_id = in->id;
	orig_instance = in->instance;

	in->id = table_id;
	in->instance = cop_id;
	key_len = cop_tbl_cfg[orig_id].key_len;

	cop_ret = cop_table_entry_searchr(in, key_len);

	in->id = orig_id;
	in->instance = orig_instance;

	out->ticks = 0;
	out->age = 0;

	if (cop_ret != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	/* Age calculation:
	 *
	 * Formula:
	 * t_age = (t_now - t_learn) * time_tick
	 * time_tick = base_tick * prescale_factor
	 * base_tick = 0.006711 s
	 *
	 * t_age = (t_now - t_learn) * 0.006711 * prescale_factor

	 * Implementation:
	 * details see function above ...
	 * t_age = (t_now - t_learn) * prescale_factor * 110 >> 14
	 */
	t_learn = (in->data.message.data[2] >> LINKC2_TIMESTAMP_OFFSET) &
							  LINKC2_TIMESTAMP_MASK;

	t_now = timestamp_now < t_learn ? timestamp_now + 256 : timestamp_now;

	time_tick = (prescale * ONU_GPE_COP_PSCALE_FAC_GET) >> 14;
	ONU_DEBUG_MSG("prescale: %i, time_tick: %i, t_now: %i, t_learn: %i",
			prescale, time_tick, t_now, t_learn);

	out->ticks = (uint16_t)(t_now - t_learn);
	if (time_tick)
		out->age = 1 + (uint16_t)(t_now - t_learn) * time_tick;
	else
		out->age = 4095;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_age(struct onu_device *p_dev,
			   struct gpe_table_entry *in)
{

	enum cop_errorcode cop_ret;
	uint32_t cop_id, table_id, orig_id, orig_instance;

	if (in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID) {
		ONU_DEBUG_ASSERT751("gpe_age", 4441, "in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID");
		return ONU751_VALUE_RANGE_ERR;
	}

	cop_id = GPE_TABLE_COP(in->id);
	table_id = GPE_TABLE_ID(in->id);
	orig_id = in->id;
	orig_instance = in->instance;

	in->id = table_id;
	in->instance = cop_id;

	cop_ret = cop_table_entry_exec(in, 0, IF_FWD_AGE);

	in->id = orig_id;
	in->instance = orig_instance;

	if (cop_ret != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}


/** The gpe_cop_debug_set function is used to set/reset
	the debug mode on one specific COP.
	This function is used for debugging only.
*/
enum onu_errorcode gpe_cop_debug_set(struct onu_device *p_dev,
				     const struct gpe_cop_tracing *in)
{
	UNUSED_PARAM_DEV;
	if (in->cop_idx >= ONU_GPE_NUMBER_OF_COP) {
		ONU_DEBUG_ASSERT751("gpe_cop_debug_set", 4471, "in->cop_idx >= ONU_GPE_NUMBER_OF_COP");
		return ONU751_VALUE_RANGE_ERR;
	}

#ifdef INCLUDE_COP_DEBUG
	return (enum onu_errorcode)cop_debug_set(in->cop_idx, in->trace_enable ? 1 : 0);
#else
	return ONU_STATUS_OK;
#endif
}

enum onu_errorcode gpe_cop_debug_server(struct onu_device *p_dev,
					const struct gpe_cop_debug *in)
{
	UNUSED_PARAM_DEV;
#ifdef INCLUDE_COP_DEBUG
	cop_debug_server(in->stepcnt, in->copmsk);
#endif

	return ONU_STATUS_OK;
}



enum onu_errorcode gpe_cop_table0_read(struct onu_device *p_dev,
				       struct gpe_table_entry *entry)
{
	return (enum onu_errorcode)cop_table0_read(entry);
}

enum onu_errorcode gpe_sce_constant_set(struct onu_control *ctrl,
					const uint32_t idx,
					const uint32_t val)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = idx;
	entry.data.constants.entry_data = val;
	
	return gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
}

enum onu_errorcode gpe_sce_constant_get(struct onu_control *ctrl,
					const uint32_t idx,
					uint32_t *val)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = idx;

	ret = gpe_table_entry_intresp(ctrl, &entry, ONU_GPE_COP_READ);
	if (ret == ONU_STATUS_OK)
		*val = entry.data.constants.entry_data;

	return ret;
}

/** Put all PEs in packet mode (sync = 0) */
enum onu_errorcode gpe_sce_process_mode_set(struct onu_control *ctrl,
					    enum sce_process_mode mode)
{
	enum onu_errorcode ret;

	ret = gpe_sce_constant_set (ctrl,
		ONU_GPE_CONST_PACKET_ENABLE,
		(mode == SCE_MODE_PACKET ? 1 : 0));
	if (ret != 0) {
		return ONU_STATUS_FW_PACKET_ERR;
	}

	return ONU_STATUS_OK;
}

static enum onu_errorcode gpe_sce_pcp_decoding_init(struct onu_control *ctrl)
{
	struct gpe_table_entry entry;
	enum pe_errorcode error;
	/* PCP decoding table according to IEEE802.1ad*/
	uint8_t priority[ONU_GPE_PCP_DECODING_TABLE_SIZE] = {
		0, 1, 2, 3, 4, 5, 6, 7,
		0, 1, 2, 3, 4, 4, 6, 7,
		0, 1, 2, 2, 4, 4, 6, 7,
		0, 0, 2, 2, 4, 4, 6, 7
	};
	uint8_t de[ONU_GPE_PCP_DECODING_TABLE_SIZE] = {
		0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 1, 0, 0, 0,
		0, 0, 1, 0, 1, 0, 0, 0,
		1, 0, 1, 0, 1, 0, 0, 0
	};
	uint8_t i;

	memset(&entry, 0, sizeof(entry));

	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.id = ONU_GPE_PCP_DECODING_TABLE_ID;

	for (i = 0; i < ONU_GPE_PCP_DECODING_TABLE_SIZE; i++) {
		entry.index = i;

		entry.data.pcp_decoding.priority = priority[i];
		entry.data.pcp_decoding.color = 0;
		entry.data.pcp_decoding.de = de[i];

		error = (enum pe_errorcode)gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
		if (error)
			return (enum onu_errorcode)error;
	}

	return 0;
}

static enum onu_errorcode gpe_sce_pcp_encoding_init(struct onu_control *ctrl)
{
	struct gpe_table_entry entry;
	enum pe_errorcode error;
	uint32_t i;

	memset(&entry, 0, sizeof(entry));

	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.id = ONU_GPE_PCP_ENCODING_TABLE_ID;

	for (i = 0; i < ONU_GPE_PCP_ENCODING_TABLE_SIZE; i++) {
		entry.index = i;
		entry.data.pcp_encoding.pcp = i % 8;

		error = (enum pe_errorcode)gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
		if (error)
			return (enum onu_errorcode)error;
	}

	return 0;
}


uint32_t gpe_vinax_tag_word;

enum onu_errorcode gpe_sce_pe_init(struct onu_device *p_dev)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t table_id, i;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	for (table_id = 0; table_id < sce_table_cfg_size; table_id++) {
		ret = sce_pe_table_init(ctrl, table_id);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	/* special initalization for constants table */

	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	{
		static const uint8_t const_order[] = {
			ONU_GPE_CONST_VID, ONU_GPE_CONST_DEFAULT_DSCP, ONU_GPE_CONST_UNUSED0,
			ONU_GPE_CONST_FWD_TABLESIZE, ONU_GPE_CONST_TPID_CD, ONU_GPE_CONST_TPID_AB,
			ONU_GPE_CONST_ADDED_LATENCY, ONU_GPE_CONST_UNUSED1, 12, 33, 23, 24,
			ONU_GPE_CONST_METER_L2_MODE, 18, ONU_GPE_CONST_DEFAULT_FID, 19, 20, 22,
		};

		for (i = 0; i < ARRAY_SIZE(const_order); i++) {
			uint32_t val = 0;

			switch (const_order[i]) {
			case ONU_GPE_CONST_FWD_TABLESIZE:
				val = cop_tbl_cfg[ONU_GPE_SHORT_FWD_TABLE_MAC_ID].size << 16;
				break;
			case ONU_GPE_CONST_TPID_CD:
				val = (ONU_ETHERTYPE_CVLAN << 16) | ONU_ETHERTYPE_QINQ;
				break;
			case ONU_GPE_CONST_TPID_AB:
				val = (ONU_ETHERTYPE_SVLAN << 16) | ONU_ETHERTYPE_CVLAN;
				break;
			case 18:
				gpe_vinax_tag_word = 0x8100000aU;
				val = 0x8100000aU;
				break;
			default:
				break;
			}
			entry.index = const_order[i];
			entry.data.constants.entry_data = val;
			ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
			if (ret != 0)
				return ret;
		}
		for (i = 7; i != (uint32_t)-1; i--) {	/* idx 0x2e - i, data i */
			entry.index = 0x2e - i;
			entry.data.constants.entry_data = i;
			ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
			if (ret != 0)
				return ret;
		}
	}

	for (i = 0; i < 4; i++) {
		uint32_t seg_req = 8, seg = 0, map[3];

		ret = gpe_vlan_segment_create(p_dev, &seg_req, &seg);
		if (ret != 0)
			return ret;
		map[0] = i; map[1] = 0; map[2] = seg;	/* {index, valid=0, pointer=seg} */
		ret = gpe_vlan_segment_map_set(p_dev, map);
		if (ret != 0)
			return ret;
	}
	{
		uint32_t mb_req = 32, mb_out[2] = { 0, 0 };

		ret = gpe_meter_block_create(p_dev, &mb_req, mb_out);
		if (ret != 0)
			return ret;
		ret = gpe_sce_constant_set(ctrl, 22, mb_out[1]);	/* base meter id */
		if (ret != 0)
			return ret;
	}

	ret = gpe_sce_pcp_decoding_init(ctrl);
	if (ret != 0)
		return ret;

	ret = gpe_sce_pcp_encoding_init(ctrl);
	if (ret != 0)
		return ret;

	{
		struct gpe_table_entry fid_entry;

		memset(&fid_entry, 0, sizeof(fid_entry));
		ret = gpe_fid_add(p_dev, &fid_entry);
		if (ret == ONU_STATUS_OK && fid_entry.index != 0)
			ret = (enum onu_errorcode)(-3099);
		if (ret != 0) {
			ONU_DEBUG_ERR("Default FID add failed, ret=%d", ret);
			return ret;
		}
	}

	return 0;
}

enum onu_errorcode gpe_sce_constants_get(struct onu_device *p_dev,
					 struct gpe_sce_constants *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;
	uint32_t pe[51];
	uint32_t i;

	for (i = 0; i < ARRAY_SIZE(pe); i++) {
		ret = gpe_sce_constant_get(ctrl, i, &pe[i]);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	memset(param, 0, sizeof(*param));

	param->packet_processing_enable = pe[0];

	param->eapol_transparent_enable = pe[1] & 0x1u;

	param->default_outer_vid = (uint16_t)(pe[2] & 0xFFFFu);
	param->default_inner_vid = (uint16_t)((pe[2] >> 16) & 0xFFFFu);

	param->default_dscp = pe[3];

	param->vlan_unaware_l3_mc = pe[4];

	param->fwd_table_size = pe[5];

	param->tpid_c = (uint16_t)(pe[6] & 0xFFFFu);
	param->tpid_d = (uint16_t)((pe[6] >> 16) & 0xFFFFu);

	param->tpid_a = (uint16_t)(pe[7] & 0xFFFFu);
	param->tpid_b = (uint16_t)((pe[7] >> 16) & 0xFFFFu);

	param->global_timer = pe[8];

	param->added_latency = pe[9];

	param->pcp_max_prio        = pe[10] & 0x7u;
	param->pcp_max_prio_enable = (pe[10] >> 3) & 0x1u;
	param->trunking_enable     = (pe[10] >> 4) & 0x1u;
	param->triple_trunking     = (pe[10] >> 5) & 0x1u;
	param->tcp_pingpong        = (pe[10] >> 6) & 0x1u;

	param->unused2 = pe[11];

	param->tci_disable    = pe[12] & 0x1u;
	param->dual_if_enable = (pe[12] >> 1) & 0x1u;

	param->ani_exception_meter_id = pe[13] & 0x1FFu;
	param->ani_exception_enable   = (pe[13] >> 9) & 0x1u;

	param->vlan_trunking = pe[15] & 0x1u;

	param->meter_l2_only_enable = pe[17] & 0x1u;

	param->vinax_tag = pe[18];

	param->l4_disable            = pe[19] & 0x1u;
	param->l3_disable            = (pe[19] >> 1) & 0x1u;
	param->common_ip_handling_en = (pe[19] >> 2) & 0x1u;
	param->lrn_full_fwd          = (pe[19] >> 3) & 0x1u;

	param->default_outer_pbit        = pe[20] & 0x7u;
	param->default_outer_pbit_enable = (pe[20] >> 3) & 0x1u;
	param->ani_pcp_en                = (pe[20] >> 4) & 0x1u;

	param->uxc_meter_id     = pe[21] & 0x1FFu;
	param->uxc_meter_enable = (pe[21] >> 15) & 0x1u;

	param->vlan_meter_offset = pe[22] & 0x1FFu;

	param->transparent_mask = pe[23];

	param->extraction_mask = pe[24];

	param->drop_mask = pe[33];

	param->traffic_class_map[0] = pe[39] & 0x7u;
	param->traffic_class_map[1] = pe[40] & 0x7u;
	param->traffic_class_map[2] = pe[41] & 0x7u;
	param->traffic_class_map[3] = pe[42] & 0x7u;
	param->traffic_class_map[4] = pe[43] & 0x7u;
	param->traffic_class_map[5] = pe[44] & 0x7u;
	param->traffic_class_map[6] = pe[45] & 0x7u;
	param->traffic_class_map[7] = pe[46] & 0x7u;


	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_sce_constants_set(struct onu_device *p_dev,
					 const struct gpe_sce_constants *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;
	uint32_t pe[51];
	uint32_t i;

	if (param->ani_exception_meter_id >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_sce_constants_set", 5845, "param->ani_exception_meter_id >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}

	for (i = 0; i < ARRAY_SIZE(pe); i++) {
		ret = gpe_sce_constant_get(ctrl, i, &pe[i]);
		if (ret != ONU_STATUS_OK)
			return ret;
	}


	pe[1] = param->eapol_transparent_enable & 0x1u;

	pe[2] = ((uint32_t)param->default_inner_vid << 16) | param->default_outer_vid;

	pe[3] = param->default_dscp;

	pe[4] = param->vlan_unaware_l3_mc;

	pe[5] = param->fwd_table_size;

	pe[6] = ((uint32_t)param->tpid_d << 16) | param->tpid_c;

	pe[7] = ((uint32_t)param->tpid_b << 16) | param->tpid_a;

	pe[8] = param->global_timer;

	pe[9] = param->added_latency;

	pe[10] = (pe[10] & ~0x7Fu)
	       | (param->pcp_max_prio & 0x7u)
	       | ((param->pcp_max_prio_enable != 0) << 3)   /* CLASS A */
	       | ((param->trunking_enable     != 0) << 4)   /* CLASS A */
	       | ((param->triple_trunking  & 0x1u) << 5)    /* CLASS B */
	       | ((param->tcp_pingpong     & 0x1u) << 6);   /* CLASS B */

	pe[11] = param->unused2;

	pe[12] = (param->tci_disable & 0x1u) | ((param->dual_if_enable & 0x1u) << 1);

	pe[13] = (param->ani_exception_meter_id & 0x1FFu)
	       | ((param->ani_exception_enable != 0) << 9);   /* CLASS A */

	pe[15] = (pe[15] & ~0x1u) | (param->vlan_trunking & 0x1u);

	pe[17] = param->meter_l2_only_enable & 0x1u;

	gpe_vinax_tag_word = param->vinax_tag;
	pe[18] = param->vinax_tag;

	pe[19] = (param->l4_disable             != 0)
	       | ((param->l3_disable            != 0) << 1)
	       | ((param->common_ip_handling_en != 0) << 2)
	       | ((param->lrn_full_fwd           != 0) << 3);

	pe[20] = (pe[20] & ~0x1Fu)
	       | (param->default_outer_pbit & 0x7u)
	       | ((param->default_outer_pbit_enable != 0) << 3)  /* CLASS A */
	       | ((param->ani_pcp_en & 0x1u) << 4);                /* CLASS B */

	pe[21] = (pe[21] & ~0x81FFu)
	       | (param->uxc_meter_id & 0x1FFu)
	       | ((param->uxc_meter_enable & 0x1u) << 15);   /* CLASS B */

	pe[22] = param->vlan_meter_offset & 0x1FFu;

	pe[23] = param->transparent_mask;

	pe[24] = param->extraction_mask;

	pe[33] = param->drop_mask;

	pe[39] = param->traffic_class_map[0] & 0x7u;
	pe[40] = param->traffic_class_map[1] & 0x7u;
	pe[41] = param->traffic_class_map[2] & 0x7u;
	pe[42] = param->traffic_class_map[3] & 0x7u;
	pe[43] = param->traffic_class_map[4] & 0x7u;
	pe[44] = param->traffic_class_map[5] & 0x7u;
	pe[45] = param->traffic_class_map[6] & 0x7u;
	pe[46] = param->traffic_class_map[7] & 0x7u;


	for (i = 1; i < ARRAY_SIZE(pe); i++) {
		ret = gpe_sce_constant_set(ctrl, i, pe[i]);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_fid_add(struct onu_device *p_dev,
				    const struct gpe_vlan_fid_in *in,
				    struct gpe_vlan_fid_out *out)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct gpe_table_entry entry_add;

	if (in->vlan_1 == 0) {
		ONU_DEBUG_ASSERT751("gpe_vlan_fid_add", 5983, "in->vlan_1 == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry_add, 0, sizeof(entry_add));

	entry_add.data.fwd_id.vid_outer = in->vlan_1 & 0xFFF;

	ret = gpe_fid_add(p_dev, &entry_add);
	if (ret == ONU_STATUS_OK)
		out->fid = entry_add.index;

	return ret;
}

enum onu_errorcode gpe_vlan_fid_get(struct onu_device *p_dev,
				    const struct gpe_vlan_fid_in *in,
				    struct gpe_vlan_fid_out *out)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct gpe_table_entry entry_in, entry_out;

	if (in->vlan_1 == 0) {
		ONU_DEBUG_ASSERT751("gpe_vlan_fid_get", 6007, "in->vlan_1 == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry_in, 0, sizeof(entry_in));
	memset(&entry_out, 0, sizeof(entry_out));

	entry_in.data.fwd_id.vid_outer = in->vlan_1 & 0xFFF;

	ret = gpe_fid_get(p_dev, &entry_in, &entry_out);
	if (ret != ONU_STATUS_OK)
		return ret;

	out->fid = entry_out.index;

	return ret;
}

enum onu_errorcode gpe_vlan_fid_delete(struct onu_device *p_dev,
				       const struct gpe_vlan_fid_in *in)
{
	struct gpe_table_entry entry;

	if (in->vlan_1 == 0) {
		ONU_DEBUG_ASSERT751("gpe_vlan_fid_delete", 6029, "in->vlan_1 == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry, 0, sizeof(entry));
	entry.data.fwd_id.vid_outer = in->vlan_1 & 0xFFF;

	return gpe_fid_delete(p_dev, &entry);
}

#if defined(INCLUDE_DUMP)

#ifdef LINUX
#include <linux/unaligned.h>
#endif

static const char *type[] = {
	"ARRAY",
	"VARRAY",
	"LIST",
	"LLIST",
	"HASH",
	"ILLEGAL",
	"ILLEGAL",
	"ILLEGAL"
};

static const char *coptype[] = {
	"FID",
	"FWD",
	"TAG",
	"TBL",
	"MSF",
	"EXT",
	"NONE",
	"NONE",
	"NONE"
};

void gpe_table_dump(struct seq_file *s)
{
	struct gpe_table_entry table0;
	uint16_t cnt;
	uint32_t data[8]; /* max entry width is 256 bit */
	enum onu_errorcode ret;
	uint16_t cop_id;
	uint32_t tableid;

	char *tabletype;
	uint32_t size;
	uint32_t entry_width;
	uint32_t key_size;
	uint32_t counter;
	uint32_t base;
	uint32_t data_mask;
	uint32_t aux_v;
	uint32_t aux;
	uint32_t func;

	seq_printf(s, "TSE: Table: Type: Size: Entry: Key: Counter: Base: "
		      "Data Mask: AUXv: AUX: Func: Name:\n");

	for (cop_id = 0; cop_id < 6; cop_id++) {
		seq_printf(s, "----------------------------------------------"
			      "----------------------------------------------"
			      "-------------\n");

		for (cnt = 1; cnt < 8; cnt++) {
			table0.id = 0;
			table0.instance = cop_id;

			for (tableid = 0; tableid <= 2; tableid++) {
				table0.index = 0x000 + (cnt*4) + tableid;
				ret		= (enum onu_errorcode)cop_table0_read(&table0);
				if (ret) /* stop upon error while data read */
					break;
				data[tableid] 	= table0.data.message.data[0];
			}

			data_mask = (data[0] >> 16) & 0xFFFF;
			key_size = onu_gpe_cop_keysize[(data[0] >> 8) & 0x7];
			entry_width =
				onu_gpe_cop_entrysize[(data[0] >> 6) & 0x3];
			func = (data[0] >>  3) & 0x7;
			tabletype = (char *) type[(data[0] >>  0) & 0x7];

			size	= (data[1] >> 16) & 0xFFFF;
			base	= (data[1] >>  0) & 0xFFFF;

			aux_v	= (data[2] >> 31) & 0x1;
			counter	= (data[2] >> 16) & 0x3FF;
			aux 	= (data[2] >>  0) & 0xFFFF;

			if (size > 0) {
				seq_printf(s, "%4i %2i %6s "
					      "%6i "
					      "%6i "
					      "%6i "
					      "%6i  "
					      "0x%04x "
					      "0x%04x %6i 0x%04x %6i "
					      "%s\n",
					cop_id, cnt, tabletype,
					size,
					entry_width,
					key_size,
					counter,
					base,
					data_mask, aux_v, aux, func,
					cop_tbl_cfg[cop_id*8 + cnt].name);
			}
		}
	}

	if (ret)
		seq_printf(s,
			   "there was an error during table0 register read\n");
}

struct table_meta_info {
	uint32_t cop_id;
	uint32_t tableid;
	uint32_t tabletype;
	uint32_t entry_id;
	uint32_t entry_width;
	uint32_t func;
	uint32_t data_mask;
	uint32_t wordsize;
	uint32_t key_size;
	uint32_t counter;
	uint32_t base;
	uint32_t size;
	uint32_t aux;
	uint32_t aux_v;
};

STATIC void gpe_default_cop_table_entry(struct seq_file *s,
					const uint16_t cnt,
					struct table_meta_info *m,
					uint32_t *data)
{
	int16_t msg;
	uint32_t next;

#ifndef ONU_COP_FLIP_DUMPS
	switch (m->key_size) {
			case 16:
				seq_printf(s, "%04x", (data[0] >> 16) & 0xFFFF);
				seq_printf(s, "(%04x) ", data[0] & 0xFFFF);
			for (msg = 1; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 32:
				seq_printf(s, "(%08x) ", data[0]);
			for (msg = 1; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 64:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x) ", data[1]);
			for (msg = 2; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 96:
				for (msg = 0; msg < 2; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 128:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x) ", data[3]);
			for (msg = 4; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 144:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x) ", data[3]);
				seq_printf(s, "%04x", (data[4] >> 16) & 0xFFFF);
				seq_printf(s, "(%04x) ", data[4] & 0xFFFF);
			for (msg = 5; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 160:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[3]);
				seq_printf(s, "%08x) ", data[4]);
			for (msg = 5; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;

			default:
			for (msg = 0; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
		}
#else
	switch (m->key_size) {
			case 16:
			for (msg = m->wordsize-1; msg > 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "%04x", (data[0] >> 16) & 0xFFFF);
				seq_printf(s, "(%04x) ", data[0] & 0xFFFF);
				break;
			case 32:
			for (msg = m->wordsize-1; msg > 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x) ", data[0]);
				break;
			case 64:
			for (msg = m->wordsize-1; msg > 1; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;
			case 96:
				for (msg = 1; msg >= 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 128:
			for (msg = m->wordsize-1; msg > 3; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x ", data[3]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;
			case 144:
			for (msg = m->wordsize-1; msg > 4; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%04x) ", data[4] & 0xFFFF);
				seq_printf(s, "%04x", (data[4] >> 16) & 0xFFFF);
				seq_printf(s, "(%08x ", data[3]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;
			case 160:
			for (msg = m->wordsize-1; msg > 4; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x ", data[4]);
				seq_printf(s, "%08x ", data[3]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;

			default:
			for (msg = m->wordsize-1; msg >= 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				break;
		}
	msg = m->wordsize;
#endif
	if (m->tabletype == ONU_GPE_COP_LLIST) {

		next = (data[msg-1] >> 16) & 0x3FFF;
		next = (next - m->base) / m->entry_width;

		if ((data[msg-1] & (1<<30)) == 0) {
			if (next >= m->size)
				seq_printf(s, "->[%i (ILLEGAL)] ", next);
			else
				seq_printf(s, "->[%i] ", next);
		}

		if ((m->base + cnt * m->entry_width) == m->aux)
			seq_printf(s, "<-AUX ");
	}

	if (m->entry_id == ONU_GPE_VLAN_RULE_TABLE_ID) {
		if (data[msg-1] & (1<<29))
			seq_printf(s, "DEF ");
	}

	if (m->tabletype == ONU_GPE_COP_VARRAY ||
	    m->tabletype == ONU_GPE_COP_LIST   ||
	    m->tabletype == ONU_GPE_COP_LLIST  ||
	    m->tabletype == ONU_GPE_COP_HASH ) {

		if (data[msg-1] & (1<<31))
			seq_printf(s, "V ");
	}

	if (m->tabletype == ONU_GPE_COP_LIST ||
	    m->tabletype == ONU_GPE_COP_LLIST) {

		if (data[msg-1] & (1<<30))
			seq_printf(s, "E ");
	}

	seq_printf(s, "\n");
}

STATIC void cprintf(struct seq_file *s, const char *fmt, const uint32_t val)
{
	if(val)
		seq_printf(s, fmt, val);
	else
		seq_printf(s, "; ");
}

STATIC void cprintfe(struct seq_file *s, const char *fmt,
		     const uint8_t p, const uint32_t val)
{
	if (val) {
		seq_printf(s, fmt, val);
	} else {
		switch(p) {
		case 4: seq_printf(s, ";    "); break;
		case 3: seq_printf(s, ";   "); break;
		case 2: seq_printf(s, ";  "); break;
		default: seq_printf(s, "; "); break;
		}
	}
}

STATIC void gpe_custom_ext_vlan_table_entry(struct seq_file *s,
					    const uint32_t no,
					    struct table_meta_info *meta,
					    uint32_t *data)
{
	struct gpe_extended_vlan_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "out tpid;");
		seq_printf(s, "in tpid;");
		seq_printf(s, "vlan rule pointer;");
		seq_printf(s, "dscp pointer\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	seq_printf(s, "%d", no);
	cprintf(s, ";0x%04x", entry.output_tpid);
	cprintf(s, ";0x%04x", entry.input_tpid);
	cprintfe(s, ";%4d", 4, entry.vlan_rule_table_pointer);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_ext_vlan_rule_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_vlan_rule_table entry;

	if (data == NULL) {
		seq_printf(s, ";;;enable;;;ethertype filter;;;;;outer;;;;;;;"
					 "inner;;;;;;\n");
		seq_printf(s, "no;");
		seq_printf(s, "end;");
		seq_printf(s, "def;");
		seq_printf(s, "two;");
		seq_printf(s, "one;");
		seq_printf(s, "zero;");
		seq_printf(s, "5;");
		seq_printf(s, "4;");
		seq_printf(s, "3;");
		seq_printf(s, "2;");
		seq_printf(s, "1;");
		seq_printf(s, "de enable;");
		seq_printf(s, "de filter;");
		seq_printf(s, "input tpid enable;");
		seq_printf(s, "vid enable;");
		seq_printf(s, "vid filter;");
		seq_printf(s, "priority enable;");
		seq_printf(s, "priority filter;");
		seq_printf(s, "de enable;");
		seq_printf(s, "de filter;");
		seq_printf(s, "input tpid enable;");
		seq_printf(s, "vid enable;");
		seq_printf(s, "vid filter;");
		seq_printf(s, "priority enable;");
		seq_printf(s, "priority filter\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.end);
	cprintf(s, ";%d", entry.def);
	cprintf(s, ";%d", entry.two_enable);
	cprintf(s, ";%d", entry.one_enable);
	cprintf(s, ";%d", entry.zero_enable);
	cprintf(s, ";%d", entry.ethertype_filter5_enable);
	cprintf(s, ";%d", entry.ethertype_filter4_enable);
	cprintf(s, ";%d", entry.ethertype_filter3_enable);
	cprintf(s, ";%d", entry.ethertype_filter2_enable);
	cprintf(s, ";%d", entry.ethertype_filter1_enable);
	cprintf(s, ";%d", entry.outer_de_enable);
	cprintf(s, ";%d", entry.outer_de_filter);
	cprintf(s, ";%d", entry.outer_input_tpid_enable);
	cprintf(s, ";%d", entry.outer_vid_enable);
	cprintfe(s, ";%4d", 4, entry.outer_vid_filter);
	cprintf(s, ";%d", entry.outer_priority_enable);
	cprintf(s, ";%d", entry.outer_priority_filter);
	cprintf(s, ";%d", entry.inner_de_enable);
	cprintf(s, ";%d", entry.inner_de_filter);
	cprintf(s, ";%d", entry.inner_input_tpid_enable);
	cprintf(s, ";%d", entry.inner_vid_enable);
	cprintfe(s, ";%4d", 4, entry.inner_vid_filter);
	cprintf(s, ";%d", entry.inner_priority_enable);
	cprintf(s, ";%d", entry.inner_priority_filter);
	seq_printf(s, "\n");
}

STATIC void
gpe_custom_ext_vlan_treatment_table_entry(struct seq_file *s,
					  const uint32_t no,
					  struct table_meta_info *meta,
					  uint32_t *data)
{
	struct gpe_vlan_treatment_table entry;

	if (data == NULL) {
		seq_printf(s, ";;;;tagb;tagb;tagb;taga;taga;taga\n");
		seq_printf(s, "no;");
		seq_printf(s, "inner not generate;");
		seq_printf(s, "outer not generate;");
		seq_printf(s, "discard enable;");
		seq_printf(s, "tpid;");
		seq_printf(s, "vid;");
		seq_printf(s, "treatment;");
		seq_printf(s, "tpid;");
		seq_printf(s, "vid;");
		seq_printf(s, "treatment\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.inner_not_generate);
	cprintf(s, ";%d", entry.outer_not_generate);
	cprintf(s, ";%d", entry.discard_enable);
	cprintf(s, ";%d", entry.tagb_tpid_treatment);
	cprintfe(s, ";%4d", 4, entry.tagb_vid_treatment);
	cprintfe(s, ";%2d", 2, entry.tagb_treatment);
	cprintf(s, ";%d", entry.taga_tpid_treatment);
	cprintfe(s, ";%4d", 4, entry.taga_vid_treatment);
	cprintfe(s, ";%2d", 2, entry.taga_treatment);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_ext_dsgem_table_entry(struct seq_file *s,
					     const uint32_t no,
					     struct table_meta_info *meta,
					     uint32_t *data)
{
	struct gpe_ds_gem_port_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge port index0;1;2;3;4;5;6;7;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "ingress color marking;");
		seq_printf(s, "ext vlan enable;");
		seq_printf(s, "ext vlan index;");
		seq_printf(s, "ext vlan ingress mode;");
		seq_printf(s, "gem mac swap enable;");
		seq_printf(s, "gem loopback enable;");
		seq_printf(s, "gem port type;");
		seq_printf(s, "lan port index;");
		seq_printf(s, "max bridge index;");
		seq_printf(s, "interworking option;");
		seq_printf(s, "queue selection mode;");
		seq_printf(s, "egress queue offset;");
		seq_printf(s, "exception_profile;");
		seq_printf(s, "ds_gem_meter_enable;");
		seq_printf(s, "ds_gem_meter_id\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.bridge_port_index0);
	cprintf(s, ";%d", entry.bridge_port_index1);
	cprintf(s, ";%d", entry.bridge_port_index2);
	cprintf(s, ";%d", entry.bridge_port_index3);
	cprintf(s, ";%d", entry.bridge_port_index4);
	cprintf(s, ";%d", entry.bridge_port_index5);
	cprintf(s, ";%d", entry.bridge_port_index6);
	cprintf(s, ";%d", entry.bridge_port_index7);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.ingress_color_marking);
	cprintf(s, ";%d", entry.ext_vlan_enable);
	cprintf(s, ";%d", entry.ext_vlan_index);
	cprintf(s, ";%d", entry.ext_vlan_ingress_mode);
	cprintf(s, ";%d", entry.gem_mac_swap_enable);
	cprintf(s, ";%d", entry.gem_loopback_enable);
	cprintf(s, ";%d", entry.gem_port_type);
	cprintf(s, ";%d", entry.lan_port_index);
	cprintf(s, ";%d", entry.max_bridge_index);
	cprintf(s, ";%d", entry.interworking_option);
	cprintf(s, ";%d", entry.queue_selection_mode);
	cprintf(s, ";%d", entry.egress_queue_offset);
	cprintf(s, ";%d", entry.exception_profile);
	cprintf(s, ";%d", entry.ds_gem_meter_enable);
	cprintf(s, ";%d", entry.ds_gem_meter_id);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_ext_usgem_table_entry(struct seq_file *s,
					     const uint32_t no,
					     struct table_meta_info *meta,
					     uint32_t *data)
{
	struct gpe_us_gem_port_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "queue marking mode;");
		seq_printf(s, "ext vlan egress mode;");
		seq_printf(s, "ext vlan incremental enable;");
		seq_printf(s, "egress color marking;");
		seq_printf(s, "ext vlan enable;");
		seq_printf(s, "ext vlan index;");
		seq_printf(s, "egress queue index;");
		seq_printf(s, "us_gem_meter_id;");
		seq_printf(s, "us_gem_meter_enable;");
		seq_printf(s, "exception_profile\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.queue_marking_mode);
	cprintf(s, ";%d", entry.ext_vlan_egress_mode);
	cprintf(s, ";%d", entry.ext_vlan_incremental_enable);
	cprintf(s, ";%d", entry.egress_color_marking);
	cprintf(s, ";%d", entry.ext_vlan_enable);
	cprintf(s, ";%d", entry.ext_vlan_index);
	cprintf(s, ";%d", entry.egress_queue_index);
	cprintf(s, ";%d", entry.us_gem_meter_id);
	cprintf(s, ";%d", entry.us_gem_meter_enable);
	cprintf(s, ";%d", entry.exception_profile);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_tagging_filter_table_entry(struct seq_file *s,
						  const uint32_t no,
						  struct table_meta_info *meta,
						  uint32_t *data)
{
	struct gpe_tagging_filter_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "pass_on_match_enable;");
		seq_printf(s, "tagged_drop_enable;");
		seq_printf(s, "tagged_pass_enable;");
		seq_printf(s, "tci_mask;");
		seq_printf(s, "vlan_table_index\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.pass_on_match_enable);
	cprintf(s, ";%d", entry.tagged_drop_enable);
	cprintf(s, ";%d", entry.tagged_pass_enable);
	cprintf(s, ";0x%04x", entry.tci_mask);
	cprintf(s, ";0x%04x", entry.vlan_table_index);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdmac_table_entry(struct seq_file *s,
					       const uint32_t no,
					       struct table_meta_info *meta,
					       uint32_t *data)
{
	struct gpe_short_fwd_table_mac entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "bridge_port_index;");
		seq_printf(s, "key_code;");
		seq_printf(s, "fid;");
		seq_printf(s, "learning_time_stamp;");
		seq_printf(s, "activity;");
		seq_printf(s, "dynamic_enable;");
		seq_printf(s, "limitation\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.zero_port_map_indicator == 1)
		return;

	seq_printf(s, "%d", no);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";%d", entry.bridge_port_index);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";%d", entry.fid);
	cprintf(s, ";%d", entry.learning_time_stamp);
	cprintf(s, ";%d", entry.activity);
	cprintf(s, ";%d", entry.dynamic_enable);
	cprintf(s, ";%d", entry.limitation);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdmacmc_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_short_fwd_table_mac_mc entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "port_map;");
		seq_printf(s, "include_enable;");
		seq_printf(s, "key_code;");
		seq_printf(s, "fid;");
		seq_printf(s, "dynamic_enable;");
		seq_printf(s, "msf_enable\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.one_port_map_indicator == 0)
		return;

	seq_printf(s, "%d", no);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";0x%x", entry.port_map);
	cprintf(s, ";0x%x", entry.include_enable & 0xf);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";%d", entry.fid);
	cprintf(s, ";%d", entry.dynamic_enable);
	cprintf(s, ";%d", entry.msf_enable);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdipv4_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_short_fwd_table_ipv4 entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "bridge_port_index;");
		seq_printf(s, "ip_address;");
		seq_printf(s, "fid;");
		seq_printf(s, "key_code;");
		seq_printf(s, "activity\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.zero_dynamic_enable == 1)
		return;

	if (entry.zero_port_map_indicator == 1)
		return;

	if (entry.zero_limitation == 1)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";%d", entry.bridge_port_index);
	cprintf(s, ";0x%08x", entry.ip_address);
	cprintf(s, ";%d", entry.fid);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";%d", entry.activity);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdipv4mc_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_short_fwd_table_ipv4_mc entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "ip_address;");
		seq_printf(s, "fid;");
		seq_printf(s, "key_code;");
		seq_printf(s, "port_map;");
		seq_printf(s, "include_enable;");
		seq_printf(s, "msf_enable;");
		seq_printf(s, "igmp;");
		seq_printf(s, "source_filter_pointer;");
		seq_printf(s, "activity\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.zero_dynamic_enable == 1)
		return;

	if (entry.one_port_map_indicator == 0)
		return;

	if (entry.zero_limitation == 1)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";0x%08x", entry.ip_address);
	cprintf(s, ";%d", entry.fid & 0x3f);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";0x%02x", entry.port_map);
	cprintf(s, ";0x%02x", entry.include_enable & 0xf);
	cprintf(s, ";%d", entry.msf_enable);
	cprintf(s, ";%d", entry.igmp);
	cprintf(s, ";%d", entry.source_filter_pointer);
	cprintf(s, ";%d", entry.activity);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_fidassmasked_table_entry(struct seq_file *s,
						const uint32_t no,
						struct table_meta_info *meta,
						uint32_t *data)
{
	struct gpe_fwd_id_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "vid_outer;");
		seq_printf(s, "cross_connect\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.vid_outer);
	cprintf(s, ";%d", entry.cross_connect);
	seq_printf(s, "\n");
}

STATIC void gpe_cop_table_display(struct seq_file *s,
				  uint32_t entry_id,
				  void (*custom_dump)(struct seq_file *s,
						      const uint32_t no,
						      struct table_meta_info *m,
						      uint32_t *data))
{
	struct gpe_table_entry entry;
	struct table_meta_info m;
	uint16_t cnt;
	uint32_t data[8];
	enum onu_errorcode ret;
	uint32_t code_ram;
	uint32_t data_ram;
	uint32_t i;
	uint32_t instr;
	uint32_t debug = 0;
#ifdef INCLUDE_COP_DEBUG
	int8_t opcode[256];
#endif
	uint16_t tmp;
	struct onu_control *ctrl = &onu_control[0];

#ifdef INCLUDE_COP_DEBUG
	opcode[0] = 0;
#endif

	/* Global */
	entry.id = entry_id;
	m.cop_id    = GPE_TABLE_COP(entry.id);
	m.tableid  = GPE_TABLE_ID(entry.id);

#ifdef INCLUDE_COP_DEBUG
	/*    one trace might get lost, debugging PE and hardware coprocessor in
	    parallel is not possible */
	debug = cop_debug_get(m.cop_id);
	cop_debug_set(m.cop_id, 0);
#endif

	entry.instance 	= m.cop_id;

	/*
	 TABLEx0 - TABLEx2
	*/

	for (i = 0; i <= 2; i++) {
		entry.index = 0x000 + (m.tableid * 4) + i;
		ret 	    = (enum onu_errorcode)cop_table0_read(&entry);
		data[i]	    = entry.data.message.data[0];
	}

	m.entry_id = entry_id;
	m.data_mask = (data[0] >> 16) & 0xFFFF;
	m.key_size = onu_gpe_cop_keysize[(data[0] >> 8) & 0x7];
	m.entry_width = onu_gpe_cop_entrysize[(data[0] >> 6) & 0x3];
	m.func = (data[0] >>  3) & 0x7;
	m.tabletype = (data[0] >>  0) & 0x7;

	m.size = (data[1] >> 16) & 0xFFFF;
	m.base = (data[1] >>  0) & 0xFFFF;

	m.aux_v = (data[2] >> 31) & 0x1;
	m.counter = (data[2] >> 16) & 0x3FF;
	m.aux = (data[2] >>  0) & 0xFFFF;

	/* Global*/
	seq_printf(s, "\nName:        %s\n", cop_tbl_cfg[entry.id].name);
	seq_printf(s, "ID:          %d\n", entry_id);

	/*
	 Table Data
	*/
	m.wordsize = cop_table_size_get(m.cop_id, m.tableid);
	if (m.tabletype == ONU_GPE_COP_HASH) {
		m.wordsize = 1;
		m.key_size = 0;
	}

	m.entry_width = m.entry_width / 32;

	/* print header */
	if (custom_dump && raw_mode == 0)
		custom_dump(s, -1, &m, NULL);

	entry.instance 	= 1; /* don't care */
	for (cnt = 0; cnt < m.size; cnt++) {
		if (custom_dump == NULL || raw_mode != 0)
			seq_printf(s, "[%04d]: ", cnt);

		entry.id = entry_id;
		entry.index = cnt;
		ret = TABLE_READ(ctrl, &entry);
		if (ret) /* stop upon error while data read */
			break;

		memcpy(&data, &entry.data, m.wordsize * 4);

		if (custom_dump && raw_mode == 0)
			custom_dump(s, cnt, &m, data);
		else
			gpe_default_cop_table_entry(s, cnt, &m, data);
	}

	if (custom_dump && raw_mode == 0)
		return;

	/* Table */
	seq_printf(s, "\nTable:       %i\n", m.tableid);

	seq_printf(s, " Type:       %s (%i)\n"
				  " Size:       %i\n"
				  " Entry size: %i\n"
				  " Key size:   %i\n"
				  " Counter:    %i\n"
				  " Base:       0x%04x\n\n",
				  type[m.tabletype],
				  m.tabletype,
				  m.size,
				  m.entry_width*32,
				  m.key_size,
				  m.counter,
				  m.base);

	seq_printf(s, " Data Mask:  0x%04x\n"
				  " AUX valid:  %i\n"
				  " AUX:        0x%04x\n\n"
				  " Func:       %i\n",
				  m.data_mask,
				  m.aux_v,
				  m.aux,
				  m.func
				  );

	/* Table.CUSTOM */
	if (m.func == 1) {
		entry.instance 	= m.cop_id;

		/* CUSTOM0-CUSTOM7 */
		for (i = 0; i <= 7; i++) {
			entry.index	= 0x300 + i;
			ret		= (enum onu_errorcode)cop_table0_read(&entry);
			data[i]		= entry.data.message.data[0];
		}

		seq_printf(s,
					"  XTRUE:     %d\n"
					"  DEF RULE:  %d\n"
					"  TPID:      0x%04x\n",
					(data[0] >>  1) & 1,
					(data[0] >>  0) & 1,
					(data[0] >> 16) & 0xffff
					);

		seq_printf(s,
					"  ETY 1:     0x%04x\n"
					"  ETY 2:     0x%04x\n"
					"  ETY 3:     0x%04x\n"
					"  ETY 4:     0x%04x\n"
					"  ETY 5:     0x%04x (MASK=%04x)\n"
					"  SPARE 1:   0x%04x (MASK=%04x)\n"
					"  SPARE 2:   0x%04x (MASK=%04x)\n",
					data[1] & 0xffff,
					data[2] & 0xffff,
					data[3] & 0xffff,
					data[4] & 0xffff,
					data[5] & 0xffff, (data[5]>>16) & 0xffff,
					data[6] & 0xffff, (data[6]>>16) & 0xffff,
					data[7] & 0xffff, (data[7]>>16) & 0xffff
				);
	}

	/*
	 GLOBAL0-GLOBAL3
	*/
	entry.id = entry_id;
	entry.instance 	= m.cop_id;
	if (is_falcon_chip_a2x())
		tmp = 5;
	else
		tmp = 2;

	for (i = 0; i <= tmp; i++) {
		entry.index = 0x100+i;
		ret 	    = (enum onu_errorcode)cop_table0_read(&entry);
		data[i]     = entry.data.message.data[0];
	}

	code_ram    = (data[1]>>16) & 0xff;
	data_ram    = (data[1]>> 0) & 0xffff;

	/* COP */
	seq_printf(s, "\nCOP:         %s (%i)\n", coptype[m.cop_id], m.cop_id);
	if (is_falcon_chip_a2x())
		seq_printf(s, " Comp:       0x%08x\n",data[5]);

	seq_printf(s, " Version:    %d\n"
				  " Tables:     %d\n"
				  " Code RAM:   %d\n"
				  " Data RAM:   %d\n",
				(data[1]>>28) & 0xf,
				(data[1]>>24) & 0xf,
				(data[1]>>16) & 0xff,
				((data[1]>> 0) & 0xffff)*4
			   );

	seq_printf(s, " Functions:  ");
	if (data[0] & (1<<16)) seq_printf(s, "Generic ");
	if (data[0] & (1<<17)) seq_printf(s, "Custom ");
	seq_printf(s, "\n");

	seq_printf(s, " Types:      ");
	if (data[0] & (1<<0) )  seq_printf(s, "ARRAY ");
	if (data[0] & (1<<0) )  seq_printf(s, "VARRAY ");
	if (data[0] & (1<<0) )  seq_printf(s, "LIST ");
	if (data[0] & (1<<0) )  seq_printf(s, "LLIST ");
	if (data[0] & (1<<0) )  seq_printf(s, "HASH ");
	seq_printf(s, "\n");

	seq_printf(s, " Trace:      %d\n"
				  " Trace ID:   0x%02x\n"
				  " Prescale:   0x%04x\n",
				/*(data[2]>> 0) & 0x1, */ debug,
				(data[2]>>16) & 0x7f,
				(data[3]>> 0) & 0xffff
			   );

	seq_printf(s, "\n");


	/*
	 Micro Code
	*/

	for (i = 0; i < 255; i++) {
		seq_printf(s, "%c", mc_version_string[m.cop_id][i]);

		if (mc_version_string[m.cop_id][i] == '\0') {
			seq_printf(s, "\n");
			if (mc_version_string[m.cop_id][i+1] == '\0') {
				seq_printf(s, "\n");
				break;
			}
		}
	}

	/* Microcode label information */
	seq_printf(s, "Interface / Available function pointers:\n");
	for (i = 0; i < IF_LABEL_MAX; i++) {
		  if (labelmapping[i].cop_id == m.cop_id)
			seq_printf(s, " %s: 0x%02x\n",
						labelmapping[i].label_name,
						labelmapping[i].func_addr);
	}
	seq_printf(s, "\n");

	/* Microcode code */
	if (code_ram > 0) {
		seq_printf(s, " Code:\n");

		for (i = 0; i < code_ram; i++) {
			entry.index = 0x200 + i;
			ret 	= (enum onu_errorcode)cop_table0_read(&entry);
			instr	= entry.data.message.data[0] & 0xffff;

#ifdef INCLUDE_COP_DEBUG
			cop_debug_disassembly(instr, opcode, sizeof(opcode));
			seq_printf(s, "  %02X:      %04X ", i, instr);
			seq_printf(s, "%s", opcode);
			seq_printf(s, "\n");
#else
			seq_printf(s, "  %02X:      %04X\n", i, instr);
#endif

		}
		seq_printf(s, "\n");
	}

#ifdef INCLUDE_COP_DEBUG
	/* consider PE and COP might operate parallel, one trace might get lost,
	   debugging of PE and COP in parallel not possible */
	cop_debug_set((uint8_t)m.cop_id, debug);
#endif

	if (ret)
		seq_printf(s, "there was an error code: %d during "
			      "gpe_table_entry_read\n", ret);
}


void gpe_table_dsgem(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_DS_GEM_PORT_TABLE_ID,
			      gpe_custom_ext_dsgem_table_entry);
}

void gpe_table_usgem(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_US_GEM_PORT_TABLE_ID,
			      gpe_custom_ext_usgem_table_entry);
}

void gpe_table_fidhash(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_FID_HASH_TABLE_ID, NULL);
}


void gpe_gem_port_dump(struct seq_file *s)
{
	uint32_t i;

	seq_printf(s, "GEM PORT ID  GEM PORT IDX  OMCI  MC  ENCRYPT  DIR\n");

	for (i = 0; i != ONU_GPE_MAX_GEM_PORT_ID; i++) {
		struct gem_port_id in;
		struct gpe_gem_port out;

		in.val = i;
		if (gpe_gem_port_get(NULL, &in, &out) != ONU_STATUS_OK)
			continue;

		seq_printf(s, "%11d  %12d  %4d  %2d  %7d  %3d\n",
			   out.gem_port_id, out.gem_port_index,
			   out.gem_port_is_omci, out.gem_port_is_mc,
			   out.encryption_enable,
			   out.data_direction);
	}
}

void gpe_gem_port_counters_dump(struct seq_file *s)
{
	uint32_t i;

	seq_printf(s, "GEM PORT ID  GEM PORT IDX  TX FRAMES   TX BYTES  "
		      "RX FRAMES   RX BYTES   \n");

	for (i = 0; i != ONU_GPE_MAX_GEM_PORT_ID; i++) {
		struct gem_port_id in;
		struct gpe_gem_port port;
		uint32_t cnt[9];
		const struct gpe_cnt_ictrlg_gem_val *ic;
		const struct gpe_cnt_octrlg_gem_val *oc;

		in.val = i;
		if (gpe_gem_port_get(NULL, &in, &port) != ONU_STATUS_OK)
			continue;
		if (gpe_gem_total_counter_get(NULL, &port.gem_port_index,
					      cnt) != ONU_STATUS_OK)
			continue;

		ic = (const struct gpe_cnt_ictrlg_gem_val *)&cnt[1];
		oc = (const struct gpe_cnt_octrlg_gem_val *)&cnt[5];

		seq_printf(s, "%11u  %12u  %9llu  %9llu  %9llu  %9llu\n",
			   i, port.gem_port_index,
			   oc->tx_frames, oc->tx_bytes,		/* words 5..8, printed FIRST */
			   ic->rx_frames, ic->rx_bytes);	/* words 1..4 */
	}
}

void gpe_table_fidass(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_FID_ASSIGNMENT_TABLE_ID,
			      gpe_custom_fidassmasked_table_entry);
}

void gpe_table_fidassmasked(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_FID_ASSIGNMENT_TABLE_ID,
			      gpe_custom_fidassmasked_table_entry);
}

void gpe_table_shortfwdmacalt(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_ID,
			      gpe_custom_shortfwdmac_table_entry);
}


typedef char gpe_acl_lane0_id_is_0x2d[(ONU_GPE_ACL_FILTER_LANE0_TABLE_ID == 0x2d) ? 1 : -1];
typedef char gpe_acl_lane1_id_is_0x14[(ONU_GPE_ACL_FILTER_LANE1_TABLE_ID == 0x14) ? 1 : -1];
typedef char gpe_acl_lane2_id_is_0x1c[(ONU_GPE_ACL_FILTER_LANE2_TABLE_ID == 0x1c) ? 1 : -1];
typedef char gpe_acl_lane3_id_is_0x04[(ONU_GPE_ACL_FILTER_LANE3_TABLE_ID == 0x04) ? 1 : -1];
typedef char gpe_l4filter_id_is_0x2c[(ONU_GPE_L4_FILTER_TABLE_ID == 0x2c) ? 1 : -1];
typedef char gpe_ipv6rh_id_is_0x1a[(ONU_GPE_IPV6_REDUCT_HASH_TABLE_ID == 0x1a) ? 1 : -1];

typedef char gpe_fidassmasked_id_is_0x01[(ONU_GPE_FID_ASSIGNMENT_TABLE_ID == 0x01) ? 1 : -1];
typedef char gpe_sfwdmacalt_id_is_0x0c[(ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_ID == 0x0c) ? 1 : -1];
typedef char gpe_lanport_id_is_0x43[(ONU_GPE_LAN_PORT_TABLE_ID == 0x43) ? 1 : -1];
typedef char gpe_vlanstartid_id_is_0x4a[(ONU_GPE_VLAN_START_ID_TABLE_ID == 0x4a) ? 1 : -1];
typedef char gpe_ipv6r_id_is_0x1b[(ONU_GPE_IPV6_REDUCT_TABLE_ID == 0x1b) ? 1 : -1];
typedef char gpe_ethexp_id_is_0x4f[(ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID == 0x4f) ? 1 : -1];

void gpe_table_l4filter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_L4_FILTER_TABLE_ID, NULL);
}

void gpe_table_ipv6reducthash(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_IPV6_REDUCT_HASH_TABLE_ID, NULL);
}

void gpe_table_ipv6reduct(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_IPV6_REDUCT_TABLE_ID, NULL);
}

void gpe_table_aclfltlane0(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE0_TABLE_ID, NULL);
}

void gpe_table_aclfltlane1(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE1_TABLE_ID, NULL);
}

void gpe_table_aclfltlane2(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE2_TABLE_ID, NULL);
}

void gpe_table_aclfltlane3(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE3_TABLE_ID, NULL);
}

void gpe_table_tagg(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_TAGGING_FILTER_TABLE_ID,
			      gpe_custom_tagging_filter_table_entry);
}

STATIC void gpe_custom_vlan_table_entry(struct seq_file *s,
					const uint32_t no,
					struct table_meta_info *meta,
					uint32_t *data)
{
	uint32_t w;

	(void)meta;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "pcp;");
		seq_printf(s, "dei;");
		seq_printf(s, "vid;");
		seq_printf(s, "vlan_meter_enable;");
		seq_printf(s, "vlan_meter_id;");
		seq_printf(s, "end\n");
		return;
	}

	memcpy(&w, data, sizeof(w));

	if ((w & 0x80000000u) == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", (w & 0xffffu) >> 13);
	cprintf(s, ";%d", (w >> 12) & 0x1);
	cprintf(s, ";%d", w & 0xfff);
	cprintf(s, ";%d", (w >> 29) & 0x1);
	cprintf(s, ";%d", (w >> 22) & 0x7f);
	cprintf(s, ";%d", (w >> 30) & 0x1);
	seq_printf(s, "\n");
}

void gpe_table_vlan(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_VLAN_TABLE_ID,
			      gpe_custom_vlan_table_entry);
}

void gpe_table_extvlan(struct seq_file *s)
{
	gpe_cop_table_display(s,ONU_GPE_EXTENDED_VLAN_TABLE_ID,
			      gpe_custom_ext_vlan_table_entry);
}

void gpe_table_vlanrule(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_VLAN_RULE_TABLE_ID,
			      gpe_custom_ext_vlan_rule_table_entry);
}

void gpe_table_vlantreatment(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_VLAN_TREATMENT_TABLE_ID,
			      gpe_custom_ext_vlan_treatment_table_entry);
}

void gpe_table_shortfwdhash(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_HASH_TABLE_ID, NULL);
}

void gpe_table_shortfwdmac(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_MAC_ID,
			      gpe_custom_shortfwdmac_table_entry);
}

void gpe_table_shortfwdmacmc(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID,
			      gpe_custom_shortfwdmacmc_table_entry);
}

void gpe_table_shortfwdipv4(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_IPV4_ID,
			      gpe_custom_shortfwdipv4_table_entry);
}

void gpe_table_shortfwdipv4mc(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID,
			      gpe_custom_shortfwdipv4mc_table_entry);
}


void gpe_table_dsmcipv4(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE_ID, NULL);
}

void gpe_table_learnlim(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_LEARNING_LIMITATION_TABLE_ID, NULL);
}

void gpe_table_macfilter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_MAC_FILTER_TABLE_ID, NULL);
}

void gpe_table_counter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_COUNTER_TABLE_ID, NULL);
}

void gpe_table_ethertype_filter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ETHERTYPE_FILTER_TABLE_ID, NULL);
}

STATIC void gpe_custom_table_bridgeport(struct seq_file *s, 
					struct table_meta_info *m,
					struct gpe_table_entry *e)
{
	struct gpe_bridge_port_table entry;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "umc_flood_disable;");
		seq_printf(s, "umc_flood_disable_ipv6;");
		seq_printf(s, "uuc_flood_disable;");
		seq_printf(s, "local_switching_enable;");
		seq_printf(s, "port_lock_enable;");
		seq_printf(s, "learning_enable;");
		seq_printf(s, "tp_type;");
		seq_printf(s, "tp_pointer;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "egress_filter_mask;");
		seq_printf(s, "da_filter_pointer;");
		seq_printf(s, "sa_filter_pointer;");
		seq_printf(s, "egress_color_marking;");
		seq_printf(s, "ingress_color_marking;");
		seq_printf(s, "da_filter_mode;");
		seq_printf(s, "sa_filter_mode;");
		seq_printf(s, "port_state;");
		seq_printf(s, "forwarding_method;");
		seq_printf(s, "meter_id_egress;");
		seq_printf(s, "meter_egress_enable;");
		seq_printf(s, "meter_id_ingress;");
		seq_printf(s, "meter_ingress_enable;");
		seq_printf(s, "egress_untagged_drop;");
		seq_printf(s, "tagging_filter_egress;");
		seq_printf(s, "tagging_filter_egress_enable;");
		seq_printf(s, "ingress_untagged_drop;");
		seq_printf(s, "tagging_filter_ingress;");
		seq_printf(s, "tagging_filter_ingress_enable\n");
		return;
	}

	memcpy(&entry, &e->data.bridge_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";%d", entry.umc_flood_disable);
	cprintf(s, ";%d", entry.umc_flood_disable_ipv6);
	cprintf(s, ";%d", entry.uuc_flood_disable);
	cprintf(s, ";%d", entry.local_switching_enable);
	cprintf(s, ";%d", entry.port_lock_enable);
	cprintf(s, ";%d", entry.learning_enable);
	cprintf(s, ";%d", entry.tp_type);
	cprintf(s, ";%d", entry.tp_pointer);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.egress_filter_mask);
	cprintf(s, ";%d", entry.da_filter_pointer);
	cprintf(s, ";%d", entry.sa_filter_pointer);
	cprintf(s, ";%d", entry.egress_color_marking);
	cprintf(s, ";%d", entry.ingress_color_marking);
	cprintf(s, ";%d", entry.da_filter_mode);
	cprintf(s, ";%d", entry.sa_filter_mode);
	cprintf(s, ";%d", entry.port_state);
	cprintf(s, ";%d", entry.forwarding_method);
	cprintf(s, ";%d", entry.meter_id_egress);
	cprintf(s, ";%d", entry.meter_egress_enable);
	cprintf(s, ";%d", entry.meter_id_ingress);
	cprintf(s, ";%d", entry.meter_ingress_enable);
	cprintf(s, ";%d", entry.egress_untagged_drop);
	cprintf(s, ";%d", entry.tagging_filter_egress);
	cprintf(s, ";%d", entry.tagging_filter_egress_enable);
	cprintf(s, ";%d", entry.ingress_untagged_drop);
	cprintf(s, ";%d", entry.tagging_filter_ingress);
	cprintf(s, ";%d", entry.tagging_filter_ingress_enable);	/* 29th and last value column, as the header */
	seq_printf(s, "\n");
}

STATIC void gpe_custom_table_bridge(struct seq_file *s, 
				    struct table_meta_info *m,
				    struct gpe_table_entry *e)
{
	struct gpe_bridge_table entry;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "flooding_bridge_port_enable;");
		seq_printf(s, "bp15;");
		seq_printf(s, "bp14;");
		seq_printf(s, "bp13;");
		seq_printf(s, "bp12;");
		seq_printf(s, "bp11;");
		seq_printf(s, "bp10;");
		seq_printf(s, "bp9;");
		seq_printf(s, "bp8;");
		seq_printf(s, "bp7;");
		seq_printf(s, "bp6;");
		seq_printf(s, "bp5;");
		seq_printf(s, "bp4;");
		seq_printf(s, "bp3;");
		seq_printf(s, "bp2;");
		seq_printf(s, "bp1;");
		seq_printf(s, "bp0;");
		seq_printf(s, "bc_meter_enable;");
		seq_printf(s, "bc_meter_id;");
		seq_printf(s, "mc_meter_enable;");
		seq_printf(s, "mc_meter_id;");
		seq_printf(s, "uuc_meter_enable;");
		seq_printf(s, "uuc_meter_id\n");
		return;
	}

	memcpy(&entry, &e->data.bridge, sizeof(entry));

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.flooding_bridge_port_enable);
	cprintf(s, ";%d", entry.egress_bridge_port_index15);
	cprintf(s, ";%d", entry.egress_bridge_port_index14);
	cprintf(s, ";%d", entry.egress_bridge_port_index13);
	cprintf(s, ";%d", entry.egress_bridge_port_index12);
	cprintf(s, ";%d", entry.egress_bridge_port_index11);
	cprintf(s, ";%d", entry.egress_bridge_port_index10);
	cprintf(s, ";%d", entry.egress_bridge_port_index9);
	cprintf(s, ";%d", entry.egress_bridge_port_index8);
	cprintf(s, ";%d", entry.egress_bridge_port_index7);
	cprintf(s, ";%d", entry.egress_bridge_port_index6);
	cprintf(s, ";%d", entry.egress_bridge_port_index5);
	cprintf(s, ";%d", entry.egress_bridge_port_index4);
	cprintf(s, ";%d", entry.egress_bridge_port_index3);
	cprintf(s, ";%d", entry.egress_bridge_port_index2);
	cprintf(s, ";%d", entry.egress_bridge_port_index1);
	cprintf(s, ";%d", entry.egress_bridge_port_index0);
	cprintf(s, ";%d", entry.bc_meter_enable);
	cprintf(s, ";%d", entry.bc_meter_id);
	cprintf(s, ";%d", entry.mc_meter_enable);
	cprintf(s, ";%d", entry.mc_meter_id);
	cprintf(s, ";%d", entry.uuc_meter_enable);
	cprintf(s, ";%d", entry.uuc_meter_id);
	seq_printf(s, "\n");
}

STATIC void gpe_pe_default_table_display(struct seq_file *s, 
					 struct table_meta_info *m,
					 struct gpe_table_entry *entry)
{
	uint32_t i;
	uint8_t *data;

	seq_printf(s, "[%04d]: ", entry->index);

	if (m->tabletype == ONU_GPE_COP_BITVECT) {
		data = (uint8_t *)&entry->data + entry->index / 8;

		seq_printf(s, "%u\n",
			   *data & (1 << (entry->index % 8))
			   ? 1 : 0);
		return;
	}

	for (i = 0; i < m->entry_width / 8; i++) {
		data = (uint8_t *)&entry->data + i;

		seq_printf(s, "%02x ", *data);

		if (i == 0) {
			if (m->tabletype == ONU_GPE_COP_VARRAY ||
				m->tabletype == ONU_GPE_COP_LIST   ||
				m->tabletype == ONU_GPE_COP_LLIST  ||
				m->tabletype == ONU_GPE_COP_HASH) {

				if (*data & (i << 7))
					seq_printf(s, "V ");
			}

			if (m->tabletype == ONU_GPE_COP_LIST ||
				m->tabletype == ONU_GPE_COP_LLIST) {

				if (*data & (i << 6))
					seq_printf(s, "E ");
			}
		}
	}

	seq_printf(s, "\n");
}

STATIC void gpe_custom_lanport_oam_table_entry(struct seq_file *s,
					       struct table_meta_info *m,
					       struct gpe_table_entry *e)
{
	(void)m;
	(void)e;

	seq_printf(s, "not supported\n");
}

STATIC void gpe_custom_vlan_start_id_table_entry(struct seq_file *s,
						 struct table_meta_info *m,
						 struct gpe_table_entry *e)
{
	uint32_t w;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "vlan_start_pointer_enable;");
		seq_printf(s, "vlan_start_pointer\n");
		return;
	}

	w = e->data.message.data[0];

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", (w >> 31) & 0x1);
	cprintf(s, ";%d", (w >> 16) & 0x3FF);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_lanport_general_table_entry(struct seq_file *s,
						   struct table_meta_info *m,
						   struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "exception_profile;");
		seq_printf(s, "base_queue_index;");
		seq_printf(s, "interworking_option;");
		seq_printf(s, "interworking_index;");
		seq_printf(s, "dot1_xstate;");
		seq_printf(s, "lan_mac_swap_enable;");
		seq_printf(s, "lan_loopback_enable\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.exception_profile);
	cprintf(s, ";%d", entry.base_queue_index);
	cprintf(s, ";%d", entry.interworking_option);
	cprintf(s, ";%d", entry.interworking_index);
	cprintf(s, ";%d", entry.dot1_xstate);
	cprintf(s, ";%d", entry.lan_mac_swap_enable);
	cprintf(s, ";%d", entry.lan_loopback_enable);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_lanport_tfc_mgmt_table_entry(struct seq_file *s,
						    struct table_meta_info *m,
						    struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "lan_port_traffic_disable;");
		seq_printf(s, "uni_mc_meter_enable;");
		seq_printf(s, "uni_mc_meter_id;");
		seq_printf(s, "uni_bc_meter_enable;");
		seq_printf(s, "uni_bc_meter_id;");
		seq_printf(s, "uni_except_meter_enable;");
		seq_printf(s, "uni_except_meter_id;");
		seq_printf(s, "cfm_meter_enable;");
		seq_printf(s, "cfm_meter_id;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "queue_marking_mode\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", (e->data.message.data[5] >> 27) & 0x1);
	cprintf(s, ";%d", entry.uni_mc_meter_enable);
	cprintf(s, ";%d", entry.uni_mc_meter_id);
	cprintf(s, ";%d", entry.uni_bc_meter_enable);
	cprintf(s, ";%d", entry.uni_bc_meter_id);
	cprintf(s, ";%d", entry.uni_except_meter_enable);
	cprintf(s, ";%d", entry.uni_except_meter_id);
	cprintf(s, ";%d", entry.cfm_meter_enable);
	cprintf(s, ";%d", entry.cfm_meter_id);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.queue_marking_mode);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_lanport_vlan_table_entry(struct seq_file *s,
						struct table_meta_info *m,
						struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "ext_vlan_enable_ingress;");
		seq_printf(s, "ext_vlan_ingress_mode;");
		seq_printf(s, "ext_vlan_index_ingress;");
		seq_printf(s, "ext_vlan_enable_egress;");
		seq_printf(s, "ext_vlan_egress_mode;");
		seq_printf(s, "ext_vlan_index_egress;");
		seq_printf(s, "ext_vlan_enable_egress2;");
		seq_printf(s, "ext_vlan_mode_egress2;");
		seq_printf(s, "ext_vlan_index_egress2;");
		seq_printf(s, "ext_vlan_mc_enable_ingress;");
		seq_printf(s, "ext_vlan_mc_index_ingress;");
		seq_printf(s, "ext_vlan_mc_enable_egress;");
		seq_printf(s, "ext_vlan_mc_index_egress;");
		seq_printf(s, "ext_vlan_incremental_enable;");
		seq_printf(s, "nto1_vlan_learning_enable;");
		seq_printf(s, "vinax_tag_enable\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.ext_vlan_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_ingress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_egress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_egress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mode_egress2);
	cprintf(s, ";%d", entry.ext_vlan_index_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_egress);
	cprintf(s, ";%d", entry.ext_vlan_incremental_enable);
	cprintf(s, ";%d", entry.nto1_vlan_learning_enable);
	cprintf(s, ";%d", entry.vinax_tag_enable);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_lanport_acc_ctrl_table_entry(struct seq_file *s,
						    struct table_meta_info *m,
						    struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "ethertype_filter_enable;");
		seq_printf(s, "ethertype_filter_mode;");
		seq_printf(s, "ethertype_filter_pointer;");
		seq_printf(s, "acl_filter_enable;");
		seq_printf(s, "acl_no_match_drop;");
		seq_printf(s, "acl_filter_index_start;");
		seq_printf(s, "acl_filter_index_end;");
		seq_printf(s, "l4_dpfilter_table_enable_egress;");
		seq_printf(s, "l4_dpfilter_table_mode_egress;");
		seq_printf(s, "l4_dpfilter_table_pointer_egress;");
		seq_printf(s, "l4_spfilter_table_enable_egress;");
		seq_printf(s, "l4_spfilter_table_mode_egress;");
		seq_printf(s, "l4_spfilter_table_pointer_egress;");
		seq_printf(s, "l4_dpfilter_table_enable_ingress;");
		seq_printf(s, "l4_dpfilter_table_mode_ingress;");
		seq_printf(s, "l4_dpfilter_table_pointer_ingress;");
		seq_printf(s, "l4_spfilter_table_enable_ingress;");
		seq_printf(s, "l4_spfilter_table_mode_ingress;");
		seq_printf(s, "l4_spfilter_table_pointer_ingress;");
		seq_printf(s, "pppoe_filter_enable\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.ethertype_filter_enable);
	cprintf(s, ";%d", entry.ethertype_filter_mode);
	cprintf(s, ";%d", entry.ethertype_filter_pointer);
	cprintf(s, ";%d", entry.acl_filter_enable);
	cprintf(s, ";%d", entry.acl_no_match_drop);
	cprintf(s, ";%d", entry.acl_filter_index_start);
	cprintf(s, ";%d", entry.acl_filter_index_end);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.pppoe_filter_enable);
	seq_printf(s, "\n");
}

STATIC void
gpe_pe_table_display(struct seq_file *s, uint32_t entry_id,
		     void (*custom_dump)(struct seq_file *s,
					 struct table_meta_info *m,
					 struct gpe_table_entry *entry))
{
	struct table_meta_info m;
	uint32_t pe_idx;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	struct onu_control *ctrl = &onu_control[0];

	m.tableid  = GPE_TABLE_ID(entry_id);
	m.tabletype = pe_tbl_cfg[m.tableid].type;
	m.size = pe_tbl_cfg[m.tableid].size;
	m.entry_width = pe_tbl_cfg[m.tableid].entry_width;
	m.base = pe_tbl_cfg[m.tableid].base;

	entry.id = entry_id;

	if(custom_dump && raw_mode == 0) {
		custom_dump(s, &m, NULL);
		entry.instance = 1 << 0;
		for (entry.index = 0; entry.index < m.size; entry.index++) {
			ret = TABLE_GET(ctrl, &entry);
			if (ret) {
				seq_printf(s, "[%04d]: error %d", entry.index,
					   ret);
				continue;
			}
			if (custom_dump && raw_mode == 0)
				custom_dump(s, &m, &entry);
			else
				gpe_pe_default_table_display(s, &m, &entry);

		}
	} else {
		seq_printf(s, "Name:        %s\n", pe_tbl_cfg[m.tableid].name);
		seq_printf(s, "ID:          %d\n\n", entry_id);
		seq_printf(s, "Table:       %i\n", m.tableid);
		seq_printf(s, " Type:       %s (%i)\n"
			   " Size:       %i\n"
			   " Entry size: %i\n"
			   " Base:       0x%04x\n",
			   type[m.tabletype], m.tabletype,
			   m.size,
			   m.entry_width,
			   m.base);
		for (pe_idx = 0; pe_idx < ctrl->num_pe; pe_idx++) {
			entry.instance = 1 << pe_idx;

			seq_printf(s, "\nPacket Engine #%u:\n", pe_idx);

			for (entry.index = 0; entry.index < m.size;
								entry.index++) {
				ret = TABLE_GET(ctrl, &entry);
				if (ret) {
					seq_printf(s, "[%04d]: error %d",
							entry.index, ret);
					continue;
				}

				if(custom_dump && raw_mode == 0)
					custom_dump(s, &m, &entry);
				else
					gpe_pe_default_table_display(s, &m,
								     &entry);
			}
		}
	}

}

void gpe_table_vlan_start_id(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_VLAN_START_ID_TABLE_ID,
			     gpe_custom_vlan_start_id_table_entry);
}

void gpe_table_lanport_general(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_general_table_entry);
}

void gpe_table_lanport_vlan(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_vlan_table_entry);
}

void gpe_table_lanport_acc_ctrl(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_acc_ctrl_table_entry);
}

void gpe_table_lanport_tfc_mgmt(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_tfc_mgmt_table_entry);
}

void gpe_table_lanport_oam(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_oam_table_entry);
}

void gpe_table_bridgeport(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_BRIDGE_PORT_TABLE_ID,
			     gpe_custom_table_bridgeport);
}

void gpe_table_pmapper(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_PMAPPER_TABLE_ID, NULL);
}

STATIC void gpe_custom_table_lanport(struct seq_file *s,
				     struct table_meta_info *m,
				     struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "ext_vlan_incremental_enable;");
		seq_printf(s, "ext_vlan_enable_ingress;");
		seq_printf(s, "ext_vlan_ingress_mode;");
		seq_printf(s, "ext_vlan_index_ingress;");
		seq_printf(s, "ext_vlan_enable_egress;");
		seq_printf(s, "ext_vlan_egress_mode;");
		seq_printf(s, "ext_vlan_index_egress;");
		seq_printf(s, "ext_vlan_enable_egress2;");
		seq_printf(s, "ext_vlan_mode_egress2;");
		seq_printf(s, "ext_vlan_index_egress2;");
		seq_printf(s, "ext_vlan_mc_enable_ingress;");
		seq_printf(s, "ext_vlan_mc_index_ingress;");
		seq_printf(s, "ext_vlan_mc_enable_egress;");
		seq_printf(s, "ext_vlan_mc_index_egress;");
		seq_printf(s, "ethertype_filter_enable;");
		seq_printf(s, "ethertype_filter_mode;");
		seq_printf(s, "ethertype_filter_pointer;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "queue_marking_mode;");
		seq_printf(s, "uni_mc_meter_enable;");
		seq_printf(s, "uni_mc_meter_id;");
		seq_printf(s, "uni_bc_meter_enable;");
		seq_printf(s, "uni_bc_meter_id;");
		seq_printf(s, "uni_except_meter_enable;");
		seq_printf(s, "uni_except_meter_id;");
		seq_printf(s, "exception_profile;");
		seq_printf(s, "acl_filter_enable;");
		seq_printf(s, "acl_no_match_drop;");
		seq_printf(s, "acl_filter_index_start;");
		seq_printf(s, "acl_filter_index_end;");
		seq_printf(s, "lan_mac_swap_enable;");
		seq_printf(s, "lan_loopback_enable;");
		seq_printf(s, "pppoe_filter_enable;");
		seq_printf(s, "cfm_meter_enable;");
		seq_printf(s, "cfm_meter_id;");
		seq_printf(s, "base_queue_index;");
		seq_printf(s, "interworking_option;");
		seq_printf(s, "interworking_index;");
		seq_printf(s, "l4_dpfilter_table_enable_egress;");
		seq_printf(s, "l4_dpfilter_table_mode_egress;");
		seq_printf(s, "l4_dpfilter_table_pointer_egress;");
		seq_printf(s, "l4_spfilter_table_enable_egress;");
		seq_printf(s, "l4_spfilter_table_mode_egress;");
		seq_printf(s, "l4_spfilter_table_pointer_egress;");
		seq_printf(s, "l4_dpfilter_table_enable_ingress;");
		seq_printf(s, "l4_dpfilter_table_mode_ingress;");
		seq_printf(s, "l4_dpfilter_table_pointer_ingress;");
		seq_printf(s, "l4_spfilter_table_enable_ingress;");
		seq_printf(s, "l4_spfilter_table_mode_ingress;");
		seq_printf(s, "l4_spfilter_table_pointer_ingress;");
		seq_printf(s, "nto1_vlan_learning_enable;");
		seq_printf(s, "vinax_tag_enable;");
		seq_printf(s, "per_vlan_meter_enable;");
		seq_printf(s, "dot1_xstate");
		seq_printf(s, "\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.ext_vlan_incremental_enable);
	cprintf(s, ";%d", entry.ext_vlan_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_ingress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_egress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_egress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mode_egress2);
	cprintf(s, ";%d", entry.ext_vlan_index_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_egress);
	cprintf(s, ";%d", entry.ethertype_filter_enable);
	cprintf(s, ";%d", entry.ethertype_filter_mode);
	cprintf(s, ";%d", entry.ethertype_filter_pointer);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.queue_marking_mode);
	cprintf(s, ";%d", entry.uni_mc_meter_enable);
	cprintf(s, ";%d", entry.uni_mc_meter_id);
	cprintf(s, ";%d", entry.uni_bc_meter_enable);
	cprintf(s, ";%d", entry.uni_bc_meter_id);
	cprintf(s, ";%d", entry.uni_except_meter_enable);
	cprintf(s, ";%d", entry.uni_except_meter_id);
	cprintf(s, ";%d", entry.exception_profile);
	cprintf(s, ";%d", entry.acl_filter_enable);
	cprintf(s, ";%d", entry.acl_no_match_drop);
	cprintf(s, ";%d", entry.acl_filter_index_start);
	cprintf(s, ";%d", entry.acl_filter_index_end);
	cprintf(s, ";%d", entry.lan_mac_swap_enable);
	cprintf(s, ";%d", entry.lan_loopback_enable);
	cprintf(s, ";%d", entry.pppoe_filter_enable);
	cprintf(s, ";%d", entry.cfm_meter_enable);
	cprintf(s, ";%d", entry.cfm_meter_id);
	cprintf(s, ";%d", entry.base_queue_index);
	cprintf(s, ";%d", entry.interworking_option);
	cprintf(s, ";%d", entry.interworking_index);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.nto1_vlan_learning_enable);
	cprintf(s, ";%d", entry.vinax_tag_enable);
	cprintf(s, ";%d", entry.per_vlan_meter_enable);
	cprintf(s, ";%d", entry.dot1_xstate);
	seq_printf(s, "\n");
}

void gpe_table_lanport(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_table_lanport);
}

void gpe_table_enqueue(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_ENQUEUE_TABLE_ID, NULL);
}

void gpe_table_pcpdec(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_PCP_DECODING_TABLE_ID, NULL);
}

void gpe_table_dscpdec(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_DSCP_DECODING_TABLE_ID, NULL);
}

void gpe_table_pcpenc(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_PCP_ENCODING_TABLE_ID, NULL);
}

void gpe_table_dscpenc(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_DSCP_ENCODING_TABLE_ID, NULL);
}

void gpe_table_redir(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_REDIRECTION_TABLE_ID, NULL);
}

void gpe_table_bridge(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_BRIDGE_TABLE_ID,
			     gpe_custom_table_bridge);
}

void gpe_table_const(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_CONSTANTS_TABLE_ID, NULL);
}

void gpe_table_status(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_STATUS_TABLE_ID, NULL);
}

void gpe_table_exp(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_EXCEPTION_TABLE_ID, NULL);
}

void gpe_table_ethertype_exp(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID, NULL);
}
#endif

/*! @} */

/*! @} */
