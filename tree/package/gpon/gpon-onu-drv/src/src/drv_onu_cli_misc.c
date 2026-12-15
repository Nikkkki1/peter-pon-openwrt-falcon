/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_std_defs.h"
#include "drv_onu_error.h"
#include "drv_onu_interface.h"
#include "drv_onu_api.h"
#include "drv_onu_cli_core.h"
#include "drv_onu_common_interface.h"
#include "drv_onu_ploam_interface.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_tse_config.h"
#include "drv_onu_ll_sce.h"
#include "ifxos_memory_alloc.h"
/* the 8 CLI verbs stock's init scripts call are declared here, not in
   the per-subsystem *_api.h headers this file already pulls in. Without it every wrapper
   compiles as an implicit declaration -- which on this toolchain is a hard error, and on a
   permissive one would silently assume int-returning and pass the args unchecked. */
#include "drv_onu_abi751.h"

#ifdef INCLUDE_CLI_SUPPORT

extern int onu_cli_check_help(
	const char *p_cmd,
	const char *p_usage,
	const uint32_t bufsize_max,
	char *p_out);

/** \addtogroup ONU_CLI_COMMANDS
   @{
*/

/** Generic handler for table set/get/read/write/add/delete commands

   \param[in] usage     Command help information
   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
   \param[in] set       Hander intended for set-like (set/write/add/delete)
                        operations
   \param[in] get       Hander intended for get-like (get/read) operations
*/
static char *cli_next_token(char **pp);
typedef enum onu_errorcode (*cli_gpe_table_set_fct)(struct onu_device *p_dev,
						    struct gpe_table_entry *param);

static char cli_table_op_usage[256];

static void cli_table_op_usage_build(char *p, const uint32_t key_count,
				     const uint32_t data_count, const uint32_t in_mask,
				     const uint32_t out_mask)
{
	static const char type[] = "- uint32_t";
	const char *opt = "";
	uint32_t bit;

	p += sprintf(p, "\nInput Parameter\n");
	for (bit = 0; bit < 16; bit++) {
		if (!((in_mask >> bit) & 1))
			continue;
		switch (bit) {
		case 0:
			p += sprintf(p, "%s instance\n", type);
			break;
		case 1:
			p += sprintf(p, "%s id\n", type);
			break;
		case 2:
			p += sprintf(p, "%s index\n", type);
			break;
		case 3:
			if ((in_mask >> 7) & 1)
				opt = "\t(optional)";
			p += sprintf(p, "%s data_count %s\n", type, opt);
			break;
		case 4:
			p += sprintf(p, "%s key[%u]\n", type, key_count);
			break;
		case 5:
			if ((in_mask >> 8) & 1)
				opt = "\t(optional)";
			p += sprintf(p, "%s data[%u] %s\n", type, data_count, opt);
			break;
		case 6:
			p += sprintf(p, "%s table_id\n", type);
			break;
		default:
			break;
		}
	}
	p += sprintf(p, "\nOutput Parameter\n");
	for (bit = 0; bit < 16; bit++) {
		if (!((out_mask >> bit) & 1))
			continue;
		if (bit == 0)
			p += sprintf(p, "- enum onu_errorcode errorcode\n");
		else if (bit == 3)
			p += sprintf(p, "%s index\n", type);
	}
	sprintf(p, "\n");
}

