/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_gpearb.h"

enum gpe_arb_mode arbiter_mode = ARB_MODE_NA;

enum gpe_arb_mode gpearb_mode_get(void)
{
	return arbiter_mode;
}

void gpearb_mode_set(enum gpe_arb_mode arb_mode)
{
	uint8_t i;
	static const uint32_t data_25g[16] = {
		0x05000b0a, 0x070b090a, 0x090b0a04, 0x0a060201,
		0x0a040900, 0x0904050b, 0x00090b0a, 0x000b0a07,
		0x0b0a0905, 0x00040906, 0x0105090b, 0x0509000a,
		0x0b090a06, 0x090a0502, 0x0a00070b, 0x05040b09
	};
	static const uint32_t data_default[16] = {
		0x05000b0a, 0x000a0b07, 0x090b0a08, 0x0a060201,
		0x0a040300, 0x090b050b, 0x00080b0a, 0x000b0a07,
		0x0b0a0905, 0x0a0b0506, 0x01050a0b, 0x050b000a,
		0x0b070a06, 0x080a0502, 0x0a00090b, 0x05040b03
	};

	if (arb_mode == ARB_MODE_GIG2_5) {
		gpearb_w32(63, cntr);
		for (i = 0; i < 16; i++)
			gpearb_w32(data_25g[i], pid[i]);
	} else {
		gpearb_w32(63, cntr);
		for (i = 0; i < 16; i++)
			gpearb_w32(data_default[i], pid[i]);
	}

	arbiter_mode = arb_mode;
}

void gpearb_init(enum gpe_arb_mode arb_mode)
{
	sys_gpe_hw_activate_or_reboot(SYS_GPE_ACT_ARB_SET);

	gpearb_mode_set(arb_mode);
}

#if defined(INCLUDE_DUMP)

void gpearb_dump(struct seq_file *s)
{
	char ts_row[] = "| | | | | | | | | | | | |            ";
	const char *mode_name;
	uint32_t ts_max, val, idx;
	uint8_t i, w, j;
	int ts;

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_ARB_SET) == 0) {
		seq_printf(s, "gpearb not activated\n");
		return;
	}

	switch (arbiter_mode) {
	case ARB_MODE_GIG2_5:
		mode_name = "2.5 Gbit/s";
		break;
	case ARB_MODE_DEFAULT:
		mode_name = "Default";
		break;
	case ARB_MODE_NA:
		mode_name = "n/a";
		break;
	default:
		mode_name = "unknown";
		break;
	}
	seq_printf(s, "Mode      = %d (%s)\n\n", arbiter_mode, mode_name);

	seq_printf(s, "%-9s = 0x%08x\n", "cntr", gpearb_r32(cntr));
	for (i = 0; i < 16; i++)
		seq_printf(s, "pid%d%s     = 0x%08x\n", i,
			   i < 10 ? " " : "", gpearb_r32(pid[i]));
	seq_printf(s, "%-9s = 0x%08x\n", "dscntctrl", gpearb_r32(dscntctrl));
	seq_printf(s, "%-9s = 0x%08x\n", "dstcnt", gpearb_r32(dstcnt));
	seq_printf(s, "%-9s = 0x%08x\n", "dscnt", gpearb_r32(dscnt));
	seq_printf(s, "%-9s = 0x%08x\n", "uscntctrl", gpearb_r32(uscntctrl));
	seq_printf(s, "%-9s = 0x%08x\n", "ustcnt", gpearb_r32(ustcnt));
	seq_printf(s, "%-9s = 0x%08x\n", "uscnt", gpearb_r32(uscnt));

	seq_printf(s, "\n\n");
	seq_printf(s, "Graphical display of Timeslots\n");
	seq_printf(s, "TS|0|1|2|3|4|5|6|7|8|9|A|B| (Module-ID)\n");

	ts_max = gpearb_r32(cntr) & 0xff;
	for (w = 0; w < 16; w++) {
		val = gpearb_r32(pid[w]);
		for (j = 0; j < 4; j++) {
			ts = 4 * w + j;
			if ((uint32_t)ts > ts_max)
				break;
			idx = (2 * (val >> (8 * j)) + 1) & 0xff;
			if (idx >= sizeof(ts_row) - 1)
				continue;
			ts_row[idx] = '*';
			seq_printf(s, "%2d%s\n", ts, ts_row);
			ts_row[idx] = ' ';
		}
	}
	seq_printf(s, "\n");
}

#endif
