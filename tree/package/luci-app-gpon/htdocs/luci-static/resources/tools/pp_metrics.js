// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.pp_theme as ppt';


const REG = {};
const ORDER = [];

function def(id, o) {
	o.id = id;
	o.scale = o.scale || 1;
	o.dec = o.dec || 0;
	o.fmt = o.fmt || 'num';
	o.unit = o.unit || '';
	o.axis = o.axis || id;
	REG[id] = o;
	ORDER.push(id);
}

def('cpu.util_pm', { label: _('CPU utilisation'), desc: _('Share of time Linux kept the processors busy: the mean of CPU0 and CPU1.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 0, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
def('cpu.util0_pm', { label: _('CPU0 utilisation'), desc: _('Share of time CPU0 was busy. The GPON drivers, their interrupts and omcid run only on CPU0.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 3, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
def('cpu.util1_pm', { label: _('CPU1 utilisation'), desc: _('Share of time CPU1 was busy. The rest of Linux runs on both CPUs.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 5, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
def('cpu.load1_x100', { label: _('Load (1 min)'), desc: _('Average number of tasks running or waiting over the last minute.'),
	scale: 100, dec: 2, kind: 'gauge', colour: 4, axis: 'load', min: 0, bands: { up: true, warn: 400, err: 800 } });
def('cpu.ctxt_hz', { label: _('Context switches'), desc: _('How often per second the processor switched between tasks.'),
	unit: '/s', fmt: 'si', kind: 'rate', colour: 2, axis: 'hz', min: 0 });
def('cpu.irq_hz', { label: _('Interrupts'), desc: _('Hardware interrupts per second, all sources together.'),
	unit: '/s', fmt: 'si', kind: 'rate', colour: 1, axis: 'hz', min: 0 });
/* /proc/stat irq + softirq over the total, per mille (tick-sampled) */
def('cpu.irq_pm', { label: _('Time in interrupts'), desc: _('Share of the processor\'s time spent handling interrupts.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 6, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 300, err: 600 } });
/* MemAvailable. Bands INFERENCE: 63 MiB for Linux (mem=63M); below ~12 MiB the page cache is being squeezed. */
def('mem.avail_kb', { label: _('Memory available'), desc: _('Memory that programs can still get without swapping (MemAvailable).'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 5, axis: 'kib', min: 0, bands: { down: true, warn: 12288, err: 6144 } });
def('mem.free_kb', { label: _('Free memory'), desc: _('Memory not used for anything (MemFree).'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 6, axis: 'kib', min: 0 });
def('mem.cached_kb', { label: _('Cached files'), desc: _('Memory holding file contents, freed when programs need it (Cached).'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 3, axis: 'kib', min: 0 });
def('mem.shmem_kb', { label: _('Shared memory and tmpfs'), desc: _('Memory used by /tmp and shared memory (Shmem); Linux cannot reclaim it.'),
	unit: 'KiB', fmt: 'kib', kind: 'gauge', colour: 7, axis: 'kib', min: 0 });
def('net.conntrack', { label: _('Tracked connections'), desc: _('Connections the module\'s own firewall is tracking (its management traffic, not the router\'s).'),
	kind: 'gauge', colour: 6, axis: 'count', min: 0 });
def('pon.state', { label: _('PON state now'), desc: _('The activation state of the ONU (O1 to O7; O5 = in service).'),
	fmt: 'ostate', kind: 'state', colour: 5, axis: 'ostate', min: 0, max: 7,
	bands: { states: { 5: 'ok', 6: 'err', 7: 'err' }, other: 'warn' } });
def('pon.prev_state', { label: _('Previous PON state'), desc: _('The state the ONU was in before the current one.'),
	fmt: 'ostate', kind: 'state', colour: 4, axis: 'ostate', min: 0, max: 7 });
def('pon.tree_us_pm', { label: _('Upstream allocated on the fibre (latest)'), desc: _('How far into the upstream frame the OLT\'s grants to all modules on this fibre reach, in the latest reading; gaps between grants and unused grants count.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 2, axis: 'pct', min: 0, max: 100 });
def('pon.tree_us_max_pm', { label: _('Upstream allocated on the fibre (peak, 1 min)'), desc: _('The furthest the OLT\'s grants to all modules on this fibre reached into the upstream frame in the last minute; gaps between grants and unused grants count.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 3, axis: 'pct', min: 0, max: 100 });
def('pon.tree_us_class', { label: _('Fibre load measurable'), desc: _('Whether the OLT\'s upstream allocation follows demand on this line, so the figure shows how busy the fibre is.'),
	fmt: 'enum', enums: { 0: _('Not yet known'), 1: _('Yes'), 2: _('Not on this line: the OLT schedules the full upstream every second, busy or idle') },
	kind: 'state', colour: 4, axis: 'bool', min: 0, max: 2 });
def('pon.tree_us_mean_pm', { label: _('Fibre upstream allocated'), desc: _('How far into each upstream frame the OLT\'s grants to all modules on this fibre reach, averaged over short samples; gaps between grants and unused grants count.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 3, axis: 'pct', min: 0, max: 100 });
def('pon.tree_ds_pm', { label: _('Fibre downstream in use'), desc: _('Share of the downstream that carries traffic for all modules on this fibre. Measured only while "Measure the whole fibre" is on.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 6, axis: 'pct', min: 0, max: 100 });
def('pon.tree_ds_max_pm', { label: _('Fibre downstream in use (peak, 1 min)'), desc: _('The highest share of the downstream in use in the last minute.'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 7, axis: 'pct', min: 0, max: 100 });
def('pon.own_ds_kbps', { label: _('This module\'s downstream'), desc: _('What this module receives for itself, without the TV channels every home on the fibre receives.'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 6, axis: 'bps', min: 0 });
def('pon.mc_ds_kbps', { label: _('TV shared on the fibre'), desc: _('Multicast traffic every module on this fibre receives (TV channels).'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 4, axis: 'bps', min: 0 });
def('pon.sweep_state', { label: _('Whole-fibre measurement'), desc: _('Whether the module is measuring the downstream of the whole fibre.'),
	fmt: 'enum', enums: { 0: _('Off'), 1: _('Measuring'), 2: _('Switched off by its safety check') },
	kind: 'state', colour: 5, axis: 'bool', min: 0, max: 2 });
def('pon.ds_cap_kbps', { label: _('Downstream capacity'), desc: _('The downstream capacity the shared fibre\'s shares are measured against. Error correction lowers it.'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'gauge', colour: 7, axis: 'bps', min: 0 });
/* the module's own downstream data ports (the OMCI channel and the multicast TV port excluded) and how many of
 * them the OLT encrypts (AES, set per port by the OLT; the chip's Port-ID filter holds it). Counts only, read once a minute. */
def('pon.ds_ports', { label: _('Downstream data ports'), desc: _('The ports the OLT set up to carry this home\'s own downstream data (TV excluded).'),
	kind: 'state', colour: 3, axis: 'count', min: 0 });
def('pon.ds_ports_enc', { label: _('Encrypted data ports'), desc: _('How many of this home\'s downstream data ports the OLT encrypts.'),
	kind: 'state', colour: 2, axis: 'count', min: 0 });
def('live.sample_us', { label: _('Sampler cost per tick'), desc: _('Time the live sampler spent collecting one sample.'),
	unit: 'µs', fmt: 'us', kind: 'gauge', colour: 3, axis: 'us', min: 0, bands: { up: true, warn: 20000, err: 100000 } });

const ONOFF = { 0: _('Off'), 1: _('On') };
/* pon.los / pon.lol: 0/1 from bosa_rx_status_get */
def('pon.los', { label: _('Loss of signal'), desc: _('Whether the receiver has lost the light from the fibre.'),
	fmt: 'enum', enums: { 0: _('Light detected'), 1: _('No light') }, kind: 'state', colour: 7, axis: 'bool', min: 0, max: 1,
	bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
def('pon.lol', { label: _('Loss of lock'), desc: _('Whether the receiver has lost synchronisation with the downstream signal.'),
	fmt: 'enum', enums: { 0: _('Locked'), 1: _('Lock lost') }, kind: 'state', colour: 1, axis: 'bool', min: 0, max: 1,
	bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
/* the GTC alarm set of `gtcag`, read from /proc/driver/onu/gtc_alarm WITHOUT its acknowledge: the level
 * now (0/1) and, for the 14 hardware alarms, how many times the chip latched it since the GTC started (`<f>.sets`). Labels: the
 * gtcag field each one is; four ids are the DSISTAT_1 latch names (status_check refuses "frame" in a key). */
const GTC_ALARMS = [
	[ 'sig_fail', _('Signal fail'), _('Downstream bit errors above the signal-fail threshold the OLT set.') ],
	[ 'sig_degrade', _('Signal degrade'), _('Downstream bit errors above the signal-degrade threshold the OLT set.') ],
	[ 'loss_of_signal', _('Loss of signal'), _('The receiver has no downstream signal.') ],
	[ 'gem_lof', _('GEM loss of frame'), _('The GEM layer lost track of where a frame starts.') ],
	[ 'gem_stv', _('GEM frame starvation'), _('The chip reported GEM frame starvation.') ],
	[ 'gtc_lof', _('GTC loss of frame'), _('The receiver lost the downstream frame alignment.') ],
	[ 'gtc_lsf', _('GTC loss of superframe'), _('The receiver lost the downstream superframe alignment.') ],
	[ 'ploam_rx_error', _('PLOAM receive error'), _('A downstream PLOAM message failed its check.') ],
	[ 'ploam_rx_buffer_error', _('PLOAM receive overflow'), _('Downstream PLOAM messages arrived faster than they were read.') ],
	[ 'ploam_tx_buffer_error', _('PLOAM send overflow'), _('Upstream PLOAM messages queued faster than they were sent.') ],
	[ 'counter_overflow', _('Counter overflow'), _('One of the GTC\'s hardware counters wrapped around.') ],
	[ 'plen_warning', _('Payload length warning'), _('A downstream frame\'s payload-length field needed correcting.') ],
	[ 'plen_error', _('Payload length error'), _('A downstream frame\'s payload-length field could not be read.') ],
	[ 'loss_of_allocation', _('Bandwidth map alarm'), _('The chip flagged an event in the upstream bandwidth map the OLT sends.') ],
	[ 'ploam_dis', _('Disabled by the operator'), _('The operator\'s OLT disabled this module (PLOAM: disable serial number).') ],
	[ 'ploam_dact', _('Deactivated by the operator'), _('The OLT withdrew this module\'s ONU-ID (PLOAM: deactivate ONU-ID).') ],
	[ 'ploam_mis', _('Link mismatch'), _('The PLOAM layer reported a link mismatch.') ],
	[ 'ploam_mem', _('PLOAM message error'), _('The module received a PLOAM message it could not use.') ],
	[ 'ploam_suf', _('Start-up failure'), _('Registration with the OLT did not complete.') ]
];
const ALARM_ENUM = { 0: _('Clear', 'alarm state'), 1: _('Active', 'alarm state') };
def('alarm.any', { label: _('Any GTC alarm'), desc: _('Whether any of the GTC alarms is active now.'),
	fmt: 'enum', enums: ALARM_ENUM, kind: 'state', colour: 7, axis: 'bool', min: 0, max: 1, bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
GTC_ALARMS.forEach(function(a, i) {
	def('alarm.' + a[0], { label: a[1], desc: a[2], fmt: 'enum', enums: ALARM_ENUM, kind: 'state', colour: i % 8, axis: 'bool', min: 0, max: 1,
		bands: { states: { 0: 'ok', 1: 'err' }, other: 'unknown' } });
});
GTC_ALARMS.slice(0, 14).forEach(function(a, i) {
	def('alarm.' + a[0] + '.sets', { label: _('%s: times latched').format(a[1]),
		desc: _('How many times the chip latched this alarm since the GTC started.'), kind: 'state', colour: i % 8, axis: 'count', min: 0 });
});
def('alarm.sets', { label: _('GTC alarms latched'), desc: _('All latched GTC alarms added up, since the GTC started.'),
	kind: 'state', colour: 1, axis: 'count', min: 0 });
def('alarm.latch_resets', { label: _('Alarm latch resets'), desc: _('How many times the driver cleared every alarm latch at once (each GTC start, each return to service).'),
	kind: 'state', colour: 4, axis: 'count', min: 0 });
/* RX power, nW (raw × 10⁶ / 2¹⁷ in the sampler). Bands INFERENCE, the ITU-T G.984.2 class B+ receiver window: sensitivity
 * −28 dBm, overload −8 dBm; "warn" below −24 dBm as the Connection page's lightQuality() calls it weak. */
def('optic.rx_nw', { label: _('Receive power'), desc: _('Optical power arriving from the fibre (1490 nm, downstream).'),
	unit: 'dBm', fmt: 'dbm', dec: 1, kind: 'gauge', colour: 6, axis: 'dbm', min: -32, max: 0,
	bands: { window: true, loErr: -28, loWarn: -24, hiWarn: null, hiErr: -8 } });
/* TX power, nW by the SFF formula of sfp_daemon.c ddm_measure; null while tx_enable = 0. Bands INFERENCE: class B+ ONU
 * transmitter +0.5 … +5 dBm (warn outside), err beyond −1 / +7 dBm. */
def('optic.tx_nw', { label: _('Transmit power'), desc: _('Optical power the laser sends up the fibre (1310 nm, upstream).'),
	unit: 'dBm', fmt: 'dbm', dec: 1, kind: 'gauge', colour: 3, axis: 'dbm', min: -4, max: 8,
	bands: { window: true, loErr: -1, loWarn: 0.5, hiWarn: 5, hiErr: 7 } });
def('optic.tx_on', { label: _('Laser'), desc: _('Whether the laser is enabled (off before registration and when the router disables it).'),
	fmt: 'enum', enums: ONOFF, kind: 'state', colour: 3, axis: 'bool', min: 0, max: 1 });
/* bias / modulation current, µA shown in mA. No bands: the limits are the unit's own calibration (goi_config). */
def('optic.bias_ua', { label: _('Laser bias current'), desc: _('The steady current that keeps the laser lit.'),
	unit: 'mA', scale: 1000, dec: 2, kind: 'gauge', colour: 4, axis: 'ma', min: 0 });
def('optic.mod_ua', { label: _('Laser modulation current'), desc: _('The extra current that turns the laser\'s light into bits.'),
	unit: 'mA', scale: 1000, dec: 2, kind: 'gauge', colour: 1, axis: 'ma', min: 0 });
def('optic.laser_c100', { label: _('Laser temperature'), desc: _('Temperature of the laser package.'),
	unit: '°C', scale: 100, dec: 1, kind: 'gauge', colour: 3, axis: 'degc', bands: { up: true, warn: 7000, err: 8500 } });
def('soc.die_c100', { label: _('Chip temperature'), desc: _('Temperature inside the FALC ON chip.'),
	unit: '°C', scale: 100, dec: 1, kind: 'gauge', colour: 7, axis: 'degc', bands: { up: true, warn: 9000, err: 10500 } });
/* supply, mV. Bands INFERENCE: SFF-8472 3.3 V ± 5 % (warn), ± 9 % (err). */
def('optic.vcc_mv', { label: _('Supply voltage'), desc: _('The 3.3 V supply the router gives the module.'),
	unit: 'V', scale: 1000, dec: 2, kind: 'gauge', colour: 5, axis: 'volt',
	bands: { window: true, loErr: 3.0, loWarn: 3.135, hiWarn: 3.465, hiErr: 3.6 } });
def('uni.link', { label: _('Link to the router'), desc: _('The state of the module\'s electrical link to the router.'),
	fmt: 'enum', enums: { 0: _('Off'), 1: _('Link Down'), 2: '10M', 3: '100M', 4: '1000M', 5: '2500M' }, kind: 'state', colour: 5,
	axis: 'link', min: 0, max: 5, bands: { states: { 0: 'warn', 1: 'err' }, other: 'ok' } });
/* lanpsg link_status decoded (2/3/4/5 = 10/100/1000/2500; off / down = 0) — the speed the lane really runs at */
def('uni.speed_mbps', { label: _('Router link speed'), desc: _('The speed the link to the router runs at.'),
	unit: 'Mbit/s', kind: 'gauge', colour: 5, axis: 'mbps', min: 0 });
def('lane.rx_err_ps', { label: _('Code errors on the router link'), desc: _('Errors per second in the signal the module receives from the router.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('lane.loss_absorbed', { label: _('Link interruptions absorbed'), desc: _('Short losses of the link to the router that ended before the module took the link down.'),
	kind: 'state', colour: 4, axis: 'count', min: 0 });
def('lane.loss_down', { label: _('Link outages'), desc: _('Losses of the link to the router that took the link down.'),
	kind: 'state', colour: 1, axis: 'count', min: 0 });
/* the upstream pause (mod_onu /proc/driver/onu/us_pause): one state code */
def('lane.pause', { label: _('Upload hold-back'), desc: _('Whether the module holds the router back with PAUSE frames while its upload queue fills, and whether the router accepts them.'),
	fmt: 'enum', enums: { 0: _('Off'), 1: _('On: the router accepts PAUSE frames'), 2: _('On: PAUSE frames sent without agreement (the link is not negotiated)'),
		3: _('No effect: the router does not accept PAUSE frames'), 4: _('Not used at 1 Gbit/s'), 5: _('Waiting for the link'),
		6: _('Off: the thresholds set are not valid') },
	kind: 'state', colour: 3, axis: 'count', min: 0, max: 6, bands: { states: { 3: 'warn', 6: 'warn' }, other: 'ok' } });
def('uni.duplex', { label: _('Duplex'), desc: _('Whether the link to the router sends both ways at once.'),
	fmt: 'enum', enums: { 0: _('Half Duplex', 'link duplex'), 1: _('Full Duplex') }, kind: 'state', colour: 6, axis: 'bool', min: 0, max: 1 });
/* gtctcg tx_gem_bytes_total = every byte the stick sends in the upstream time your provider grants (its data, the idle
 * fill, the bandwidth reports) — the upstream your provider gives, short of the burst overhead. Its since-boot PEAK is the ceiling. */
def('pon.us_grant_kbps', { label: _('Upstream granted by the OLT'), desc: _('Everything the module sends in the upstream time the OLT grants it: user data and the idle fill. At its peak, the most the OLT allows this module to send.'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 1, axis: 'bps', min: 0 });
def('pon.us_alloc_ps', { label: _('Upstream grants'), desc: _('Upstream time slots the OLT grants the module per second.'),
	unit: '/s', scale: 1000, dec: 0, kind: 'rate', colour: 2, axis: 'hz', min: 0 });
/* upstream allocations the module's GTC rejected (GTC REJ_TC, the same gtctcg read as pon.us_alloc_ps) */
def('pon.us_refused_ps', { label: _('Upstream grants refused'), desc: _('Upstream time slots the OLT granted that the module could not use, per second.'),
	unit: '/s', scale: 1000, dec: 1, kind: 'rate', colour: 7, axis: 'hz', min: 0 });
def('uni.rx_kbps', { label: _('Upstream traffic'), desc: _('Data the router sends out through the module (upstream).'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 3, axis: 'bps', min: 0 });
def('uni.tx_kbps', { label: _('Downstream traffic'), desc: _('Data the module delivers to the router (downstream).'),
	unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: 6, axis: 'bps', min: 0 });
def('uni.rx_pps', { label: _('Upstream packets'), desc: _('Packets per second the router sends out through the module.'),
	unit: 'pkt/s', fmt: 'si', kind: 'rate', colour: 3, axis: 'pps', min: 0 });
def('uni.tx_pps', { label: _('Downstream packets'), desc: _('Packets per second the module delivers to the router.'),
	unit: 'pkt/s', fmt: 'si', kind: 'rate', colour: 6, axis: 'pps', min: 0 });
/* /proc/interrupts, by name */
[ [ 'gtc_ds', _('Interrupts: GTC downstream') ], [ 'gtc_us', _('Interrupts: GTC upstream') ], [ 'fsqm', _('Interrupts: buffer manager (FSQM)') ],
  [ 'tmu', _('Interrupts: traffic manager (TMU)') ], [ 'link', _('Interrupts: link') ], [ 'config', _('Interrupts: configuration') ],
  [ 'pma_rx', _('Interrupts: optical receiver (PMA RX)') ], [ 'pma_tx', _('Interrupts: optical transmitter (PMA TX)') ],
  [ 'timer', _('Interrupts: timer') ] ].forEach(function(r, i) {
	def('irq.' + r[0] + '_hz', { label: r[1], desc: _('Interrupts per second from this source.'),
		unit: '/s', fmt: 'si', kind: 'rate', colour: i % 8, axis: 'hz', min: 0 });
});
/* the GPON driver's own instruments for its five threaded interrupts — the worst run of each handler since the module
 * loaded (/proc/driver/onu/status, µs) and the CPU its thread uses (/proc/<pid>/stat, per mille) */
[ [ 'gtc_ds', _('GTC downstream') ], [ 'gtc_us', _('GTC upstream') ], [ 'tmu', _('traffic manager (TMU)') ], [ 'link', _('link') ],
  [ 'config', _('configuration') ] ].forEach(function(r, i) {
	def('irq.' + r[0] + '.max_us', { label: _('Longest interrupt: %s').format(r[1]), desc: _('The longest this interrupt\'s handler ever ran since the driver started.'),
		unit: 'µs', kind: 'gauge', colour: i % 8, axis: 'us', min: 0 });
	def('irq.' + r[0] + '.cpu_pm', { label: _('Interrupt time: %s').format(r[1]), desc: _('Share of the processor this interrupt\'s thread uses.'),
		unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: i % 8, axis: 'pct', min: 0, max: 100 });
});
/* gtctcg totals differenced: milli-events per second (SLOW). Bands INFERENCE: an uncorrectable error or a drop is never
 * normal on a clean line (warn from 0.001/s = one every ~17 min, err from 1/s); corrected ones are the FEC doing its job. */
def('gtc.hec_corr_ps', { label: _('Header errors corrected'), desc: _('GEM header errors the receiver corrected, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 0, axis: 'eps', min: 0 });
def('gtc.hec_uncorr_ps', { label: _('Header errors not corrected'), desc: _('GEM header errors the receiver could not correct, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('gtc.bip_ps', { label: _('Bit errors (BIP)'), desc: _('Bit errors in the downstream frames, per second (BIP-8).'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 1, axis: 'eps', min: 0, bands: { up: true, warn: 1000, err: 100000 } });
def('gtc.fec_corr_ps', { label: _('FEC corrections'), desc: _('Errors that forward error correction repaired, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 2, axis: 'eps', min: 0 });
def('gtc.fec_uncorr_ps', { label: _('FEC failures'), desc: _('Code words forward error correction could not repair, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('gtc.drop_ps', { label: _('Frames dropped'), desc: _('Downstream frames the GTC dropped, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 4, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
/* gtcrg ranged_delay, in the GTC's own units (OPEN: not decoded to bits or ns yet) */
def('gtc.eqd', { label: _('Equalisation delay'), desc: _('The delay the operator assigned when it measured the distance (as the GTC reports it).'),
	kind: 'gauge', colour: 5, axis: 'eqd', min: 0 });
def('psm.state', { label: _('Power saving state'), desc: _('The state of the power-saving state machine.'),
	kind: 'state', colour: 2, axis: 'psm', min: 0 });

def('pe.busy_pm', { label: _('Packet engine busy'), desc: _('Share of samples in which the packet engine\'s processors were working (all of them).'),
	unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: 1, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
[ 0, 1, 2, 3, 4, 5 ].forEach(function(p) {
	def('pe.' + p + '.busy_pm', { label: _('Packet processor %d busy').format(p),
		desc: _('Share of samples in which this packet processor was working (its busiest virtual machine).'),
		unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: (p + 2) % 8, axis: 'pct', min: 0, max: 100, bands: { up: true, warn: 800, err: 950 } });
});
def('pe.view_us', { label: _('Packet engine read time'), desc: _('Kernel time for one packet engine reading (4096 samples of the processors\' run bits).'),
	unit: 'µs', fmt: 'us', kind: 'gauge', colour: 3, axis: 'us', min: 0, bands: { up: true, warn: 3000, err: 10000 } });
/* FSQM OFSC: free 64-byte segments of the 18,432 (gpesg ssb_size). Bands INFERENCE: below 10 % the queues are deep, below 1 % the
 * pool is about to run out (the fsqm interrupt then counts NIL allocations). */
def('pe.pool_free', { label: _('Free buffer segments'), desc: _('Free 64-byte segments in the packet buffer that every stage shares (FSQM).'),
	kind: 'gauge', colour: 5, axis: 'seg', min: 0, bands: { down: true, warn: 1843, err: 184 } });
/* the FSQM pool's PEAK occupancy since the ratchet was armed — FSQT4 re-armed below each new low (no
 * pause signal on FSQT4; FSQT0-3 untouched). Segments of 64 bytes, shown in KiB (÷ 16). peak_used is a LOWER bound of the true
 * peak, min_free an UPPER bound of the true minimum; null while never armed. */
def('fsqm.peak_used', { label: _('Peak buffer usage'), desc: _('Highest recorded use of the shared packet buffer since boot. Actual peak usage may be higher.'),
	unit: 'KiB', scale: 16, fmt: 'kib', kind: 'state', colour: 7, axis: 'kib', min: 0 });
def('fsqm.min_free', { label: _('Minimum free buffer space'), desc: _('Lowest recorded free space in the shared packet buffer since boot. The true minimum may be lower.'),
	unit: 'KiB', scale: 16, fmt: 'kib', kind: 'state', colour: 5, axis: 'kib', min: 0 });
def('fsqm.pool', { label: _('Buffer size'), desc: _('The size of the shared packet buffer.'),
	unit: 'KiB', scale: 16, fmt: 'kib', kind: 'state', colour: 6, axis: 'kib', min: 0 });
def('fsqm.peak_state', { label: _('Buffer peak tracking'), desc: _('Whether the driver is still tracking peak buffer usage.'),
	fmt: 'enum', enums: { 0: _('Not started'), 1: _('Tracking'), 2: _('Buffer was full'), 3: _('Stopped (too many interrupts)'), 4: _('Stopped (thresholds configured)') },
	kind: 'state', colour: 3, axis: 'fsqmstate', min: 0, max: 4, bands: { states: { 1: 'ok', 2: 'err', 3: 'warn' }, other: 'unknown' } });
def('fsqm.t4u_irqs', { label: _('Buffer peak interrupts'), desc: _('Number of interrupts used to track peak buffer usage since tracking began.'),
	kind: 'state', colour: 2, axis: 'count', min: 0 });
[ 0, 1, 2, 3, 4, 5 ].forEach(function(t) {
	def('tse.' + t + '.busy_pm', { label: _('Table search engine %d busy').format(t),
		desc: _('Share of samples in which this table search engine was not idle.'),
		unit: '%', scale: 10, dec: 1, kind: 'gauge', colour: (t + 1) % 8, axis: 'pct', min: 0, max: 100 });
});
/* IQT4 (the nine ingress queues' 32-bit packet counters), differenced: PDUs per second handed to the packet engine */
[ 0, 1, 2, 3, 4, 5, 6, 7, 8 ].forEach(function(i) {
	def('iqm.q' + i + '_pps', { label: _('Into the engine: queue %d').format(i), desc: _('Packets per second this ingress queue handed to the packet engine.'),
		unit: 'pkt/s', fmt: 'si', kind: 'rate', colour: i % 8, axis: 'pps', min: 0 });
});
/* gpeigsg gocc / gpdc and gpetgsg gocc / fpcr / Σ gpdc (every 5 s). Occupancy is the instant of the read (no hardware maximum). */
def('iqm.occ', { label: _('Ingress buffer in use'), desc: _('Segments the ingress queues hold at the moment of the reading.'),
	kind: 'gauge', colour: 2, axis: 'seg', min: 0 });
def('iqm.drop_ps', { label: _('Ingress drops'), desc: _('Packets the ingress queues dropped because the buffer was full, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('tmu.occ', { label: _('Egress buffer in use'), desc: _('Segments the egress queues hold at the moment of the reading.'),
	kind: 'gauge', colour: 4, axis: 'seg', min: 0 });
/* fpcr of the 9,216 PDU pointers tmu_init sets. Bands INFERENCE, as the pool's. */
def('tmu.free_pdu', { label: _('Free egress packet slots'), desc: _('Free packet pointers of the traffic manager (of 9,216).'),
	kind: 'gauge', colour: 6, axis: 'pdu', min: 0, bands: { down: true, warn: 922, err: 92 } });
def('tmu.drop_ps', { label: _('Egress drops'), desc: _('Packets the traffic manager dropped because its shared buffer was full (all colours), per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 1, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
/* each egress queue's own discards (its threshold exceeded), summed per direction, every 5 s. No band: a saturated transfer
 * drops at its bottleneck by design */
def('tmu.us_drop_ps', { label: _('Upstream queue drops'), desc: _('Packets the upstream queues dropped because they were full, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 2, axis: 'eps', min: 0 });
def('tmu.ds_drop_ps', { label: _('Downstream queue drops'), desc: _('Packets the queues toward the router dropped because they were full, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 5, axis: 'eps', min: 0 });
/* scesg: 0 = healthy; bit 0 terr (a thread error), bit 1 bstat0 (a breakpoint hit), bit 2 tdebug0 (a thread in debug mode) */
def('pe.health', { label: _('Packet engine health'), desc: _('Whether any packet processor reports a thread error, a breakpoint or debug mode.'),
	fmt: 'enum', enums: { 0: _('Healthy') }, kind: 'state', colour: 5, axis: 'pehealth', min: 0, max: 7,
	bands: { states: { 0: 'ok' }, other: 'err' } });
/* the COP counters through the PE mailbox, SLOW (60 s): milli-events per second */
def('sce.exc_lost_ps', { label: _('Exceptions lost'), desc: _('Packets for the processor that the engine could not hand over, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 7, axis: 'eps', min: 0, bands: { up: true, warn: 1, err: 1000 } });
def('sce.discard_ps', { label: _('Engine discards'), desc: _('Packets the packet engine\'s rules discarded, per second.'),
	unit: '/s', scale: 1000, dec: 3, kind: 'rate', colour: 3, axis: 'eps', min: 0 });
const GEM_IDX_N = 16;
for (let i = 0; i < GEM_IDX_N; i++) {
	def('gem.' + i + '.rx_kbps', { label: _('GEM index %d downstream').format(i), desc: _('Data arriving from the fibre on this GEM port (downstream).'),
		unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: i % 8, axis: 'bps', min: 0 });
	def('gem.' + i + '.tx_kbps', { label: _('GEM index %d upstream').format(i), desc: _('Data the module sends up the fibre on this GEM port (upstream).'),
		unit: 'bit/s', scale: 0.001, fmt: 'bps', kind: 'rate', colour: (i + 4) % 8, axis: 'bps', min: 0 });
}

const OSTATE = {
	0: _('O0, Power-up state'), 1: _('O1, Initial state'), 2: _('O2, Standby state'), 3: _('O3, Serial Number state'),
	4: _('O4, Ranging state'), 5: _('O5, Operation state'), 6: _('O6, Intermittent LOS state'), 7: _('O7, Emergency Stop state')
};

/* the O-state in everyday words (the Overview card, the stick diagram) */
const OWORD = {
	0: _('Starting up'), 1: _('Looking for the signal'), 2: _('Waiting for the OLT'), 3: _('Serial number exchange'),
	4: _('Measuring the distance'), 5: _('In service'), 6: _('Signal lost, recovering'), 7: _('Stopped by the OLT')
};

function isNum(v) {
	return typeof v === 'number' && isFinite(v);
}

function fixed(v, d) {
	const s = v.toFixed(d);
	return (s === '-0' || /^-0\.0*$/.test(s)) ? s.substring(1) : s;
}

function value(id, raw) {
	const m = REG[id];
	if (!m || !isNum(raw))
		return null;
	if (m.fmt === 'dbm') {
		const d = dbm(raw);
		return isFinite(d) ? d : null;       /* no light: a gap on a chart */
	}
	return raw / m.scale;
}

/* nanowatts -> dBm; null for no reading, -Infinity for no light */
function dbm(raw) {
	if (!isNum(raw))
		return null;
	return raw > 0 ? 10 * Math.log10(raw / 1e6) : -Infinity;
}

/* a typographic minus, as the Connection page prints dBm (ppt.signed: right-to-left safe) */
function signed(v, d) {
	return ppt.signed(fixed(v, d));
}

function si(v, dec) {
	const a = Math.abs(v);
	if (a >= 1e9) return [ fixed(v / 1e9, a >= 1e10 ? 1 : 2), 'G' ];
	if (a >= 1e6) return [ fixed(v / 1e6, a >= 1e7 ? 1 : 2), 'M' ];
	if (a >= 1e4) return [ fixed(v / 1e3, a >= 1e5 ? 0 : 1), 'k' ];
	return [ fixed(v, dec), '' ];
}

const UNIT_T = {
	'/s': _('/s'), 'k/s': _('k/s'), 'M/s': _('M/s'), 'G/s': _('G/s'),
	'bit/s': _('bit/s'), 'kbit/s': _('kbit/s'), 'Mbit/s': _('Mbit/s'), 'Gbit/s': _('Gbit/s'),
	'pkt/s': _('pkt/s'), 'kpkt/s': _('kpkt/s'), 'Mpkt/s': _('Mpkt/s'), 'Gpkt/s': _('Gpkt/s'),
	'KiB': _('KiB'), 'MiB': _('MiB'), 'GiB': _('GiB'),
	's': _('s'), 'ms': _('ms'), 'µs': _('µs'), 'mA': _('mA'), 'V': _('V'), 'dBm': _('dBm'), '°C': _('°C')
};
function unitT(u) {
	return (u && UNIT_T[u] != null) ? UNIT_T[u] : u;
}

/* -> { num: '41.2', unit: 'MiB' } (num '—' when there is no reading), the unit in the page's language */
function parts(id, raw) {
	const p = rawParts(id, raw);
	p.unit = unitT(p.unit);
	return p;
}

function rawParts(id, raw) {
	const m = REG[id];
	if (!m || !isNum(raw))
		return { num: '—', unit: m ? m.unit : '' };
	if (m.fmt === 'dbm') {
		const d = dbm(raw);
		return { num: isFinite(d) ? signed(d, m.dec) : ppt.minus() + '\u221e', unit: m.unit };
	}
	if (m.fmt === 'enum')
		return { num: (m.enums && m.enums[raw] != null) ? m.enums[raw] : String(raw), unit: '' };
	const v = raw / m.scale;
	switch (m.fmt) {
	case 'kib':
		if (Math.abs(v) >= 1048576) return { num: fixed(v / 1048576, 2), unit: 'GiB' };
		if (Math.abs(v) >= 1024) return { num: fixed(v / 1024, 1), unit: 'MiB' };
		return { num: fixed(v, 0), unit: 'KiB' };
	case 'us':
		if (Math.abs(v) >= 1e6) return { num: fixed(v / 1e6, 2), unit: 's' };
		if (Math.abs(v) >= 1000) return { num: fixed(v / 1000, 1), unit: 'ms' };
		return { num: fixed(v, 0), unit: 'µs' };
	case 'si': {
		const s = si(v, m.dec);
		return { num: s[0], unit: (s[1] ? s[1] : '') + m.unit };
	}
	case 'bps': {                                  /* bit rates: kbit/s from 1000 up ("1.0 kbit/s", not "1000 bit/s") */
		const a = Math.abs(v);
		if (a >= 1e9) return { num: fixed(v / 1e9, a >= 1e10 ? 1 : 2), unit: 'G' + m.unit };
		if (a >= 1e6) return { num: fixed(v / 1e6, a >= 1e7 ? 1 : 2), unit: 'M' + m.unit };
		if (a >= 1e3) return { num: fixed(v / 1e3, a >= 1e5 ? 0 : 1), unit: 'k' + m.unit };
		return { num: fixed(v, 0), unit: m.unit };
	}
	case 'ostate':
		return { num: 'O' + Math.round(v), unit: '' };
	}
	return { num: fixed(v, m.dec), unit: m.unit };
}

function format(id, raw) {
	const p = parts(id, raw);
	if (!p.unit || p.num === '—')
		return p.num;
	return p.num + (p.unit === '%' ? '' : ' ') + p.unit;     /* narrow no-break space, '37.5%' stays glued */
}

function health(id, raw) {
	const m = REG[id];
	if (!m || !m.bands)
		return null;
	if (!isNum(raw))
		return 'unknown';
	const b = m.bands;
	if (b.states)
		return b.states[raw] || b.other || 'ok';
	if (b.window) {
		if (m.fmt === 'dbm' && raw <= 0)
			return 'err';                               /* no light */
		const v = value(id, raw);
		if (v === null)
			return 'unknown';
		if ((b.loErr != null && v < b.loErr) || (b.hiErr != null && v > b.hiErr))
			return 'err';
		if ((b.loWarn != null && v < b.loWarn) || (b.hiWarn != null && v > b.hiWarn))
			return 'warn';
		return 'ok';
	}
	if (b.up)
		return raw >= b.err ? 'err' : (raw >= b.warn ? 'warn' : 'ok');
	if (b.down)
		return raw <= b.err ? 'err' : (raw <= b.warn ? 'warn' : 'ok');
	return null;
}

/* which edge of its band a reading is past: 'low' | 'high' | null (inside, no bands, a state band, or no reading) */
function side(id, raw) {
	const m = REG[id];
	const lvl = health(id, raw);
	if (!m || !m.bands || m.bands.states || lvl === null || lvl === 'ok' || lvl === 'unknown')
		return null;
	if (m.bands.up)
		return 'high';
	if (m.bands.down)
		return 'low';
	const b = m.bands, v = value(id, raw);
	if (v === null)
		return 'low';                                   /* dBm: no light */
	return (b.hiWarn != null && v > b.hiWarn) || (b.hiErr != null && v > b.hiErr) ? 'high' : 'low';
}

/* the unit an AXIS is drawn in, for display values up to maxAbs: { div, unit } — ticks are computed on value / div, so a
 * KiB axis ticks in whole MiB and a µs axis in ms */
function axisUnit(id, maxAbs) {
	const r = rawAxisUnit(id, maxAbs);
	r.unit = unitT(r.unit);
	return r;
}

function rawAxisUnit(id, maxAbs) {
	const m = REG[id];
	if (!m)
		return { div: 1, unit: '' };
	switch (m.fmt) {
	case 'kib':
		return maxAbs >= 1048576 * 2 ? { div: 1048576, unit: 'GiB' } : (maxAbs >= 2048 ? { div: 1024, unit: 'MiB' } : { div: 1, unit: 'KiB' });
	case 'us':
		return maxAbs >= 2e6 ? { div: 1e6, unit: 's' } : (maxAbs >= 2000 ? { div: 1000, unit: 'ms' } : { div: 1, unit: 'µs' });
	case 'si':
		return maxAbs >= 2e6 ? { div: 1e6, unit: 'M' + m.unit } : (maxAbs >= 2e4 ? { div: 1000, unit: 'k' + m.unit } : { div: 1, unit: m.unit });
	case 'bps':
		return maxAbs >= 2e9 ? { div: 1e9, unit: 'G' + m.unit } : (maxAbs >= 2e6 ? { div: 1e6, unit: 'M' + m.unit } :
			(maxAbs >= 2e3 ? { div: 1000, unit: 'k' + m.unit } : { div: 1, unit: m.unit }));
	case 'ostate':
		return { div: 1, unit: '' };
	}
	return { div: 1, unit: m.unit };
}

/* one axis tick: v in the axis unit (value / div), step the tick step in the same unit */
function tickLabel(id, v, step) {
	const m = REG[id];
	if (m && m.fmt === 'ostate')
		return 'O' + Math.round(v);
	const dec = step > 0 ? Math.max(0, Math.min(3, -Math.floor(Math.log10(step) + 1e-9))) : 0;
	return fixed(v, dec);
}

function stateLabel(v) {
	return isNum(v) && OSTATE[v] ? OSTATE[v] : _('N/A');
}

/* lineDown: the owner took the line down (gpon.onu.line off; luci.gpon status line_down) — O0 then says so */
function stateWord(v, lineDown) {
	if (lineDown && v === 0)
		return _('Line taken down by its switch in ONU Configuration');
	return isNum(v) && OWORD[v] ? OWORD[v] : _('No data');
}

function stateShort(v) {
	return isNum(v) ? 'O' + v : '—';
}

return baseclass.extend({
	GEM_IDX_N: GEM_IDX_N,
	ids: function() { return ORDER.slice(); },
	get: function(id) { return REG[id] || null; },
	unitOf: function(id) { return REG[id] ? REG[id].unit : ''; },
	value: value,
	parts: parts,
	format: format,
	health: health,
	side: side,
	dbm: dbm,
	axisUnit: axisUnit,
	tickLabel: tickLabel,
	stateLabel: stateLabel,
	stateShort: stateShort,
	stateWord: stateWord
});