static int cli_gpe_table_op(
	const char *usage,
	const uint32_t usage_key_count,
	const uint32_t usage_data_count,
	const uint32_t usage_in_mask,
	const uint32_t usage_out_mask,
	struct onu_device *p_dev,
	bool get_instance,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out,
	cli_gpe_table_set_fct set,
	enum onu_errorcode (*get)(struct onu_device *p_dev,
				  const struct gpe_table *in,
				  struct gpe_table_entry *out),
	bool input_data)
{
	int ret = 0;
	uint32_t i;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t data_count = 0;
	uint32_t *data;
	union gpe_table_entry_u entry;
	char copybuf[256];
	char *str;
	char *tok;

	ret = sprintf(cli_table_op_usage, "%s", usage);
	cli_table_op_usage_build(cli_table_op_usage + ret, usage_key_count,
				 usage_data_count, usage_in_mask, usage_out_mask);

	if ((ret = onu_cli_check_help(p_cmd, cli_table_op_usage, bufsize_max, p_out)) >= 0)
		return ret;

	strncpy(copybuf, p_cmd, sizeof(copybuf) - 1);
	copybuf[sizeof(copybuf) - 1] = '\0';
	str = copybuf;

	memset(&entry, 0, sizeof(entry));
	data = (uint32_t *)&entry.out.data;

	if (get_instance) {
		/* instance */
		tok = cli_next_token(&str);
		if (!tok)
			goto usage_err;
		entry.out.instance = onu_strtoul(tok, NULL, 10);
	}

	if (set == gpe_fid_add || set == (cli_gpe_table_set_fct)gpe_fid_delete) {
		data_count = (set == gpe_fid_add) ? 2 : 1;
		if (input_data) {
			for (i = 0; i < data_count; i++) {
				tok = cli_next_token(&str);
				if (!tok)
					goto usage_err;
				data[i] = onu_strtoul(tok, NULL, 10);
			}
		}
	} else {
		/* id */
		tok = cli_next_token(&str);
		if (!tok)
			goto usage_err;
		entry.out.id = onu_strtoul(tok, NULL, 10);

		tok = cli_next_token(&str);
		if (!tok)
			goto usage_err;
		entry.out.index = onu_strtoul(tok, NULL, 0);
		entry.out.nil = (entry.out.index == 0xFFFFFFFF) ? 1 : 0;

		tok = cli_next_token(&str);

		if (input_data && tok) {
			/* data_count */
			data_count = onu_strtoul(tok, NULL, 10);
			if (data_count > sizeof(union gpe_table_data) / 4)
				goto usage_err;

			/* data */
			for (i = 0; i < data_count; i++) {
				tok = cli_next_token(&str);
				if (!tok)
					goto usage_err;
				data[i] = onu_strtoul(tok, NULL, 10);
			}
		}
	}

	if (!GPE_IS_PE_TABLE(entry.out.id)) {
		if (get == gpe_table_entry_get && data_count == 0 &&
		    cop_tbl_cfg[entry.out.id].key_len)
			return sprintf(p_out, "Key data is not specified!");
		gpe_table_raw_swap(data, data, (uint8_t)data_count);
	}

	if (set) {
		if (get_instance == false)
			entry.out.instance = 0x3f;
		memcpy(&entry.out.hashdata, &entry.out.data,
		       sizeof(entry.out.hashdata));

		fct_ret = set(p_dev, &entry.out);

		ret = sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);	/* $LC28 */
		if (set == gpe_table_entry_search)
			ret += sprintf(p_out + ret, "index:%u" ONU_CRLF, entry.out.index);	/* $LC33 */
		return ret;
	} else if (get) {
		if (get_instance == false) {
			if (GPE_IS_PE_TABLE(entry.out.id))
				entry.out.instance = 1;
			else
				entry.out.instance = 0;
		}

		fct_ret = get(p_dev, &entry.in, &entry.out);

		if (fct_ret)
			return sprintf(p_out, "errorcode=%d" ONU_CRLF,
				       (int)fct_ret);

		ret = sprintf(p_out, "errorcode=%d data=", 0);

		if (GPE_IS_PE_TABLE(entry.out.id))
			data_count = pe_tbl_cfg[GPE_TABLE_ID(entry.out.id)].
				entry_width / 32;
		else
			data_count = cop_tbl_cfg[entry.out.id].entry_width / 32;

		if (data_count == 0)
			data_count = 1;

		if (!GPE_IS_PE_TABLE(entry.out.id))
			gpe_table_raw_swap(data, data, (uint8_t)data_count);

		for (i = 0; i < data_count; i++)
			ret += sprintf(ret + p_out, "%08x ", data[i]);

		return ret + sprintf(ret + p_out, ONU_CRLF);
	} else {
		return sprintf(p_out, "errorcode=%d" ONU_CRLF, (int)-1);
	}

usage_err:
	return onu_cli_check_help("-h", cli_table_op_usage, bufsize_max, p_out);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_set" ONU_CRLF
		"Short Form: gpets" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_set,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_get" ONU_CRLF
		"Short Form: gpetg" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x1ae, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				NULL,
				gpe_table_entry_get,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_pe_table_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_pe_table_set" ONU_CRLF
		"Short Form: gpepts" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2f, 1, p_dev, true, p_cmd, bufsize_max, p_out,
				gpe_table_entry_set,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_pe_table_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_pe_table_get" ONU_CRLF
		"Short Form: gpeptg" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x1af, 1, p_dev, true, p_cmd, bufsize_max, p_out,
				NULL,
				gpe_table_entry_get,
				true);
}
/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_write(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_write" ONU_CRLF
		"Short Form: gpetw" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_write,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_read(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_read" ONU_CRLF
		"Short Form: gpetr" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x6, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				NULL,
				gpe_table_entry_read,
				false);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_add" ONU_CRLF
		"Short Form: gpeta" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_add,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_delete" ONU_CRLF
		"Short Form: gpetd" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_delete,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_search(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_table_search" ONU_CRLF
		"Short Form: gpetsrch" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 9, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_table_entry_search,
				NULL,
				true);
}


