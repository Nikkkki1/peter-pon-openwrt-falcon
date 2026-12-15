/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_resource_gpe.h"
#include "drv_onu_ll_tod.h"

uint32_t gtc_preassigned_delay_get(void);
uint32_t gtc_onu_resp_time_ds_bit_get(void);
int gtc_pma_dsdly_get(void);

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_TOD_INTERNAL GPE - TOD Interface
   @{
*/

void tod_init(const uint16_t intdel, const uint16_t pw)
{
	uint32_t reg = 0;

	set_val(reg, intdel, TOD_CFG_INTDEL_MASK, TOD_CFG_INTDEL_OFFSET);
	set_val(reg, pw, TOD_CFG_PW_MASK, TOD_CFG_PW_OFFSET);

	tod_w32(reg, cfg);

	/* Enable delayed PPS interrupt */
	tod_interrupt_enable_set(TOD_IRNEN_PPS | TOD_IRNEN_PPSDEL,
				 TOD_IRNEN_PPSDEL);

}

void tod_frm_enable(const bool enable)
{
	tod_w32_mask(TOD_CFG_FRM_EN, enable ? TOD_CFG_FRM_EN : 0, cfg);
}

void tod_sfcc_set(const uint32_t val)
{
	tod_w32(val, sfcc);
}

uint32_t tod_sfcc_get(void)
{
	return tod_r32(sfcc);
}

void tod_rlds_set(const uint32_t val)
{
	tod_w32(val, rlds);
}

uint32_t tod_rlds_get(void)
{
	return tod_r32(rlds);
}

void tod_rldns_set(const uint16_t high, const uint16_t low)
{
	tod_w32((((uint32_t)high << TOD_RLDNS_RLDNSHI_OFFSET) | (uint32_t)low),
		rldns);
}

uint32_t tod_rldns_get(void)
{
	return tod_r32(rldns);
}

uint32_t tod_tcns_get(void)
{
	return tod_r32(tcns);
}

uint32_t tod_tcs_get(void)
{
	return tod_r32(tcs);
}

uint32_t tod_hilo2nsec(const uint32_t hi, const uint32_t lo)
{
	return (hi & 0xffff) * TOD_RLDNS_HI_STEP
	     + ((lo & 0xffff) * TOD_RLDNS_LO_FREQ_SCALE) / TOD_RLDNS_LO_FREQ;
}

void tod_reload_get(const uint32_t sec, const uint32_t nsec,
		    const struct tod_corr *corr, struct tod_reload *rld)
{
	uint32_t sec_val, nsec_val = nsec, nsec_l_val, nsec_h_val, nsec_corr;

	nsec_corr = onu_round_div((uint32_t)((31 - corr->gtc_ds_delay) *
							  TOD_GTC_DS_DEL_SCALE),
				   TOD_GTC_DS_DEL_DIV);

	nsec_val += nsec_corr;

	sec_val   = sec + nsec_val/TOD_NSEC;
	nsec_val %= TOD_NSEC;

	nsec_h_val = nsec_val / TOD_RLDNS_HI_STEP;
	nsec_l_val = nsec_val % TOD_RLDNS_HI_STEP;

	nsec_l_val = onu_round_div((uint32_t)(nsec_l_val * TOD_RLDNS_LO_FREQ),
				   TOD_RLDNS_LO_FREQ_SCALE);

	rld->sec	= sec_val;
	rld->nsec_high	= nsec_h_val;
	rld->nsec_low	= nsec_l_val;
}



extern onu_lock_t tod_lock;

void tod_reload_hw_get(struct tod_reload_hw *rld)
{
	uint32_t rldns;
	unsigned long flags = 0;

	onu_spin_lock_get(&tod_lock, ONU_LOCK_MODE_NONE, &flags);
	rldns		= tod_rldns_get();
	rld->sec	= tod_rlds_get();
	rld->nsec_high	= (rldns & TOD_RLDNS_RLDNSHI_MASK) >> TOD_RLDNS_RLDNSHI_OFFSET;
	rld->nsec_low	= (rldns & TOD_RLDNS_RLDNSLO_MASK) >> TOD_RLDNS_RLDNSLO_OFFSET;
	rld->sfcc	= tod_sfcc_get();
	(onu_spin_lock_release)(&tod_lock, ONU_LOCK_MODE_NONE, flags,
				"tod_reload_get");
}

static struct tod_sync_shadow tod_sync_state;

void tod_sync_get(struct tod_sync_shadow *out)
{
	unsigned long flags = 0;

	onu_spin_lock_get(&tod_lock, ONU_LOCK_MODE_NONE, &flags);
	*out = tod_sync_state;
	onu_spin_lock_release(&tod_lock, ONU_LOCK_MODE_NONE, flags);
}

#define TOD_DLT_PS_NUM		(500065UL)
#define TOD_DLT_PS_DEN		(1000000UL)
#define TOD_DLT_NS_BIAS		(19711L)
#define TOD_PICO_PER_NANO	(1000L)

int tod_reload_update(const struct tod_sync_shadow *src, const uint32_t eqd_us_bits)
{
	struct tod_sync_shadow s;
	uint32_t pre, resp, psdel, nsec_h, nsec_l;
	uint64_t sum_ps;
	int64_t dlt;
	int32_t dlt_ns, nsec_val, sec_val, q, rem;
	int ret = 0;
	unsigned long flags = 0;

	s = src ? *src : tod_sync_state;

	onu_spin_lock_get(&tod_lock, ONU_LOCK_MODE_NONE, &flags);
	pre  = gtc_preassigned_delay_get();
	resp = gtc_onu_resp_time_ds_bit_get();

	sum_ps = ((uint64_t)eqd_us_bits + (uint64_t)(pre << 8)) * 2 + resp;
	ONU_DEBUG_WRN("eqd_us_bits %llu, resp_ds_bits %llu, SUM_ps(%llu)",
		      (unsigned long long)eqd_us_bits,
		      (unsigned long long)resp,
		      (unsigned long long)sum_ps);

	dlt = onu_i64div((int64_t)(sum_ps * TOD_DLT_PS_NUM), TOD_DLT_PS_DEN);
	ONU_DEBUG_WRN("dlt_ds_bits %lld", (long long)dlt);

	dlt -= 2 * (int64_t)gtc_pma_dsdly_get();
	ONU_DEBUG_WRN("dlt_ds_bits2 %lld", (long long)dlt);

	psdel = gtc_r32(downstr_gtc_dsdelstat) & GTC_DSDELSTAT_PSDEL_MASK;
	dlt += (int32_t)psdel - 32;
	ONU_DEBUG_WRN("dlt_ds_bits3 %lld", (long long)dlt);

	dlt = onu_i64div(dlt * TOD_GTC_DS_DEL_SCALE, TOD_GTC_DS_DEL_DIV);
	dlt_ns = (int32_t)dlt
	       + s.tod_offset_pico_seconds / TOD_PICO_PER_NANO
	       - TOD_DLT_NS_BIAS;
	ONU_DEBUG_WRN("dlt_ns %d (after adding offset)", dlt_ns);

	nsec_val = (int32_t)s.tod_nano_seconds - dlt_ns;
	q        = nsec_val / (int32_t)TOD_NSEC;
	rem      = nsec_val - q * (int32_t)TOD_NSEC;
	sec_val  = (int32_t)s.tod_seconds + q;
	if (rem < 0) {
		sec_val -= 1;
		rem += (int32_t)TOD_NSEC;
	}

	if (sec_val < 0) {
		ONU_DEBUG_WRN("Skip ToD reload, sec=%d, nsec=%d", sec_val, rem);
		ret = 1;
	} else {
		nsec_h = (uint32_t)rem / TOD_RLDNS_HI_STEP;
		nsec_l = onu_round_div(((uint32_t)rem % TOD_RLDNS_HI_STEP)
						* TOD_RLDNS_LO_FREQ,
				       TOD_RLDNS_LO_FREQ_SCALE);

		tod_frm_enable(false);
		tod_rldns_set((uint16_t)nsec_h, (uint16_t)nsec_l);
		tod_rlds_set((uint32_t)sec_val);
		tod_sfcc_set(s.multiframe_count);
	}

	if (src)
		memmove(&tod_sync_state, src, sizeof(tod_sync_state));

	onu_spin_lock_release(&tod_lock, ONU_LOCK_MODE_NONE, flags);
	return ret;
}


uint32_t tod_tai_get(uint32_t *out)
{
	const uint32_t v = tod_r32(ppssec);

	*out = v;
	return v;
}

void tod_tai2gps(const uint32_t *tai, uint32_t out[4])
{
	const uint32_t t = *tai;
	uint32_t rem = 0;

	if (t < 315964782u) {
		out[0] = 0;
		out[1] = 0;
		out[2] = 0;
	} else {
		const uint32_t n = t - 315964781u;
		const uint32_t w = n / 604800u;

		out[0] = n;
		out[1] = w;
		out[2] = w & 0x3ffu;
		rem = n % 604800u;
	}
	out[3] = rem;
}

int tod_tai2nmea(const uint32_t *tai, struct onu_tod_nmea_ctx *ctx)
{
	static const char * const fmt[2] = {
		"$GPZDA,%02d%02d%02d.00,%02d,%02d,%04d,00,00*",
		"$GPZDG,%02d%02d%02d.0,%02d,%02d,%04d,00.00,2*"
	};
	static const uint8_t len_tbl[2] = { 33, 34 };
	struct onu_tm tm;
	uint32_t i, len;
	uint8_t csum = 0;

	onu_time_to_tm(*tai - (uint32_t)(int32_t)ctx->time_offset, 0, &tm);

	snprintf(ctx->buf, 40, fmt[ctx->format],
		 tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_mday, tm.tm_mon, tm.tm_year);

	len = len_tbl[ctx->format];
	for (i = 1; i < len; i++)			/* i = 1 skips the '$' */
		csum ^= (uint8_t)ctx->buf[i];

	return snprintf(&ctx->buf[len + 1], 39 - len, "%02X\r\n", csum);
}

void tod_asc_handle(void *p, void (*fn)(const char *))
{
	if (fn)
		fn((char *)p + 4);
}

uint32_t tod_pps_get(void)
{
	return tod_r32(ppssec);
}

void tod_interrupt_enable_set(const uint32_t clear, const uint32_t set)
{
	tod_w32_mask(clear, set, irnen);
}

#define SEC_PER_DAY	(60 * 60 * 24)
#define SEC_PER_WEEK	(SEC_PER_DAY * 7)

static int is_leap(unsigned long year)
{
	return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static unsigned long sec_per_year(unsigned long year)
{
	return (is_leap(year) ? 366 : 365) * SEC_PER_DAY;
}

static unsigned long __maybe_unused to_gps_sec(unsigned long tai_sec)
{
	return tai_sec -
		sec_per_year(1970) -
		sec_per_year(1971) -
		sec_per_year(1972) -
		sec_per_year(1973) -
		sec_per_year(1974) -
		sec_per_year(1975) -
		sec_per_year(1976) -
		sec_per_year(1977) -
		sec_per_year(1978) -
		sec_per_year(1979) -
		SEC_PER_DAY * 5 +
		19;
}

void tod_isr_handle(void)
{
	tod_thread_wakeup();
}


#if defined(LINUX) && defined(__KERNEL__)



void tod_dump(struct seq_file *s)
{
	seq_printf(s, "TOD Init Version 1.0\n");
}

#endif

/*! @} */

/*! @} */