/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_add" ONU_CRLF
		"Short Form: gpesfwda" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 2, 2, 0x3e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_add,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_relearn(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_relearn" ONU_CRLF
		"Short Form: gpesfwdr" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_relearn,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_forward(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_forward" ONU_CRLF
		"Short Form: gpesfwdfwd" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 0, 8, 0x2e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_forward,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_short_fwd_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_short_fwd_delete" ONU_CRLF
		"Short Form: gpesfwdd" ONU_CRLF;
#else
	const char usage[] = "";
#endif

	return cli_gpe_table_op(usage, 2, 0, 0x1e, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_short_fwd_delete,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_age_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_table_entry in;
	struct sce_mac_entry_age out;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_age_get" ONU_CRLF
		"Short Form: gpeageg" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t key_word[0]" ONU_CRLF
		"- uint32_t key_word[1]" ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint16_t age" ONU_CRLF
		"- uint16_t ticks" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}

	ret = onu_cli_sscanf(p_cmd, "%u %u %u", &in.index, &in.data.message.data[0], &in.data.message.data[1]);
	if (ret != 3) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	in.id = 10;

	memset(&out, 0, sizeof(out));
	fct_ret = gpe_age_get(p_dev, &in, &out);
	return sprintf(p_out, "errorcode=%d age=%u sec. (ticks=%u)" ONU_CRLF, (int)fct_ret, out.age, out.ticks);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_age(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_table_entry in;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_age" ONU_CRLF
		"Short Form: gpeage" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}

	ret = onu_cli_sscanf(p_cmd, "%u", &in.index);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	in.id = 10;

	fct_ret = gpe_age(p_dev, &in);
	return sprintf(p_out, "errorcode=%d" ONU_CRLF, (int)fct_ret);
}


/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_fid_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_fid_add" ONU_CRLF
		"Short Form: gpefa" ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	return cli_gpe_table_op(usage, 1, 1, 0x30, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				gpe_fid_add,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_fid_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form : gpe_fid_delete" ONU_CRLF
		"Short Form: gpefd" ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	return cli_gpe_table_op(usage, 1, 0, 0x10, 1, p_dev, false, p_cmd, bufsize_max, p_out,
				(cli_gpe_table_set_fct)gpe_fid_delete,
				NULL,
				true);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
struct cli_gpe_long_fwd_751 {
	uint32_t dir;
	uint32_t bridge_index;
	uint32_t port_map;
	uint32_t fid;
	uint32_t include_enable;
	uint32_t source_filter_enable;
	uint32_t source_filter_pointer;
	uint32_t mld;
	uint16_t ip[8];
};
_Static_assert(sizeof(struct cli_gpe_long_fwd_751) == 48, "7.5.1 FIO_GPE_LONG_FWD_* wire is 48 B");
_Static_assert(offsetof(struct gpe_table_entry, instance) == 0x04 &&
	       offsetof(struct gpe_table_entry, index) == 0x08 &&
	       offsetof(struct gpe_table_entry, nil) == 0x0c &&
	       offsetof(struct gpe_table_entry, data) == 0x10,
	       "the long-fwd handlers read the 48-B wire through struct gpe_table_entry");

int cli_gpe_long_fwd_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_long_fwd_751 in;
	struct gpe_table_entry entry;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_long_fwd_add" ONU_CRLF
		"Short Form: gpelfa" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t dir" ONU_CRLF
		"- uint32_t bridge_index" ONU_CRLF
		"- uint32_t port_map" ONU_CRLF
		"- uint32_t fid" ONU_CRLF
		"- uint32_t include_enable" ONU_CRLF
		"- uint32_t source_filter_enable" ONU_CRLF
		"- uint32_t source_filter_pointer" ONU_CRLF
		"- uint32_t mld" ONU_CRLF
		"- uint16_t ip[8]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u %u %u %u %u %hu[8]", &in.dir, &in.bridge_index, &in.port_map, &in.fid, &in.include_enable, &in.source_filter_enable, &in.source_filter_pointer, &in.mld, &in.ip[0]);
	if (ret != 16) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&entry, 0, sizeof(entry));
	memcpy(&entry, &in, sizeof(in));
	fct_ret = gpe_long_fwd_add(p_dev, &entry);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
int cli_gpe_long_fwd_delete(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_long_fwd_751 in;
	struct gpe_table_entry entry;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_long_fwd_delete" ONU_CRLF
		"Short Form: gpelfd" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t dir" ONU_CRLF
		"- uint32_t bridge_index" ONU_CRLF
		"- uint32_t port_map" ONU_CRLF
		"- uint32_t fid" ONU_CRLF
		"- uint32_t include_enable" ONU_CRLF
		"- uint32_t source_filter_enable" ONU_CRLF
		"- uint32_t source_filter_pointer" ONU_CRLF
		"- uint32_t mld" ONU_CRLF
		"- uint16_t ip[8]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u %u %u %u %u %hu[8]", &in.dir, &in.bridge_index, &in.port_map, &in.fid, &in.include_enable, &in.source_filter_enable, &in.source_filter_pointer, &in.mld, &in.ip[0]);
	if (ret != 16) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&entry, 0, sizeof(entry));
	memcpy(&entry, &in, sizeof(in));
	fct_ret = gpe_long_fwd_delete(p_dev, &entry);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
int cli_gpe_long_fwd_forward(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_long_fwd_751 in;
	struct gpe_table_entry entry;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_long_fwd_forward" ONU_CRLF
		"Short Form: gpelff" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t dir" ONU_CRLF
		"- uint32_t bridge_index" ONU_CRLF
		"- uint32_t port_map" ONU_CRLF
		"- uint32_t fid" ONU_CRLF
		"- uint32_t include_enable" ONU_CRLF
		"- uint32_t source_filter_enable" ONU_CRLF
		"- uint32_t source_filter_pointer" ONU_CRLF
		"- uint32_t mld" ONU_CRLF
		"- uint16_t ip[8]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u %u %u %u %u %hu[8]", &in.dir, &in.bridge_index, &in.port_map, &in.fid, &in.include_enable, &in.source_filter_enable, &in.source_filter_pointer, &in.mld, &in.ip[0]);
	if (ret != 16) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&entry, 0, sizeof(entry));
	memcpy(&entry, &in, sizeof(in));
	fct_ret = gpe_long_fwd_forward(p_dev, &entry);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_table_reinit(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_reinit_table reinit_table;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_table_reinit" ONU_CRLF
		"Short Form: gpetri" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t table_id" ONU_CRLF
		ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u ", &reinit_table.table_id);

	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	fct_ret = gpe_table_reinit(p_dev, &reinit_table);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}


/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_gpe_extvlan_translate(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct gpe_table_entry in;
	struct gpe_table_entry out;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_extvlan_translate" ONU_CRLF
		"Short Form: gpeet" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		ONU_CRLF
		"- uint32_t key0" ONU_CRLF
		ONU_CRLF
		"- uint32_t key1" ONU_CRLF
		ONU_CRLF
		"- uint32_t key2" ONU_CRLF
		ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		ONU_CRLF
		"- uint32_t data0" ONU_CRLF
		ONU_CRLF
		"- uint32_t data1" ONU_CRLF
		ONU_CRLF
		"- uint32_t data2" ONU_CRLF
		ONU_CRLF
		"- uint32_t data3" ONU_CRLF
		ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u %u %u", &in.index, &in.data.message.data[0], &in.data.message.data[1], &in.data.message.data[2]);

	if (ret != 4) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&out, 0, sizeof(out));
	fct_ret = gpe_ext_vlan_do(p_dev, &in, &out);
	return sprintf(p_out, "errorcode=%d index=%u data0=0x%08x data1=0x%08x data2=0x%08x data3=0x%08x" ONU_CRLF,
			(int)fct_ret,
			out.index,
			out.data.message.data[0],
			out.data.message.data[1],
			out.data.message.data[2],
			out.data.message.data[3] );
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
struct cli_tr181_iobuf {
	struct gpe_tr181_counters_cfg tr181_in;
	struct gpe_tr181_counters tr181_out;
};
typedef char cli_tr181_iobuf_fits[(sizeof(struct cli_tr181_iobuf) <= ONU_IO_BUF_SIZE) ? 1 : -1];
#define CLI_TR181_IOBUF_OFFSET (ONU_IO_BUF_SIZE - sizeof(struct cli_tr181_iobuf))

static int cli_gpe_tr181_counter_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = ONU_STATUS_OK;
	struct cli_tr181_iobuf *iob =
		(struct cli_tr181_iobuf *)&p_dev->io_buf[CLI_TR181_IOBUF_OFFSET];
	struct gpe_tr181_counters_cfg *in = &iob->tr181_in;
	struct gpe_tr181_counters *out = &iob->tr181_out;
	char *tok, *str;
	uint8_t i;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_tr181_counter_get" ONU_CRLF
		"Short Form: " CLI_EMPTY_CMD_HELP ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint8_t us_egress_queue_num" ONU_CRLF
		"- us_egress_queue_list[" _MKSTR(ONU_GPE_MAX_QUEUE) "]" ONU_CRLF
		"- uint8_t ds_egress_queue_num" ONU_CRLF
		"- ds_egress_queue_list[" _MKSTR(ONU_GPE_MAX_QUEUE) "]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint64_t bytes_sent" ONU_CRLF
		"- uint64_t bytes_received" ONU_CRLF
		"- uint64_t packets_sent" ONU_CRLF
		"- uint64_t packets_received" ONU_CRLF
		"- uint32_t errors_sent" ONU_CRLF
		"- uint32_t errors_received" ONU_CRLF
		"- uint32_t discard_packets_sent" ONU_CRLF
		"- uint32_t discard_packets_received" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0)
		return ret;

	if ((const uint8_t *)p_cmd >= p_dev->io_buf &&
	    (const uint8_t *)p_cmd < (const uint8_t *)iob &&
	    (const uint8_t *)p_cmd + strlen(p_cmd) >= (const uint8_t *)iob)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	memset(in, 0, sizeof(*in));
	memset(out, 0, sizeof(*out));

	strncpy(p_out, p_cmd, bufsize_max);
	str = p_out;

	tok = cli_next_token(&str);
	if (!tok)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	in->us_egress_queue_num = (uint8_t)onu_strtoul(tok, NULL, 10);

	if (in->us_egress_queue_num >= ARRAY_SIZE(in->us_egress_queue_list))
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	for (i = 0; i < in->us_egress_queue_num; i++) {
		tok = cli_next_token(&str);
		if (!tok)
			return onu_cli_check_help("-h", usage,
						  bufsize_max, p_out);

		in->us_egress_queue_list[i] = (uint8_t)onu_strtoul(tok,NULL,10);
	}

	tok = cli_next_token(&str);
	if (!tok)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	in->ds_egress_queue_num = (uint8_t)onu_strtoul(tok, NULL, 10);

	if (in->ds_egress_queue_num >= ARRAY_SIZE(in->ds_egress_queue_list))
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	for (i = 0; i < in->ds_egress_queue_num; i++) {
		tok = cli_next_token(&str);
		if (!tok)
			return onu_cli_check_help("-h", usage,
						  bufsize_max, p_out);

		in->ds_egress_queue_list[i] = (uint8_t)onu_strtoul(tok,NULL,10);
	}

	fct_ret = gpe_tr181_counter_get(p_dev, in, out);
	return sprintf(p_out, "errorcode=%d bytes_sent=%llu "
			      "bytes_received=%llu packets_sent=%llu "
			      "packets_received=%llu errors_sent=%u "
			      "errors_received=%u discard_packets_sent=%u "
			      "discard_packets_received=%u" ONU_CRLF,
				(int)fct_ret, out->bytes_sent,
				out->bytes_received, out->packets_sent,
				out->packets_received, out->errors_sent,
				out->errors_received, out->discard_packets_sent,
				out->discard_packets_received);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_sce_reg_print(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct sce_thread param;
	uint32_t val;
	unsigned int i;
	static const char reg_map[] = {
		REG_R0, REG_R4, REG_R8,  REG_R12, REG_L0, REG_L4, REG_PC,
		REG_R1, REG_R5, REG_R9,  REG_FP,  REG_L1, REG_L5, REG_SP,
		REG_R2, REG_R6, REG_R10, REG_GP,  REG_L2, REG_L6, REG_T,
		REG_R3, REG_R7, REG_R11, REG_ST,  REG_L3, REG_L7 };
	static const char *format[]= {
		"R0: %08X  ", "R4: %08X  ", "R8 : %08X  ","R12: %08X  ",
		"L0: %04X  ", "L4: %04X  ", "PC: %04X  ",
		"R1: %08X  ", "R5: %08X  ", "R9 : %08X  ","FP : %08X  ",
		"L1: %04X  ", "L5: %04X  ", "SP: %d  ",
		"R2: %08X  ", "R6: %08X  ", "R10: %08X  ","GP : %08X  ",
		"L2: %04X  ", "L6: %04X  ", "T : %d  ",
		"R3: %08X  ", "R7: %08X  ", "R11: %08X  ","ST : %08X  ",
		"L3: %04X  ", "L7: %04X  " };

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: sce_reg_print" ONU_CRLF
		"Short Form: scerp" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t tid" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u", &param.tid);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}

	p_out[0] = '\0';
	for (i = 0; i < ARRAY_SIZE(reg_map); i++) {
#if defined(INCLUDE_SCE_DEBUG)
		if (param.tid > VM52)
			ret = -1;
		else
			ret = sce_fw_pe_reg_get(param.tid, reg_map[i], &val);
#else
		ret = -1;
#endif		
		if (ret != 0)
			val = 0xeeeeeeee;

		sprintf(p_out + strlen(p_out), format[i], val);
		if ((i % 7) == 6)
			sprintf(p_out + strlen(p_out), "\n");
	}
	sprintf(p_out + strlen(p_out), "\n");

	return strlen(p_out) + sprintf(p_out + strlen(p_out),
				       "errorcode=%d" ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_sce_break_print(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct sce_thread param;
	int i;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: sce_break_print" ONU_CRLF
		"Short Form: scebp" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t tid" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u", &param.tid);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}

	p_out[0] = '\0';
	for (i = 0; i < SCE_MAX_BREAKPOINTS; i++) {
#if defined(INCLUDE_SCE_DEBUG)
		uint32_t addr;

		if (!sce_fw_breakpoint_get(param.tid, i, &addr))
			sprintf(p_out + strlen(p_out), "Breakpoint #%d at 0x%08X\n", i, addr);
#else
		ret = -1;
#endif
	}
	return strlen(p_out) + sprintf(p_out + strlen(p_out),
				       "errorcode=%d" ONU_CRLF, (int)fct_ret);
}

/** Handle command

   \param[in] p_dev     ONU device pointer
   \param[in] p_cmd     Input commands
   \param[in] p_out     Output FD
*/
static int cli_sce_break_check(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
#if defined(INCLUDE_SCE_DEBUG)
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct sce_thread_mask out;
	int tid;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
#endif

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: sce_break_check" ONU_CRLF
		"Short Form: scebc" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t mask" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	p_out[0] = '\0';
#if defined(INCLUDE_SCE_DEBUG)
	fct_ret = sce_break_check(p_dev, &out);

	p_out[0] = '\0';
	if (out.mask > 0) {
		for (tid = 0; tid < ctrl->num_pe*4; tid++) {
			if (out.mask & (1<<tid)) {
				sprintf(p_out + strlen(p_out),
					"Reached breakpoint "
					"on tid %d\n",
					tid);
			}
		}
	}
	return strlen(p_out) + sprintf(p_out + strlen(p_out),
				       "errorcode=%d mask=0x%x " ONU_CRLF,
				       (int)fct_ret, out.mask);
#else
	return sprintf(p_out, "errorcode=-1 " ONU_CRLF);
#endif		

}


static int cli_onu_ssb_check(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t in[2];			/* FIO_ONU_SSB_CHECK in  = 8  */
	uint32_t out[17];		/* FIO_ONU_SSB_CHECK out = 68 = damaged_cnt + 8 + 8 */

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_ssb_check" ONU_CRLF
		"Short Form: onusc" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t seg_num" ONU_CRLF
		"- uint32_t pattern" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t damaged_cnt" ONU_CRLF
		"- uint32_t patterns[8]" ONU_CRLF
		"- uint32_t dmgd_cell_addr[8]" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u %u", &in[0], &in[1]);
	if (ret != 2) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(out, 0, sizeof(out));
	fct_ret = onu_ssb_check(p_dev, in, out);
	return sprintf(p_out, "errorcode=%d damaged_cnt=%u patterns=\"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\" dmgd_cell_addr=\"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\" " ONU_CRLF,
		(int)fct_ret, out[0],
		out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8],
		out[9], out[10], out[11], out[12], out[13], out[14], out[15], out[16]);
}

static int cli_onu_rar_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t rar[9];		/* FIO_ONU_RAR_SET in = 36 */

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_rar_set" ONU_CRLF
		"Short Form: onurars" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t rar[9]" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	ret = onu_cli_sscanf(p_cmd, "%u[9]", &rar[0]);
	if (ret != 9) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	fct_ret = onu_rar_set(p_dev, rar);
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

static int cli_onu_rar_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	uint32_t rar[9];		/* FIO_ONU_RAR_GET out = 36 */

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_rar_get" ONU_CRLF
		"Short Form: onurarg" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t rar[9]" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	memset(rar, 0, sizeof(rar));
	fct_ret = onu_rar_get(p_dev, rar);
	return sprintf(p_out, "errorcode=%d rar=\"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\" " ONU_CRLF,
		(int)fct_ret,
		rar[0], rar[1], rar[2], rar[3], rar[4], rar[5], rar[6], rar[7], rar[8]);
}

struct cli_gpe_vlan_tagging_filter_get_in {
	uint32_t val;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_get_in_is_4[(sizeof(struct cli_gpe_vlan_tagging_filter_get_in) == 4) ? 1 : -1];

struct cli_gpe_vlan_tagging_filter_get_out {
	uint32_t index;
	uint32_t vlan_count;
	uint32_t vlan[64];
	uint32_t vlan_mask;
	uint32_t pass_on_match_enable;
	uint32_t tagged_drop_enable;
	uint32_t tagged_pass_enable;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_get_out_is_280[(sizeof(struct cli_gpe_vlan_tagging_filter_get_out) == 280) ? 1 : -1];

static int cli_gpe_vlan_tagging_filter_get(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_vlan_tagging_filter_get_in in;
	struct cli_gpe_vlan_tagging_filter_get_out out;
	uint32_t i;
	int len;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_vlan_tagging_filter_get" ONU_CRLF
		"Short Form: gpevtfg" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t val" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t vlan_count" ONU_CRLF
		"- uint32_t vlan[64]" ONU_CRLF
		"- uint32_t vlan_mask" ONU_CRLF
		"- uint32_t pass_on_match_enable" ONU_CRLF
		"- uint32_t tagged_drop_enable" ONU_CRLF
		"- uint32_t tagged_pass_enable" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}
	memset(&in, 0, sizeof(in));
	ret = onu_cli_sscanf(p_cmd, "%u", &in.val);
	if (ret != 1) {
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	memset(&out, 0, sizeof(out));
	fct_ret = gpe_vlan_tagging_filter_get(p_dev, &in, &out);
	len = sprintf(p_out, "errorcode=%d index=%u vlan_count=%u vlan=\"",
		      (int)fct_ret, out.index, out.vlan_count);
	for (i = 0; i < out.vlan_count && i < 64; i++)
		len += sprintf(p_out + len, "%u ", out.vlan[i]);
	len += sprintf(p_out + len, "\" ");
	len += sprintf(p_out + len, "vlan_mask=%u pass_on_match_enable=%u tagged_drop_enable=%u tagged_pass_enable=%u ",
		       out.vlan_mask, out.pass_on_match_enable, out.tagged_drop_enable, out.tagged_pass_enable);
	return len;
}


static char *cli_next_token(char **pp)
{
	char *tok = onu_strsep(pp, " ");

	if (tok == NULL)
		return NULL;
	if (strlen(tok) == 0)
		return NULL;

	return tok;
}

#define CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str)			\
	do {								\
		uint32_t _i;						\
		for (_i = 0; _i < (bufsize_max); _i++)			\
			if (((p_out)[_i] = (p_cmd)[_i]) == '\0')	\
				break;					\
		(str) = (p_out);					\
	} while (0)

#define CLI_ONU_DBG_EVENT_DATA_MAX 1984

struct cli_onu_dbg_event_add_in {
	uint32_t id;
	uint32_t data_count;
	uint8_t data[CLI_ONU_DBG_EVENT_DATA_MAX];
} __attribute__((packed));
typedef char cli_onu_dbg_event_add_in_is_1992[(sizeof(struct cli_onu_dbg_event_add_in) == 1992) ? 1 : -1];

static int cli_onu_dbg_event_add(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_onu_dbg_event_add_in *in;
	char *str;
	char *tok;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: onu_dbg_event_add" ONU_CRLF
		"Short Form: onudea" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t id" ONU_CRLF
		"- uint8_t data[] (hex)" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	in = (struct cli_onu_dbg_event_add_in *)
		IFXOS_MemAlloc(sizeof(struct cli_onu_dbg_event_add_in));
	if (in == NULL)
		return sprintf(p_out, "errorcode=-1" ONU_CRLF);

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		IFXOS_MemFree(in);
		return ret;
	}
	memset(in, 0, sizeof(struct cli_onu_dbg_event_add_in));

	CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str);

	tok = cli_next_token(&str);
	if (tok == NULL) {
		IFXOS_MemFree(in);
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	in->id = onu_strtoul(tok, NULL, 10);

	while ((tok = cli_next_token(&str)) != NULL) {
		if (in->data_count >= CLI_ONU_DBG_EVENT_DATA_MAX)
			break;
		in->data[in->data_count] = (uint8_t) onu_strtoul(tok, NULL, 16);
		in->data_count++;
	}

	fct_ret = event_add((struct onu_control *)p_dev->ctrl, in->id,
			    in->data, in->data_count);
	IFXOS_MemFree(in);

	/* $LC25 has NO space before the newline — unlike the two gpevtf* replies below */
	return sprintf(p_out, "errorcode=%d" ONU_CRLF, (int)fct_ret);
}

struct cli_gpe_vlan_tagging_filter_create_in {
	uint32_t index;
	uint32_t vlan_count;
	uint32_t vlan[64];
	uint32_t vlan_mask;
	uint32_t pass_on_match_enable;
	uint32_t tagged_drop_enable;
	uint32_t tagged_pass_enable;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_create_in_is_280[(sizeof(struct cli_gpe_vlan_tagging_filter_create_in) == 280) ? 1 : -1];

struct cli_gpe_vlan_tagging_filter_create_out {
	uint32_t val;
} __attribute__((packed));
typedef char cli_gpe_vlan_tagging_filter_create_out_is_4[(sizeof(struct cli_gpe_vlan_tagging_filter_create_out) == 4) ? 1 : -1];

static int cli_gpe_vlan_tagging_filter_parse(
	char *str,
	struct cli_gpe_vlan_tagging_filter_create_in *in)
{
	char *tok;
	uint32_t i;

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->index = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->vlan_count = onu_strtoul(tok, NULL, 10);
	if (in->vlan_count >= sizeof(in->vlan) / sizeof(in->vlan[0]))
		return -1;

	for (i = 0; i < in->vlan_count; i++) {
		tok = cli_next_token(&str);
		if (tok == NULL)
			return -1;
		in->vlan[i] = onu_strtoul(tok, NULL, 10) & 0xff;
	}

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->vlan_mask = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->pass_on_match_enable = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->tagged_drop_enable = onu_strtoul(tok, NULL, 10);

	tok = cli_next_token(&str);
	if (tok == NULL)
		return -1;
	in->tagged_pass_enable = onu_strtoul(tok, NULL, 10);

	return 0;
}

static int cli_gpe_vlan_tagging_filter_create(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_vlan_tagging_filter_create_in in;
	struct cli_gpe_vlan_tagging_filter_create_out out;
	char *str;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_vlan_tagging_filter_create" ONU_CRLF
		"Short Form: gpevtfc" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t vlan_count" ONU_CRLF
		"- uint32_t vlan[64]" ONU_CRLF
		"- uint32_t vlan_mask" ONU_CRLF
		"- uint32_t pass_on_match_enable" ONU_CRLF
		"- uint32_t tagged_drop_enable" ONU_CRLF
		"- uint32_t tagged_pass_enable" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		"- uint32_t val" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0)
		return ret;

	memset(&in, 0, sizeof(in));
	memset(&out, 0, sizeof(out));

	CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str);

	if (cli_gpe_vlan_tagging_filter_parse(str, &in) != 0)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	fct_ret = gpe_vlan_tagging_filter_create(p_dev, &in, &out);

	return sprintf(p_out, "errorcode=%d val=%u " ONU_CRLF,
		       (int)fct_ret, out.val);
}

static int cli_gpe_vlan_tagging_filter_set(
	struct onu_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	int ret = 0;
	enum onu_errorcode fct_ret = (enum onu_errorcode) 0;
	struct cli_gpe_vlan_tagging_filter_create_in in;
	char *str;

#ifndef ONU_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: gpe_vlan_tagging_filter_set" ONU_CRLF
		"Short Form: gpevtfs" ONU_CRLF
		ONU_CRLF
		"Input Parameter" ONU_CRLF
		"- uint32_t index" ONU_CRLF
		"- uint32_t vlan_count" ONU_CRLF
		"- uint32_t vlan[64]" ONU_CRLF
		"- uint32_t vlan_mask" ONU_CRLF
		"- uint32_t pass_on_match_enable" ONU_CRLF
		"- uint32_t tagged_drop_enable" ONU_CRLF
		"- uint32_t tagged_pass_enable" ONU_CRLF
		ONU_CRLF
		"Output Parameter" ONU_CRLF
		"- enum onu_errorcode errorcode" ONU_CRLF
		ONU_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = onu_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0)
		return ret;

	memset(&in, 0, sizeof(in));

	CLI_CMD_TO_OUT(p_out, p_cmd, bufsize_max, str);

	if (cli_gpe_vlan_tagging_filter_parse(str, &in) != 0)
		return onu_cli_check_help("-h", usage, bufsize_max, p_out);

	fct_ret = gpe_vlan_tagging_filter_set(p_dev, &in);

	/* $LC28 "errorcode=%d \n" — WITH the trailing space, unlike onudea's $LC25 */
	return sprintf(p_out, "errorcode=%d " ONU_CRLF, (int)fct_ret);
}

/** Register misc commands */
void onu_cli_misc_register(
	void)
{
onu_cli_command_add("help", "Help", onu_cli_help);
onu_cli_command_add("gpets", "gpe_table_set", cli_gpe_table_set);
onu_cli_command_add("gpetg", "gpe_table_get", cli_gpe_table_get);
onu_cli_command_add("gpetw", "gpe_table_write", cli_gpe_table_write);
onu_cli_command_add("gpetr", "gpe_table_read", cli_gpe_table_read);
onu_cli_command_add("gpeta", "gpe_table_add", cli_gpe_table_add);
onu_cli_command_add("gpetd", "gpe_table_delete", cli_gpe_table_delete);
onu_cli_command_add("gpetsrch", "gpe_table_search", cli_gpe_table_search);
onu_cli_command_add("gpesfwda", "gpe_short_fwd_add", cli_gpe_short_fwd_add);
onu_cli_command_add("gpesfwdd", "gpe_short_fwd_delete", cli_gpe_short_fwd_delete);
onu_cli_command_add("gpesfwdr", "gpe_short_fwd_relearn", cli_gpe_short_fwd_relearn);
onu_cli_command_add("gpeageg", "gpe_age_get", cli_gpe_age_get);
onu_cli_command_add("gpeage", "gpe_age", cli_gpe_age);
onu_cli_command_add("gpesfwdfwd", "gpe_short_fwd_forward", cli_gpe_short_fwd_forward);
onu_cli_command_add("gpefa", "gpe_fid_add", cli_gpe_fid_add);
onu_cli_command_add("gpefd", "gpe_fid_delete", cli_gpe_fid_delete);
onu_cli_command_add("gpetri", "gpe_table_reinit", cli_gpe_table_reinit);
onu_cli_command_add("gpeet", "gpe_extvlan_translate", cli_gpe_extvlan_translate);
onu_cli_command_add(CLI_EMPTY_CMD, "gpe_tr181_counter_get", cli_gpe_tr181_counter_get);
onu_cli_command_add("scerp", "sce_reg_print", cli_sce_reg_print);
onu_cli_command_add("scebp", "sce_break_print", cli_sce_break_print);
onu_cli_command_add("scebc", "sce_break_check", cli_sce_break_check);
onu_cli_command_add("gpepts", "gpe_pe_table_set", cli_gpe_pe_table_set);
onu_cli_command_add("gpeptg", "gpe_pe_table_get", cli_gpe_pe_table_get);
onu_cli_command_add("onudea", "onu_dbg_event_add", cli_onu_dbg_event_add);
onu_cli_command_add("gpevtfc", "gpe_vlan_tagging_filter_create", cli_gpe_vlan_tagging_filter_create);
onu_cli_command_add("gpevtfs", "gpe_vlan_tagging_filter_set", cli_gpe_vlan_tagging_filter_set);
onu_cli_command_add("gpevtfg", "gpe_vlan_tagging_filter_get", cli_gpe_vlan_tagging_filter_get);
onu_cli_command_add("onusc", "onu_ssb_check", cli_onu_ssb_check);
onu_cli_command_add("onurars", "onu_rar_set", cli_onu_rar_set);
onu_cli_command_add("onurarg", "onu_rar_get", cli_onu_rar_get);
}

/*! @} */

#endif
