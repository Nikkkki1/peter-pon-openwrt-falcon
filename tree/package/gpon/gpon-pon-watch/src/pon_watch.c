/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/resource.h>                           /* a reaped child's CPU time and major faults (wait4: the step trace's X) */
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/timex.h>                              /* adjtimex: whether time sync has set the wall clock (clock_synced) */
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/statvfs.h>                            /* /tmp's use in system.log (sys_trend) */
#include <sys/vfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#include "proc/proc.h"
#include <libubus.h>                                /* the syslog stream straight from logd (logd_open); the ubus documents (ub_call) */
#include <libubox/blobmsg.h>
#include <libubox/blobmsg_json.h>                   /* the ubus documents' text: `ubus call`'s own formatter (ub_call) */
#include <omng_strip.h>                             /* the omci-ng documents stripped in process (libomng_strip.a) */
#include <omng_paths.h>
#include <profile_fields.h>                         /* the identity fields and their classes — profile.json's
                                                       allow-list without consent (omci-utils-ng's Build/InstallDev) */
#include <gpon_keys.h>                              /* THE option validator gk_check /
                                                       gk_check_items and the registry's rows (gk_row: a custom profile option's
                                                       report class) — omci-utils-ng's libomng_keys.a (Build/InstallDev) */
#include <omng_ident.h>                             /* the identity text grammar's ONE decoder (omng_ident_next:
                                                       \xHH, \0) — a credential typed in that grammar is known by its bytes */
#include <omng_report.h>

/* ------------------------------------------------------------------ driver ABI (our driver headers) */
/* struct fio_exchange (drv_onu_common_interface.h) == struct optic_exchange (drv_optic_interface.h). */
struct pw_exchange { int error; uint32_t length; void *p_data; };
#define PW_FIO_ONU_CLI   _IO(1, 255)
#define PW_FIO_OPTIC_CLI _IO(200, 100)    /* OPTIC_MAGIC 200, nr 100 */
#define PW_ONU_BUF   10600                /* ONU_IO_BUF_SIZE: the CLI reply fits in BUF-1 */
#define PW_OPTIC_BUF 5120                 /* OPTIC_IO_BUF_SIZE */

/* PLAN-BEGIN */
static const char BUILTIN_PLAN[] =
	"core onu ploamsg\n" "core onu gtcrg\n" "core onu gtcsg\n" "core onu gtcbsg\n" "core onu gtcsng\n"
	"core onu psmfsg\n" "core onu gpetssg\n" "core onu lanssg\n"
	"core optic goiesg\n" "core optic bosaasg\n" "core optic bosarsg\n" "core optic bosatsg\n"
	"core optic bosasg\n" "core optic bosapg\n"
	"core reg 0xBDC00000\n" "core reg 0xBDC0006C\n" "core reg 0xBDC00108\n" "core reg 0xBDC000A8\n"
	"core reg 0xBDC00140\n" "core reg 0xBD50002C\n"
	"slow onu gtctcg\n" "slow onu gtctg\n" "slow onu gtcctg\n" "slow onu gtcdgcg\n" "slow onu gtcpsmg\n"
	"slow onu gpegtcg 0\n" "slow onu gpegcg 0 0 0\n" "slow onu gpegcg 0 0 1\n" "slow onu gpegpg 0\n"
	"slow onu gpegtg 0\n" "slow onu lantcg 0\n" "slow onu lantg 0\n" "slow onu lanpsg 0\n"
	"slow onu lanplsg 0\n" "slow onu lanscg\n" "slow onu lanspcg\n" "slow onu psmftg\n" "slow onu psmtcg\n"
	"slow onu psmcg\n" "slow onu psmfcg\n" "slow onu psmfemg\n" "slow onu psmfeg\n" "slow onu gpetsg\n"
	"slow onu gpetncg\n" "slow onu gpetpcg\n" "slow onu onuccg\n" "slow onu gpesg\n" "slow onu gpeigsg\n"
	"slow onu gpetgsg\n" "slow onu gpeiqsg 0\n" "slow onu gpeeqsg 0\n" "slow onu gpeepsg 0\n"
	"slow onu gpessg 0\n" "slow onu gpemsg 0\n" "slow onu scesg\n"   /* every queue's discards: emit_qos_hw (omng qos_hw) */
	"slow optic goisg\n" "slow optic goircg\n" "slow optic goirg\n" "slow optic bosatpg\n"
	"slow optic bosarcg\n" "slow optic bosatcg\n" "slow optic dcdcasg\n" "slow optic calabcg\n"
	"slow optic calamcg\n" "slow optic callag\n" "slow optic calcog\n" "slow optic calrog\n"
	"slow optic mm1490opg\n" "slow optic mm1490ovg\n" "slow optic mm1490ocg\n" "slow optic mm1550ovg\n"
	"slow optic mm1550evg\n" "slow optic mmdevg\n" "slow optic mmdtg\n" "slow optic mmltg\n"
	"slow optic mmcg\n" "slow optic mpdcg\n" "slow optic ldosg\n" "slow optic opticvg\n"
	"slow optic opticpcg\n"
	"slow reg 0xBDC00004\n" "slow reg 0xBDC00008\n" "slow reg 0xBDC0000C\n" "slow reg 0xBDC00010\n"
	"slow reg 0xBDC00014\n" "slow reg 0xBDC00018\n" "slow reg 0xBDC0001C\n" "slow reg 0xBDC00020\n"
	"slow reg 0xBDC00024\n" "slow reg 0xBDC00028\n" "slow reg 0xBDC0002C\n" "slow reg 0xBDC00030\n"
	"slow reg 0xBDC00034\n" "slow reg 0xBDC00038\n" "slow reg 0xBDC0003C\n" "slow reg 0xBDC00070\n"
	"slow reg 0xBDC00074\n" "slow reg 0xBDC0007C\n" "slow reg 0xBDC00080\n" "slow reg 0xBDC00084\n"
	"slow reg 0xBDC00088\n" "slow reg 0xBDC0008C\n" "slow reg 0xBDC00090\n" "slow reg 0xBDC00094\n"
	"slow reg 0xBDC00098\n" "slow reg 0xBDC0009C\n" "slow reg 0xBDC000A0\n" "slow reg 0xBDC000A4\n"
	"slow reg 0xBDC00100\n" "slow reg 0xBDC00104\n" "slow reg 0xBDC00114\n" "slow reg 0xBDC00118\n"
	"slow reg 0xBDC00138\n" "slow reg 0xBDC0013C\n" "slow reg 0xBDC00144\n" "slow reg 0xBDC00148\n"
	"slow reg 0xBDC0014C\n" "slow reg 0xBDC002D8\n" "slow reg 0xBDC002F4\n" "slow reg 0xBDC002F8\n"
	"slow reg 0xBDC002DC\n" "slow reg 0xBDC002E4\n"
	"slow proc-onu gpe_gem_port\n" "slow proc-onu octrlg\n" "slow proc-onu ictrlg\n" "slow proc-onu octrll\n"
	"slow proc-onu ictrll\n" "slow proc-onu fsqm\n" "slow proc-onu iqm\n" "slow proc-onu ssb\n"
	"slow proc-onu tmu\n" "slow proc-onu status\n" "slow proc-onu version\n"
	"slow proc-optic status\n" "slow proc-optic monitor\n" "slow proc-optic gainset\n"
	"slow proc-optic temperatures\n"
	"slow onu gtclctg\n" "slow onu gtcpig\n" "slow onu gpetbssg 0\n" "slow onu gpebtcg 0\n" "slow onu gpebptcg 0\n"
	"slow onu gpebpcg 0 0 0\n"
	"slow optic bertsg\n" "slow optic goivsg\n" "slow optic caldsg\n" "slow optic mpdtg\n" "slow optic calmpg\n"
	"slow optic caldavg\n"
	"slow proc-onu pe_live\n"
	"slow proc-onu cop_trace\n"
	"slow proc-onu gtc_alarm\n"
	"slow proc-onu tcont_grant\n"
	"slow proc-onu host_lane\n"
	"slow proc-onu pon_load\n"
	"slow proc-onu gpe_bridge\n" "slow proc-onu gpe_fidass\n" "slow proc-onu gpe_fidassmasked\n" "slow proc-onu gpe_vlan\n"
	"slow proc-onu gpe_dsgem\n" "slow proc-onu gpe_usgem\n" "slow proc-onu gpe_shortfwdmac\n"
	"slow proc-onu gpe_shortfwdipv4mc\n"
	"slow proc-onu gpe_bridgeport\n" "slow proc-onu gpe_lanport_vlan\n" "slow proc-onu gpe_tagg\n"
	/* the CHANGE tier: static configuration, read when the provider's set-up has settled (the MIB key — ME 2 MIB data sync +
	   omci_ngd's MIB-reset count — stable over one slow interval after it changed), never at a fixed rate (change_due()) */
	"change onu vig\n" "change onu gtcuhcg\n" "change onu gtcnmcg\n" "change onu gtcfag\n" "change onu gtcbcg\n"
	"change onu gtcwg\n" "change onu gpecg\n" "change onu gpebcg\n" "change onu gpeigcg\n" "change onu gpetgcg\n"
	"change onu gpesbcg\n" "change onu gpenpcg\n" "change onu onudlg\n" "change onu onuleg\n" "change onu onustg\n"
	"change onu onua0pcg\n" "change onu onupg\n" "change onu onulpcg\n" "change onu lancg\n" "change onu ploamfag\n"
	"change onu onueeg\n" "change onu gpeatg\n" "change onu gpepcg\n"
	"change onu lanpcg 0\n" "change onu lanlcg 0\n" "change onu lanctg 0\n" "change onu wolsg 0\n" "change onu lanpccg 0\n"
	"change onu lanpclcg 0\n" "change onu lanpilcg 0 0\n" "change onu lanpldcg 0\n" "change onu lanplvcg 0\n"
	"change onu lannicg 0\n" "change onu lanpmcg 0\n" "change onu lanp8021acg 0\n"
	"change onu gpealcg 0\n" "change onu gpeafcg 0\n" "change onu gpelecg 0\n" "change onu gpevtcg 0\n" "change onu gpeefcg 0\n"
	"change onu gpebctg 0\n" "change onu gpebtg 0\n" "change onu gpebpctg 0\n" "change onu gpebptg 0\n" "change onu gpegctg 0\n"
	"change onu gpeiqcg 0\n" "change onu gpeaecg 0\n" "change onu gpeglcg 0\n" "change onu gpeeeg 0\n" "change onu gpevsmg 0\n"
	"change onu gpesvg 0\n" "change onu gpepig 0 1\n" "change onu gpevmg 0 0\n"
	"change optic bosaicg\n" "change optic opticdg\n" "change optic goicg\n" "change optic goivcg\n" "change optic fcsicg\n"
	"change optic dcdcacg\n" "change optic bertmg\n" "change optic bosalg\n" "change optic calibcg\n" "change optic calimcg\n"
	"change optic calmdgg\n" "change optic calmdccg\n" "change optic calmdrcg\n" "change optic calmdog\n" "change optic caldcg\n"
	"change optic calfg\n" "change optic calmtg\n" "change optic caldgcg\n" "change optic caldmg\n" "change optic goilcg\n"
	"change optic bertcg\n"
	"change optic calmgg 0\n" "change optic calmgg 1\n" "change optic calmgg 2\n" "change optic calmccg 0\n"
	"change optic calmccg 1\n" "change optic calmccg 2\n" "change optic calmrcg 0\n" "change optic calmrcg 1\n"
	"change optic calmrcg 2\n" "change optic calmog 0\n" "change optic calmog 1\n" "change optic calmog 2\n"
	"change optic calcg 0\n" "change optic calcg 1\n" "change optic calcg 2\n" "change optic calgcg 0\n"
	"change optic calgcg 1\n" "change optic calgcg 2\n" "change optic calmlg 0\n" "change optic calmlg 1\n"
	/* /proc/driver dumps not in the slow tier: the hardware tables (TMU, meters, SSB self-test, MDIO scan) and the GPE
	   (packet-engine) tables, read entry by entry through the PE mailbox (MBX) — configuration, so the CHANGE tier. The tables
	   of learned/forwarded ADDRESSES (MAC, IPv4, IPv6, multicast, MAC filter) print them as raw hex no mask recognises: read
	   only with consent (PROC_CONSENT). Every change-tier dump is bounded (PROC_MAX_BYTES) and timed (a `# cost` line). */
	"change proc-onu eim\n" "change proc-onu sys\n" "change proc-onu octrlg_table\n" "change proc-onu ictrlg_table\n"
	"change proc-onu fsqm_llt\n" "change proc-onu fsqm_rcnt\n" "change proc-onu gpearb\n" "change proc-onu sce\n"
	"change proc-onu tmu_eqt\n" "change proc-onu tmu_ept\n" "change proc-onu tmu_sbit\n"
	"change proc-onu tmu_sbot\n" "change proc-onu tmu_tbst\n" "change proc-onu tmu_ppt\n" "change proc-onu tbm\n"
	"change proc-onu gpe_gem_port_cnt\n" "change proc-onu ssb_statistics\n" "change proc-onu ssb_checked\n"
	"change proc-onu ssb_errors\n" "change proc-onu ssb_rar\n"
	/* gpe_bridge, gpe_fidass, gpe_fidassmasked, gpe_vlan, gpe_dsgem, gpe_usgem and gpe_shortfwdmac moved to the SLOW tier above;
	   gpe_bridgeport, gpe_lanport_vlan and gpe_tagg too */
	"change proc-onu gpe_table\n" "change proc-onu gpe_fidhash\n"
	"change proc-onu gpe_extvlan\n" "change proc-onu gpe_vlanrule\n" "change proc-onu gpe_vlantreatment\n"
	"change proc-onu gpe_shortfwdhash\n" "change proc-onu gpe_l4filter\n"
	"change proc-onu gpe_shortfwdmacalt\n" "change proc-onu gpe_shortfwdmacmc\n" "change proc-onu gpe_shortfwdipv4\n"
	"change proc-onu gpe_ipv6reducthash\n" "change proc-onu gpe_ipv6reduct\n"
	"change proc-onu gpe_aclfltlane0\n" "change proc-onu gpe_aclfltlane1\n" "change proc-onu gpe_aclfltlane2\n"
	"change proc-onu gpe_aclfltlane3\n" "change proc-onu gpe_dsmcipv4\n" "change proc-onu gpe_learnlim\n"
	"change proc-onu gpe_exp\n" "change proc-onu gpe_ethertype_exp\n" "change proc-onu gpe_vlan_start_id\n"
	"change proc-onu gpe_macfilter\n" "change proc-onu gpe_copcounter\n"
	"change proc-onu gpe_pmapper\n" "change proc-onu gpe_lanport\n" "change proc-onu gpe_lanport_general\n"
	"change proc-onu gpe_lanport_acc_ctrl\n" "change proc-onu gpe_lanport_tfc_mgmt\n"
	"change proc-onu gpe_lanport_oam\n" "change proc-onu gpe_pcpdec\n" "change proc-onu gpe_dscpdec\n"
	"change proc-onu gpe_pcpenc\n" "change proc-onu gpe_dscpenc\n" "change proc-onu gpe_redir\n"
	"change proc-onu gpe_const\n" "change proc-onu gpe_status\n" "change proc-onu gpe_ethfilter\n" "change proc-onu gpe_enqueue\n"
	"change proc-optic version\n" "change proc-optic temptable\n" "change proc-optic temptrans\n"
	"latch onu gtcag\n";
/* PLAN-END */

/* The safety tables the validators enforce (see the header). Adding a hazard here is how a new rule is made. */
static const uint32_t CLEAR_ON_READ[] = { 0xBDC00078, 0xBDC0010C, 0xBDC00110 };
static const struct { uint32_t lo, hi; const char *why; } READ_EFFECT_RANGE[] = {
	{ 0xBDC00068, 0xBDC0006C, "GTC MRX3: a read POPS the downstream PLOAM receive FIFO" },
	{ 0xBDC002F0, 0xBDC002F4, "GTC BWMB_RD: a read ADVANCES the BW-map trace address" },
	{ 0xBD808820, 0xBD808824, "SXGMII TBI RXERR: the 8b10b error counter is cleared by a read" },
	{ 0xBD540000, 0xBD560000, "FSQM IMQ: a read is an ALLOC command (drv_onu_reg_fsqm.h imq_a1x)" },
	{ 0xBD560000, 0xBD580000, "FSQM OMQ: a read is an ALLOC command (drv_onu_reg_fsqm.h omq)" },
	{ 0xBD5A0000, 0xBD5C0000, "FSQM RCNT inc/dec: a read DECREMENTS the repeat counter (drv_onu_reg_fsqm.h rcnt_incdec)" },
	/* a LINK-type interface's DATA0+DATA1 read takes a complete 64-bit word out of its receive FIFO
	   (drv_onu_reg_link.h LEN: "decremented whenever a complete 64bit word is read from DATA (Data0+Data1)") */
	{ 0xBD600224, 0xBD60022C, "LINK0 DATA0/DATA1: a read POPS the LINK receive FIFO" },
	{ 0xBD600324, 0xBD60032C, "LINK1 DATA0/DATA1: a read POPS the LINK receive FIFO" },
	{ 0xBD600424, 0xBD60042C, "LINK2 DATA0/DATA1: a read POPS the LINK receive FIFO" },
	{ 0xBD6006A4, 0xBD6006AC, "MERGE LINK_DATA0/1: a read POPS the merger's LINK receive FIFO" },
	{ 0xBD6006E4, 0xBD6006EC, "MERGE TMU_LINK_DATA0/1: a read POPS the merger's TMU-LINK receive FIFO" },
	{ 0xBD441024, 0xBD44102C, "OCTRLC DATA0/DATA1: a read POPS the CPU egress FIFO (the driver's own punt path reads it)" },
	{ 0xBD461024, 0xBD46102C, "ICTRLC0 DATA0/DATA1: the CPU ingress FIFO data window" },
	{ 0xBD461124, 0xBD46112C, "ICTRLC1 DATA0/DATA1: the CPU ingress FIFO data window" } };
static const uint32_t NEVER_REGS[]    = { 0xBDC00040, 0xBDC00044, 0xBDC00048, 0xBDC0004C };  /* aes_dekey[0..3] */
static const char *const LATCH_ONLY[]  = { "gtcag" };
static const char *const NEVER_VERBS[] = { "gtcpg", "gtc_password_get", "gtccg", "gtc_cfg_get", "wolcg", "wol_cfg_get" };
/* /proc/driver/onu files refused in every tier, each with its reason (plan_validate prints it) */
static const char *const PROC_NEVER[][2] = {
	{ "gtc", "its dump reads the clear-on-read latches and prints aes_dekey" },
	{ "gtc_clear", "READING it clears the GTC alarm latches" },
	{ "merge", "its dump reads the merger's LINK and TMU-LINK DATA0+DATA1: each read POPS a receive-FIFO entry" },
	{ "gpe_omci_dl_data", "it is the OLT-pushed software image itself (up to MBs of binary), not a diagnostic" } };
/* /proc/driver/onu tables that hold learned or forwarded ADDRESSES (MACs, IPv4/IPv6, multicast groups) as raw hex words no
   pd_mask() pass can recognise: read only with the user's consent, otherwise one NOT COLLECTED line. */
static const char *const PROC_CONSENT[] = { "gpe_shortfwdmac", "gpe_shortfwdmacalt", "gpe_shortfwdmacmc", "gpe_shortfwdipv4",
                                            "gpe_shortfwdipv4mc", "gpe_ipv6reduct", "gpe_ipv6reducthash", "gpe_dsmcipv4",
                                            "gpe_macfilter" };
static const char *const PERSONAL_FIELD[][2] = { { "gtcpig", "pon_id" }, { "lanpmcg", "mac_addr" } };
static const struct { const char *verb; int argpos; } RESET_MASK[] = { { "gpegcg", 2 }, { "gpebpcg", 2 } };

enum tier { T_CORE, T_SLOW, T_LATCH, T_CHANGE, T_N };
enum kind { K_ONU, K_OPTIC, K_REG, K_PROC_ONU, K_PROC_OPTIC, K_N };
static const char *const TIER_NAME[T_N] = { "core", "slow", "latch", "change" };
static const char *const KIND_NAME[K_N] = { "onu", "optic", "reg", "proc-onu", "proc-optic" };

struct entry { enum tier tier; enum kind kind; char text[96]; };
struct plan { struct entry *e; int n, cap; };

/* ------------------------------------------------------------------ options */
#define DEFER_START_S 60
#define GUIDE_PATH "/usr/share/pon_watch/README.md"   /* installed by the package Makefile (files/usr/share/pon_watch/) */
#define MEM_FLOOR_KB 9104
#define MEM_STEP_KB  7312
#ifndef MEM_YIELD_KB
#define MEM_YIELD_KB (MEM_FLOOR_KB + MEM_STEP_KB)
#endif
#define MEM_BACK_KB 704
#define MEM_RESERVE_KB 21344
#define CAPTURE_PART "/tmp/olt_fw/olt_image.part"
#define CAPTURE_FILE "/tmp/olt_fw/olt_image.bin"
#define MEM_POLL_MS 1000
#define YIELD_DIR   "/var/run/pon_watch.yield"
#define YIELD_MAGIC "pon_watch-yield 1"
#define PW_STR_(x) #x
#define PW_STR(x) PW_STR_(x)
#ifndef PW_VERSION
#define PW_VERSION "host"                             /* the package Makefile passes $(PKG_VERSION)-$(PKG_RELEASE) */
#endif
/* Every child's environment: a fixed PATH, never the caller's (run_capture), and the BACKGROUND mark: every
   program the logger starts runs for the logger, never for a person, so the heavy tools (omci_mib --build, omci_assist --json)
   do not run on a unit short of memory — omci-utils-ng's src/assist/mem_admit.uc (4): after at most 10 s still under its
   admission level they exit TOOL_MEM_SHORT having done nothing; the logger says so in one line and tries again later. */
#define PW_CHILD_PATH "PATH=" PROC_PATH                /* lib/proc's fixed list: /usr/sbin:/usr/bin:/sbin:/bin */
#define PW_CHILD_BG "OMNG_MEM_BACKGROUND=1"
#define TOOL_MEM_SHORT 6                               /* = mem_admit.uc BG_EXIT — change both or neither */
#ifdef PW_TEST_SEAM
static const char *pw_child_path(void) { const char *p = getenv("PW_TEST_PATH"); return p && *p ? p : PW_CHILD_PATH; }
static const char *pw_test_root(void) { const char *r = getenv("PW_TEST_ROOT"); return r ? r : ""; }
#else
#define pw_child_path() PW_CHILD_PATH
#define pw_test_root() ""
#endif
static struct {
	int interval, slow_every, cap_kb, latch, dmesg, logread, proc, pack_level, pack_every;
	const char *dir, *pack, *plan_file, *onu_dev, *optic_dev, *status;
	int personal;               /* --collect-personal: the user's consent; 0 = mask personal data (the default) */
	int defer_s;
	const char *guide;          /* --guide: the reader's guide packed at the archive root as README.md */
	int mem_yield_kb;           /* --mem-yield-kb: under this MemAvailable reading the history goes (MEM_YIELD_KB; 0 = off) */
	const char *yield_dir;      /* --yield-dir: where a program asks the logger for memory (YIELD_DIR; '' = no requests) */
} O = { 5, 12, 4096, 0, 1, 1, 1, 6, 5, "/tmp/pon_watch", "/tmp/pon_report.tgz", NULL,
        "/dev/onu0", "/dev/optic0", "/var/run/pon_watch.json", 0, DEFER_START_S, GUIDE_PATH, MEM_YIELD_KB, YIELD_DIR };

/* forward declarations — the memory service runs at every wait point (run_capture, logread_delta, the tick's sleep) */
static int pw_daemon;                                          /* (defined below; mem_service() reads it) */
static int yield_ifd;
static void mem_service(int ifd_ready);
static int mem_due_ms(int left);
static int mem_held;
static long mem_avail_read(void);                              /* (below: MemAvailable in kB, -1 unreadable; TOOL_MEM_SHORT's line) */
static const char *pw_doing = "start";
static const char *mem_look_doing = "start";                   /* (what it was doing at the last look) */
#define ST_N 2048
#define ST_KEEP_MS 150000u
struct st_ent { uint32_t ms; uint8_t cpu; char ev; char txt[42]; };
static struct st_ent st_ring[ST_N];
static unsigned long st_n;
static volatile sig_atomic_t st_dump_now;
static void st_add(char ev, const char *a, const char *b)
{
	struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
	struct st_ent *e = &st_ring[st_n++ % ST_N];
	e->ms = (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000L);
	int c = sched_getcpu(); e->cpu = c < 0 ? 255 : (uint8_t)c;
	e->ev = ev;
	snprintf(e->txt, sizeof e->txt, "%s%s%s", a ? a : "", b ? " " : "", b ? b : "");
}
#define PW_DOING(s) do { pw_doing = (s); st_add('S', pw_doing, NULL); } while (0)
static void st_check(long n);                                 /* (below: after each snapshot) */
static void st_dump(long tick, const char *why);
static char st_prev[64];                                      /* the previous tick's ploamsg elapsed_msec (st_check) */
static unsigned long st_dumped_n;                              /* st_n at the last step trace written (st_dump) */
static long st_dumped_tick = -1;                               /* its tick; -1 = none yet */

#ifdef PW_SELFTEST
static unsigned long st_alloc_n, st_alloc_fail;               /* the allocations counted, and the one to fail (0 = none) */
static int st_alloc_hit(void) { return st_alloc_fail && ++st_alloc_n == st_alloc_fail; }
static void *st_malloc(size_t n) { return st_alloc_hit() ? NULL : malloc(n); }
static void *st_calloc(size_t n, size_t z) { return st_alloc_hit() ? NULL : calloc(n, z); }
static void *st_realloc(void *p, size_t n) { return st_alloc_hit() ? NULL : realloc(p, n); }
static char *st_strdup(const char *s) { return st_alloc_hit() ? NULL : strdup(s); }
static char *st_strndup(const char *s, size_t n) { return st_alloc_hit() ? NULL : strndup(s, n); }
#undef malloc
#undef calloc
#undef realloc
#undef strdup
#undef strndup
#define malloc(n) st_malloc(n)
#define calloc(n, z) st_calloc(n, z)
#define realloc(p, n) st_realloc(p, n)
#define strdup(s) st_strdup(s)
#define strndup(s, n) st_strndup(s, n)
#endif
static void pw_oom(void) { fputs("[pon_watch] out of memory\n", stderr); exit(2); }
static void *xrealloc(void *p, size_t n) { void *q = realloc(p, n ? n : 1); if (!q) pw_oom(); return q; }
static void *xmalloc(size_t n) { return xrealloc(NULL, n); }
static void *xcalloc(size_t n, size_t z) { void *q = calloc(n ? n : 1, z ? z : 1); if (!q) pw_oom(); return q; }
static char *xstrdup(const char *s) { char *q = strdup(s); if (!q) pw_oom(); return q; }
static char *xstrndup(const char *s, size_t n) { char *q = strndup(s, n); if (!q) pw_oom(); return q; }

/* ------------------------------------------------------------------ a growable buffer */
struct sb { char *s; size_t n, cap; };
static struct sb *sb_hint_for; static size_t sb_hint_n;
static void sb_grow(struct sb *b, size_t add)
{
	if (b->n + add + 1 <= b->cap) return;
	if (b == sb_hint_for && !b->cap && add < sb_hint_n) add = sb_hint_n;
	size_t c = b->cap ? b->cap : 16384;
	while (c < b->n + add + 1) c *= 2;
	b->s = xrealloc(b->s, c); b->cap = c;
}
static void sb_add(struct sb *b, const char *s, size_t n) { sb_grow(b, n); memcpy(b->s + b->n, s, n); b->n += n; b->s[b->n] = 0; }
static void sb_puts(struct sb *b, const char *s) { sb_add(b, s, strlen(s)); }
static void sb_printf(struct sb *b, const char *fmt, ...)
{
	va_list ap, aq;
	va_start(ap, fmt); va_copy(aq, ap);
	int n = vsnprintf(NULL, 0, fmt, ap); va_end(ap);
	if (n > 0) { sb_grow(b, (size_t)n); vsnprintf(b->s + b->n, (size_t)n + 1, fmt, aq); b->n += (size_t)n; }
	va_end(aq);
}
static void sb_add_text(struct sb *b, const char *s, size_t n)
{
	const char *z;
	while (n && (z = memchr(s, 0, n))) { sb_add(b, s, (size_t)(z - s)); sb_add(b, "\\0", 2); n -= (size_t)(z - s) + 1; s = z + 1; }
	if (n) sb_add(b, s, n);
}
static void sb_file(struct sb *b, const char *path)          /* append a whole file (a /proc read) */
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return;
	char buf[4096]; ssize_t r;
	while ((r = read(fd, buf, sizeof buf)) > 0) sb_add_text(b, buf, (size_t)r);
	close(fd);
}
#define PROC_MAX_BYTES (64 * 1024)
#define CHANGE_PASS_MAX (768 * 1024)
static size_t change_pass_bytes;
static int sb_file_max(struct sb *b, const char *path, size_t max)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return 0;
	char buf[4096]; ssize_t r; size_t got = 0; int cut = 0;
	while ((r = read(fd, buf, sizeof buf)) > 0) {
		if (got + (size_t)r > max) { sb_add_text(b, buf, max - got); cut = 1; break; }
		sb_add_text(b, buf, (size_t)r); got += (size_t)r;
	}
	close(fd);
	return cut;
}
static void sb_cmd(struct sb *b, const char *cmd);

static long ms_since(const struct timespec *t0);
/* ------------------------------------------------------------------ plan parsing and validation */
static int plan_add(struct plan *p, enum tier t, enum kind k, const char *text)
{
	if (strlen(text) >= sizeof p->e[0].text) return -1;
	if (p->n == p->cap) {
		int c = p->cap ? p->cap * 2 : 128;
		struct entry *e = realloc(p->e, sizeof *e * (size_t)c);
		if (!e) return -1;
		p->e = e; p->cap = c;
	}
	p->e[p->n].tier = t; p->e[p->n].kind = k;
	snprintf(p->e[p->n].text, sizeof p->e[0].text, "%s", text);
	p->n++;
	return 0;
}
static int lookup(const char *const *names, int n, const char *s)
{
	for (int i = 0; i < n; i++) if (!strcmp(names[i], s)) return i;
	return -1;
}
/* Parse plan text. Returns the number of malformed lines (each reported on stderr). */
static int plan_parse(struct plan *p, const char *text, const char *origin, FILE *err)
{
	int bad = 0, lineno = 0;
	const char *s = text;
	while (*s) {
		const char *nl = strchr(s, '\n');
		size_t len = nl ? (size_t)(nl - s) : strlen(s);
		char line[256];
		lineno++;
		if (len >= sizeof line) { fprintf(err, "[pon_watch] %s:%d: line too long\n", origin, lineno); bad++; goto next; }
		memcpy(line, s, len); line[len] = 0;
		char *c = strchr(line, '#'); if (c) *c = 0;
		char *tok_t = strtok(line, " \t\r");
		if (!tok_t) goto next;
		char *tok_k = strtok(NULL, " \t\r");
		char *rest = tok_k ? strtok(NULL, "\r") : NULL;
		while (rest && (*rest == ' ' || *rest == '\t')) rest++;
		if (rest) { char *e = rest + strlen(rest); while (e > rest && isspace((unsigned char)e[-1])) *--e = 0; }
		if (!strcmp(tok_t, "secret")) {
			fprintf(err, "[pon_watch] %s:%d: there is no 'secret' tier — the logger never collects passwords or keys\n", origin, lineno);
			bad++; goto next;
		}
		int t = lookup(TIER_NAME, T_N, tok_t), k = tok_k ? lookup(KIND_NAME, K_N, tok_k) : -1;
		if (t < 0 || k < 0 || !rest || !*rest || plan_add(p, (enum tier)t, (enum kind)k, rest)) {
			fprintf(err, "[pon_watch] %s:%d: expected '<core|slow|change|latch> <onu|optic|reg|proc-onu|proc-optic> <text>'\n", origin, lineno);
			bad++;
		}
next:
		s += len; if (*s == '\n') s++;
	}
	return bad;
}
static int parse_reg(const char *s, uint32_t *out)
{
	char *end;
	if (strncasecmp(s, "0x", 2)) return -1;
	unsigned long v = strtoul(s, &end, 16);
	if (*end || end - s != 10) return -1;                  /* exactly 0x + 8 hex digits: no short offsets */
	*out = (uint32_t)v;
	return 0;
}
static int in_u32(const uint32_t *a, size_t n, uint32_t v) { for (size_t i = 0; i < n; i++) if (a[i] == v) return 1; return 0; }
static int in_str(const char *const *a, size_t n, const char *v) { for (size_t i = 0; i < n; i++) if (!strcmp(a[i], v)) return 1; return 0; }
#define NELEM(a) (sizeof(a) / sizeof((a)[0]))

/* Every rule in the header, applied to ANY plan. Returns the number of violations (each printed). */
static int plan_validate(const struct plan *p, FILE *err)
{
	int bad = 0;
	for (int i = 0; i < p->n; i++) {
		const struct entry *e = &p->e[i];
		char verb[96]; snprintf(verb, sizeof verb, "%s", e->text);
		char *sp = strchr(verb, ' '); if (sp) *sp = 0;
		switch (e->kind) {
		case K_REG: {
			uint32_t a;
			if (parse_reg(e->text, &a)) { fprintf(err, "  REFUSED %s reg '%s': not 0x + 8 hex digits\n", TIER_NAME[e->tier], e->text); bad++; break; }
			if (in_u32(CLEAR_ON_READ, NELEM(CLEAR_ON_READ), a)) { fprintf(err, "  REFUSED %s reg %s: CLEAR-ON-READ GTC latch (0x078/0x10C/0x110)\n", TIER_NAME[e->tier], e->text); bad++; }
			if (in_u32(NEVER_REGS, NELEM(NEVER_REGS), a)) { fprintf(err, "  REFUSED %s reg %s: aes_dekey key material — never collected\n", TIER_NAME[e->tier], e->text); bad++; }
			for (size_t r = 0; r < NELEM(READ_EFFECT_RANGE); r++)
				if (a >= READ_EFFECT_RANGE[r].lo && a < READ_EFFECT_RANGE[r].hi) { fprintf(err, "  REFUSED %s reg %s: %s\n", TIER_NAME[e->tier], e->text, READ_EFFECT_RANGE[r].why); bad++; break; }
			break; }
		case K_ONU: case K_OPTIC: {
			size_t l = strlen(verb);
			if (!l || verb[l - 1] != 'g') { fprintf(err, "  REFUSED %s %s '%s': not getter-shaped (must end in 'g')\n", TIER_NAME[e->tier], KIND_NAME[e->kind], verb); bad++; }
			if (in_str(LATCH_ONLY, NELEM(LATCH_ONLY), verb) && e->tier != T_LATCH) { fprintf(err, "  REFUSED %s %s: clears latched alarms — latch tier only\n", TIER_NAME[e->tier], verb); bad++; }
			if (in_str(NEVER_VERBS, NELEM(NEVER_VERBS), verb)) { fprintf(err, "  REFUSED %s %s: its reply carries a password (PLOAM or wake-on-LAN) — never collected\n", TIER_NAME[e->tier], verb); bad++; }
			for (size_t r = 0; r < NELEM(RESET_MASK); r++) {
				if (strcmp(verb, RESET_MASK[r].verb)) continue;
				char tmp[96]; snprintf(tmp, sizeof tmp, "%s", e->text);
				char *save = NULL, *tk = strtok_r(tmp, " ", &save);
				for (int pos = 0; tk && pos < RESET_MASK[r].argpos; pos++) tk = strtok_r(NULL, " ", &save);
				if (!tk || strcmp(tk, "0")) { fprintf(err, "  REFUSED %s '%s': reset_mask (arg %d) must be 0 — non-zero CLEARS what it reports\n", TIER_NAME[e->tier], e->text, RESET_MASK[r].argpos); bad++; }
			}
			break; }
		case K_PROC_ONU: case K_PROC_OPTIC:
			if (strchr(e->text, '/') || strchr(e->text, ' ')) { fprintf(err, "  REFUSED proc '%s': a bare /proc/driver file name\n", e->text); bad++; }
			for (size_t r = 0; e->kind == K_PROC_ONU && r < NELEM(PROC_NEVER); r++)
				if (!strcmp(e->text, PROC_NEVER[r][0])) { fprintf(err, "  REFUSED /proc/driver/onu/%s: %s\n", e->text, PROC_NEVER[r][1]); bad++; }
			if (e->tier != T_SLOW && e->tier != T_CHANGE) { fprintf(err, "  REFUSED proc '%s' in tier %s: proc dumps run in the slow or the change tier\n", e->text, TIER_NAME[e->tier]); bad++; }
			break;
		default: break;
		}
	}
	return bad;
}
static int plan_count(const struct plan *p, enum tier t, int kind /* -1 = any */)
{
	int n = 0;
	for (int i = 0; i < p->n; i++) if (p->e[i].tier == t && (kind < 0 || p->e[i].kind == (enum kind)kind)) n++;
	return n;
}

/* ------------------------------------------------------------------ the driver CLI */
static int fd_onu = -1, fd_optic = -1;
/* Every descriptor the logger opens is close-on-exec: that alone keeps them out of a child it starts — posix_spawn
   closes nothing else (pw_spawn) — O_CLOEXEC, IN_CLOEXEC, pipe2, fopen "e", gzopen "e", FD_CLOEXEC on logd's stream; the
   driver handles too. */
static int pw_dev_open(const char *path) { return open(path, O_RDWR | O_CLOEXEC); }
static char *cli_buf;
static const char *(*cli_hook)(enum kind, const char *);   /* --selftest only: a fake driver */
static const char *proc_root = "/proc/driver";              /* --selftest points it at a fixture tree */

/* Run one CLI command; returns the reply (in cli_buf, trailing newlines stripped) or NULL. */
static const char *cli(enum kind k, const char *cmd)
{
	if (cli_hook) return cli_hook(k, cmd);
	int fd = (k == K_OPTIC) ? fd_optic : fd_onu;
	size_t cap = (k == K_OPTIC) ? PW_OPTIC_BUF : PW_ONU_BUF;
	if (fd < 0 || strlen(cmd) >= cap - 1) return NULL;
	strcpy(cli_buf, cmd);
	struct pw_exchange x = { 0, (uint32_t)strlen(cmd), cli_buf };
	st_add('I', cmd, NULL);
	int irc = ioctl(fd, (k == K_OPTIC) ? PW_FIO_OPTIC_CLI : PW_FIO_ONU_CLI, &x);
	st_add('i', cmd, irc < 0 ? "fail" : x.error ? "err" : "ok");
	if (irc < 0 || x.error != 0 || x.length == 0)
		return NULL;
	cli_buf[cap - 1] = 0;
	size_t l = strlen(cli_buf);
	while (l && (cli_buf[l - 1] == '\n' || cli_buf[l - 1] == '\r')) cli_buf[--l] = 0;
	return cli_buf;
}

/* ------------------------------------------------------------------ key=value rows (and the HEALTH lookup) */
struct kv { char tag[112]; char key[48]; char val[64]; };
static struct kv *kvs; static int nkv, capkv;
static const char *const KV_TAGS[] = { "ploamsg", "gtcsg", "gtcrg", "bosarsg", "bosatsg", "goiesg", "psmfsg", "lanssg" };
static void kv_remember(const char *tag, const char *tok)
{
	if (!in_str(KV_TAGS, NELEM(KV_TAGS), tag)) return;
	if (nkv == capkv) { capkv = capkv ? capkv * 2 : 128; kvs = xrealloc(kvs, sizeof *kvs * (size_t)capkv); }
	const char *eq = strchr(tok, '=');
	snprintf(kvs[nkv].tag, sizeof kvs[0].tag, "%s", tag);
	snprintf(kvs[nkv].key, sizeof kvs[0].key, "%.*s", (int)(eq - tok), tok);
	snprintf(kvs[nkv].val, sizeof kvs[0].val, "%s", eq + 1);
	nkv++;
}
static const char *kv_get(const char *tag, const char *key)   /* tag: one of KV_TAGS */
{
	for (int i = 0; i < nkv; i++) if (!strcmp(kvs[i].tag, tag) && !strcmp(kvs[i].key, key)) return kvs[i].val;
	return "";
}
/* A token (a reply split at blanks) is a row when it matches ^[a-z_0-9]+= */
static int is_row(const char *t)
{
	const char *p = t;
	while (*p && (islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '_')) p++;
	return p > t && *p == '=';
}
/* Emit `RAW <tag> <raw>` and the rows; returns the number of rows. */
static int emit_rows(struct sb *b, const char *rawtag, const char *rowtag, const char *raw)
{
	sb_printf(b, "RAW %s %s\n", rawtag, raw);
	int rows = 0;
	char *copy = xstrdup(raw), *save = NULL;
	for (char *t = strtok_r(copy, " \n", &save); t; t = strtok_r(NULL, " \n", &save))
		if (is_row(t)) { sb_printf(b, "%s %s\n", rowtag, t); kv_remember(rowtag, t); rows++; }
	free(copy);
	return rows;
}
static int got, miss;
/* a copy of `r` with the value of every PERSONAL_FIELD of `verb` replaced by <withheld> (NULL when the verb has none) */
static char *withhold_fields(const char *verb, const char *r)
{
	struct sb o = { 0 }; int any = 0;
	for (size_t i = 0; i < NELEM(PERSONAL_FIELD); i++) if (!strcmp(verb, PERSONAL_FIELD[i][0])) any = 1;
	if (!any) return NULL;
	const char *p = r;
	while (*p) {
		const char *t = p; while (*t == ' ' || *t == '\n') t++;
		if (t > p) { sb_add(&o, p, (size_t)(t - p)); p = t; continue; }
		const char *e = p;
		if (*p == '"') { e++; while (*e && *e != '"') e++; if (*e) e++; }
		else { const char *eq = NULL; for (e = p; *e && *e != ' ' && *e != '\n'; e++) if (*e == '=' && !eq) eq = e;
		       if (eq && eq[1] == '"') { e = eq + 2; while (*e && *e != '"') e++; if (*e) e++; } }
		const char *eq = memchr(p, '=', (size_t)(e - p));
		int hit = 0;
		for (size_t i = 0; eq && i < NELEM(PERSONAL_FIELD); i++)
			if (!strcmp(verb, PERSONAL_FIELD[i][0]) && strlen(PERSONAL_FIELD[i][1]) == (size_t)(eq - p) && !strncmp(p, PERSONAL_FIELD[i][1], (size_t)(eq - p))) hit = 1;
		if (hit) { sb_add(&o, p, (size_t)(eq - p + 1)); sb_puts(&o, "<withheld>"); }
		else sb_add(&o, p, (size_t)(e - p));
		p = e;
	}
	if (!o.s) o.s = xstrdup("");
	return o.s;
}
static void emit_verb(struct sb *b, enum kind k, const char *cmd)
{
	char tag[96]; snprintf(tag, sizeof tag, "%s", cmd);
	char *sp = strchr(tag, ' '); if (sp) *sp = 0;
	const char *r = cli(k, cmd);
	if (!r || !*r) { sb_printf(b, "MISSING %s  (no key=value rows — usage text, or the subsystem is absent)\n", tag); miss++; return; }
	/* ⛔ a verb is MISSING if it produced no key=value token — usage text is non-empty and looks like data. */
	/* the tokens emit_rows' strtok_r gives, read in place: is_row stops at a separator (neither ' ' nor '\n' is a row byte) */
	int has = 0;
	for (const char *t = r + strspn(r, " \n"); *t && !has; t += strspn(t, " \n")) { has = is_row(t); t += strcspn(t, " \n"); }
	if (!has) { sb_printf(b, "MISSING %s  (no key=value rows — usage text, or the subsystem is absent)\n", tag); miss++; return; }
	if (!O.personal) {                       /* a personal field no mask has the shape of -> <withheld> (PERSONAL_FIELD) */
		char *w = withhold_fields(tag, r);
		if (w) { emit_rows(b, tag, tag, w); free(w); got++; return; }
	}
	emit_rows(b, tag, tag, r);
	got++;
}
static void emit_reg(struct sb *b, const char *addr)
{
	char cmd[128], rowtag[112], rawtag[112];
	snprintf(cmd, sizeof cmd, "onurg 32 %s", addr);
	snprintf(rawtag, sizeof rawtag, "onurg %s", addr);
	snprintf(rowtag, sizeof rowtag, "onurg_%s", addr);
	const char *r = cli(K_ONU, cmd);
	emit_rows(b, rawtag, rowtag, r ? r : "");
}
static void sb_ssb_blank(struct sb *b, const char *s)
{
	static const char HEX[] = "0123456789abcdefABCDEF";
	while (*s) {
		const char *eol = strchr(s, '\n');
		size_t len = eol ? (size_t)(eol - s + 1) : strlen(s);
		if (len < 10 || strspn(s, HEX) != 8 || s[8] != ':') {
			sb_add(b, s, len);
			s += len;
			continue;
		}
		sb_add(b, s, 9);
		for (size_t i = 9; i < len;) {
			size_t h = strspn(s + i, HEX);
			if (!h) { sb_add(b, s + i, 1); i++; continue; }
			if (h > len - i) h = len - i;
			if (strspn(s + i, "0") >= h) sb_add(b, s + i, h);
			else for (size_t k = 0; k < h; k++) sb_add(b, "*", 1);
			i += h;
		}
		s += len;
	}
}
static const char *const PROC_MASK_COL[][2] = { { "gpe_shortfwdipv4mc", "ip_address" } };
static const char *proc_mask_col(const char *name)
{
	for (size_t i = 0; i < NELEM(PROC_MASK_COL); i++)
		if (!strcmp(PROC_MASK_COL[i][0], name)) return PROC_MASK_COL[i][1];
	return NULL;
}
/* the table `s` with column `col` of every row after the `no;…` header withheld (a row = a line opening with a digit) */
static void sb_col_withheld(struct sb *b, const char *s, const char *col)
{
	int k = -1;
	while (*s) {
		const char *eol = strchr(s, '\n');
		size_t len = eol ? (size_t)(eol - s + 1) : strlen(s);
		if (!strncmp(s, "no;", 3)) {                 /* the header: which field is `col` */
			k = -1;
			int f = 0;
			for (const char *p = s; p < s + len; f++) {
				size_t w = strcspn(p, ";\n");
				if (w == strlen(col) && !strncmp(p, col, w)) { k = f; break; }
				p += w;
				if (p >= s + len || *p != ';') break;
				p++;
			}
			sb_add(b, s, len);
		} else if (k >= 0 && *s >= '0' && *s <= '9') {
			const char *p = s;
			for (int f = 0; f < k && p < s + len; f++) {   /* to the start of field k */
				size_t w = strcspn(p, ";\n");
				p += w;
				if (p < s + len && *p == ';') p++;
			}
			if (p >= s + len) {                              /* a row shorter than the header: nothing to withhold */
				sb_add(b, s, len);
			} else {
				size_t w = strcspn(p, ";\n");
				sb_add(b, s, (size_t)(p - s));
				sb_puts(b, "<withheld>");
				sb_add(b, p + w, len - (size_t)(p + w - s));
			}
		} else {
			sb_add(b, s, len);
		}
		s += len;
	}
}
/* The slow tier's own dump of two /proc/driver/onu tables in THIS snapshot (its span in the body): the per-GEM / per-bridge-port
   traffic and vlan_hw walk that capture instead of reading the table again, so the three agree and the table is read once per slow
   tick. Reset by snapshot(); a table the plan did not dump this tick (a plan without it, --no-proc) is read from /proc as before. */
static struct slow_cap { const char *name; size_t off, n; int have; } slow_cap[] = { { "gpe_gem_port", 0, 0, 0 }, { "gpe_bridgeport", 0, 0, 0 } };
static void slow_cap_reset(void) { for (size_t i = 0; i < NELEM(slow_cap); i++) slow_cap[i].have = 0; }
/* the table `name` as this tick's slow tier dumped it into body `b` (a copy: the caller tokenises it), else read from /proc */
static void slow_table(const struct sb *b, const char *name, struct sb *t)
{
	for (size_t i = 0; i < NELEM(slow_cap); i++)
		if (slow_cap[i].have && !strcmp(slow_cap[i].name, name) && slow_cap[i].off + slow_cap[i].n <= b->n) {
			if (slow_cap[i].n) sb_add(t, b->s + slow_cap[i].off, slow_cap[i].n);
			return;
		}
	char path[200]; snprintf(path, sizeof path, "%s/onu/%s", proc_root, name);
	sb_file(t, path);
}
static void emit_tier(struct sb *b, const struct plan *p, enum tier t, int kind)
{
	for (int i = 0; i < p->n; i++) {
		const struct entry *e = &p->e[i];
		if (e->tier != t || (int)e->kind != kind) continue;
		if (kind == K_REG) emit_reg(b, e->text);
		else if (kind == K_ONU || kind == K_OPTIC) emit_verb(b, e->kind, e->text);
		else {
			char path[160];
			snprintf(path, sizeof path, "%s/%s/%s", proc_root, kind == K_PROC_ONU ? "onu" : "optic", e->text);
			if (access(path, R_OK)) {
				sb_printf(b, "== %s not present: %s\n", path, errno == ENOENT ? "the driver on this image has no such table" : strerror(errno));
				continue;
			}
			const char *mcol = !O.personal && kind == K_PROC_ONU ? proc_mask_col(e->text) : NULL;
			if (mcol) {
				struct sb t = { 0 };
				sb_printf(b, "===== %s =====\n# column %s withheld (an address; no consent)\n", path, mcol);
				sb_file(&t, path);
				if (t.s) sb_col_withheld(b, t.s, mcol);
				free(t.s);
				continue;
			}
			if (!O.personal && kind == K_PROC_ONU && in_str(PROC_CONSENT, NELEM(PROC_CONSENT), e->text)) {
				sb_printf(b, "== %s NOT COLLECTED: it holds learned/forwarded addresses as raw hex (personal) — only with the user's consent\n", path);
				continue;
			}
			sb_printf(b, "===== %s =====\n", path);
			if (!O.personal && kind == K_PROC_ONU && !strcmp(e->text, "ssb")) {
				struct sb t = { 0 };
				sb_file(&t, path);
				if (t.s) sb_ssb_blank(b, t.s);
				free(t.s);
			} else if (t == T_CHANGE) {          /* bounded and timed: the first run on a fibre unit is the measurement */
				if (change_pass_bytes >= CHANGE_PASS_MAX) { sb_printf(b, "# NOT READ: this change pass is over its %d-byte budget\n", CHANGE_PASS_MAX); continue; }
				struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
				size_t n0 = b->n; int cut = sb_file_max(b, path, PROC_MAX_BYTES);
				if (b->n > n0 && b->s[b->n - 1] != '\n') sb_puts(b, "\n");
				change_pass_bytes += b->n - n0;
				sb_printf(b, "# cost %s: %ld ms, %zu bytes%s\n", path, ms_since(&t0), b->n - n0, cut ? " (CUT at the bound)" : "");
			} else {
				size_t n0 = b->n;
				sb_file(b, path);
				if (t == T_SLOW && kind == K_PROC_ONU)
					for (size_t c = 0; c < NELEM(slow_cap); c++)
						if (!strcmp(slow_cap[c].name, e->text)) {
							slow_cap[c].off = n0; slow_cap[c].n = b->n - n0; slow_cap[c].have = 1;
						}
			}
		}
	}
}

static inline int pw_lc(int c) { return c >= 'A' && c <= 'Z' ? c | 0x20 : c; }
static inline int pw_ishex(int c) { return (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'f'); }
static inline int pw_isalnum(int c) { return (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z'); }
/* Append `line` to `out` with every recognised secret value replaced (never in place: <redacted> can be LONGER than
   the value it replaces, and the input sits in a buffer that holds the next line). */
static void sb_redacted(struct sb *out, const char *line)
{
	static const char *const marks[] = { "password", "passwd", "passphrase", "pwd", "dekey", "key" };
	const char *p = line;
	while (*p) {
		const char *hit = NULL, *vstart = NULL;
		for (const char *q = p; *q && !hit; q++) {
			int c = pw_lc((unsigned char)*q);
			if (c != 'p' && c != 'd' && c != 'k') continue;           /* the markers' first letters */
			for (size_t m = 0; m < sizeof marks / sizeof marks[0]; m++) {
				if (marks[m][0] != c) continue;
				size_t ml = strlen(marks[m]);
				if (strncasecmp(q, marks[m], ml)) continue;
				const char *v = q + ml;
				while (*v && (isalnum((unsigned char)*v) || *v == '_' || *v == '[' || *v == ']')) v++;   /* key_x, dekey[0] */
				if (*v != '=' && *v != ':') continue;
				v++;
				while (*v == ' ' || *v == '"' || *v == '\'') v++;
				if (!*v || *v == ',' || *v == '\n') continue;          /* nothing after the marker */
				hit = q; vstart = v;
				break;
			}
		}
		if (!hit) { sb_puts(out, p); return; }
		const char *e = vstart; while (*e && *e != ' ' && *e != '"' && *e != '\'' && *e != ',' && *e != '\n') e++;
		sb_add(out, p, (size_t)(vstart - p)); sb_puts(out, "<redacted>");
		p = e;
	}
}

static int cred_name(const char *n, size_t len);
static const char *cred_cmd_value(const char *line, const char **vend)
{
	const char *v = NULL, *q;
	if ((q = strstr(line, "sfp_i2c "))) {
		q += 8; while (*q == ' ') q++;
		if (q[0] == '-' && q[1] == 'i') {
			q += 2; while (*q == ' ') q++;
			int idx = 0, nd = 0; while (isdigit((unsigned char)*q) && nd < 3) { idx = idx * 10 + (*q++ - '0'); nd++; }
			while (*q == ' ') q++;
			if (nd && idx >= 9 && idx <= 11 && q[0] == '-' && (q[1] == 's' || q[1] == 'X') && q[2] == ' ') v = q + 3;
		}
	}
	if (!v && (q = strstr(line, "fw_setenv "))) {
		q += 10; while (*q == ' ') q++;
		const char *n = q; while (*q && *q != ' ' && *q != '\'' && *q != '"') q++;
		if (*q == ' ' && cred_name(n, (size_t)(q - n))) { while (*q == ' ') q++; v = q; }
	}
	if (!v && (q = strstr(line, " set ")) && strstr(line, "uci")) {
		q += 5; while (*q == ' ') q++;
		const char *eq = q, *nm = q; while (*eq && *eq != '=' && *eq != ' ') { if (*eq == '.') nm = eq + 1; eq++; }
		if (*eq == '=' && cred_name(nm, (size_t)(eq - nm))) v = eq + 1;
	}
	if (!v) return NULL;
	const char *e = v + strlen(v);
	while (e > v && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) e--;
	if (e > v && e[-1] == '\'' && (strstr(line, "executing: '") || strstr(line, "cmd='"))) e--;   /* the line's wrapper */
	if (*v == '\'' || *v == '"') { char c = *v++; if (e > v && e[-1] == c) e--; }               /* the value's own quotes */
	if (e <= v) return NULL;                                   /* an empty value (a clear): nothing to mask */
	*vend = e;
	return v;
}
/* One kernel-log or syslog line: a credential-writing command's value (cred_cmd_value) becomes <credential>, then the marker
   redaction (sb_redacted) runs over the line. Both personal-data modes. */
static void sb_logline(struct sb *out, const char *line)
{
	const char *ve = NULL, *vs = cred_cmd_value(line, &ve);
	if (!vs) { sb_redacted(out, line); return; }
	struct sb t = { 0 };
	sb_add(&t, line, (size_t)(vs - line)); sb_puts(&t, "<credential>"); sb_puts(&t, ve);
	sb_redacted(out, t.s);
	free(t.s);
}

static void read_str(const char *path, char *out, size_t n);

#define PD_MASKED   OMNG_REPORT_PD_MASKED            /* omng_report.h: the spelling gh_issue's judge reads (one home) */
#define PD_INCLUDED OMNG_REPORT_PD_INCLUDED
static const char *pd_header(void) { return O.personal ? PD_INCLUDED : PD_MASKED; }
#define CRED_NOTICE "Never included, even with consent: the GPON serial number (only its 4-letter vendor code is kept), the PLOAM password, the LOID and the LOID password."

struct pmap { char key[40]; char ph[48]; };          /* canonical address -> placeholder */
static struct pmap *pm; static int npm, cappm, n_ph4, n_ph6, n_phssh;
static char (*cred_ser)[9]; static int ncred_ser, capcred_ser;     /* the unit's serial, vendor-specific part (8 hex, upper case) */
/* the same set holds the learned IDENTITY values (ph[0] != 0: their role placeholder) — masked only without
   consent (pd_mask), each by the same passes as a credential; a value learned as both is a credential (the wider mask) */
static struct credv { char v[104]; int bytes; char ph[44]; } *cred_val; static int ncred_val, capcred_val;
/* the OLT's identity learning (olt_learn, with the JSON walk below): the schema's personal members of tools.omcid.olt
   (-1 = not read yet; -2 = no schema says which: every string member — fail closed) and the omcid.json last read */
static char olt_pers[8][32]; static int nolt_pers = -1;
static struct stat olt_st; static int olt_have;
static void olt_learn(void);
/* the 4-letter maker code of the serial learned last — diagnostic, so INDEX.txt names it in every report
   (`serial_vendor=`); "" until a serial was learned */
static char sn_vendor[5];
static char pd_macs[16][13]; static int npd_macs;    /* the unit's MACs, 12 hex, lower case */
static char pd_host[65];                             /* uname nodename */

static int pm_key(const char *key) { for (int i = 0; i < npm; i++) if (!strcmp(pm[i].key, key)) return i; return -1; }
static int pm_used(const char *ph) { for (int i = 0; i < npm; i++) if (!strcmp(pm[i].ph, ph)) return 1; return 0; }
static void pm_add(const char *key, const char *ph)
{
	if (npm == cappm) { cappm = cappm ? cappm * 2 : 32; pm = xrealloc(pm, sizeof *pm * (size_t)cappm); }
	snprintf(pm[npm].key, sizeof pm[0].key, "%s", key); snprintf(pm[npm].ph, sizeof pm[0].ph, "%s", ph); npm++;
}
/* give an address a ROLE unless it already has a placeholder; a role taken by another address gets -2, -3 … */
static void pd_role(const char *key, const char *role)
{
	if (pm_key(key) >= 0) return;
	char ph[48]; snprintf(ph, sizeof ph, "<%.40s>", role);
	for (int k = 2; pm_used(ph) && k < 1000; k++) snprintf(ph, sizeof ph, "<%.36s-%d>", role, k);
	pm_add(key, ph);
}
static const char *pd_ph(const char *key, int v6)
{
	int i = pm_key(key); if (i >= 0) return pm[i].ph;
	char ph[48];
	do snprintf(ph, sizeof ph, v6 ? "<ip6-%d>" : "<ip-%d>", v6 ? ++n_ph6 : ++n_ph4); while (pm_used(ph));
	pm_add(key, ph);
	return pm[npm - 1].ph;
}
#ifdef PW_SELFTEST                                          /* (the selftest's only) */
static void pd_reset(void)
{
	free(pm); pm = NULL; npm = cappm = n_ph4 = n_ph6 = n_phssh = 0; pd_host[0] = 0; npd_macs = 0;
	if (cred_val) memset(cred_val, 0, sizeof cred_val[0] * (size_t)capcred_val);
	free(cred_val); cred_val = NULL; ncred_val = capcred_val = 0;
	free(cred_ser); cred_ser = NULL; ncred_ser = capcred_ser = 0; sn_vendor[0] = 0;
	olt_have = 0; nolt_pers = -1;
}
#endif

/* exactly a.b.c.d (1-3 decimal digits, each <= 255) at s; returns the length consumed, 0 if not */
static size_t parse4(const char *s, uint32_t *v)
{
	const char *p = s; uint32_t a = 0;
	for (int k = 0; k < 4; k++) {
		int d = 0; unsigned o = 0;
		while (isdigit((unsigned char)*p) && d < 4) { o = o * 10 + (unsigned)(*p - '0'); p++; d++; }
		if (!d || d > 3 || o > 255) return 0;
		a = a << 8 | o;
		if (k < 3) { if (*p != '.') return 0; p++; }
	}
	*v = a; return (size_t)(p - s);
}
static int key6(const char *s, size_t n, char key[40], int *nobody)
{
	char b[64]; unsigned char a[16];
	if (n >= sizeof b) return -1;
	memcpy(b, s, n); b[n] = 0;
	if (inet_pton(AF_INET6, b, a) != 1) return -1;
	int z = 1; for (int i = 0; i < 15; i++) if (a[i]) z = 0;
	*nobody = z && a[15] <= 1;                                        /* :: and ::1 */
	key[0] = '6'; for (int i = 0; i < 16; i++) snprintf(key + 1 + 2 * i, 3, "%02x", a[i]);
	return 0;
}
static int nobody4(uint32_t v)
{
	uint32_t inv = ~v;
	return v == 0 || (v >> 24) == 127 || ((v >> 24) == 255 && (inv & (inv + 1)) == 0);   /* netmasks incl. /32 */
}
/* role names are made of [A-Za-z0-9_-] only: anything else in a UCI section or interface name becomes '_' or goes */
static void role_name(char *out, size_t n, const char *a, size_t al, const char *b)
{
	size_t o = 0;
	for (size_t i = 0; i < al && o + 1 < n; i++) {
		unsigned char c = (unsigned char)a[i];
		if (c == '@' || c == '[' || c == ']') continue;           /* @route[0] -> route0 */
		out[o++] = (isalnum(c) || c == '_' || c == '-') ? (char)c : '_';
	}
	out[o] = 0;
	if (b && *b) snprintf(out + o, n - o, "-%s", b);
}
/* every address in `val` gets `role` */
static void pd_role_all(const char *val, const char *role)
{
	const char *p = val;
	while (*p) {
		while (*p && !isxdigit((unsigned char)*p) && *p != ':') p++;
		const char *e = p; while (*e && (isxdigit((unsigned char)*e) || *e == ':' || *e == '.')) e++;
		if (e == p) break;
		uint32_t v; char key[40]; int nb;
		size_t l = parse4(p, &v);
		if (l && l == (size_t)(e - p)) { if (!nobody4(v)) { snprintf(key, sizeof key, "4%08x", v); pd_role(key, role); } }
		else if (!key6(p, (size_t)(e - p), key, &nb) && !nb) pd_role(key, role);
		p = e;
	}
}
/* `uci show network` lines: network.<section>.<option>='<value>' ['<value>' …]. Options are taken in the order below, so an
   address that is both a gateway and a DNS server is named for the more telling role (<lct-gw>, not <lct-dns>). */
static void pd_learn_uci(const char *text)
{
	static const char *const opt[]   = { "ipaddr", "gateway", "ip6addr", "ip6gw", "ula_prefix", "ip6prefix", "broadcast", "dns" };
	static const char *const short_[] = { "ip",     "gw",      "ip6",     "gw6",   "ula",        "prefix6",   "bcast",     "dns" };
	for (size_t i = 0; i < NELEM(opt); i++)
		for (const char *l = text; l && *l; ) {
			const char *nl = strchr(l, '\n'), *end = nl ? nl : l + strlen(l);
			char line[512]; size_t n = (size_t)(end - l); if (n >= sizeof line) n = sizeof line - 1;
			memcpy(line, l, n); line[n] = 0;
			l = nl ? nl + 1 : NULL;
			char *eq = strchr(line, '='); if (!eq || strncmp(line, "network.", 8)) continue;
			*eq = 0;
			char *sec = line + 8, *o = strrchr(sec, '.'); if (!o || o == sec || strcmp(o + 1, opt[i])) continue;
			*o = 0;
			char role[48]; role_name(role, sizeof role, sec, strlen(sec), short_[i]);
			pd_role_all(eq + 1, role);
		}
}
/* the kernel's ip=<client>:<server>:<gw>:<netmask>:<hostname>:… argument */
static void pd_learn_cmdline(const char *cmdline)
{
	const char *p = strstr(cmdline, "ip=");
	while (p && p != cmdline && p[-1] != ' ') p = strstr(p + 1, "ip=");
	if (!p) return;
	p += 3;
	static const char *const role[] = { "cmdline-ip", "cmdline-server", "cmdline-gw" };
	for (int f = 0; f < 3 && *p && *p != ' '; f++) {
		const char *e = p; while (*e && *e != ':' && *e != ' ') e++;
		char v[48]; size_t n = (size_t)(e - p); if (n < sizeof v) { memcpy(v, p, n); v[n] = 0; pd_role_all(v, role[f]); }
		p = *e == ':' ? e + 1 : e;
	}
}
/* the 8 hex digits of a serial at v[4..11] (v[0..3] checked to be letters by the caller) join the learned set */
static void cred_add_serial(const char *v)
{
	char h[9];
	for (int i = 0; i < 4; i++) sn_vendor[i] = (char)toupper((unsigned char)v[i]);
	sn_vendor[4] = 0;
	for (int i = 0; i < 8; i++) h[i] = (char)toupper((unsigned char)v[4 + i]);
	h[8] = 0;
	for (int i = 0; i < ncred_ser; i++) if (!strcmp(cred_ser[i], h)) return;
	if (ncred_ser == capcred_ser) {
		int nc = capcred_ser ? capcred_ser * 2 : 4; cred_ser = xrealloc(cred_ser, sizeof cred_ser[0] * (size_t)nc); capcred_ser = nc;
	}
	memcpy(cred_ser[ncred_ser++], h, 9);
}
static void pd_learn_serial(const char *reply)
{
	const char *p = reply ? strstr(reply, "serial_number=") : NULL;
	if (!p) return;
	p += 14;
	for (int i = 0; i < 4; i++) if (!isalpha((unsigned char)p[i])) return;
	for (int i = 4; i < 12; i++) if (!isxdigit((unsigned char)p[i])) return;
	cred_add_serial(p);
}
static void cred_learn_serial(const char *v)
{
	while (*v == ' ' || *v == '\'' || *v == '"') v++;
	for (int i = 0; i < 4; i++) if (!isalpha((unsigned char)v[i])) return;
	for (int i = 4; i < 12; i++) if (!isxdigit((unsigned char)v[i])) return;
	if (isalnum((unsigned char)v[12])) return;
	cred_add_serial(v);
}
/* one value joins the learned set (`bytes`: a byte encoding — see struct credv; ph: NULL = a credential, else the identity
   value's placeholder). Kept LONGEST FIRST: cred_mask() / pd_mask() run one pass per value in this order, so an old value that
   is a prefix of a new one (or the reverse) cannot leave the longer one's tail behind. A value learned as text and again as
   bytes keeps `bytes` (the wider mask); one learned as an identity value and as a credential is a credential. */
static void lv_add(const char *s, int bytes, const char *ph)
{
	size_t n = strlen(s); int same = 1;
	for (size_t i = 1; i < n; i++) if (s[i] != s[0]) same = 0;
	if (n < 4 || n >= sizeof cred_val[0].v || same) return;                   /* too short / one repeated character */
	for (int i = 0; i < ncred_val; i++)
		if (!strcasecmp(cred_val[i].v, s)) { cred_val[i].bytes |= bytes; if (!ph) cred_val[i].ph[0] = 0; return; }
	if (ncred_val == capcred_val) {
		int nc = capcred_val ? capcred_val * 2 : 16; cred_val = xrealloc(cred_val, sizeof cred_val[0] * (size_t)nc); capcred_val = nc;
	}
	int at = ncred_val;
	while (at > 0 && strlen(cred_val[at - 1].v) < n) at--;
	memmove(cred_val + at + 1, cred_val + at, sizeof cred_val[0] * (size_t)(ncred_val - at));
	memcpy(cred_val[at].v, s, n + 1);
	cred_val[at].bytes = bytes;
	snprintf(cred_val[at].ph, sizeof cred_val[at].ph, "%s", ph ? ph : "");
	ncred_val++;
}
/* one configured credential value: as written, as the text it decodes to (hex bytes, `30 30 …` / `0x30 …` / `3030…`
   — the PLOAM password's notations), and as contiguous hex of those bytes. A value whose bytes are all one byte (the vendor
   default "0000000000", zeros) teaches nothing: masking it would rewrite every run of zeros. */
static void lv_learn_val(const char *raw, const char *ph)
{
	char v[104], t[52], h[104]; unsigned char by[50]; size_t nb = 0, n;
	while (*raw == ' ' || *raw == '\'' || *raw == '"') raw++;
	snprintf(v, sizeof v, "%s", raw);
	n = strlen(v); while (n && (v[n - 1] == ' ' || v[n - 1] == '\'' || v[n - 1] == '"' || v[n - 1] == '\n' || v[n - 1] == '\r')) v[--n] = 0;
	if (!n) return;
	const char *p = v; int hexok = 1;
	while (*p && hexok) {                                /* hex groups: optional 0x, two digits, separators ' ' ':' '-' */
		while (*p == ' ' || *p == ':' || *p == '-') p++;
		if (!*p) break;
		if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
		if (!pw_ishex((unsigned char)p[0]) || !pw_ishex((unsigned char)p[1]) || nb == sizeof by) { hexok = 0; break; }
		unsigned x; sscanf(p, "%2x", &x); by[nb++] = (unsigned char)x; p += 2;
	}
	if (!hexok || nb < 2) {                              /* plain text: its bytes */
		nb = n < sizeof by ? n : sizeof by; memcpy(by, v, nb);
	} else {                                             /* hex: the text it decodes to, when printable */
		size_t m = nb;
		while (m && !by[m - 1]) m--;
		size_t k = 0, pr = m > 0;
		for (size_t i = 0; i < m && k + 1 < sizeof t; i++) { if (by[i] < 0x20 || by[i] > 0x7e) pr = 0; t[k++] = (char)by[i]; }
		t[k] = 0; while (k && t[k - 1] == ' ') t[--k] = 0;
		if (pr) lv_add(t, 0, ph);
		if (m >= 3 && m < nb) {
			for (size_t i = 0; i < m && 2 * i + 2 < sizeof h; i++) snprintf(h + 2 * i, 3, "%02x", by[i]);
			lv_add(h, 1, ph);
		}
	}
	int same = 1; for (size_t i = 1; i < nb; i++) if (by[i] != by[0]) same = 0;
	if (same) return;
	lv_add(v, 0, ph);                                      /* as written: its own shape decides (cred_word) */
	for (size_t i = 0; i < nb && 2 * i + 2 < sizeof h; i++) snprintf(h + 2 * i, 3, "%02x", by[i]);
	if (nb >= 3) lv_add(h, strcasecmp(h, v) != 0, ph);     /* a byte encoding, unless it IS the value as written */
}
static void cred_learn_val(const char *raw) { lv_learn_val(raw, NULL); }
enum { CK_NONE, CK_SERIAL, CK_VALUE };
static const struct { const char *name; int kind; } CRED_KEYS[] = {
	{ "nSerial", CK_SERIAL }, { "onu_serial", CK_SERIAL },
	{ "nPassword", CK_VALUE }, { "ploam_password", CK_VALUE }, { "onu_ploam", CK_VALUE },
	{ "omci_loid", CK_VALUE }, { "omci_lpwd", CK_VALUE }, { "onu_loid", CK_VALUE }, { "onu_loid_password", CK_VALUE },
	{ "olt_image_sink", CK_VALUE },
};
static int cred_key(const char *n, size_t len)
{
	for (size_t i = 0; i < NELEM(CRED_KEYS); i++)
		if (strlen(CRED_KEYS[i].name) == len && !strncmp(CRED_KEYS[i].name, n, len)) return CRED_KEYS[i].kind;
	return CK_NONE;
}
static int personal_home(const char *key, size_t len, char *ph, size_t phn)
{
	for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
		if (PROFILE_FIELDS[i].uci && PROFILE_FIELDS[i].report && !strcmp(PROFILE_FIELDS[i].report, "personal") &&
		    strlen(PROFILE_FIELDS[i].uci) == len && !strncmp(PROFILE_FIELDS[i].uci, key, len)) {
			snprintf(ph, phn, "<%s>", PROFILE_FIELDS[i].id);
			return 1;
		}
	return 0;
}
enum { PC_DIAG, PC_PERS, PC_CELL };
/* the class word of a registry row's `report` (NULL row or member: personal, fail closed) */
static int profile_report(const struct gpon_key *f)
{
	if (!f || !f->report) return PC_PERS;
	if (!strcmp(f->report, "cell")) return PC_CELL;
	return strcmp(f->report, "diagnostic") ? PC_PERS : PC_DIAG;
}
/* a custom profile's UCI key "gpon.u_NAME[.OPTION]" (len bytes): 1 and the name's span [*na, *ne) (u_ included) and the option
   (*opt NULL for the section line "gpon.u_NAME"); 0 = not one. Any [A-Za-z0-9_] name after u_ (a hand-edited one included) */
static int profile_key(const char *k, size_t len, const char **na, const char **ne, const char **opt, size_t *optl)
{
	if (len < 8 || strncmp(k, "gpon.u_", 7)) return 0;
	const char *p = k + 5, *e = k + len, *q = p;
	while (q < e && (pw_isalnum((unsigned char)*q) || *q == '_')) q++;
	if (q == p + 2 || (q < e && *q != '.')) return 0;
	*na = p; *ne = q;
	*opt = q < e ? q + 1 : NULL; *optl = q < e ? (size_t)(e - q - 1) : 0;
	return 1;
}
/* a cell item's VALUE class: the `report` column of the PROFILE_FIELDS row whose `cell` is COORD [c, c + cl); 1 = diagnostic, 0 =
   personal (a personal row, a row with no report class, a coordinate no row has: fail closed). *row = the row (NULL: none) */
static int profile_cell_report(const char *c, size_t cl, const struct profile_field **row)
{
	*row = NULL;
	for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
		if (PROFILE_FIELDS[i].cell && strlen(PROFILE_FIELDS[i].cell) == cl && !strncmp(PROFILE_FIELDS[i].cell, c, cl)) {
			*row = &PROFILE_FIELDS[i];
			return PROFILE_FIELDS[i].report && !strcmp(PROFILE_FIELDS[i].report, "diagnostic");
		}
	return 0;
}
/* 1 = [s, s + n) holds a learned CREDENTIAL anywhere in it, in any case: a value learned as one (cred_val without a placeholder:
   as written, decoded, its hex) or a learned serial's 8 hex digits. Used where the OWNER typed the text (a custom profile's
   values; an identity text a status document prints): there a credential is the credential's, whatever its shape or the
   words around it — the ordinary-word rule (cred_word) is for text the module writes, not for a value the owner typed */
static void report_learn_need(void);
static int cred_word(const char *v);
static int cred_in(const char *s, size_t n)
{
	report_learn_need();
	for (int i = 0; i < ncred_val + ncred_ser; i++) {
		const char *v = i < ncred_val ? cred_val[i].v : cred_ser[i - ncred_val];
		if (i < ncred_val && cred_val[i].ph[0]) continue;               /* an identity value, not a credential */
		size_t vl = strlen(v);
		if (!vl || vl > n) continue;
		int c0 = pw_lc((unsigned char)v[0]);
		for (size_t k = 0; k + vl <= n; k++)
			if (pw_lc((unsigned char)s[k]) == c0 && !strncasecmp(s + k, v, vl)) return 1;
	}
	return 0;
}
static int cred_in_tok(const char *s, size_t n)
{
	report_learn_need();
	for (int i = 0; i < ncred_val + ncred_ser; i++) {
		const char *v = i < ncred_val ? cred_val[i].v : cred_ser[i - ncred_val];
		if (i < ncred_val && cred_val[i].ph[0]) continue;
		size_t vl = strlen(v);
		if (!vl || vl > n) continue;
		int c0 = pw_lc((unsigned char)v[0]), tok = cred_word(v);
		for (size_t k = 0; k + vl <= n; k++)
			if (pw_lc((unsigned char)s[k]) == c0 && (tok ? !strncmp(s + k, v, vl) : !strncasecmp(s + k, v, vl)) &&
			    (!tok || ((!k || !(pw_isalnum((unsigned char)s[k - 1]) || s[k - 1] == '_')) &&
			              (k + vl == n || !(pw_isalnum((unsigned char)s[k + vl]) || s[k + vl] == '_'))))) return 1;
	}
	return 0;
}
/* one JSON escape at s[*ip] ('\\'): its bytes appended to o (\uXXXX and a surrogate pair as UTF-8), *ip left on the escape's
   last character; 0, or -1 (no valid escape, nothing appended: the caller reads the backslash as itself) */
static int jx_esc(const char *s, size_t n, size_t *ip, struct sb *o)
{
	size_t i = *ip;
	if (i + 1 >= n || s[i] != '\\') return -1;
	char e = s[++i], ch[4]; unsigned long u, lo;
	switch (e) {
	case '"': case '\\': case '/': sb_add(o, &e, 1); *ip = i; return 0;
	case 'b': sb_puts(o, "\b"); *ip = i; return 0;
	case 'f': sb_puts(o, "\f"); *ip = i; return 0;
	case 'n': sb_puts(o, "\n"); *ip = i; return 0;
	case 'r': sb_puts(o, "\r"); *ip = i; return 0;
	case 't': sb_puts(o, "\t"); *ip = i; return 0;
	case 'u': break;
	default: return -1;
	}
	char hx[5] = { 0 };
	if (i + 4 >= n) return -1;
	memcpy(hx, s + i + 1, 4); i += 4;
	for (int k = 0; k < 4; k++) if (!isxdigit((unsigned char)hx[k])) return -1;
	u = strtoul(hx, NULL, 16);
	if (u >= 0xD800 && u < 0xDC00) {                      /* a high surrogate: its low half follows as \uXXXX */
		if (i + 6 >= n || s[i + 1] != '\\' || s[i + 2] != 'u') return -1;
		memcpy(hx, s + i + 3, 4);
		for (int k = 0; k < 4; k++) if (!isxdigit((unsigned char)hx[k])) return -1;
		lo = strtoul(hx, NULL, 16);
		if (lo < 0xDC00 || lo > 0xDFFF) return -1;
		u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 6;
	} else if (u >= 0xDC00 && u <= 0xDFFF) return -1;
	if (u == 0) return -1;                                /* a NUL inside a text the logger keeps as a C string */
	if (u < 0x80) { ch[0] = (char)u; sb_add(o, ch, 1); }
	else if (u < 0x800) { ch[0] = (char)(0xC0 | (u >> 6)); ch[1] = (char)(0x80 | (u & 0x3F)); sb_add(o, ch, 2); }
	else if (u < 0x10000) { ch[0] = (char)(0xE0 | (u >> 12)); ch[1] = (char)(0x80 | ((u >> 6) & 0x3F)); ch[2] = (char)(0x80 | (u & 0x3F)); sb_add(o, ch, 3); }
	else { ch[0] = (char)(0xF0 | (u >> 18)); ch[1] = (char)(0x80 | ((u >> 12) & 0x3F)); ch[2] = (char)(0x80 | ((u >> 6) & 0x3F)); ch[3] = (char)(0x80 | (u & 0x3F)); sb_add(o, ch, 4); }
	*ip = i;
	return 0;
}
enum { DV_JSON = 1, DV_IDENT = 2 };
/* the DECODED VIEW of [s, s + n): DV_JSON (jx_esc) and / or DV_IDENT (omng_ident_next), JSON first. v gets the bytes (NUL
   terminated: a byte 0x00 is a byte of the view), (*posp)[k] the source index decoded byte k starts at, (*posp)[v->n] = n.
   A backslash that starts no escape stands for itself (both grammars' rule) */
static void dview(const char *s, size_t n, int mode, struct sb *v, size_t **posp)
{
	struct sb m = { 0 }; size_t *mp = xmalloc(sizeof *mp * (n + 1)), mn = 0;
	sb_puts(&m, "");
	for (size_t i = 0; i < n; i++) {                       /* JSON's escapes (or the text as it is) */
		size_t at = i, before = m.n;
		if (!(mode & DV_JSON) || s[i] != '\\' || jx_esc(s, n, &i, &m)) { sb_add(&m, s + i, 1); i = at; }
		for (size_t k = before; k < m.n; k++) {
			if (mn == n) break;
			mp[mn++] = at;
		}
	}
	m.n = mn; m.s[mn] = 0; mp[mn] = n;
	size_t *pos = xmalloc(sizeof *pos * (mn + 1)), pn = 0;
	sb_puts(v, "");
	for (size_t p = 0; p < mn; ) {                         /* the identity grammar's (or the bytes as they are) */
		const char *q = m.s + p;
		char b = (mode & DV_IDENT) ? (char)omng_ident_next(&q) : *q++;
		sb_add(v, &b, 1); pos[pn++] = mp[p];
		p = (size_t)(q - m.s);
	}
	pos[pn] = n;
	free(m.s); free(mp);
	*posp = pos;
}
/* 1 = [s, s + n) holds a learned credential in ANY spelling of its bytes: as it is (cred_in), JSON-decoded, decoded by the
   identity grammar, or both — the one test of a text the owner typed (a custom profile's values and name, a document's `label` /
   `value`) */
#define SPELL_WIN 600                                    /* the longest spelling of a credential: 103 bytes as \\xHH in JSON = 515 */
#define SPELL_MAXW (8 * SPELL_WIN)                        /* the longest stretch decoded at once (SPELL_WIN overlapping the next) */
static int cred_in_any_x(const char *s, size_t n, int (*test)(const char *, size_t))
{
	if (test(s, n)) return 1;
	if (!memchr(s, '\\', n)) return 0;
	for (size_t w0 = 0; w0 < n; w0 += SPELL_MAXW - SPELL_WIN) {        /* bounded views: a long text never becomes ONE */
		size_t wn = n - w0 < SPELL_MAXW ? n - w0 : SPELL_MAXW;
		for (int mode = DV_JSON; mode <= (DV_JSON | DV_IDENT); mode++) {
			struct sb v = { 0 }; size_t *pos = NULL;
			dview(s + w0, wn, mode, &v, &pos);
			int hit = v.s && test(v.s, v.n);
			free(v.s); free(pos);
			if (hit) return 1;
		}
		if (w0 + wn == n) break;
	}
	return 0;
}
static int cred_in_any(const char *s, size_t n) { return cred_in_any_x(s, n, cred_in); }
static int cred_in_any_tok(const char *s, size_t n) { return cred_in_any_x(s, n, cred_in_tok); }
/* 1 = a run of hex digits in [s, s + n) spells, as bytes, a learned credential (the hex of the serial's text, of a password):
   every maximal run of 8+ digits, read from its first and from its second digit — what an exemption from the >= 32-hex rule must
   still pass (jb_val), and what a custom profile's item must (cred_kv_filter) */
static int hexv(int c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; }
/* a pair of hex digits at s[k] (maybe 0x-prefixed: *k moves past it), bounded: no letter or digit right after */
static int hex_pair_at(const char *s, size_t n, size_t *k)
{
	size_t p = *k;
	if (p + 1 < n && s[p] == '0' && (s[p + 1] | 0x20) == 'x') p += 2;
	if (p + 1 >= n || !pw_ishex((unsigned char)s[p]) || !pw_ishex((unsigned char)s[p + 1])) return -1;
	if (p + 2 < n && pw_isalnum((unsigned char)s[p + 2])) return -1;
	*k = p + 2;
	return hexv((unsigned char)s[p]) * 16 + hexv((unsigned char)s[p + 1]);
}
static char *hx_b; static size_t hx_cap;
static int hex_next(const char *s, size_t n, size_t *i, size_t *a, size_t *e)
{
	while (*i < n) {
		size_t p = *i;
		/* separated pairs (their first not inside a word) */
		size_t k = p, nb = 0; int v;
		while ((!p || !(pw_isalnum((unsigned char)s[p - 1]) || s[p - 1] == '_')) && (v = hex_pair_at(s, n, &k)) >= 0) {
			if (nb + 1 > hx_cap) { hx_cap = hx_cap ? hx_cap * 2 : 256; hx_b = xrealloc(hx_b, hx_cap); }
			hx_b[nb++] = (char)v;
			if (k + 1 < n && (s[k] == ' ' || s[k] == ':' || s[k] == '-') && (pw_ishex((unsigned char)s[k + 1]))) { k++; continue; }
			break;
		}
		if (nb >= 4 && k > p + 2 * nb) {                  /* (a separator between them: a contiguous run is the next arm's) */
			*i = k;
			if (cred_in(hx_b, nb)) { *a = p; *e = k; return 1; }
			continue;
		}
		if (!pw_ishex((unsigned char)s[p])) { (*i)++; continue; }
		size_t r = p; while (r < n && pw_ishex((unsigned char)s[r])) r++;
		*i = r;
		for (size_t off = 0; off < 2 && r - p - off >= 8; off++) {
			size_t m = (r - p - off) / 2;
			if (m > hx_cap) { hx_cap = m + 256; hx_b = xrealloc(hx_b, hx_cap); }
			for (size_t q = 0; q < m; q++) hx_b[q] = (char)(hexv((unsigned char)s[p + off + 2 * q]) * 16 + hexv((unsigned char)s[p + off + 2 * q + 1]));
			if (cred_in(hx_b, m)) { *a = p; *e = r; return 1; }
		}
	}
	return 0;
}
static int hex_runs_cred(const char *s, size_t n)
{
	size_t i = 0, a, e;
	return hex_next(s, n, &i, &a, &e);
}
/* ... in the text as it is and in its decoded views (a JSON string's `\n` before spaced hex is a newline, not a letter) */
static int hex_runs_cred_any(const char *s, size_t n) { return cred_in_any_x(s, n, hex_runs_cred); }
static void profile_learn(const char *v, int personal, const char *ph)
{
	if (cred_in_any(v, strlen(v)) || hex_runs_cred(v, strlen(v))) cred_learn_val(v);
	else if (personal) lv_learn_val(v, ph);
}
/* the custom profiles' NAMES the configuration holds (a section's, gpon.onu.persona's u_NAME) — masked by
   position in `uci show` (cred_kv_filter) and as a whole TOKEN in any other text (pass_pnames), never inside a longer word
   (u_id leaves onu_id alone), whatever their length; a name holding a credential is the credential's instead */
static char (*pname)[64]; static int npname, cappname;
static void pname_learn(const char *n)
{
	size_t l = strlen(n);
	if (cred_in_any(n, l)) { cred_learn_val(n); return; }
	if (l < 3 || l > 63) return;
	for (int i = 0; i < npname; i++) if (!strcmp(pname[i], n)) return;
	if (npname == cappname) {
		int nc = cappname ? cappname * 2 : 8; pname = xrealloc(pname, sizeof pname[0] * (size_t)nc); cappname = nc;
	}
	memcpy(pname[npname++], n, l + 1);
}
static int pname_known(const char *p, size_t l)
{
	for (int i = 0; i < npname; i++) if (strlen(pname[i]) == l && !memcmp(pname[i], p, l)) return 1;
	return 0;
}
/* the items of a UCI value as `uci show` prints it — 'a' 'b' … (a list) or 'a', a quote inside written '\'' — each to each(); an
   unquoted word is one item too */
static void uci_items(const char *v, void (*each)(const char *, void *), void *ctx)
{
	struct sb it = { 0 };
	for (const char *p = v; *p; ) {
		while (*p == ' ') p++;
		if (!*p) break;
		it.n = 0; sb_puts(&it, "");
		if (*p == '\'') {
			for (p++; *p; ) {
				if (*p == '\'' && p[1] == '\\' && p[2] == '\'' && p[3] == '\'') { sb_puts(&it, "'"); p += 4; continue; }
				if (*p == '\'') { p++; break; }
				sb_add(&it, p, 1); p++;
			}
		} else {
			const char *q = p; while (*q && *q != ' ') q++;
			sb_add(&it, p, (size_t)(q - p)); p = q;
		}
		each(it.s, ctx);
	}
	free(it.s);
}
struct pl_ctx { int cls; char ph[44]; };
static void profile_item(const char *item, void *ctx)
{
	const struct pl_ctx *c = ctx;
	if (c->cls != PC_CELL) { profile_learn(item, c->cls != PC_DIAG, c->ph); return; }
	const char *eq = strchr(item, '=');
	const struct profile_field *row;
	if (!eq) { profile_learn(item, 1, "<profile.cell>"); return; }                    /* no COORD=VALUE: fail closed */
	int diag = profile_cell_report(item, (size_t)(eq - item), &row);
	char ph[44];
	snprintf(ph, sizeof ph, "<%s>", row ? row->id : "profile.cell");
	profile_learn(eq + 1, !diag, ph);
}
/* one `uci show gpon` line of a custom profile (key / value split at the first '='): the section's name, then its option */
static void profile_line(const char *key, size_t kl, const char *val)
{
	const char *na, *ne, *opt; size_t ol;
	if (!profile_key(key, kl, &na, &ne, &opt, &ol)) return;
	char name[64], kb[128];
	snprintf(name, sizeof name, "%.*s", (int)(ne - na), na);
	pname_learn(name);
	if (!opt) return;
	struct pl_ctx c = { PC_PERS, "" };                                     /* an option the registry does not name: personal */
	snprintf(c.ph, sizeof c.ph, "<profile.%.*s>", (int)(ol > 30 ? 30 : ol), opt);
	snprintf(kb, sizeof kb, "%.*s", (int)(kl < sizeof kb - 1 ? kl : sizeof kb - 1), key);
	c.cls = profile_report(gk_row(kb));                     /* the registry's class (gpon.u_NAME.OPTION -> gpon.@profile.OPTION) */
	uci_items(val, profile_item, &c);
}
/* gpon.onu.persona's value (the `uci show` text: quoted) when it is a custom profile's name, u_ + [A-Za-z0-9_] as profile_key
   takes a section's: learned personal like the section's own name — whether or not the section exists (a name the resolver
   cannot find is still the owner's text); a library model's name, auto and generic are not learned (diagnostic) */
static void profile_persona_value(const char *key, size_t kl, const char *val)
{
	if (kl != 16 || strncmp(key, "gpon.onu.persona", 16)) return;
	while (*val == '\'' || *val == '"' || *val == ' ') val++;
	size_t n = 0;
	while (pw_isalnum((unsigned char)val[n]) || val[n] == '_') n++;
	if (n < 3 || strncmp(val, "u_", 2) || (val[n] && val[n] != '\'' && val[n] != '"' && val[n] != ' ' && val[n] != '\n')) return;
	char name[64];
	snprintf(name, sizeof name, "%.*s", (int)(n < 63 ? n : 63), val);
	pname_learn(name);
}
static void unit_cell_item(const char *it, void *ctx)
{
	unsigned cls, inst, attr;
	char eq, t[132];
	unsigned char b[64];
	const char *v = strchr(it, '=');
	(void)ctx;
	if (!v || sscanf(it, "%u.%u.%u%c", &cls, &inst, &attr, &eq) != 4 || eq != '=' || (cls == 6 && attr == 5)) return;
	v++;
	uint32_t n = omng_ident_decode(v, b, sizeof b);
	if (n > sizeof b) n = sizeof b;
	while (n && !b[n - 1]) n--;
	if (!n) return;
	lv_learn_val(v, "<unit_cell>");                      /* as written */
	int pr = 1;
	for (uint32_t i = 0; i < n; i++) if (b[i] < 0x20 || b[i] > 0x7e) pr = 0;
	if (pr) { memcpy(t, b, n); t[n] = 0; lv_learn_val(t, "<unit_cell>"); }   /* its text, and the hex of its bytes */
	else if (n >= 3) { for (uint32_t i = 0; i < n; i++) snprintf(t + 2 * i, 3, "%02x", b[i]); lv_add(t, 1, "<unit_cell>"); }
}
static void cred_learn_kv(const char *text)
{
	for (int pass = 0; pass < 2; pass++)
		for (const char *l = text; l && *l; ) {
			const char *nl = strchr(l, '\n'), *end = nl ? nl : l + strlen(l);
			char *line = xstrndup(l, (size_t)(end - l));
			l = nl ? nl + 1 : NULL;
			char *eq = strchr(line, '=');
			if (eq) {
				*eq = 0;
				char ph[44];
				if (pass) { profile_line(line, strlen(line), eq + 1); profile_persona_value(line, strlen(line), eq + 1); }
				else if (personal_home(line, strlen(line), ph, sizeof ph)) lv_learn_val(eq + 1, ph);
				else if (!strcmp(line, "gpon.onu.unit_cell")) uci_items(eq + 1, unit_cell_item, NULL);
				else {
					const char *nm = strrchr(line, '.'); nm = nm ? nm + 1 : line;
					int k = cred_key(nm, strlen(nm));
					if (k == CK_SERIAL) cred_learn_serial(eq + 1);
					else if (k == CK_VALUE) cred_learn_val(eq + 1);
				}
			}
			free(line);
		}
}
static void persona_devices_learn(void);
static const char *cred_learn_cmd = "fw_printenv 2>/dev/null; uci -q show gpon 2>/dev/null";   /* the selftest points it at a file */
static long cred_learns;                                     /* reads this run (start + every refresh) */
/* driver = 1 also asks the driver for the serial (gtcsng) — only where no caller holds the CLI reply buffer: at start and at a
   pack; a refresh inside pd_mask() reads the env and the config only (the serial the unit is given is in the env: nSerial) */
static void cred_learn(int driver)
{
	if (driver && fd_onu >= 0) pd_learn_serial(cli(K_ONU, "gtcsng"));   /* a getter the built-in plan runs every tick anyway */
	struct sb t = { 0 };
	sb_cmd(&t, cred_learn_cmd);
	if (t.s) cred_learn_kv(t.s);
	persona_devices_learn();                            /* the library's names; an installed model's label */
	if (t.s) { memset(t.s, 0, t.cap); free(t.s); }
	cred_learns++;
}
static int cred_mode;                                  /* 0 not started (the selftest, --pack-only) · 1 inotify · 2 every tick */
static int cred_ifd = -1, cred_wd_cfg = -1, cred_wd_uci = -1;
static char cred_p_cfg[200], cred_p_uci[200];
#define CRED_DIR_EV (IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE)
static void cred_watch_stop(void)
{
	if (cred_ifd >= 0) close(cred_ifd);
	cred_ifd = cred_wd_cfg = cred_wd_uci = -1; cred_mode = 0;
}
static void cred_watch_start(const char *root)
{
	char fwenv[200];
	cred_watch_stop();
	snprintf(cred_p_cfg, sizeof cred_p_cfg, "%s/etc/config", root);
	snprintf(cred_p_uci, sizeof cred_p_uci, "%s/tmp/.uci", root);                   /* uci's save directory */
	snprintf(fwenv, sizeof fwenv, "%s/etc/fw_env.config", root);
	cred_mode = 2;
	cred_ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (cred_ifd < 0) return;
	cred_wd_cfg = inotify_add_watch(cred_ifd, cred_p_cfg, CRED_DIR_EV);
	cred_wd_uci = inotify_add_watch(cred_ifd, cred_p_uci, CRED_DIR_EV);        /* absent until the first `uci set`: retried */
	FILE *f = fopen(fwenv, "re");
	int nenv = 0, bad = cred_wd_cfg < 0 || !f;
	char line[256];
	while (f && !bad && fgets(line, sizeof line, f)) {        /* "<device or file> <offset> <size> …" per copy, '#' comments */
		char *d = line; while (*d == ' ' || *d == '\t') d++;
		if (*d == '#' || *d == '\n' || !*d) continue;
		char *e = d; while (*e && *e != ' ' && *e != '\t' && *e != '\n') e++;
		*e = 0;
		if (inotify_add_watch(cred_ifd, d, IN_MODIFY | IN_CLOSE_WRITE) < 0) bad = 1; else nenv++;
	}
	if (f) fclose(f);
	if (bad || !nenv) { close(cred_ifd); cred_ifd = cred_wd_cfg = cred_wd_uci = -1; return; }   /* stays 2: every tick */
	cred_mode = 1;
}
/* Read again if a watched file was written since the last call. tick = 1 at the start of a snapshot (mode 2 reads then); 0 from
   pd_mask(), before every file is written — in mode 1 that costs one non-blocking read() of the inotify descriptor. */
static void cred_refresh(int tick)
{
	if (cred_mode == 2) { if (tick) cred_learn(0); return; }
	if (cred_mode != 1) return;
	int hit = 0;
	if (cred_wd_uci < 0 && tick && (cred_wd_uci = inotify_add_watch(cred_ifd, cred_p_uci, CRED_DIR_EV)) >= 0) hit = 1;
	char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
	ssize_t n;
	while (cred_mode == 1 && (n = read(cred_ifd, buf, sizeof buf)) > 0)
		for (char *p = buf; p + sizeof(struct inotify_event) <= buf + n; ) {
			const struct inotify_event *e = (const struct inotify_event *)(void *)p;
			p += sizeof *e + e->len;
			if (e->mask & IN_Q_OVERFLOW) { hit = 1; continue; }                 /* events were lost: read again */
			if (e->wd == cred_wd_cfg || e->wd == cred_wd_uci) {
				if (!(e->mask & IN_IGNORED)) { if (e->len && !strcmp(e->name, "gpon")) hit = 1; continue; }   /* only gpon */
				hit = 1;                                                        /* the directory went away */
				if (e->wd == cred_wd_uci) { cred_wd_uci = -1; continue; }
			} else {                                                            /* an env copy written */
				hit = 1;
				if (!(e->mask & IN_IGNORED)) continue;
			}
			cred_watch_stop(); cred_mode = 2; break;                            /* /etc/config or an env copy gone: every tick */
		}
	if (hit) cred_learn(0);
}
static void pd_learn_mac(const char *s)
{
	char h[13]; int n = 0, zero = 1, ff = 1;
	for (const char *p = s; *p && n < 13; p++) if (isxdigit((unsigned char)*p)) { h[n] = (char)tolower((unsigned char)*p); if (h[n] != '0') zero = 0; if (h[n] != 'f') ff = 0; n++; }
	if (n != 12 || zero || ff || npd_macs == (int)NELEM(pd_macs)) return;
	h[12] = 0;
	for (int i = 0; i < npd_macs; i++) if (!strcmp(pd_macs[i], h)) return;
	memcpy(pd_macs[npd_macs++], h, 13);
}
/* What the masks need to know about THIS unit, read once at start and kept in memory only (nothing here is written). */
static void pd_learn(void)
{
	struct sb t = { 0 };
	sb_cmd(&t, "uci -q show network 2>/dev/null");
	if (t.s) pd_learn_uci(t.s);
	free(t.s); t.s = NULL; t.n = t.cap = 0;
	sb_file(&t, "/proc/cmdline");
	if (t.s) pd_learn_cmdline(t.s);
	free(t.s);
	struct ifaddrs *ifa = NULL;
	if (!getifaddrs(&ifa)) {
		for (struct ifaddrs *i = ifa; i; i = i->ifa_next) {
			if (!i->ifa_addr || !i->ifa_name) continue;
			char role[48], key[40];
			if (i->ifa_addr->sa_family == AF_INET) {
				uint32_t v = ntohl(((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr.s_addr);
				if (nobody4(v)) continue;
				role_name(role, sizeof role, i->ifa_name, strlen(i->ifa_name), "ip");
				snprintf(key, sizeof key, "4%08x", v); pd_role(key, role);
			} else if (i->ifa_addr->sa_family == AF_INET6) {
				const unsigned char *a = ((struct sockaddr_in6 *)(void *)i->ifa_addr)->sin6_addr.s6_addr;
				int z = 1; for (int k = 0; k < 15; k++) if (a[k]) z = 0;
				if (z && a[15] <= 1) continue;
				role_name(role, sizeof role, i->ifa_name, strlen(i->ifa_name), (a[0] == 0xfe && (a[1] & 0xc0) == 0x80) ? "ll6" : "ip6");
				key[0] = '6'; for (int k = 0; k < 16; k++) snprintf(key + 1 + 2 * k, 3, "%02x", a[k]);
				pd_role(key, role);
			}
		}
		freeifaddrs(ifa);
	}
	DIR *d = opendir("/sys/class/net");
	struct dirent *de;
	while (d && (de = readdir(d))) {
		if (de->d_name[0] == '.') continue;
		char p[320], v[64]; snprintf(p, sizeof p, "/sys/class/net/%s/address", de->d_name); read_str(p, v, sizeof v);
		pd_learn_mac(v);
	}
	if (d) closedir(d);
	struct utsname u;
	if (!uname(&u)) snprintf(pd_host, sizeof pd_host, "%s", u.nodename);
}

/* ---- the passes. Each reads `in` and appends the rewritten text to `out`. */
static int word(int c) { return pw_isalnum((unsigned char)c) || c == '_'; }
/* A: `<marker>…=value` / `<marker>…: value` (the sb_redacted() shape, with the value ending at its closing quote), plus the
      host-name field of an ip= argument and a dnsmasq-dhcp client name */
/* nmarks = how many of marks[] (1: `loid` only — cred_mask, both modes; all: pd_mask without consent, + the ip= host name) */
/* the end of a masking pass: the rest of the input after the last replacement. A pass that replaced nothing wrote nothing — then
   it only says so (pass_nohit) and the caller keeps its input (pass_take): the copy of the whole text it used to make is skipped */
static int pass_nohit;
static int pass_len_known;   /* the text passed to the passes is known to hold no NUL inside its length (pass_take) */
static void pass_end(struct sb *out, const char *in, const char *flush)
{
	if (flush == in && !out->n) { pass_nohit = 1; return; }
	sb_puts(out, flush);
}
static void pass_marks_n(struct sb *out, const char *in, size_t nmarks)
{
	static const char *const marks[] = { "loid", "duid", "hostname", "username", "vendor_sn", "default.serial_no" };
	static const char *const ph[]    = { "<loid>", "<duid>", "<hostname>", "<username>", "<vendor-sn>", "<vendor-sn>" };
	const char *p = in, *flush = in;
	if (nmarks > NELEM(marks)) nmarks = NELEM(marks);
	while (*p) {
		/* ip=<client>:<server>:<gw>:<netmask>:<HOSTNAME>:… — the fifth field */
		if (nmarks > 1 && *p == 'i' && !strncmp(p, "ip=", 3) && (p == in || p[-1] == ' ' || p[-1] == '"' || p[-1] == '\'')) {
			const char *f = p + 3; int k = 0;
			while (*f && *f != ' ' && *f != '"' && *f != '\n' && k < 4) { if (*f == ':') k++; f++; }
			if (k == 4) {
				const char *e = f; while (*e && *e != ':' && *e != ' ' && *e != '"' && *e != '\n') e++;
				if (e > f) { sb_add(out, flush, (size_t)(f - flush)); sb_puts(out, "<hostname>"); flush = p = e; continue; }
			}
		}
		{ int c = pw_lc((unsigned char)*p);
		  if (c != 'l' && (nmarks == 1 || (c != 'd' && c != 'h' && c != 'u' && c != 'v'))) { p++; continue; } }
		int hit = -1; const char *v = NULL;
		for (size_t m = 0; m < nmarks && hit < 0; m++) {            /* no word boundary: omci_loid=, dhcp_default_duid= */
			if (pw_lc((unsigned char)p[0]) != marks[m][0] || pw_lc((unsigned char)p[1]) != marks[m][1]) continue;
			size_t ml = strlen(marks[m]);
			if (strncasecmp(p, marks[m], ml)) continue;
			const char *q = p + ml;
			while (*q && (isalnum((unsigned char)*q) || *q == '_' || *q == '[' || *q == ']')) q++;
			if (*q != '=' && *q != ':') continue;
			q++;
			while (*q == ' ') q++;
			if (!*q || *q == '\n' || *q == ',') continue;
			hit = (int)m; v = q;
		}
		if (hit < 0) { p++; continue; }
		char quote = (*v == '"' || *v == '\'') ? *v : 0;
		const char *vs = quote ? v + 1 : v, *e = vs;
		if (quote) while (*e && *e != quote && *e != '\n') e++;
		else while (*e && *e != ' ' && *e != ',' && *e != '\n' && *e != '"' && *e != '\'') e++;
		if (e == vs) { p = v; continue; }
		sb_add(out, flush, (size_t)(vs - flush)); sb_puts(out, ph[hit]);
		flush = p = e;
	}
	pass_end(out, in, flush);
}
static void pass_marks(struct sb *out, const char *in) { pass_marks_n(out, in, (size_t)-1); }
static void pass_loid(struct sb *out, const char *in) { pass_marks_n(out, in, 1); }
static int ishex(int c) { return pw_ishex((unsigned char)c); }
static int issep(int c) { return c == ':' || c == '-'; }
/* is there a two-hex GROUP ending just before `p` (p[-1] a separator)? then `p` is inside a longer sequence */
static int group_before(const char *in, const char *p)
{
	return p - in >= 3 && issep(p[-1]) && ishex(p[-2]) && ishex(p[-3]) && (p - in == 3 || !isalnum((unsigned char)p[-4]));
}
static void pass_unit_macs(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (npd_macs && *p) {
		if (!ishex(*p)) { p++; continue; }
		const char *e = p; while (ishex(*e)) e++;                 /* the whole hex run: p[-1] is not hex (or p == in) */
		if (e - p == 12)
			for (int i = 0; i < npd_macs; i++)
				if (!strncasecmp(p, pd_macs[i], 12)) { sb_add(out, flush, (size_t)(p + 6 - flush)); sb_puts(out, "xxxxxx"); flush = e; break; }
		p = e;
	}
	pass_end(out, in, flush);
}
/* B: MACs */
static void pass_mac(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (*p) {
		if (ishex(p[0]) && ishex(p[1]) && issep(p[2]) && (p == in || (!isalnum((unsigned char)p[-1]) && !group_before(in, p)))) {
			char sep = p[2]; int ok = 1, zero = 1, ff = 1;
			for (int g = 0; g < 6 && ok; g++) {
				const char *q = p + 3 * g;
				if (!ishex(q[0]) || !ishex(q[1]) || (g < 5 && q[2] != sep)) ok = 0;
				else { if (q[0] != '0' || q[1] != '0') zero = 0; if (tolower((unsigned char)q[0]) != 'f' || tolower((unsigned char)q[1]) != 'f') ff = 0; }
			}
			const char *e = p + 17;
			if (ok && (isalnum((unsigned char)*e) || (issep(*e) && ishex(e[1]) && ishex(e[2]) && !isalnum((unsigned char)e[3])))) ok = 0;
			if (ok && !zero && !ff) {
				sb_add(out, flush, (size_t)(p - flush)); sb_add(out, p, 9);
				sb_printf(out, "xx%cxx%cxx", sep, sep);
				flush = p = e;
				/* dnsmasq-dhcp: "DHCPACK(br-lan) <ip> <mac> <client name>" — the name is the last word of the line */
				const char *ls = p; while (ls > in && ls[-1] != '\n') ls--;
				if (*p == ' ' && p[1] && p[1] != '\n') {
					const char *le = strchr(p, '\n'); if (!le) le = p + strlen(p);
					if (memmem(ls, (size_t)(p - ls), "dnsmasq-dhcp", 12) && !memchr(p + 1, ' ', (size_t)(le - p - 1))) {
						sb_puts(out, " <client-name>"); flush = p = le;
					}
				}
				continue;
			}
			while (ishex(*p) || issep(*p)) p++;       /* never retry inside the same run */
			continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* replace every case-insensitive occurrence of `needle` (hex boundaries if `bounded`), keeping its first `keep` characters */
static void pass_literal(struct sb *out, const char *in, const char *needle, size_t keep, const char *repl, int bounded)
{
	size_t nl = strlen(needle);
	const char *p = in, *flush = in;
	if (!nl) { pass_end(out, in, in); return; }
	int c0 = pw_lc((unsigned char)needle[0]);
	while (*p) {
		if (pw_lc((unsigned char)*p) == c0 && !strncasecmp(p, needle, nl) && (!bounded || ((p == in || !ishex(p[-1])) && !ishex(p[nl])))) {
			sb_add(out, flush, (size_t)(p + keep - flush)); sb_puts(out, repl);
			flush = p = p + nl; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* C: GPON serial numbers, 4 letters + 8 hex, bounded by non-alphanumerics */
static void pass_serial(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (*p) {
		if (!isupper((unsigned char)*p)) { p++; continue; }
		int ok = (p == in || !isalnum((unsigned char)p[-1]));
		for (int i = 0; ok && i < 4; i++) if (!isupper((unsigned char)p[i])) ok = 0;
		for (int i = 4; ok && i < 12; i++) if (!ishex(p[i])) ok = 0;
		if (ok && !isalnum((unsigned char)p[12])) {
			sb_add(out, flush, (size_t)(p + 4 - flush)); sb_puts(out, "********");
			flush = p = p + 12; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* D: IPv6 — a run of hex/':'/'.' with at least two ':' that inet_pton accepts (trailing ':' or '.' trimmed) */
static void pass_ip6(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (*p) {
		if ((ishex(*p) || *p == ':') && (p == in || !(word(p[-1]) || p[-1] == ':' || p[-1] == '.'))) {
			const char *e = p; int colons = 0;
			while (ishex(*e) || *e == ':' || *e == '.') { if (*e == ':') colons++; e++; }
			if (colons >= 2 && !word(*e)) {
				size_t n = (size_t)(e - p); char key[40]; int nb = 0, got = 0;
				while (n > 0) {
					if (!key6(p, n, key, &nb)) { got = 1; break; }
					if (p[n - 1] == ':' || p[n - 1] == '.') n--; else break;
				}
				if (got && !nb) { sb_add(out, flush, (size_t)(p - flush)); sb_puts(out, pd_ph(key, 1)); flush = p + n; }
			}
			p = e; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* a dotted quad right after "version"/"ver" (any case, then ' ', ':' or '=') is a version number, not an address; so is the
   one glued to "gpon-", the vendor's boot loader numbering ("U-Boot 2015.04-lantiq-gpon-1.3.6.1") */
static int version_before(const char *in, const char *p)
{
	if (p - in >= 5 && !strncmp(p - 5, "gpon-", 5)) return 1;
	const char *q = p;
	while (q > in && (q[-1] == ' ' || q[-1] == ':' || q[-1] == '=')) q--;
	const char *w = q; while (w > in && isalpha((unsigned char)w[-1])) w--;
	size_t n = (size_t)(q - w);
	return (n >= 7 && !strncasecmp(q - 7, "version", 7)) || (n == 3 && !strncasecmp(w, "ver", 3));
}
/* E: IPv4 */
static void pass_ip4(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (*p) {
		if (isdigit((unsigned char)*p) && (p == in || !(word(p[-1]) || p[-1] == '.'))) {
			const char *e = p; while (isdigit((unsigned char)*e) || *e == '.') e++;
			uint32_t v; size_t l = parse4(p, &v);
			if (l && (p + l == e || (p + l == e - 1 && e[-1] == '.')) && !nobody4(v) && !version_before(in, p)) {
				char key[40]; snprintf(key, sizeof key, "4%08x", v);
				sb_add(out, flush, (size_t)(p - flush)); sb_puts(out, pd_ph(key, 0));
				flush = p + l;
			}
			p = e; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* a node name that is a maker's or the product's own word names nobody, and masking it everywhere would blank the report's own
   vocabulary ("Nokia G-010S-A" became "<hostname> G-010S-A" on a unit its owner had named Nokia) */
static int host_is_product_word(const char *h)
{
	static const char *const w[] = { "OpenWrt", "(none)", "Nokia", "Alcatel", "Huawei", "Lantiq", "Falcon", "Zyxel", "Sercomm", "GPON",
	                                 "ONU", "ONT", "SFP", "PON", "Peter-Pon", "PeterPon", "router", "module", "stick" };
	for (size_t i = 0; i < NELEM(w); i++) if (!strcasecmp(h, w[i])) return 1;
	return 0;
}
/* the node name in `uname -a` ("Linux <nodename> <release> …"), at a line start */
static void pass_uname(struct sb *out, const char *in)
{
	char pat[80];
	if (!pd_host[0] || host_is_product_word(pd_host)) { pass_end(out, in, in); return; }
	snprintf(pat, sizeof pat, "Linux %s ", pd_host);
	size_t pl = strlen(pat);
	const char *p = in, *flush = in;
	while (*p) {
		if ((p == in || p[-1] == '\n') && !strncmp(p, pat, pl)) {
			sb_add(out, flush, (size_t)(p + 6 - flush)); sb_puts(out, "<hostname> ");
			flush = p = p + pl; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* an SSH key's fingerprint as dropbear prints it at a login (`SHA256:` + up to 43 base64 characters) -> <ssh-key-N>, one number
   per key: a public key names its owner to anybody who has it (GitHub lists every account's). 64 hex digits are a file's
   checksum, not a key's */
static void pass_sshkey(struct sb *out, const char *in)
{
	const char *flush = in;
	for (const char *p = in; (p = strstr(p, "SHA256:")); ) {
		const char *v = p + 7, *e = v;
		while (pw_isalnum((unsigned char)*e) || *e == '+' || *e == '/') e++;
		size_t n = (size_t)(e - v);
		if (n < 8 || n > 43) { p = e; continue; }
		char key[40], ph[48]; snprintf(key, sizeof key, "k%.*s", (int)(n < 38 ? n : 38), v);
		int i = pm_key(key);
		if (i < 0) { snprintf(ph, sizeof ph, "<ssh-key-%d>", ++n_phssh); pm_add(key, ph); i = npm - 1; }
		if (*e == '=') e++;
		sb_add(out, flush, (size_t)(p - flush)); sb_puts(out, pm[i].ph);
		flush = p = e;
	}
	pass_end(out, in, flush);
}
/* the CREDENTIALS, in BOTH modes — a `loid=` value, the serial shape (vendor code kept), this unit's own serial digits
   (any case, e.g. inside the 16-hex form) and this unit's own LOID / LOID password / PLOAM password (cred_learn) */
/* a pass's start (pass_begin) and its result (pass_take): its output replaces `b`; a pass that replaced nothing leaves `b` as
   it is — as its output would have been: the text up to its first NUL (every pass reads `in` as a C string) */
static void pass_begin(struct sb *o, const struct sb *b)
{
	memset(o, 0, sizeof *o);
	sb_hint_for = o; sb_hint_n = b->n;
	pass_nohit = 0;
}
static void pass_take(struct sb *b, struct sb *o)
{
	sb_hint_for = NULL;
	/* (b is NUL-terminated at b->n: the length up to its first NUL is the first NUL inside b->n bytes, else b->n). Once looked
	   for, the answer holds until a pass replaces the text: the next pass that finds nothing does not look again */
	if (pass_nohit) {
		free(o->s);
		if (!pass_len_known) { const char *z = memchr(b->s, 0, b->n); if (z) b->n = (size_t)(z - b->s); pass_len_known = 1; }
		return;
	}
	if (!o->s) sb_grow(o, 0);                               /* (an empty text: "" as before) */
	free(b->s); *b = *o;
	pass_len_known = 0;
}
/* a GitHub token — the owner's login on ANOTHER service (gh_issue's device-flow token: write access to every
   public repository of the owner's account) — in any text: GitHub's token shape, a prefix gho_ / ghp_ / ghu_ / ghs_ / ghr_
   (OAuth, personal, user-to-server, server-to-server, refresh) then 30 or more of [A-Za-z0-9_], not inside a longer word. The
   logger never reads gh_issue's token file; this pass is for a token that reaches a log line or a command's output anyway */
static void pass_ghtoken(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (*p) {
		if (p[0] == 'g' && p[1] == 'h' && p[2] && strchr("opusr", p[2]) && p[3] == '_' && (p == in || !(isalnum((unsigned char)p[-1]) || p[-1] == '_'))) {
			const char *e = p + 4;
			while (isalnum((unsigned char)*e) || *e == '_') e++;
			if (e - (p + 4) >= 30) {
				sb_add(out, flush, (size_t)(p - flush)); sb_puts(out, "<credential>");
				flush = p = e; continue;
			}
		}
		p++;
	}
	pass_end(out, in, flush);
}
static int cred_word(const char *v)
{
	int al = 1, dg = 1;
	for (const char *p = v; *p; p++) { if (!isalpha((unsigned char)*p)) al = 0; if (!isdigit((unsigned char)*p)) dg = 0; }
	return *v && (al || dg);
}
/* the value at `p` (in `in`) is printed AS a credential: right after a credential's NAME — cred_name() (the status schema's rule)
   or a CK_VALUE variable, its last dotted component — then '=' or ':' (spaces and the name's closing quote around it) and an
   optional opening quote, or the name, spaces and an opening quote: `omci_lpwd=V`, `"omci_lpwd":"V"`, `Setting LOID Password: V.`,
   `fw_setenv omci_lpwd 'V'`. A bare "NAME V" is NOT a slot: "PLOAM password unchanged" names no value. */
/* the value at `p` is printed AS a value: after a NAME (its last dotted component: [*na, *ne), maybe empty) and '=' or ':'
   (spaces and the name's closing quote around it) and an optional opening quote, or in quotes. 0 = not a slot. */
static int slot_at(const char *in, const char *p, const char **na, const char **ne)
{
	const char *q = p;
	int quoted = q > in && (q[-1] == '\'' || q[-1] == '"');
	if (quoted) q--;
	while (q > in && q[-1] == ' ') q--;
	if (q > in && (q[-1] == '=' || q[-1] == ':')) {
		q--;
		while (q > in && q[-1] == ' ') q--;
		if (q > in && (q[-1] == '\'' || q[-1] == '"')) q--;
	} else if (!quoted) return 0;
	const char *e = q;
	while (q > in && (word(q[-1]) || q[-1] == '-' || q[-1] == '.')) q--;
	for (const char *r = q; r < e; r++) if (*r == '.') q = r + 1;
	*na = q; *ne = e;
	return 1;
}
static int cred_slot(const char *in, const char *p)
{
	const char *q, *e;
	return slot_at(in, p, &q, &e) && e > q && (cred_name(q, (size_t)(e - q)) || cred_key(q, (size_t)(e - q)) == CK_VALUE);
}
/* an identity value (not a credential: it may be named anything — omcid's `vendor=`, UCI's `vendor_id=`, a JSON
   member) is printed AS a value: any slot_at, a quoted one or one with a NAME */
static int value_slot(const char *in, const char *p)
{
	const char *q, *e;
	return slot_at(in, p, &q, &e) && (e > q || p[-1] == '\'' || p[-1] == '"');
}
/* a word-shaped learned value (cred_word): masked as a whole token (not inside a longer word or number) where `slot` says it is
   printed as one — a credential's (cred_slot) or an identity value's (value_slot) */
static void pass_slot(struct sb *out, const char *in, const char *v, const char *repl, int (*slot)(const char *, const char *))
{
	size_t n = strlen(v);
	const char *p = in, *flush = in;
	int c0 = pw_lc((unsigned char)v[0]);
	while (*p) {
		if (pw_lc((unsigned char)*p) == c0 && !strncasecmp(p, v, n) && (p == in || !word(p[-1])) && !word(p[n]) && slot(in, p)) {
			sb_add(out, flush, (size_t)(p - flush)); sb_puts(out, repl);
			flush = p = p + n; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
/* one learned value through its pass: everywhere (pass_literal), or in a slot only when it has ordinary text's shape */
static void pass_learned(struct sb *out, const char *in, const struct credv *c)
{
	const char *repl = c->ph[0] ? c->ph : "<credential>";
	if (!c->bytes && cred_word(c->v)) pass_slot(out, in, c->v, repl, c->ph[0] ? value_slot : cred_slot);
	else pass_literal(out, in, c->v, 0, repl, 0);
}
/* a learned value SPELLED otherwise than its bytes — JSON's escapes, the identity grammar's \xHH / \0, or
   both — masked where it stands: each stretch of text around a backslash (SPELL_WIN each side: a credential of 103 bytes written
   \\xHH in a JSON string is 515) is decoded by dview() in the three ways, and a hit maps back to the source span it was decoded
   from; a span with no backslash is the plain passes' (their shape rules stay theirs). values = also the identity values (the
   placeholder theirs; pd_mask, no consent). A stretch is at most SPELL_MAXW bytes: a longer one (a text dense with backslashes)
   is decoded in windows that overlap by SPELL_WIN, so every spelling lies whole in one window and the views stay small */
struct spell { size_t a, b; const char *repl; };
static int spell_cmp(const void *x, const void *y)
{
	const struct spell *p = x, *q = y;
	return p->a < q->a ? -1 : p->a > q->a;
}
static void pass_spelled(struct sb *out, const char *in, int values)
{
	size_t n = strlen(in), w0, we; struct spell *sp = NULL; int ns = 0, cs = 0;
	for (size_t i = 0; i < n; i = we) {
		const char *bs = memchr(in + i, '\\', n - i);
		if (!bs) break;
		size_t b = (size_t)(bs - in);
		w0 = b > SPELL_WIN ? b - SPELL_WIN : 0; we = b + SPELL_WIN < n ? b + SPELL_WIN : n;
		int capped = 0;
		for (size_t k = b + 1; k < we; k++) if (in[k] == '\\') we = k + SPELL_WIN < n ? k + SPELL_WIN : n;
		if (we - w0 > SPELL_MAXW) { we = w0 + SPELL_MAXW; capped = 1; }
		for (int mode = DV_JSON; mode <= (DV_JSON | DV_IDENT); mode++) {
			struct sb v = { 0 }; size_t *pos = NULL;
			dview(in + w0, we - w0, mode, &v, &pos);
			for (int c = 0; v.s && c < ncred_val + ncred_ser; c++) {
				const char *nd = c < ncred_val ? cred_val[c].v : cred_ser[c - ncred_val];
				const char *repl = c < ncred_val && cred_val[c].ph[0] ? cred_val[c].ph : "<credential>";
				if (c < ncred_val && cred_val[c].ph[0] && !values) continue;      /* an identity value: pd_mask's, no consent */
				size_t l = strlen(nd);
				for (size_t k = 0; l && k + l <= v.n; k++) {
					if (pw_lc((unsigned char)v.s[k]) != pw_lc((unsigned char)nd[0]) || strncasecmp(v.s + k, nd, l)) continue;
					size_t a = w0 + pos[k], e = w0 + pos[k + l];
					if (!memchr(in + a, '\\', e - a)) continue;
					if (ns == cs) {
						cs = cs ? cs * 2 : 8; sp = xrealloc(sp, sizeof *sp * (size_t)cs);
					}
					sp[ns].a = a; sp[ns].b = e; sp[ns].repl = repl; ns++;
				}
			}
			free(v.s); free(pos);
		}
		if (capped) we -= SPELL_WIN;                        /* the next window starts SPELL_WIN back: a spelling cut here is whole there */
	}
	if (ns) qsort(sp, (size_t)ns, sizeof *sp, spell_cmp);
	size_t flush = 0;
	for (int k = 0; k < ns; k++) {
		if (sp[k].b <= flush) continue;                     /* inside a span already masked */
		size_t a = sp[k].a > flush ? sp[k].a : flush, e = sp[k].b;
		for (int q = k + 1; q < ns && sp[q].a < e; q++) if (sp[q].b > e) e = sp[q].b;   /* overlapping spans: one */
		sb_add(out, in + flush, a - flush); sb_puts(out, sp[k].repl);
		flush = e;
	}
	free(sp);
	pass_end(out, in, in + flush);
}
/* the custom profiles' names (pname_learn) as whole tokens: u_… bounded by no letter, digit or '_' on either side */
static int pname_pos(const char *in, const char *p)
{
	if (p - in >= 5 && !strncmp(p - 5, "gpon.", 5)) return 1;
	const char *q = p; int sep = 0;
	while (q > in && sep < 3 && strchr(" '\"=:(", q[-1])) { q--; sep++; }
	if (!sep) return 0;
	static const char *const W[] = { "custom profile", "persona", "names" };
	for (size_t k = 0; k < NELEM(W); k++) {
		size_t wl = strlen(W[k]);
		if ((size_t)(q - in) >= wl && !strncasecmp(q - wl, W[k], wl) && (q - in == (ptrdiff_t)wl || !word(q[-(ptrdiff_t)wl - 1]))) return 1;
	}
	return 0;
}
static void pass_pnames(struct sb *out, const char *in)
{
	const char *p = in, *flush = in;
	while (*p) {
		if (p[0] == 'u' && p[1] == '_' && (p == in || !word(p[-1]))) {
			const char *q = p; while (word(*q)) q++;
			if (q - p > 2 && (pname_known(p, (size_t)(q - p)) || pname_pos(in, p))) { sb_add(out, flush, (size_t)(p - flush)); sb_puts(out, "<profile.name>"); flush = p = q; continue; }
			p = q; continue;
		}
		p++;
	}
	pass_end(out, in, flush);
}
static int report_learned;
static void report_learn_need(void)
{
	if (report_learned) return;
	report_learned = 1;                                   /* (first: cred_learn's own tests come back here) */
	cred_learn(0);
	if (!O.personal) pd_learn();
}
static void pass_hexcred(struct sb *out, const char *in)
{
	size_t n = strlen(in), i = 0, a, e, flush = 0;
	while (hex_next(in, n, &i, &a, &e)) { sb_add(out, in + flush, a - flush); sb_puts(out, "<credential>"); flush = e; }
	pass_end(out, in, in + flush);
}
static void cred_mask(struct sb *b)
{
	pass_len_known = 0;                                     /* a new text (pd_mask's passes go on with this one) */
	report_learn_need();
	for (int i = 0; i < 3 + ncred_ser + ncred_val; i++) {
		if (i >= 3 + ncred_ser && cred_val[i - 3 - ncred_ser].ph[0]) continue;   /* an identity value: pd_mask's, no consent */
		struct sb o;
		pass_begin(&o, b);
		if (i == 0) pass_loid(&o, b->s);
		else if (i == 1) pass_serial(&o, b->s);
		else if (i == 2) pass_ghtoken(&o, b->s);
		else if (i < 3 + ncred_ser) pass_literal(&o, b->s, cred_ser[i - 3], 0, "********", 0);
		else pass_learned(&o, b->s, &cred_val[i - 3 - ncred_ser]);
		pass_take(b, &o);
	}
	struct sb o;                                            /* the credentials in another spelling */
	pass_begin(&o, b);
	pass_spelled(&o, b->s, 0);
	pass_take(b, &o);
	pass_begin(&o, b);                                      /* ... and in a hex spelling of their bytes */
	pass_hexcred(&o, b->s);
	pass_take(b, &o);
}
/* Mask `b` in place: the credentials always (cred_mask), the personal data when the user has not consented. */
static void pd_mask(struct sb *b)
{
	if (!b->s) return;
	cred_refresh(0);                                    /* a credential written since the last file: learn it first */
	cred_mask(b);
	mem_service(0);                                     /* the masks of a big text (a change pass) take seconds on the unit */
	if (O.personal) return;
	olt_learn();                                        /* the OLT's identity as omcid.json has it now */
	for (int i = 0; i < ncred_val; i++) {               /* the identity values (struct credv), longest first */
		if (!cred_val[i].ph[0]) continue;
		struct sb o;
		pass_begin(&o, b);
		pass_learned(&o, b->s, &cred_val[i]);
		pass_take(b, &o);
	}
	{   /* the identity values in another spelling of their bytes; the custom profiles' names as whole tokens */
		struct sb o;
		pass_begin(&o, b); pass_spelled(&o, b->s, 1); pass_take(b, &o);
		pass_begin(&o, b); pass_pnames(&o, b->s); pass_take(b, &o);
	}
	void (*const pass[])(struct sb *, const char *) = { pass_sshkey, pass_marks, pass_mac, pass_ip6, pass_ip4, pass_uname, pass_unit_macs };
	for (size_t i = 0; i < NELEM(pass) + 1; i++) {
		struct sb o;
		pass_begin(&o, b);
		if (i == NELEM(pass)) {                           /* the unit's node name anywhere (a ubus/JSON document has no `Linux `) */
			if (pd_host[0] && !host_is_product_word(pd_host) && strlen(pd_host) >= 3) pass_literal(&o, b->s, pd_host, 0, "<hostname>", 1);
			else pass_end(&o, b->s, b->s);
		} else pass[i](&o, b->s);
		pass_take(b, &o);
		mem_service(0);
	}
}

/* ------------------------------------------------------------------ kernel log (/dev/kmsg) and syslog (logd's stream) */
static int kmsg_fd = -1; static long dmesg_total;
static const char *kmsg_path = "/dev/kmsg";                 /* (the selftest: a file of its own) */
static void dmesg_delta(struct sb *b)
{
	struct sb body = { 0 }; long n = 0, lost = 0;
	if (kmsg_fd < 0) kmsg_fd = open(kmsg_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (kmsg_fd < 0) { sb_puts(b, "== dmesg UNAVAILABLE (/dev/kmsg)\n"); return; }
	char rec[8192];
	for (;;) {
		ssize_t r = read(kmsg_fd, rec, sizeof rec - 1);
		if (r < 0 && errno == EPIPE) { lost++; continue; }   /* the ring overwrote records we had not read */
		if (r <= 0) break;
		rec[r] = 0;
		/* "<prio>,<seq>,<usec>,<flags>;<text>\n" (+ " KEY=value" dictionary lines, skipped) */
		char *semi = strchr(rec, ';'); if (!semi) continue;
		unsigned long long us = 0; int f = 0;
		for (char *q = rec; q < semi; q++) if (*q == ',') { f++; if (f == 2) us = strtoull(q + 1, NULL, 10); }
		char *text = semi + 1, *nl = strchr(text, '\n'); if (nl) *nl = 0;
		sb_printf(&body, "[%5llu.%06llu] ", us / 1000000, us % 1000000);
		sb_logline(&body, text); sb_puts(&body, "\n");
		n++;
	}
	dmesg_total += n;
	if (lost) sb_printf(b, "== dmesg WRAPPED (%ld read(s) hit overwritten records) — some lines are missing\n", lost);
	sb_printf(b, "== dmesg total=%ld new=%ld\n", dmesg_total, n);
	if (body.n) sb_add(b, body.s, body.n);
	free(body.s);
}
static int run_spawn_err;                                   /* errno of the last start that failed, 0 when it started (run_capture) */
#ifdef PW_SELFTEST
static void st_fd_audit(char *const argv[]);                  /* (the selftest: every descriptor close-on-exec at each start) */
#endif
/* argv[0] a path; `out` becomes the child's stdout. The child's pid, or -1 with errno set (nothing was started). */
static pid_t pw_spawn(char *const argv[], int out)
{
#ifdef PW_SELFTEST
	st_fd_audit(argv);
#endif
	const char *const envp[] = { pw_child_path(), PW_CHILD_BG, NULL };
	const struct proc_io io = { PROC_NULL, out, PROC_NULL };
	const struct proc_opt opt = { .setsid = true };
	int r = proc_spawn((const char *const *)argv, envp, &io, &opt);
	if (r < 0) { errno = -r; return -1; }
	return (pid_t)r;
}
static long lr_total; static struct sb lr_partial;
static int lr_fd = -1; static struct sb lr_raw;            /* logd's stream (blobs) and the bytes of an incomplete one */
#define LR_RETRY_MS 10000                                    /* logd gone: asked again for this long before `follower ended` */
static int lr_retry_ms = LR_RETRY_MS;                        /* (the selftest shortens it) */
static struct timespec lr_lost;                              /* when logd's stream ended (tv_sec 0: it has not) */
/* logread's facility / priority names: musl's <syslog.h> tables (SYSLOG_NAMES), in their order (the FIRST match names a code) */
static const struct { const char *n; int v; } LD_PRIO[] = {
	{ "alert", 1 }, { "crit", 2 }, { "debug", 7 }, { "emerg", 0 }, { "err", 3 }, { "error", 3 }, { "info", 6 }, { "none", 0x10 },
	{ "notice", 5 }, { "panic", 0 }, { "warn", 4 }, { "warning", 4 } };
static const struct { const char *n; int v; } LD_FAC[] = {
	{ "auth", 4 << 3 }, { "authpriv", 10 << 3 }, { "cron", 9 << 3 }, { "daemon", 3 << 3 }, { "ftp", 11 << 3 }, { "kern", 0 },
	{ "lpr", 6 << 3 }, { "mail", 2 << 3 }, { "mark", 24 << 3 }, { "news", 7 << 3 }, { "security", 4 << 3 }, { "syslog", 5 << 3 },
	{ "user", 1 << 3 }, { "uucp", 8 << 3 }, { "local0", 16 << 3 }, { "local1", 17 << 3 }, { "local2", 18 << 3 },
	{ "local3", 19 << 3 }, { "local4", 20 << 3 }, { "local5", 21 << 3 }, { "local6", 22 << 3 }, { "local7", 23 << 3 } };
static uint32_t ld_be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
/* One message as logd writes it (`a`: its blob, a.len bytes = the header's length) -> logread's line for it, appended to b; 0,
   or 1 where logread prints nothing (a field missing or of another type; ctime() refusing the time). blobmsg_parse's rules,
   libubox blobmsg.c: attributes in order, each checked (blobmsg_check_attr_len: the length, the name's NUL, the type's size)
   and the walk STOPS at the first bad one, keeping what it found; a field is the FIRST attribute with its name AND type. */
static int logd_line(struct sb *b, const unsigned char *a, size_t alen)
{
	enum { L_MSG, L_ID, L_PRIO, L_SRC, L_TIME, L_N };
	static const struct { const char *name; int type; } pol[L_N] = { { "msg", 3 }, { "id", 5 }, { "priority", 5 }, { "source", 5 },
	                                                                  { "time", 4 } };
	static const unsigned char tlen[9] = { 0, 0, 0, 1, 8, 4, 2, 1, 8 };   /* per blobmsg type: STRING min 1, INTn exact, DOUBLE min 8 */
	const unsigned char *tb[L_N] = { 0 };
	size_t rem = alen - 4;
	const unsigned char *pos = a + 4;
	while (rem >= 4) {
		uint32_t il = ld_be32(pos);
		size_t raw = il & 0x00ffffffu, pad = (raw + 3) & ~(size_t)3;
		if (pad > rem || pad < 4) break;
		if (raw < 4 || raw > rem) break;                           /* blobmsg_check_attr_len */
		int ext = !!(il & 0x80000000u), id = (int)((il >> 24) & 0x7f);
		size_t blen = raw - 4, hl = 0, nl = 0;
		if (ext) {
			if (blen < 2) break;
			nl = (size_t)pos[4] << 8 | pos[5];
			hl = (2 + nl + 1 + 3) & ~(size_t)3;
			if (blen < hl || pos[6 + nl] != 0) break;
		}
		if (id > 8) break;
		if (id != 1 && id != 2) {                                  /* ARRAY / TABLE: no type check */
			const unsigned char *d = pos + 4 + hl;
			size_t dl = blen - hl;
			if (id >= 4 && id <= 7 ? dl != tlen[id] : dl < tlen[id]) break;
			if (id == 3 && d[dl - 1] != 0) break;
		}
		if (ext)
			for (int i = 0; i < L_N; i++)
				if (pol[i].type == id && strlen(pol[i].name) == nl && !tb[i] && !strcmp(pol[i].name, (const char *)pos + 6)) tb[i] = pos;
		rem -= pad;
		pos += pad;
	}
	for (int i = 0; i < L_N; i++) if (!tb[i]) return 1;
	#define LD_DATA(x) ((x) + 4 + (((size_t)(x)[4] << 8 | (x)[5]) + 3 + 3) / 4 * 4)
	uint32_t p = ld_be32(LD_DATA(tb[L_PRIO]));
	const unsigned char *td = LD_DATA(tb[L_TIME]);
	uint64_t ms = (uint64_t)ld_be32(td) << 32 | ld_be32(td + 4);
	time_t t = (time_t)(ms / 1000);
	char *c = ctime(&t);
	if (!c) return 1;                                                /* (logread would have crashed on it) */
	char cs[64]; snprintf(cs, sizeof cs, "%s", c); if (*cs) cs[strlen(cs) - 1] = 0;
	const char *fac = "<unknown>", *pri = "<unknown>";
	int fv = (int)((p & 0x3f8) >> 3) << 3, pv = (int)(p & 7);
	for (size_t i = 0; i < NELEM(LD_FAC); i++) if (LD_FAC[i].v == fv) { fac = LD_FAC[i].n; break; }
	for (size_t i = 0; i < NELEM(LD_PRIO); i++) if (LD_PRIO[i].v == pv) { pri = LD_PRIO[i].n; break; }
	char buf[1024 + 128];                                            /* logread's own buffer: LOG_LINE_SIZE + 128, cut there */
	snprintf(buf, sizeof buf, "%s %s%s.%s%s %s\n", cs, "", fac, pri, ld_be32(LD_DATA(tb[L_SRC])) ? "" : " kernel:",
	         (const char *)LD_DATA(tb[L_MSG]));
	#undef LD_DATA
	sb_puts(b, buf);
	return 0;
}
/* the complete blobs in lr_raw -> lines in lr_partial (an incomplete one waits for its rest); -1 = the stream cannot be framed */
static int logd_drain(void)
{
	size_t used = 0;
	while (lr_raw.n - used >= 4) {
		size_t raw = ld_be32((const unsigned char *)lr_raw.s + used) & 0x00ffffffu;
		if (raw < 4) return -1;                                      /* (logd never writes one; logread would spin on it) */
		if (lr_raw.n - used < raw) break;
		logd_line(&lr_partial, (const unsigned char *)lr_raw.s + used, raw);
		used += raw;
	}
	if (used) { memmove(lr_raw.s, lr_raw.s + used, lr_raw.n - used); lr_raw.n -= used; }
	return 0;
}
static void logd_got_fd(struct ubus_request *req, int fd) { *(int *)req->priv = fd; }
#define LOGD_SYNC_MS 4000                                    /* connect + lookup + the invoke's own 2 s */
#define UB_RETICK_MS 100
static struct ubus_context *volatile ub_ctx;
static volatile sig_atomic_t ub_alarm;
static struct sigaction ub_old_sa;
static void ub_on_alarm(int sig)
{
	(void)sig;
	ub_alarm = 1;
	struct ubus_context *c = ub_ctx;
	if (c) c->sock.eof = true;
}
/* the bound on (ms from now, then every UB_RETICK_MS) and ubusd's connection made under it (path NULL: libubus's default) */
static struct ubus_context *ub_begin(const char *path, int ms)
{
	struct sigaction sa = { .sa_handler = ub_on_alarm };
	sigemptyset(&sa.sa_mask);                                /* no SA_RESTART: a blocking read returns EINTR */
	sigaction(SIGALRM, &sa, &ub_old_sa);
	ub_alarm = 0;
	struct itimerval on = { { UB_RETICK_MS / 1000, (UB_RETICK_MS % 1000) * 1000 }, { ms / 1000, (ms % 1000) * 1000 } };
	setitimer(ITIMER_REAL, &on, NULL);
	struct ubus_context *ctx = ubus_connect(path);
	ub_ctx = ctx;
	if (ctx && ub_alarm) ctx->sock.eof = true;               /* it fired before the handler could see the context */
	return ctx;
}
/* the bound off, the connection closed */
static void ub_end(struct ubus_context *ctx)
{
	struct itimerval off; memset(&off, 0, sizeof off);
	setitimer(ITIMER_REAL, &off, NULL);
	ub_ctx = NULL;
	sigaction(SIGALRM, &ub_old_sa, NULL);
	if (ctx) ubus_free(ctx);
}
/* ask logd for its stream (as logread -f -l 100000 does): the pipe's read end, or -1 (no ubusd, no `log` object, no answer within
   LOGD_SYNC_MS — a silent ubusd included) */
static int logd_open(void)
{
	struct ubus_context *ctx = ub_begin(NULL, LOGD_SYNC_MS);
	uint32_t id; int fd = -1;
	if (ctx && !ub_alarm && !ubus_lookup_id(ctx, "log", &id) && !ub_alarm) {
		struct blob_buf bb; memset(&bb, 0, sizeof bb);
		blob_buf_init(&bb, 0);
		blobmsg_add_u8(&bb, "stream", 1);
		blobmsg_add_u8(&bb, "oneshot", 0);
		blobmsg_add_u32(&bb, "lines", 100000);
		struct ubus_request req;
		if (!ubus_invoke_async(ctx, id, "read", bb.head, &req)) {
			req.fd_cb = logd_got_fd; req.priv = &fd;
			ubus_complete_request(ctx, &req, 2000);
		}
		blob_buf_free(&bb);
	}
	ub_end(ctx);
	if (fd >= 0) { fcntl(fd, F_SETFL, O_NONBLOCK); fcntl(fd, F_SETFD, FD_CLOEXEC); }
	return fd;
}
/* what is readable now from logd's stream: its blobs through lr_raw, their lines into lr_partial; 1 = the stream ended (or cannot
   be framed), 0 = nothing more now */
static int lr_pump(void)
{
	char buf[8192]; ssize_t r;
	while ((r = read(lr_fd, buf, sizeof buf)) > 0) sb_add(&lr_raw, buf, (size_t)r);
	int e = errno, end = r == 0 || (r < 0 && e != EAGAIN && e != EINTR);   /* (before the drain: ctime() sets errno) */
	if (logd_drain()) return 1;
	return end;
}
static void logread_delta(struct sb *b)
{
	static int first = 1;
	int eof = 0;
	if (lr_fd < 0) {
		lr_fd = logd_open();
		lr_raw.n = 0;
		if (lr_fd >= 0) lr_lost.tv_sec = 0;
		else if (lr_lost.tv_sec && ms_since(&lr_lost) >= lr_retry_ms) { lr_lost.tv_sec = 0; eof = 1; }   /* the window passed */
	}
	if (!eof && lr_fd < 0 && !lr_lost.tv_sec) { sb_puts(b, "== logread UNAVAILABLE\n"); return; }
	/* The FIRST read waits for the backlog `lines: 100000` asks for (up to 2 s for it to start, then until the stream has been
	   quiet for 200 ms); later reads take only what is already there and never block. */
	for (int waited = 0; !eof && lr_fd >= 0;) {
		if (lr_pump()) { eof = 1; break; }
		if (!first) break;
		struct pollfd pf[2] = { { lr_fd, POLLIN, 0 }, { yield_ifd, POLLIN, 0 } };   /* + the memory door */
		int t = lr_partial.n ? 200 : 2000 - waited, np = pw_daemon && yield_ifd >= 0 ? 2 : 1;
		int pr = t > 0 ? poll(pf, (nfds_t)np, mem_due_ms(t)) : 0;
		if (pw_daemon) mem_service(np == 2 && pr > 0 && (pf[1].revents & POLLIN));
		if (t <= 0 || pr <= 0 || !pf[0].revents) { if (pr > 0 && !pf[0].revents) { waited += 50; continue; } break; }
		waited += 50;
	}
	first = 0;
	if (eof && lr_fd >= 0) {                           /* logd's stream ended (logd restarted): follow the new one — at once, */
		close(lr_fd); lr_raw.n = 0;                     /* else at the next ticks, for LR_RETRY_MS, in silence */
		eof = 0;
		if ((lr_fd = logd_open()) >= 0) { if (lr_pump()) eof = 1; }
		else clock_gettime(CLOCK_MONOTONIC, &lr_lost);
	}
	long n = 0; size_t used = 0;
	struct sb body = { 0 };
	for (size_t i = 0; i < lr_partial.n; i++)
		if (lr_partial.s[i] == '\n') {
			lr_partial.s[i] = 0;
			sb_logline(&body, lr_partial.s + used); sb_puts(&body, "\n"); used = i + 1; n++;
		}
	if (used) { memmove(lr_partial.s, lr_partial.s + used, lr_partial.n - used); lr_partial.n -= used; lr_partial.s[lr_partial.n] = 0; }
	lr_total += n;
	sb_printf(b, "== logread total=%ld new=%ld\n", lr_total, n);
	if (body.n) sb_add(b, body.s, body.n);
	free(body.s);
	if (eof) {                                          /* logd's stream ended and the window passed: follow again */
		if (lr_fd >= 0) { close(lr_fd); lr_fd = -1; }
		lr_raw.n = 0;
		sb_puts(b, "== logread follower ended — restarting it (the next delta starts with the full backlog)\n");
	}
}

#define PW_CPU_MAX 16
struct cpus { int n; unsigned long long all[8]; int id[PW_CPU_MAX]; unsigned long long per[PW_CPU_MAX][8]; };
struct pst { int pid; unsigned long long ticks, cticks; };
static struct pst *prev_ps; static int nprev_ps;
static struct cpus prev_cpus; static int have_prev_cpu;
static const char *proc_stat_path = "/proc/stat";            /* --selftest points it at a fixture */
/* the `cpu` and `cpuN` lines of /proc/stat's text (user nice system idle iowait irq softirq steal); a line of any other shape
   is ignored, and an aggregate line that does not parse leaves all[] zero (no interval: CPU% from the next tick on) */
static void parse_cpus(const char *text, struct cpus *c)
{
	memset(c, 0, sizeof *c);
	for (const char *l = text; l && *l; ) {
		const char *nl = strchr(l, '\n');
		size_t len = nl ? (size_t)(nl - l) : strlen(l);
		char line[256]; unsigned long long v[8]; int id;
		if (len < sizeof line && !strncmp(l, "cpu", 3)) {
			memcpy(line, l, len); line[len] = 0;
			if (line[3] == ' ' && sscanf(line + 3, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8)
				memcpy(c->all, v, sizeof v);
			else if (isdigit((unsigned char)line[3]) && c->n < PW_CPU_MAX
			         && sscanf(line + 3, "%d %llu %llu %llu %llu %llu %llu %llu %llu", &id, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 9) {
				c->id[c->n] = id; memcpy(c->per[c->n], v, sizeof v); c->n++;
			}
		}
		l = nl ? nl + 1 : NULL;
	}
}
static void read_cpus(struct cpus *c)
{
	struct sb t = { 0 };
	sb_file_max(&t, proc_stat_path, 16384);
	parse_cpus(t.s ? t.s : "", c);
	free(t.s);
}
/* busy / idle percent of one /proc/stat line over an interval; *dt = its jiffies. 0 = no interval (the total did not grow).
   idle = idle + iowait, clamped to the interval: the kernel's iowait can step BACKWARDS (Documentation/filesystems/proc.rst). */
static int cpu_busy(const unsigned long long now[8], const unsigned long long prev[8], unsigned long long *busy,
                    unsigned long long *idle, unsigned long long *dt)
{
	unsigned long long t = 0, p = 0;
	for (int i = 0; i < 8; i++) { t += now[i]; p += prev[i]; }
	if (t <= p) return 0;
	unsigned long long d = t - p, in = now[3] + now[4], ip = prev[3] + prev[4], di = in > ip ? in - ip : 0;
	if (di > d) di = d;
	*busy = (d - di) * 100 / d; *idle = di * 100 / d; if (dt) *dt = d;
	return 1;
}
/* a CPU set as the kernel's list format: `0`, `1`, `0-1`, `0,2-3`; empty (or a failed read) = `-` */
static void cpu_list(const cpu_set_t *s, char *out, size_t n)
{
	size_t o = 0;
	out[0] = 0;
	for (int i = 0; i < CPU_SETSIZE && o + 1 < n; i++) {
		if (!CPU_ISSET(i, s)) continue;
		int j = i;
		while (j + 1 < CPU_SETSIZE && CPU_ISSET(j + 1, s)) j++;
		int w = j == i ? snprintf(out + o, n - o, "%s%d", o ? "," : "", i) : snprintf(out + o, n - o, "%s%d-%d", o ? "," : "", i, j);
		if (w < 0 || (size_t)w >= n - o) { out[o] = 0; break; }
		o += (size_t)w; i = j;
	}
	if (!o) snprintf(out, n, "-");
}
struct prow { int pid; char comm[32]; char state; unsigned long long dt, cdt; long rss_kb; int rtprio, policy, last_cpu; char allowed[32]; int pinned; };
static int cmp_prow(const void *a, const void *b)
{
	const struct prow *x = a, *y = b;
	unsigned long long u = x->dt + x->cdt, v = y->dt + y->cdt;
	return (u < v) - (u > v);
}
static void emit_proc_table(struct sb *b)
{
	struct cpus cpu;
	unsigned long long dtot = 0, busy = 0, idle = 0;
	read_cpus(&cpu);
	int have = have_prev_cpu && cpu_busy(cpu.all, prev_cpus.all, &busy, &idle, &dtot);
	cpu_set_t every; CPU_ZERO(&every);                      /* the CPUs /proc/stat lists: "allowed on every CPU" */
	for (int i = 0; i < cpu.n; i++) if (cpu.id[i] >= 0 && cpu.id[i] < CPU_SETSIZE) CPU_SET(cpu.id[i], &every);
	struct prow *rows = NULL; int nrows = 0, caprows = 0;
	struct pst *cur = NULL; int ncur = 0;
	DIR *d = opendir("/proc");
	struct dirent *de;
	long pagekb = sysconf(_SC_PAGESIZE) / 1024;
	while (d && (de = readdir(d))) {
		if (!isdigit((unsigned char)de->d_name[0])) continue;
		char path[288], st[1024];
		snprintf(path, sizeof path, "/proc/%s/stat", de->d_name);
		int fd = open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
		ssize_t r = read(fd, st, sizeof st - 1); close(fd);
		if (r <= 0) continue;
		st[r] = 0;
		char *lp = strchr(st, '('), *rp = strrchr(st, ')'); if (!lp || !rp) continue;
		struct prow pr = { 0 };
		pr.pid = atoi(st);
		snprintf(pr.comm, sizeof pr.comm, "%.*s", (int)(rp - lp - 1), lp + 1);
		/* fields after ')': 3 state … 9 flags … 14 utime 15 stime 16 cutime 17 cstime … 24 rss … 39 processor 40 rt_priority
		   41 policy (fld[N-3]) */
		char *fld[64]; int nf = 0; char *save = NULL;
		for (char *t = strtok_r(rp + 2, " ", &save); t && nf < 64; t = strtok_r(NULL, " ", &save)) fld[nf++] = t;
		if (nf < 39) continue;
		pr.state = fld[0][0];
		unsigned long long ticks = strtoull(fld[11], NULL, 10) + strtoull(fld[12], NULL, 10);
		unsigned long long cticks = strtoull(fld[13], NULL, 10) + strtoull(fld[14], NULL, 10);
		pr.rss_kb = atol(fld[21]) * pagekb;
		/* stat's field 24 is get_mm_rss() — percpu_counter_read_positive(), APPROXIMATE on the SMP kernel
		   (omcid 2,096 kB there vs 3,616 kB exact); statm's resident is get_mm_counter_sum(), the exact sum (6.18
		   fs/proc/task_mmu.c task_statm). stat's value stays the fallback when statm cannot be read */
		snprintf(path, sizeof path, "/proc/%s/statm", de->d_name);
		if ((fd = open(path, O_RDONLY | O_CLOEXEC)) >= 0) {
			char sm[128];
			ssize_t n = read(fd, sm, sizeof sm - 1); close(fd);
			unsigned long size_pg, res_pg;
			if (n > 0 && (sm[n] = 0, sscanf(sm, "%lu %lu", &size_pg, &res_pg) == 2)) pr.rss_kb = (long)res_pg * pagekb;
		}
		pr.last_cpu = atoi(fld[36]); pr.rtprio = atoi(fld[37]); pr.policy = atoi(fld[38]);
		cpu_set_t aff; CPU_ZERO(&aff);
		if (sched_getaffinity(pr.pid, sizeof aff, &aff)) snprintf(pr.allowed, sizeof pr.allowed, "-");
		else {
			cpu_list(&aff, pr.allowed, sizeof pr.allowed);
			cpu_set_t both; CPU_AND(&both, &aff, &every);
			/* a kernel thread named `<name>/<cpu>` (ksoftirqd/0, migration/1, kworker/0:1, cpuhp/0) is per-CPU by design
			   and an `irq/…` thread is listed below with its own ALLOWED: neither is a `pinned` line */
			int kthread = (strtoul(fld[6], NULL, 10) & 0x00200000UL) != 0;     /* PF_KTHREAD */
			pr.pinned = cpu.n > 0 && !CPU_EQUAL(&both, &every) && !(kthread && strchr(pr.comm, '/'));
		}
		unsigned long long before = 0, cbefore = 0;
		int seen = 0;
		for (int i = 0; i < nprev_ps; i++) if (prev_ps[i].pid == pr.pid) { before = prev_ps[i].ticks; cbefore = prev_ps[i].cticks; seen = 1; break; }
		pr.dt = have && ticks >= before ? ticks - before : 0;
		/* a process the previous tick did not see: its children's time is not known to fall in the interval (a pid reused,
		   or a parent that reaped before it was first seen) — 0, never its whole history */
		pr.cdt = have && seen && cticks >= cbefore ? cticks - cbefore : 0;
		if (nrows == caprows) { caprows = caprows ? caprows * 2 : 128; rows = xrealloc(rows, sizeof *rows * (size_t)caprows); cur = xrealloc(cur, sizeof *cur * (size_t)caprows); }
		rows[nrows++] = pr;
		cur[ncur].pid = pr.pid; cur[ncur].ticks = ticks; cur[ncur].cticks = cticks; ncur++;
	}
	if (d) closedir(d);
	qsort(rows, (size_t)nrows, sizeof *rows, cmp_prow);
	if (have) sb_printf(b, "===== top (pon_watch native: CPU over the last slow interval) =====\ncpu busy=%llu%% idle=%llu%% processes=%d cpus=%d\n",
	                    busy, idle, nrows, cpu.n);
	else sb_printf(b, "===== top (pon_watch native: first slow tick — CPU%% from the next one on) =====\nprocesses=%d cpus=%d\n", nrows, cpu.n);
	for (int i = 0; have && i < cpu.n; i++)
		for (int k = 0; k < prev_cpus.n; k++) {
			unsigned long long pb, pi;
			if (prev_cpus.id[k] != cpu.id[i]) continue;
			if (cpu_busy(cpu.per[i], prev_cpus.per[k], &pb, &pi, NULL)) sb_printf(b, "percpu cpu=%d busy=%llu%% idle=%llu%%\n", cpu.id[i], pb, pi);
			else sb_printf(b, "percpu cpu=%d no-interval\n", cpu.id[i]);
			break;
		}
	sb_printf(b, "# CPU%% = a share of all %d CPU(s) together (one saturated CPU of 2 reads 50%%) · CHILD%% = its children that ended in the interval, same scale · LAST = the CPU it last ran on · ALLOWED = the CPUs it may run on\n",
	          cpu.n);
	sb_puts(b, "  PID  CPU% CHILD%  RSS_KB S LAST ALLOWED COMM\n");
	for (int i = 0; i < nrows && i < 25; i++)
		sb_printf(b, "%5d %5.1f %6.1f %7ld %c %4d %7s %s\n", rows[i].pid, dtot ? rows[i].dt * 100.0 / (double)dtot : 0.0,
		          dtot ? rows[i].cdt * 100.0 / (double)dtot : 0.0, rows[i].rss_kb, rows[i].state, rows[i].last_cpu, rows[i].allowed,
		          rows[i].comm);
	/* every process the scheduler may not run on every CPU — the GPON island's pins and anything else bound */
	for (int i = 0; i < nrows; i++)
		if (rows[i].pinned) sb_printf(b, "pinned %d allowed=%s last=%d %s\n", rows[i].pid, rows[i].allowed, rows[i].last_cpu, rows[i].comm);
	sb_puts(b, "===== irq threads: pid comm rtprio policy last allowed =====\n");
	for (int i = 0; i < nrows; i++)
		if (!strncmp(rows[i].comm, "irq/", 4))
			sb_printf(b, "%d %s rtprio=%d policy=%d last=%d allowed=%s\n", rows[i].pid, rows[i].comm, rows[i].rtprio, rows[i].policy,
			          rows[i].last_cpu, rows[i].allowed);
	free(prev_ps); prev_ps = cur; nprev_ps = ncur;
	prev_cpus = cpu; have_prev_cpu = cpu.all[0] || cpu.all[2] || cpu.all[3];
	free(rows);
}

/* ------------------------------------------------------------------ files */
static int write_file(const char *path, const char *data, size_t n)
{
	char tmp[512]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) return -1;
	size_t off = 0;
	while (off < n) { ssize_t w = write(fd, data + off, n - off); if (w <= 0) { close(fd); unlink(tmp); return -1; } off += (size_t)w; }
	close(fd);
	return rename(tmp, path);
}
static void utc_now(char *out, size_t n, const char *fmt) { time_t t = time(NULL); struct tm tm; gmtime_r(&t, &tm); strftime(out, n, fmt, &tm); }
/* the uptime /proc/uptime shows — the boot clock (suspend included) cut to hundredths of a second — read from the clock itself:
   a tick asks for it several times, and the file costs an open, a parse and a close each time. One division of the whole
   hundredths gives the same double the file's "S.CC" parses to. 0 when the clock cannot be read, as when the file could not. */
static double uptime_s(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_BOOTTIME, &t)) return 0;
	return (double)((long long)t.tv_sec * 100 + t.tv_nsec / 10000000) / 100.0;
}
static void read_str(const char *path, char *out, size_t n)
{
	out[0] = 0; FILE *f = fopen(path, "re"); if (!f) return;
	if (fgets(out, (int)n, f)) out[strcspn(out, "\n")] = 0;
	fclose(f);
}

static const unsigned CRED_WHOLE[] = { 65530, 148, 250, 65296, 65317, 65323, 65349 };
static int cred_whole(unsigned cls) { for (size_t i = 0; i < NELEM(CRED_WHOLE); i++) if (CRED_WHOLE[i] == cls) return 1; return 0; }
/* 1 = blank attribute `num` (G.988 numbering, 1-based) of ME `cls`; ext = the message was extended (its layouts not walked) */
static int cred_attr(unsigned cls, unsigned num, int ext)
{
	if (cred_whole(cls)) return 1;
	if (cls == 256) return ext || num == 3 || num == 10 || num == 11 || num > 13;
	if (cls == 247) return ext || num == 10;
	if (cls == 6) return ext || num == 3 || num > 14;     /* the circuit pack's serial number (the GTC serial) */
	return 0;
}
static int name_has(const char *n, size_t len, const char *const *pat, size_t np)
{
	for (size_t k = 0; k < np; k++) {
		size_t pl = strlen(pat[k]); int c0 = pw_lc((unsigned char)pat[k][0]);
		for (size_t i = 0; i + pl <= len; i++) if (pw_lc((unsigned char)n[i]) == c0 && !strncasecmp(n + i, pat[k], pl)) return 1;
	}
	return 0;
}
static int cred_name(const char *n, size_t len)
{
	static const char *const pat[] = { "loid", "passw", "pwd", "goi", "secret", "frame", "payload", "psk",
	                                 "private_key", "preshared" };
	return name_has(n, len, pat, NELEM(pat));
}
static const struct { unsigned cls; const char *mask; } ME_STRUCT[] = {
	{ 2, "" },             /* ONU data: MIB data sync */
	{ 5, "4,5" },          /* cardholder: expected / actual equipment id (identity strings) */
	{ 6, "3,4,9" },
	{ 7, "1,5,6" },        /* software image: version, product code, image hash (committed/active/valid kept) */
	{ 11, "" }, { 83, "" }, { 264, "" },                           /* PPTP Ethernet / LCT UNI, UNI-G */
	{ 329, "3" },
	{ 24, "" }, { 89, "" }, { 267, "" }, { 276, "" }, { 312, "" }, { 334, "" }, { 341, "" }, { 425, "" },  /* PM counters */
	{ 51, "" }, { 52, "" }, { 321, "" }, { 322, "" },              /* bridge (port) PM, Ethernet frame PM DS / US */
	{ 272, "" }, { 273, "" }, { 274, "" }, { 297, "" },            /* GAL Ethernet profile, threshold data 1/2, port map */
	{ 45, "" },            /* MAC bridge service profile */
	{ 46, "1,3" },
	{ 47, "10" },          /* MAC bridge port config data: TP type / pointer KEPT; the port MAC address masked */
	{ 48, "1" },           /* MAC bridge port designation data: the designated root (holds a MAC) */
	{ 49, "*" }, { 50, "*" },  /* MAC bridge port filter table / bridge table: learned and filtered MACs */
	{ 79, "" },            /* MAC bridge port filter preassign table (ethertype classes) */
	{ 84, "" }, { 130, "" }, { 171, "" },                          /* VLAN tagging filter, 802.1p mapper, extended VLAN */
	{ 78, "" },
	{ 133, "" }, { 136, "" }, { 160, "" }, { 336, "" },            /* power shedding, TCP/UDP config, equipment ext, dyn power */
	{ 158, "2,3" },        /* ONU remote debug: command and reply tables (free text) */
	{ 256, "2" },
	{ 257, "1,3" },        /* ONU2-G: equipment id, vendor product code */
	{ 262, "" }, { 263, "" }, { 266, "" }, { 268, "" },            /* T-CONT (alloc id), ANI-G, GEM IW TP, GEM port CTP */
	{ 277, "" }, { 278, "" }, { 280, "" },                         /* priority queue, traffic scheduler, traffic descriptor */
	{ 281, "9-" },         /* multicast GEM IW TP: its multicast address tables */
	{ 309, "11" },
	{ 310, "" },           /* multicast subscriber config */
	{ 311, "5-" },         /* multicast subscriber monitor: the active group lists (client addresses) */
	{ 65529, "1" },        /* "Capability" (omcid's name): the operator id masked, the rest kept */
	{ 131, "2-" },
};
/* 1 = mask attribute `num` of class `cls` without consent (an unlisted class: always) */
static int struct_masked(unsigned cls, unsigned num)
{
	for (size_t i = 0; i < NELEM(ME_STRUCT); i++) {
		if (ME_STRUCT[i].cls != cls) continue;
		const char *m = ME_STRUCT[i].mask;
		if (!strcmp(m, "*")) return 1;
		for (const char *p = m; *p; ) {
			char *e; unsigned long v = strtoul(p, &e, 10);
			if (e == p) return 1;                        /* a malformed row masks (fail closed) */
			if (*e == '-') { if (num >= v) return 1; e++; } else if (num == v) return 1;
			p = *e == ',' ? e + 1 : e;
		}
		return 0;
	}
	return 1;
}
static int cred_attr_name(const char *n, size_t len)
{
	static const char *const pat[] = { "passw", "pwd", "loid", "secret", "psk" };
	return name_has(n, len, pat, NELEM(pat));
}
static int hex_run32(const char *s, size_t n)
{
	size_t run = 0;
	for (size_t i = 0; i < n; i++) { if (isxdigit((unsigned char)s[i])) { if (++run >= 32) return 1; } else run = 0; }
	return 0;
}

/* ---- JSON: re-serialise a document with every credential value blanked. Compact output (whitespace outside strings is
   dropped); returns 0 and fills `o`, or -1 when the text is not one well-formed JSON value (the caller stores a note). */
struct jbk { const char *s; size_t n; int err, depth; long blanked; struct sb *o; int hexok; };
enum { HEXOK_DIAG = 1, HEXOK_PERSONAL = 2, HEXOK_VALUE = 4 };
static size_t jb_ws(struct jbk *j, size_t i) { while (i < j->n && (j->s[i] == ' ' || j->s[i] == '\t' || j->s[i] == '\n' || j->s[i] == '\r')) i++; return i; }
static size_t jb_str_end(struct jbk *j, size_t i)             /* i at '"' -> index after the closing quote */
{
	for (i++; i < j->n; i++) {
		if (j->s[i] == '\\') { i++; continue; }
		if (j->s[i] == '"') return i + 1;
		if ((unsigned char)j->s[i] < 0x20) break;
	}
	j->err = 1; return j->n;
}
static const char *const JB_KEEP[] = { "secret", "name", "index", "attr", "class", "id", "field", "kind" };
/* a secret object's (a PLOAM Password / Encryption_Key row's) WHEN and HOW OFTEN are not the secret — kept in every mode,
   but only in a shape that cannot carry one: a number token, true, false or null; dir only as "ds" or "us". Anything else in
   these members is blanked like the rest of the object (fail closed). info and credential stay blanked: they hold the value. */
static const char *const JB_META[] = { "mono_ms", "last_ms", "count", "dir", "onu_id" };
static int jb_meta_ok(const char *kn, size_t kl, const char *v, size_t vl)
{
	int meta = 0;
	for (size_t q = 0; q < NELEM(JB_META); q++) if (strlen(JB_META[q]) == kl && !strncmp(kn, JB_META[q], kl)) meta = 1;
	if (!meta || !vl) return 0;
	if (kl == 3 && !strncmp(kn, "dir", 3)) return vl == 4 && (!strncmp(v, "\"ds\"", 4) || !strncmp(v, "\"us\"", 4));
	if ((vl == 4 && (!strncmp(v, "true", 4) || !strncmp(v, "null", 4))) || (vl == 5 && !strncmp(v, "false", 5))) return 1;
	for (size_t i = 0; i < vl; i++)
		if (!(isdigit((unsigned char)v[i]) || ((v[i] == '-' || v[i] == '+' || v[i] == '.' || v[i] == 'e' || v[i] == 'E') && i))
		    && !(i == 0 && v[i] == '-')) return 0;
	return isdigit((unsigned char)v[vl - 1]);
}
static size_t jb_val(struct jbk *j, size_t i, int emit, int blank, int nohex);
static void jb_blank_out(struct jbk *j, size_t a, size_t b)
{
	if (b - a == 4 && !strncmp(j->s + a, "null", 4)) { sb_puts(j->o, "null"); return; }
	sb_puts(j->o, "\"<blanked>\""); j->blanked++;
}
static size_t jb_val(struct jbk *j, size_t i, int emit, int blank, int nohex)
{
	i = jb_ws(j, i);
	if (i >= j->n || j->err) { j->err = 1; return j->n; }
	if (++j->depth > 64) { j->err = 1; return j->n; }
	size_t a = i;
	char c = j->s[i];
	if (c == '{') {
		struct { size_t ka, kb, va, vb; } *m = NULL; size_t nm = 0, cap = 0; int secret = 0;
		i = jb_ws(j, i + 1);
		if (i < j->n && j->s[i] == '}') i++;
		else for (;;) {
			i = jb_ws(j, i);
			if (i >= j->n || j->s[i] != '"') { j->err = 1; break; }
			size_t ka = i, kb = jb_str_end(j, i);
			i = jb_ws(j, kb);
			if (j->err || i >= j->n || j->s[i] != ':') { j->err = 1; break; }
			size_t va = jb_ws(j, i + 1), vb = jb_val(j, va, 0, 0, 0);
			if (j->err) break;
			if (nm == cap) { cap = cap ? cap * 2 : 16; void *t = realloc(m, sizeof *m * cap); if (!t) { j->err = 1; break; } m = t; }
			m[nm].ka = ka; m[nm].kb = kb; m[nm].va = va; m[nm].vb = vb; nm++;
			if (kb - ka == 8 && !strncmp(j->s + ka, "\"secret\"", 8) && vb - va == 4 && !strncmp(j->s + va, "true", 4)) secret = 1;
			i = jb_ws(j, vb);
			if (i < j->n && j->s[i] == ',') { i++; continue; }
			if (i < j->n && j->s[i] == '}') { i++; break; }
			j->err = 1; break;
		}
		if (emit && !j->err) {
			int cls_kept = 0, cls_num = 0;          /* hexok: this object's "class" member (the last one, as a parser reads it) */
			for (size_t k = 0; j->hexok && k < nm; k++)
				if (m[k].kb - m[k].ka == 7 && !strncmp(j->s + m[k].ka, "\"class\"", 7)) {
					size_t vl = m[k].vb - m[k].va;
					cls_kept = ((j->hexok & HEXOK_DIAG) && vl == 12 && !strncmp(j->s + m[k].va, "\"diagnostic\"", 12)) ||
					           ((j->hexok & HEXOK_PERSONAL) && vl == 10 && !strncmp(j->s + m[k].va, "\"personal\"", 10));
					cls_num = vl > 0 && isdigit((unsigned char)j->s[m[k].va]);
				}
			sb_puts(j->o, "{");
			for (size_t k = 0; k < nm; k++) {
				const char *kn = j->s + m[k].ka + 1; size_t kl = m[k].kb - m[k].ka - 2;
				int keep = 0;
				for (size_t q = 0; q < NELEM(JB_KEEP); q++) if (strlen(JB_KEEP[q]) == kl && !strncmp(kn, JB_KEEP[q], kl)) keep = 1;
				size_t vl = m[k].vb - m[k].va;
				int is_flag = kl == 6 && !strncmp(kn, "secret", 6) &&
				              ((vl == 4 && !strncmp(j->s + m[k].va, "true", 4)) || (vl == 5 && !strncmp(j->s + m[k].va, "false", 5)));
				if (secret && !keep) keep = jb_meta_ok(kn, kl, j->s + m[k].va, vl);
				int b2 = blank || (secret && !keep) || (!is_flag && cred_name(kn, kl));
				if (!b2 && kl == 5 && (!strncmp(kn, "label", 5) || !strncmp(kn, "value", 5)) && vl >= 2 && j->s[m[k].va] == '"' &&
				    cred_in_any(j->s + m[k].va + 1, vl - 2)) b2 = 1;   /* (in any spelling of its bytes) */
				int nh = (j->hexok & (HEXOK_DIAG | HEXOK_PERSONAL | HEXOK_VALUE)) && ((cls_kept && !secret && ((kl == 3 && !strncmp(kn, "raw", 3)) || (kl == 4 && !strncmp(kn, "rows", 4))))
				                      || (cls_kept && !secret && (j->hexok & HEXOK_VALUE) &&
				                          ((kl == 5 && !strncmp(kn, "value", 5)) || (kl == 3 && !strncmp(kn, "hex", 3))))
				                      || (cls_num && kl == 6 && !strncmp(kn, "alarms", 6)));
				if (k) sb_puts(j->o, ",");
				sb_add(j->o, j->s + m[k].ka, m[k].kb - m[k].ka); sb_puts(j->o, ":");
				jb_val(j, m[k].va, 1, b2, nh);
			}
			sb_puts(j->o, "}");
		}
		free(m);
	} else if (c == '[') {
		if (emit) sb_puts(j->o, "[");
		i = jb_ws(j, i + 1);
		if (i < j->n && j->s[i] == ']') i++;
		else for (int first = 1;; first = 0) {
			if (emit && !first) sb_puts(j->o, ",");
			i = jb_val(j, i, emit, blank, nohex);
			if (j->err) break;
			i = jb_ws(j, i);
			if (i < j->n && j->s[i] == ',') { i++; continue; }
			if (i < j->n && j->s[i] == ']') { i++; break; }
			j->err = 1; break;
		}
		if (emit) sb_puts(j->o, "]");
	} else if (c == '"') {
		i = jb_str_end(j, i);
		/* a hex run spelling a learned credential's bytes is blanked in EVERY string, an exempted one too */
		/* ... and (the re-attack, P2) a learned credential in ANY string, in any spelling of its bytes (cred_in_any_tok) */
		if (emit && !j->err) { if (blank || (!nohex && hex_run32(j->s + a + 1, i - a - 2)) || hex_runs_cred_any(j->s + a + 1, i - a - 2) ||
		                           cred_in_any_tok(j->s + a + 1, i - a - 2)) jb_blank_out(j, a, i); else sb_add(j->o, j->s + a, i - a); }
	} else {
		while (i < j->n && (isalnum((unsigned char)j->s[i]) || j->s[i] == '-' || j->s[i] == '+' || j->s[i] == '.')) i++;
		if (i == a) j->err = 1;
		else if (!(isdigit((unsigned char)c) || c == '-' || (i - a == 4 && !strncmp(j->s + a, "true", 4)) ||
		           (i - a == 5 && !strncmp(j->s + a, "false", 5)) || (i - a == 4 && !strncmp(j->s + a, "null", 4)))) j->err = 1;
		if (emit && !j->err) { if (blank) jb_blank_out(j, a, i); else sb_add(j->o, j->s + a, i - a); }
	}
	j->depth--;
	return i;
}
static int json_blank_x(const char *s, size_t n, struct sb *o, long *blanked, int hexok)
{
	struct jbk j = { s, n, 0, 0, 0, o, hexok };
	size_t e = jb_val(&j, 0, 1, 0, 0);
	if (!j.err && jb_ws(&j, e) != n) j.err = 1;
	if (blanked) *blanked = j.blanked;
	return j.err ? -1 : 0;
}
static int json_blank(const char *s, size_t n, struct sb *o, long *blanked) { return json_blank_x(s, n, o, blanked, 0); }

struct ot_ctx { int known; unsigned cls; int ext, secret; };
#define OT_SECRET " [secret]"      /* omci_trace's credential token: "a line holding one is tagged [secret] at its end";
                                      a tagged header = the message holds one */
static int struct_all_kept(unsigned cls)                       /* ME_STRUCT lists the class and masks none of its attributes */
{
	for (unsigned n = 1; n <= 16; n++) if (struct_masked(cls, n) || cred_attr(cls, n, 0)) return 0;
	return 1;
}
/* may a `[hex: …]` line's message (h = its hex, up to the closing ']') leave in this mode? (the rule above) */
static int ot_hex_ok(const char *h)
{
	unsigned char b[2048]; size_t n = 0;
	for (; isxdigit((unsigned char)h[0]) && isxdigit((unsigned char)h[1]) && n < sizeof b; h += 2) {
		char t[3] = { h[0], h[1], 0 };
		b[n++] = (unsigned char)strtoul(t, NULL, 16);
	}
	if (*h != ']' || n < 8 || (b[3] != 0x0a && b[3] != 0x0b)) return 0;        /* not one whole OMCI message's hex */
	unsigned act = b[2] & 0x1fu, ar = b[2] & 0x40u, ak = b[2] & 0x20u, cls = (unsigned)b[4] << 8 | b[5], ext = b[3] == 0x0b;
	size_t c0 = ext ? 10 : 8;
	static const unsigned NOVAL_AR = 1u << 6 | 1u << 9 | 1u << 11 | 1u << 12 | 1u << 13 | 1u << 14 | 1u << 15 | 1u << 25 | 1u << 26 | 1u << 28;
	static const unsigned NOVAL_AK = 1u << 4 | 1u << 6 | 1u << 8 | 1u << 15 | 1u << 18 | 1u << 24 | 1u << 25 | 1u << 29;
	if ((ar && !ak && ((NOVAL_AR >> act) & 1u)) || (ak && !ar && ((NOVAL_AK >> act) & 1u))) return 1;   /* no value in it */
	/* a MIB upload next answer carries ANOTHER ME's values — the uploaded class (bytes 8-9), its mask (12-13),
	   its values from 14 — so it is judged by THAT class, as the header line's context is (" uploads ME N"); before, the header's
	   class 2 (ONU data, every attribute structure) let an uploaded IP host's MAC and addresses through. Extended: not walked */
	if (ak && !ar && act == 14) {
		if (ext || n < 14) return 0;
		unsigned ucls = (unsigned)b[8] << 8 | b[9], umask = (unsigned)b[12] << 8 | b[13];
		if (cred_whole(ucls) || ucls == 256 || ucls == 247 || ucls == 6) return 0;
		if (O.personal || struct_all_kept(ucls) || !umask) return 1;          /* consent, all structure, no value */
		for (unsigned a = 1; a <= 16; a++)
			if ((umask >> (16 - a)) & 1u && (struct_masked(ucls, a) || cred_attr(ucls, a, 0))) return 0;
		return 1;
	}
	if (cred_whole(cls) || cls == 256 || cls == 247 || cls == 6) return 0;    /* a class that holds credentials: never its values */
	if (O.personal) return 1;
	if (struct_all_kept(cls)) return 1;                                       /* every attribute of it is structure */
	size_t mo = (ar && !ak && (act == 8 || act == 29)) || (!ar && !ak && act == 17) ? c0 : (ak && !ar && act == 9) ? c0 + 1 : 0;
	if (!mo || n < mo + 2) return 0;                                          /* values without a mask naming them: fail closed */
	unsigned mask = (unsigned)b[mo] << 8 | b[mo + 1];
	if (!mask) return 0;
	for (unsigned a = 1; a <= 16; a++)
		if ((mask >> (16 - a)) & 1u && (struct_masked(cls, a) || cred_attr(cls, a, (int)ext))) return 0;
	return 1;
}
static int ot_filter_line(struct ot_ctx *c, const char *l, struct sb *out)
{
	if (l[0] == '#') {                                       /* omci_trace's first line, a message header */
		c->known = 0; c->cls = 0; c->ext = 0; c->secret = strstr(l, OT_SECRET) != NULL;
		const char *p = strstr(l, " class "), *u = strstr(l, " uploads ME ");
		if (u) p = u + 5;                                      /* " uploads ME " is 12 characters, " class " 7 */
		if (p && isdigit((unsigned char)p[7])) { c->cls = (unsigned)strtoul(p + 7, NULL, 10); c->known = 1; }
		c->ext = strstr(l, " [extended]") != NULL;
		sb_redacted(out, l); sb_puts(out, "\n");
		return 0;
	}
	if (!strncmp(l, "      attr ", 11) && isdigit((unsigned char)l[11])) {
		if (!c->known) return 2;
		unsigned num = (unsigned)strtoul(l + 11, NULL, 10);
		const char *eq = strstr(l, " = "), *co = strstr(l, ": ");
		const char *cut = eq && (!co || eq < co) ? eq : co;
		size_t nl = cut ? (size_t)(cut - l) : 11 + strspn(l + 11, "0123456789");   /* no ` = `: keep `attr N` only */
		size_t namel = cut ? (size_t)(cut - (l + 11)) : strlen(l + 11);
		/* a ` [secret]` attribute line; the recorder's list; a password-named attribute; and in a message whose HEADER is
		   tagged, every attribute of a class the list does not know (a vendor ME: fail closed). In a tagged ONU-G or circuit
		   pack message the list decides (vendor id / version stay readable, as the recorder kept them). */
		if (strstr(l, OT_SECRET) || cred_attr(c->cls, num, c->ext) || cred_attr_name(l + 11, namel) ||
		    (c->secret && c->cls != 256 && c->cls != 6)) {
			sb_add(out, l, nl); sb_puts(out, " = [blanked by pon_watch: credential]\n");
			return 1;
		}
		if (!O.personal && struct_masked(c->cls, num)) {
			sb_add(out, l, nl); sb_puts(out, " = [masked: personal, no consent]\n");
			return 3;
		}
		sb_redacted(out, l); sb_puts(out, "\n");
		return 0;
	}
	if (!strncmp(l, "      [hex: ", 12)) {                /* a message's bytes (omci_trace --hex: the refused log) */
		if (!c->known || c->secret || strstr(l, OT_SECRET) || !ot_hex_ok(l + 12)) return 4;
		sb_redacted(out, l); sb_puts(out, "\n");
		return 0;
	}
	if (!O.personal || !c->known || c->secret || strstr(l, OT_SECRET) || cred_whole(c->cls) || c->cls == 256) return 2;   /* fail closed */
	sb_redacted(out, l); sb_puts(out, "\n");
	return 0;
}

static int env_image_name(const char *n, size_t len)
{
	return (len == 14 && !strncmp(n, "sfp_a0_low_128", 14)) || (len == 11 && !strncmp(n, "sfp_a2_info", 11)) ||
	       (len == 12 && !strncmp(n, "sfp_snapshot", 12));
}
/* the unquoted items of a `uci show` value (uci_items), each its own copy */
struct kvi { char **it; int n, cap; };
static void kvi_add(const char *item, void *ctx)
{
	struct kvi *k = ctx;
	if (k->n == k->cap) {
		int nc = k->cap ? k->cap * 2 : 8; k->it = xrealloc(k->it, sizeof *k->it * (size_t)nc); k->cap = nc;
	}
	k->it[k->n++] = xstrdup(item);
}
static void kvi_free(struct kvi *k) { for (int i = 0; i < k->n; i++) free(k->it[i]); free(k->it); k->it = NULL; k->n = k->cap = 0; }
/* one item as `uci show` writes it: in quotes, a quote '\'' */
static void kv_quote(struct sb *b, const char *s)
{
	sb_puts(b, "'");
	for (const char *p = s; *p; p++) { if (*p == '\'') sb_puts(b, "'\\''"); else sb_add(b, p, 1); }
	sb_puts(b, "'");
}
/* gk_get_fn over the text being filtered: a related option's value as `uci show` printed it (its items joined by one blank) */
static const char *kv_text;
static const char *uci_get_rel(void *u, const char *key)
{
	static char ring[4][320]; static int r;
	(void)u;
	size_t kl = strlen(key);
	for (const char *l = kv_text; l && *l; ) {
		const char *nl = strchr(l, '\n'); size_t len = nl ? (size_t)(nl - l) : strlen(l);
		if (len > kl && !strncmp(l, key, kl) && l[kl] == '=') {
			char *line = xstrndup(l + kl + 1, len - kl - 1); struct kvi it = { 0 };
			uci_items(line, kvi_add, &it); free(line);
			char *o = ring[r++ & 3]; o[0] = 0;
			for (int i = 0; i < it.n; i++) { size_t ol = strlen(o); snprintf(o + ol, sizeof ring[0] - ol, "%s%s", i ? " " : "", it.it[i]); }
			kvi_free(&it);
			return o;
		}
		l = nl ? nl + 1 : NULL;
	}
	return NULL;
}
/* THE validator's verdict on each item: bad[i] = 1 where it refuses item i (a list: its items joined by one blank, as omcid reads
   the option — gk_check_items; a fault of the whole value, item NULL, refuses every item: fail closed; a scalar: gk_check). 0 =
   the option has a row (judged), -1 = no row (nothing judged) */
struct kvv { const char *base; const size_t *at; int n; char *bad; };
static int pdev_known;                                       /* persona_devices_learn: library.json's device list was read */
static void kvv_item(void *u, const char *item, size_t len, int verdict, const char *why)
{
	struct kvv *v = u;
	(void)len; (void)why;
	if (verdict == GK_OK) return;
	if (!item) { memset(v->bad, 1, (size_t)v->n); return; }
	size_t off = (size_t)(item - v->base);
	for (int i = v->n - 1; i >= 0; i--) if (off >= v->at[i]) { v->bad[i] = 1; return; }
}
static int kv_judge(const char *key, const struct kvi *it, char *bad)
{
	if (!gk_row(key)) return -1;
	struct sb j = { 0 }; size_t *at = xmalloc(sizeof *at * (size_t)(it->n + 1));
	sb_puts(&j, "");
	for (int i = 0; i < it->n; i++) { if (i) sb_puts(&j, " "); at[i] = j.n; sb_puts(&j, it->it[i]); }
	struct kvv v = { j.s, at, it->n, bad };
	int rc = gk_check_items(key, j.s, kvv_item, &v);
	if (rc == GK_UNKNOWN) {                                /* no list option: the value as a whole */
		char why[200];
		if (gk_check(key, j.s, uci_get_rel, NULL, why, sizeof why) != GK_OK) memset(bad, 1, (size_t)it->n);
	}
	if (!pdev_known && gk_row(key)->kind == GKF_PERSONA)
		for (int i = 0; i < it->n; i++) if (bad[i]) bad[i] = 2;
	free(j.s); free(at);
	return 0;
}
/* a custom profile's line, item by item (above): the key — its section's name by position —, then each item */
static void kv_profile(struct sb *b, const char *l, size_t kl, const char *val, long *blanked, long *refused, long *unjudged)
{
	const char *na, *ne, *opt; size_t ol; char key[128];
	profile_key(l, kl, &na, &ne, &opt, &ol);
	char nm[64];
	snprintf(nm, sizeof nm, "%.*s", (int)(ne - na < 63 ? ne - na : 63), na);
	int cred = cred_in_any(nm, strlen(nm));                /* a name holding a credential is the credential's, both modes */
	if (O.personal && !cred) sb_add(b, l, kl);
	else { sb_add(b, l, (size_t)(na - l)); sb_puts(b, cred ? "<credential>" : "<profile.name>"); sb_add(b, ne, (size_t)(l + kl - ne)); }
	sb_add(b, l + kl, 1);                                  /* the line's own '=' */
	if (!opt) { sb_puts(b, val); sb_puts(b, "\n"); return; }      /* the section's type line: gpon.u_NAME=profile */
	snprintf(key, sizeof key, "%.*s", (int)(kl < sizeof key - 1 ? kl : sizeof key - 1), l);
	int cls = profile_report(gk_row(key));
	struct kvi it = { 0 };
	uci_items(val, kvi_add, &it);
	char *bad = xcalloc((size_t)it.n + 1, 1);
	if (kv_judge(key, &it, bad) < 0) memset(bad, 0, (size_t)it.n + 1);   /* an option the registry lacks: personal (below) */
	for (int i = 0; i < it.n; i++) {
		const char *s = it.it[i]; size_t n = strlen(s);
		if (i) sb_puts(b, " ");
		if (cred_in_any(s, n) || hex_runs_cred_any(s, n)) { sb_puts(b, "'<blanked>'"); (*blanked)++; continue; }
		if (bad[i] == 1) { sb_puts(b, "'<refused>'"); (*refused)++; continue; }
		if (bad[i]) { sb_puts(b, "'<unjudged>'"); (*unjudged)++; continue; }
		if (!O.personal && cls == PC_PERS) { sb_printf(b, "'<profile.%.*s>'", (int)(ol > 30 ? 30 : ol), opt); continue; }
		const char *eq = strchr(s, '=');
		const struct profile_field *row = NULL;
		if (!O.personal && cls == PC_CELL && (!eq || !profile_cell_report(s, (size_t)(eq - s), &row))) {
			if (eq && row) sb_printf(b, "'%.*s=<%s>'", (int)(eq - s), s, row->id);
			else sb_puts(b, "'<profile.cell>'");
			continue;
		}
		kv_quote(b, s);
	}
	sb_puts(b, "\n");
	kvi_free(&it); free(bad);
}
/* 1 = the line `key`='value' holds text the owner typed as a name or a note — personal, whatever it says: descriptions, notes,
   a DHCP client's id, the names of leases, hosts, domains and firewall rules. A firewall zone's name, an empty value and the
   names OpenWrt ships stay: they are structure. */
static int owner_text(const char *key, const char *val)
{
	static const char *const any[] = { "description", "notes", "comment", "label", "clientid", "duid", "sendopts", "vendorid" };
	static const char *const dhcp[] = { "name", "cname", "target", "domain", "local", "address", "server", "tag" };
	static const char *const stock[] = { "'lan'", "'/lan/'", "'Allow-DHCP-Renew'", "'Allow-Ping'", "'Allow-IGMP'", "'Allow-DHCPv6'",
		"'Allow-MLD'", "'Allow-ICMPv6-Input'", "'Allow-ICMPv6-Forward'", "'Allow-IPSec-ESP'", "'Allow-ISAKMP'",
		"'Support-UDP-Traceroute'" };
	int is_dhcp = !strncmp(key, "dhcp.", 5), is_fw = !strncmp(key, "firewall.", 9), hit = 0;
	const char *o = strrchr(key, '.');
	if (!(is_dhcp || is_fw || !strncmp(key, "system.", 7) || !strncmp(key, "network.", 8)) || !strcmp(val, "''")) return 0;
	o++;
	for (size_t i = 0; i < NELEM(any); i++) hit |= !strcmp(o, any[i]);
	for (size_t i = 0; is_dhcp && i < NELEM(dhcp); i++) hit |= !strcmp(o, dhcp[i]);
	if (is_fw && !strcmp(o, "name")) {
		char sec[128]; snprintf(sec, sizeof sec, "%.*s", (int)(o - 1 - key), key);
		const char *type = uci_get_rel(NULL, sec);
		hit = !type || strcmp(type, "zone");
	}
	for (size_t i = 0; hit && i < NELEM(stock); i++) if (!strcmp(val, stock[i])) return 0;
	return hit;
}
static void cred_kv_filter(struct sb *b, const char *text)
{
	long blanked = 0, dropped = 0, refused = 0, unjudged = 0;
	kv_text = text;
	persona_devices_learn();                               /* GKF_PERSONA: the library omcid loaded */
	for (const char *l = text; l && *l; ) {
		const char *nl = strchr(l, '\n'); size_t len = nl ? (size_t)(nl - l) : strlen(l);
		const char *eq = memchr(l, '=', len);
		if (!len) { /* blank line */ }
		else if (!eq) dropped++;
		else {
			const char *nm = l; for (const char *q = l; q < eq; q++) if (*q == '.') nm = q + 1;
			const char *pa, *pe, *po; size_t pol, kl = (size_t)(eq - l);
			char *val = xstrndup(eq + 1, len - kl - 1), key[128];
			snprintf(key, sizeof key, "%.*s", (int)(kl < sizeof key - 1 ? kl : sizeof key - 1), l);
			struct kvi it = { 0 };
			if (cred_name(nm, (size_t)(eq - nm)) || env_image_name(nm, (size_t)(eq - nm)) || cred_key(nm, (size_t)(eq - nm)) == CK_VALUE) {
				sb_add(b, l, kl + 1); sb_puts(b, "<blanked>\n"); blanked++;
			} else if (profile_key(l, kl, &pa, &pe, &po, &pol)) {
				kv_profile(b, l, kl, val, &blanked, &refused, &unjudged);
			} else if (cred_in_any(eq + 1, len - kl - 1) || hex_runs_cred_any(eq + 1, len - kl - 1)) {
				sb_add(b, l, kl + 1); sb_puts(b, "<blanked>\n"); blanked++;
			} else if (!O.personal && owner_text(key, val)) {
				sb_add(b, l, kl + 1); sb_puts(b, "'<owner-text>'\n");
			} else if (gk_row(key) && (uci_items(val, kvi_add, &it), 1) && it.n) {
				char *bad = xcalloc((size_t)it.n + 1, 1); int any = 0;
				kv_judge(key, &it, bad);
				for (int i = 0; i < it.n; i++) any |= bad[i];
				if (any & 1) { sb_add(b, l, kl + 1); sb_puts(b, "<refused>\n"); refused++; }
				else if (any) { sb_add(b, l, kl + 1); sb_puts(b, "<unjudged>\n"); unjudged++; }
				else if (hex_run32(eq + 1, len - kl - 1)) { sb_add(b, l, kl + 1); sb_puts(b, "<blanked>\n"); blanked++; }
				else if (!O.personal && !strcmp(key, "gpon.onu.persona") && it.n == 1 && !strncmp(it.it[0], "u_", 2)) {
					sb_add(b, l, kl + 1); sb_puts(b, "'<profile.name>'\n");
				} else { sb_add(b, l, len); sb_puts(b, "\n"); }
				free(bad);
			} else if (hex_run32(eq + 1, len - kl - 1)) {
				sb_add(b, l, kl + 1); sb_puts(b, "<blanked>\n"); blanked++;
			} else { sb_add(b, l, len); sb_puts(b, "\n"); }
			kvi_free(&it); free(val);
		}
		l = nl ? nl + 1 : NULL;
	}
	kv_text = NULL;
	sb_printf(b, "# pon_watch: %ld credential/calibration value(s) blanked, %ld value(s) their option refuses not quoted, %ld value(s) "
	          "that could not be checked (no device list) not quoted, %ld line(s) of no NAME=VALUE shape left out (both modes)\n",
	          blanked, refused, unjudged, dropped);
}

#define OMNG_MAX_FILES 24
#define OMNG_MAX_BYTES (64 * 1024)
#define VLAN_HW_MAX (256 * 1024)
/* the TV document with every list at its bound is up to ~87 KB (omcid's OMCID_TV_DOC_CAP 96 KiB; a typical line's is
   2-5 KB): its stripper output gets omcid's own cap */
#define TV_MAX_BYTES (96 * 1024)                    /* = omci-utils-ng src/omcid/omcid_tv.h OMCID_TV_DOC_CAP */
/* omcid's OLT-request ledger, every bound filled, is ~82 KB (its own write buffer 128 KiB; a line's 6-17 KB) */
#define OLT_ASKED_MAX_BYTES (128 * 1024)            /* = omci-utils-ng src/omcid/omcid_asked.h OMCID_ASKED_DOC_CAP */
#define PERSONA_MAX_BYTES 98304                     /* = omci-utils-ng src/common/omng_status.h OMNG_PERSONA_DOC_MAX */
#define OWNER_MAX_BYTES 65536                       /* = omci-utils-ng src/common/omng_status.h OMNG_OWNER_DOC_MAX */
static size_t omng_cap(const char *name)
{
	if (name && !strcmp(name, "tv.json"))
		return TV_MAX_BYTES;
	if (name && !strcmp(name, "olt_asked.json"))
		return OLT_ASKED_MAX_BYTES;
	if (name && !strcmp(name, "persona.json"))
		return PERSONA_MAX_BYTES;
	if (name && !strcmp(name, "owner.json"))
		return OWNER_MAX_BYTES;
	return OMNG_MAX_BYTES;
}
static const char *omng_dir = "/var/run/omci-ng";           /* --omci-ng-dir ('' = off); --selftest points it at a fixture */
static const char *strip_schema = "/usr/share/omci-ng/status_schema_v1.json";   /* --schema PATH (a test points it elsewhere) */
static long omng_strips;                                    /* stripper runs (the selftest proves the cache) */
static const char *const OMNG_TOOL[][2] = { { "monitor.json", "monitor" }, { "sfp_i2c.json", "sfp_i2c" },
                                            { "ngd.json", "omci_ngd" }, { "events.json", "ngd_events" },
                                            { "live_now.json", "live" },       /* the live sampler's newest sample and */
                                            { "live_inv.json", "live_inv" },   /* its inventory */
                                            { "mib.json", "mib" },             /* collected by emit_mib() into mib.log */
                                            { "service_map.json", "service_map" },
                                            { "olt_asked.json", "olt_asked" },  /* OUR omcid's ledger of what
                                                                                  the OLT asked and how the module answered + the attributes
                                                                                  the OLT reads / writes / tests: classes,
                                                                                  actions, counts, answers — no attribute value: kept whole in
                                                                                  both modes */
                                            { "tv.json", "tv" },
                                            { "cred_change.json", "cred_change" },   /* did a GPON credential
                                                                                  change since the previous boot — booleans only, all
                                                                                  diagnostic: kept in both consent modes */
                                            { "uboot_env.json", "uboot_env" },   /* the U-Boot environment's copies and this start's
                                                                                  writes of it: all diagnostic */
                                            { "omcid.json", "omcid" },         /* OUR omcid's configuration as applied and
                                                                                  the MIB it built: template,
                                                                                  transforms, sources */
                                            { "persona.json", "persona" },
                                            { "owner.json", "owner" },         /* OUR omcid's third document,
                                                                                  the owner's settings as read:
                                                                                  each changes[] row kept, its `value` by the row's
                                                                                  `class` (personal only with consent) */
                                            { "olt_requests.json", "olt_requests" },
                                            { "boot.json", "boot" },
                                            { "agent.json", "agent" },
                                            { "drops.json", "drops" },         /* omci_ngd's frozen drop records
: every field diagnostic (no serial, no
                                                                                  credential is ever copied into one). Collected at PACK time
                                                                                  only (drops_doc): OMNG_SKIP keeps the slow tick off it */
                                            { "omci_stats.json", "omci_stats" } };
static const char *const OMNG_SKIP[] = { "mib.json", "agent.json", "drops.json", "library.json" };
struct omng_cache { char name[64]; dev_t dev; ino_t ino; long long mt_ns; off_t size; char *text; };
static struct omng_cache omc[OMNG_MAX_FILES]; static int nomc;
#ifdef PW_SELFTEST                                          /* (the selftest's only) */
static void omng_reset(void) { for (int i = 0; i < nomc; i++) free(omc[i].text); nomc = 0; }
#endif

static long ms_since(const struct timespec *t0)
{
	struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
	return (long)(t.tv_sec - t0->tv_sec) * 1000 + (t.tv_nsec - t0->tv_nsec) / 1000000;
}
#define STOP_BUDGET_MS 15000
#define STOP_PACK_MS   8000
static volatile sig_atomic_t stop_flag, pack_now;
static struct timespec stop_t0;                              /* the monotonic time of the first SIGTERM/SIGINT */
static int stop_phase;                                       /* 1 = the stop path runs (its children get the budget) */
static long stop_reserve_ms;                                 /* the part of the budget a child must leave (the pack's) */
/* A restart of the module and a firmware upgrade wait for the processes they end, and what is in RAM is lost with them: with the
   snapshots and the report file in RAM there is no last word to write, and the logger ends at once. At a restart its init script
   leaves a mark first. In an upgrade process 1 is `upgraded` when the second SIGTERM comes (the first is procd's).
   (access, open, read, close and _exit may be called in a handler.) */
static int stop_in_ram;
static int in_ram(const char *path)                          /* the file system of path, or of its directory while it is not there */
{
	char d[512];
	struct statfs f;
	snprintf(d, sizeof d, "%s", path);
	char *c = strrchr(d, '/');
	if (statfs(d, &f)) {
		if (!c || c == d) return 0;
		*c = 0;
		if (statfs(d, &f)) return 0;
	}
	return f.f_type == 0x01021994;                       /* TMPFS_MAGIC */
}
static int going_down(void)
{
	char c[9] = "";
	if (!access("/var/run/pon_watch.going_down", F_OK)) return 1;
	int fd = open("/proc/1/comm", O_RDONLY | O_CLOEXEC);
	ssize_t n = fd >= 0 ? read(fd, c, 8) : -1;
	if (fd >= 0) close(fd);
	return n == 8 && !strcmp(c, "upgraded");
}
static void on_term(int s)
{
	int e = errno;
	(void)s;
	if (stop_in_ram && going_down()) _exit(0);
	if (!stop_flag) clock_gettime(CLOCK_MONOTONIC, &stop_t0);
	stop_flag = 1;
	errno = e;
}
static long stop_left_ms(void) { return STOP_BUDGET_MS - ms_since(&stop_t0); }
/* Run argv (argv[0] a path: no shell, no PATH search; started by pw_spawn — posix_spawn, never fork) with stdout captured into `out`
   (at most `cap` bytes), stdin/stderr on /dev/null and every other descriptor closed, killed at `deadline_ms` with its process group. 0 = exited 0; else `why` says why
   (`who` names the program in it: "the stripper", "omci_trace"); the exit code of the last run that exited is left in run_exit (-1 otherwise).
   Over `cap`: the child is killed, `out` keeps what it printed up to the read that went over (less than `cap`, cut anywhere) and
   run_big is 1 — a caller that can use a cut text (the OMCI trace and the kept logs: cut at a record or a line) keeps it and says so. */
static int run_exit = -1, run_big;
static int run_capture(char *const argv[], struct sb *out, size_t cap, int deadline_ms, int *timed_out, char *why, size_t whyn,
                       const char *who)
{
	int pfd[2];
	*timed_out = 0;
	run_exit = -1; run_big = 0;
	if (stop_flag) {                                        /* stopping — no new child in a tick; the stop path's get the budget */
		long left = stop_phase ? stop_left_ms() - stop_reserve_ms : 0;
		if (left <= 0) { snprintf(why, whyn, "%s not run: the logger is stopping", who); return -1; }
		if (left < deadline_ms) deadline_ms = (int)left;
	}
	run_spawn_err = 0;
	if (pipe2(pfd, O_CLOEXEC)) { snprintf(why, whyn, "pipe: %s", strerror(errno)); return -1; }
	pid_t pid = pw_spawn(argv, pfd[1]);                     /* posix_spawn (proc_spawn): no copy of the logger's memory */
	if (pid < 0) {                                          /* nothing ran: posix_spawn reports a failed exec as its error */
		run_spawn_err = errno; close(pfd[0]); close(pfd[1]);
		snprintf(why, whyn, "cannot execute %s (%s)", argv[0], strerror(run_spawn_err)); return -1;
	}
	int st_sh = argv[1] && argv[2] && !strcmp(argv[1], "-c");
	const char *st_cmd = st_sh ? argv[2] : argv[1] ? argv[1] : argv[0];   /* the step trace: a shell's command, else the applet */
	st_add('F', st_cmd, NULL);
	struct rusage st_ru; memset(&st_ru, 0, sizeof st_ru);       /* filled by wait4 at the reap (the step trace's X) */
	close(pfd[1]);
	fcntl(pfd[0], F_SETFL, O_NONBLOCK);
	struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
	int eof = 0, big = 0, st = 0, reaped = 0, cut = 0;
	const char *was_doing = pw_doing; pw_doing = who;          /* the gap report names the child */
	while (!eof && !big) {
		long left = deadline_ms - ms_since(&t0);
		if (stop_flag && !stop_phase) { *timed_out = 1; cut = 1; break; }   /* a SIGTERM during a tick */
		if (left <= 0) { *timed_out = 1; break; }
		/* while it waits for a child, the daemon still answers a memory request and reads MemAvailable once a second
		   (mem_service): a child can take up to 60 s, and a burst's step takes one */
		struct pollfd pf[2] = { { pfd[0], POLLIN, 0 }, { yield_ifd, POLLIN, 0 } };
		int np = pw_daemon && yield_ifd >= 0 ? 2 : 1;
		int r = poll(pf, (nfds_t)np, mem_due_ms((int)left));
		if (pw_daemon) mem_service(np == 2 && r > 0 && (pf[1].revents & POLLIN));
		if (r <= 0 || !pf[0].revents) continue;              /* EINTR or nothing yet: the deadline is re-checked */
		char buf[4096]; ssize_t n;
		while ((n = read(pfd[0], buf, sizeof buf)) > 0) { if (out->n + (size_t)n > cap) { big = 1; break; } sb_add(out, buf, (size_t)n); }
		if (n == 0) eof = 1;
		else if (n < 0 && errno != EAGAIN && errno != EINTR) eof = 1;
	}
	close(pfd[0]);
	/* stdout closed: the process exits right after; still, it gets only what is left of the deadline */
	while (!*timed_out && !big && !reaped) {
		pid_t w = wait4(pid, &st, WNOHANG, &st_ru);
		if (w == pid) reaped = 1;
		else if (w < 0 && errno != EINTR) { reaped = -1; break; }
		else if (ms_since(&t0) >= deadline_ms) *timed_out = 1;
		else { struct timespec ts = { 0, 5000000 }; nanosleep(&ts, NULL); if (pw_daemon) mem_service(0); }
	}
	if (!reaped) { if (kill(-pid, SIGKILL)) kill(pid, SIGKILL); while (wait4(pid, &st, 0, &st_ru) < 0 && errno == EINTR) ; }
	/* the step trace's X carries the child's exit, its user and system CPU time (ms) and its major page faults, BEFORE the
	   command (the entry holds 41 characters: a long command is cut, never these) */
	{ char sx[96]; snprintf(sx, sizeof sx, "%s%d u%ld s%ld mj%ld", WIFSIGNALED(st) ? "sig" : "rc", WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st),
	          (long)st_ru.ru_utime.tv_sec * 1000L + (long)st_ru.ru_utime.tv_usec / 1000L,
	          (long)st_ru.ru_stime.tv_sec * 1000L + (long)st_ru.ru_stime.tv_usec / 1000L, (long)st_ru.ru_majflt);
	  st_add('X', sx, st_cmd); }
	pw_doing = was_doing;
	if (cut) { snprintf(why, whyn, "%s was stopped: the logger is stopping", who); return -1; }
	if (*timed_out) { snprintf(why, whyn, "%s did not finish within %d ms (killed)", who, deadline_ms); return -1; }
	if (big) { run_big = 1; snprintf(why, whyn, "%s printed more than %zu bytes (killed)", who, cap); return -1; }
	if (reaped < 0) { snprintf(why, whyn, "waitpid: %s", strerror(errno)); return -1; }
	if (WIFSIGNALED(st)) { snprintf(why, whyn, "%s died of signal %d", who, WTERMSIG(st)); return -1; }
	run_exit = WEXITSTATUS(st);
	if (WEXITSTATUS(st) != 0) { snprintf(why, whyn, "%s refused it (exit %d)", who, WEXITSTATUS(st)); return -1; }
	return 0;
}
#define BUILD_CMD_MAX (1024 * 1024)
static int build_cmd_ms = 30000;                             /* --selftest shortens it */
static void sb_cmd_ms(struct sb *b, const char *cmd, int ms)
{
	char *argv[] = { "/bin/sh", "-c", (char *)cmd, NULL }, why[200]; int to = 0;
	struct sb o = { 0 };
	int rc = run_capture(argv, &o, BUILD_CMD_MAX, ms, &to, why, sizeof why, "the command");
	if (o.n) sb_add_text(b, o.s, o.n);
	if (rc && (to || strstr(why, "printed more than") || strstr(why, "signal") || strstr(why, "logger is stopping"))) {   /* an exit status: popen kept the output silently too */
		if (o.n && o.s[o.n - 1] != '\n') sb_puts(b, "\n");
		sb_printf(b, "# (pon_watch: %s%s)\n", why, o.n ? " — the output above is what it printed until then" : "");
	}
	free(o.s);
}
static void sb_cmd(struct sb *b, const char *cmd) { sb_cmd_ms(b, cmd, build_cmd_ms); }
#define STRIP_LABEL "omng_strip"
static long strip_compiles;                                  /* schema compiles in process (the selftest proves the rule) */
static struct omng_strip_schema *sc_cur; static int sc_mode = -1, sc_have; static struct stat sc_st;
#ifdef PW_SELFTEST
/* --selftest only: a stand-in for the library (a stripper that lets a credential through, one that prints something that is not
   a document) — what pon_watch does with ANY stripper output (json_blank, the shape check) is proven with it. 0 = its output
   stands; -1 = a refusal. keep = --keep-personal. Never in the shipped build. */
static int (*strip_hook)(const char *tool, const char *path, int keep, struct sb *out);
#endif
static const struct omng_strip_schema *strip_schema_get(int mode)     /* mode 1 = --keep-personal */
{
	struct stat st;
	if (stat(strip_schema, &st)) return NULL;               /* no schema: every document is a refusal */
	if (sc_have && sc_mode == mode && st.st_dev == sc_st.st_dev && st.st_ino == sc_st.st_ino && st.st_size == sc_st.st_size &&
	    st.st_mtim.tv_sec == sc_st.st_mtim.tv_sec && st.st_mtim.tv_nsec == sc_st.st_mtim.tv_nsec) return sc_cur;
	omng_strip_schema_free(sc_cur);
	struct stat lst; const char *err = NULL;
	sc_cur = omng_strip_schema_load(strip_schema, mode, &lst, &err);   /* a schema it refuses is remembered by its identity too */
	strip_compiles++; sc_have = 1; sc_mode = mode; sc_st = sc_cur ? lst : st;
	return sc_cur;
}
/* <tool> <file> through the stripper (--keep-personal with consent): 0 and its output appended to `out`, or -1 with `why` */
static int strip_run(const char *tool, const char *path, struct sb *out, size_t cap, char *why, size_t whyn)
{
	run_exit = -1;
	if (stop_flag && (!stop_phase || stop_left_ms() - stop_reserve_ms <= 0)) {   /* as run_capture */
		snprintf(why, whyn, "the stripper not run: the logger is stopping"); return -1;
	}
	char *o = NULL; size_t on = 0; const char *err = NULL;
	int rc, keep = O.personal ? 1 : 0;                       /* --keep-personal: only with the user's consent */
#ifdef PW_SELFTEST
	if (strip_hook) {
		struct sb h = { 0 };
		rc = strip_hook(tool, path, keep, &h);
		o = h.s; on = h.n;
	} else
#endif
	{
		const struct omng_strip_schema *sc = strip_schema_get(keep);
		rc = !sc || omng_strip_path(sc, tool, path, &o, &on, &err);
	}
	if (rc) { free(o); run_exit = 2; snprintf(why, whyn, "the stripper refused it (exit 2)"); return -1; }
	if (on > cap) { free(o); snprintf(why, whyn, "the stripper printed more than %zu bytes", cap); return -1; }
	run_exit = 0;
	if (!out->s) { out->s = o; out->n = on; out->cap = on + 1; return 0; }   /* the library's buffer becomes the output */
	sb_add(out, o, on); free(o);
	return 0;
}
static int omng_skip(const char *name)
{
	for (size_t i = 0; i < NELEM(OMNG_SKIP); i++) if (!strcmp(name, OMNG_SKIP[i])) return 1;
	return 0;
}
static const char *omng_tool(const char *name)
{
	for (size_t i = 0; i < NELEM(OMNG_TOOL); i++) if (!strcmp(name, OMNG_TOOL[i][0])) return OMNG_TOOL[i][1];
	return NULL;
}
static int cmp_cstr(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int omng_hexmode(const char *name)
{
	if (strcmp(name, "persona.json") && strcmp(name, "owner.json")) return 0;
	return HEXOK_VALUE | HEXOK_DIAG | (O.personal ? HEXOK_PERSONAL : 0);
}
/* one file: the text to store (a header line + the document, or a one-line note) appended to b */
static void omng_one(struct sb *b, const char *name, const char *path, const struct stat *st)
{
	const char *tool = omng_tool(name);
	/* consent: the stripper with --keep-personal (personal kept, every `secret` field removed), never the raw
	   file; without consent the stripper as is (diagnostic fields only). Both outputs pass json_blank() too. */
	if (!tool && !O.personal) { sb_printf(b, "== omci-ng %s NOT COLLECTED: left out: unknown to the schema, no consent\n", name); return; }
	if (!tool) {
		struct sb raw = { 0 };
		int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0) { char buf[4096]; ssize_t n; while ((n = read(fd, buf, sizeof buf)) > 0 && raw.n <= OMNG_MAX_BYTES) sb_add(&raw, buf, (size_t)n); close(fd); }
		if (fd < 0) sb_printf(b, "== omci-ng %s NOT COLLECTED: cannot read it (%s)\n", name, strerror(errno));
		else if (raw.n > OMNG_MAX_BYTES) sb_printf(b, "== omci-ng %s NOT COLLECTED: larger than %d bytes\n", name, OMNG_MAX_BYTES);
		else {
			struct sb j = { 0 }; long bl = 0;
			if (json_blank(raw.s ? raw.s : "", raw.n, &j, &bl))
				sb_printf(b, "== omci-ng %s NOT COLLECTED: not one JSON document, so its credentials cannot be located (fail closed)\n", name);
			else {
				sb_printf(b, "===== omci-ng %s (tool unknown; raw, unknown to the schema, consent; %zu bytes; %ld credential value(s) blanked) =====\n", name, raw.n, bl);
				if (j.s) sb_add(b, j.s, j.n);
				sb_puts(b, "\n");
			}
			free(j.s);
		}
		free(raw.s);
		return;
	}
	struct omng_cache *c = NULL;
	long long mt = (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
	for (int i = 0; i < nomc; i++) if (!strcmp(omc[i].name, name)) c = &omc[i];
	if (c && c->text && c->dev == st->st_dev && c->ino == st->st_ino && c->mt_ns == mt && c->size == st->st_size) { sb_puts(b, c->text); return; }
	if (!c && nomc < OMNG_MAX_FILES) { c = &omc[nomc++]; memset(c, 0, sizeof *c); snprintf(c->name, sizeof c->name, "%s", name); }
	struct sb out = { 0 }, txt = { 0 }; char why[160];
	omng_strips++;
	int rc = strip_run(tool, path, &out, omng_cap(name), why, sizeof why);
	if (!rc && (out.n < 3 || out.s[0] != '{' || out.s[out.n - 1] != '\n' || out.s[out.n - 2] != '}' || memchr(out.s, '\n', out.n) != out.s + out.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	struct sb j = { 0 }; long bl = 0;
	if (!rc && json_blank_x(out.s, out.n, &j, &bl, omng_hexmode(name))) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; }
	size_t outn = out.n;
	free(out.s);
	if (rc) sb_printf(&txt, "== omci-ng %s NOT COLLECTED: %s — only the stripper's output is ever stored\n", name, why);
	else { sb_printf(&txt, "===== omci-ng %s (tool %s; %s %s%s; %zu bytes; %ld credential value(s) blanked) =====\n", name, tool,
	                 O.personal ? "personal fields KEPT (user consent), secret fields removed by" : "personal fields stripped by", STRIP_LABEL,
	                 O.personal ? " --keep-personal" : ", no consent", outn, bl);
	       sb_add(&txt, j.s, j.n); sb_puts(&txt, "\n"); }
	free(j.s);
	sb_puts(b, txt.s);
	if (c) {
		free(c->text); c->text = NULL;
		if (!stop_flag && O.slow_every > 0) { c->text = txt.s; txt.s = NULL; c->dev = st->st_dev; c->ino = st->st_ino; c->mt_ns = mt; c->size = st->st_size; }
	}
	free(txt.s);
}
static void emit_omng(struct sb *b)
{
	if (!omng_dir || !*omng_dir) return;
	DIR *d = opendir(omng_dir);
	if (!d) { sb_printf(b, "== omci-ng %s: %s (omci-utils-ng not running)\n", omng_dir, strerror(errno)); return; }
	char *names[OMNG_MAX_FILES + 1]; int n = 0, more = 0; struct dirent *de;
	while ((de = readdir(d))) {
		size_t l = strlen(de->d_name);
		if (de->d_name[0] == '.' || l <= 5 || l >= 64 || strcmp(de->d_name + l - 5, ".json") || omng_skip(de->d_name)) continue;
		if (n == OMNG_MAX_FILES) { more++; continue; }
		names[n++] = xstrdup(de->d_name);
	}
	closedir(d);
	qsort(names, (size_t)n, sizeof names[0], cmp_cstr);
	sb_printf(b, "===== omci-ng status documents: %s/*.json — %d file(s), %s " STRIP_LABEL "%s =====\n", omng_dir, n,
	          O.personal ? "personal fields kept, secret fields removed by" : "personal fields stripped by",
	          O.personal ? " --keep-personal (user consent)" : " (no consent)");
	for (int i = 0; i < n; i++) {
		char path[600]; struct stat st;
		snprintf(path, sizeof path, "%s/%s", omng_dir, names[i]);
		if (lstat(path, &st)) sb_printf(b, "== omci-ng %s NOT COLLECTED: %s\n", names[i], strerror(errno));
		else if (!S_ISREG(st.st_mode)) sb_printf(b, "== omci-ng %s NOT COLLECTED: not a regular file\n", names[i]);
		else omng_one(b, names[i], path, &st);
		free(names[i]);
	}
	if (more) sb_printf(b, "== omci-ng: %d more *.json file(s) not collected (at most %d)\n", more, OMNG_MAX_FILES);
}

#define STALL_MAX_BYTES (96 * 1024)
static dev_t stall_dev; static ino_t stall_ino; static long long stall_mt = -1;
static void emit_omcid_stall(struct sb *b)
{
	if (!omng_dir || !*omng_dir) return;
	char path[600]; struct stat st;
	snprintf(path, sizeof path, "%s/omcid_stall.txt", omng_dir);
	if (lstat(path, &st) || !S_ISREG(st.st_mode)) return;
	long long mt = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
	if (st.st_dev == stall_dev && st.st_ino == stall_ino && mt == stall_mt) return;
	stall_dev = st.st_dev; stall_ino = st.st_ino; stall_mt = mt;
	if (st.st_size > STALL_MAX_BYTES) { sb_printf(b, "== omcid-stall NOT COLLECTED: %s is %lld bytes (over %d)\n", path, (long long)st.st_size, STALL_MAX_BYTES); return; }
	FILE *f = fopen(path, "re");
	if (!f) { sb_printf(b, "== omcid-stall NOT COLLECTED: %s: %s\n", path, strerror(errno)); return; }
	char *t = malloc(STALL_MAX_BYTES + 1);
	size_t n = t ? fread(t, 1, STALL_MAX_BYTES, f) : 0;
	fclose(f);
	if (!t) { sb_puts(b, "== omcid-stall NOT COLLECTED: out of memory\n"); return; }
	sb_printf(b, "===== omcid-stall: %s (%zu bytes: what omcid was doing when the monitor restarted it) =====\n", path, n);
	sb_add_text(b, t, n);
	if (n && t[n - 1] != '\n') sb_puts(b, "\n");
	free(t);
}

#define OT_MAX_BYTES (256 * 1024)
#define OT_MIN_PIECE (64 * 1024)                              /* the smallest read: omci_trace renders one record in a 64 KiB buffer */
static long delta_log_max(void);                              /* (below, with the delta streams) */
static const char *ot_path = OMNG_BIN_OMCI_TRACE;   /* --omci-trace PATH ('' = off; --selftest: a fake) */
#define OT_LAST 1023
static unsigned long ot_since; static int ot_have_since;     /* the head the last good read reported */
static long ot_runs;                                          /* omci_trace runs (the selftest counts them) */

/* the "<N> written" of omci_trace's first line ("# omci_trace: <n> record(s) shown, <N> written since …"); -1 if absent */
static long ot_head(const char *text)
{
	static const char pre[] = "# omci_trace: ", mid[] = " record(s) shown, ";
	if (!text || strncmp(text, pre, sizeof pre - 1)) return -1;
	const char *p = strstr(text, mid), *nl = strchr(text, '\n');
	if (!p || (nl && p > nl)) return -1;
	p += sizeof mid - 1;
	char *e; unsigned long v = strtoul(p, &e, 10);
	return (e > p && !strncmp(e, " written", 8)) ? (long)v : -1;
}
static void emit_omci_trace(struct sb *b)
{
	if (!ot_path || !*ot_path) return;
	/* `--mask`: omci_trace blanks every byte it marks secret before printing, so no credential enters this
	   process in either mode; ot_filter_line() blanks the recorder's list again (defence in depth) */
	char num[24], why[160]; char *argv[5] = { (char *)ot_path, "--mask", NULL, num, NULL };
	long masked = 0, blanked = 0, unknown = 0, budget = delta_log_max();
	size_t b0 = b->n;
	struct ot_ctx cx = { 0 };
	for (int piece = 0; piece < 64; piece++) {    /* (each piece moves --since forward: the bound is a guard) */
		struct sb out = { 0 };
		int to = 0, rc = 0, cut = 0, had_since = ot_have_since;
		unsigned long since0 = ot_since;
		long head = -1, kept_to = -1, left = budget - (long)(b->n - b0);
		size_t cap = left < OT_MAX_BYTES ? (size_t)(left > OT_MIN_PIECE ? left : OT_MIN_PIECE) : OT_MAX_BYTES;   /* (the tick's rest) */
		for (int run = 0; run < 2; run++) {           /* a second run only when the log was re-created under a --since */
			free(out.s); memset(&out, 0, sizeof out);
			if (ot_have_since) { argv[2] = "--since"; snprintf(num, sizeof num, "%lu", ot_since); }
			else { argv[2] = "--last"; snprintf(num, sizeof num, "%d", OT_LAST); }
			ot_runs++;
			rc = run_capture(argv, &out, cap, 10000, &to, why, sizeof why, "omci_trace");
			cut = rc && run_big;                      /* over OT_MAX_BYTES: its whole messages are kept, below */
			if (rc && !cut) break;
			rc = 0;
			head = ot_head(out.s);
			if (head < 0) { snprintf(why, sizeof why, "omci_trace printed no header line"); rc = -1; break; }
			if (ot_have_since && (unsigned long)head < ot_since) { ot_have_since = 0; had_since = 0; continue; }   /* a new log */
			break;
		}
		if (!rc && cut) {                             /* drop the last message printed (it may be cut): kept_to = the one before it */
			char *last = NULL, *prev = NULL;
			for (char *l = out.s; l && *l; ) {
				if (l[0] == '#' && isdigit((unsigned char)l[1])) { prev = last; last = l; }
				char *nl = strchr(l, '\n'); l = nl ? nl + 1 : NULL;
			}
			if (!prev) { snprintf(why, sizeof why, "omci_trace printed one message of more than %zu bytes", cap); rc = -1; }
			else { kept_to = strtol(prev + 1, NULL, 10); *last = 0; out.n = (size_t)(last - out.s); }
		}
		if (rc) {
			if (!piece) {                             /* nothing read this tick: the next read starts again with --last */
				ot_have_since = 0;
				if (run_exit == 2) sb_puts(b, "== omci-trace NOT COLLECTED: no OMCI recording (omci_trace exit 2: omcid is not running, or has recorded nothing yet)\n");
				else sb_printf(b, "== omci-trace NOT COLLECTED: %s\n", why);
			} else                                    /* the messages read so far stand; the next slow tick goes on after them */
				sb_printf(b, "# omci-trace: the read after record #%lu failed (%s): the next slow tick reads on from there\n", ot_since, why);
			free(out.s);
			break;
		}
		if (!piece)
			sb_printf(b, "===== omci-trace: %s --mask %s %s (%s) =====\n", ot_path, argv[2], num, O.personal ? "the full text, with the user's consent"
			          : "the service structure: identity and address values masked (no consent)");
		for (char *l = out.s; l && *l; ) {
			char *nl = strchr(l, '\n');
			if (nl) *nl = 0;
			if (had_since && l[0] == '#' && isdigit((unsigned char)l[1])) {   /* the first message after a --since: is it the next one? */
				long first = strtol(l + 1, NULL, 10);
				if (first > (long)since0 + 1)
					sb_printf(b, "# omci-trace: records #%lu to #%ld were overwritten in omcid's log before this read: they are not in this report\n",
					          since0 + 1, first - 1);
				had_since = 0;
			}
			int k = ot_filter_line(&cx, l, b);     /* both modes: credentials blanked; without consent identity masked */
			if (k == 1) blanked++; else if (k == 2 || k == 4) unknown++; else if (k == 3) masked++;
			l = nl ? nl + 1 : NULL;
		}
		free(out.s);
		ot_have_since = 1;
		if (!cut) { ot_since = (unsigned long)head; break; }
		ot_since = (unsigned long)kept_to;
		sb_printf(b, "# omci-trace: that read went over %zu bytes: kept to record #%ld, the next read starts after it\n", cap, kept_to);
		if ((long)(b->n - b0) + OT_MIN_PIECE > budget || piece == 63) {
			sb_printf(b, "# omci-trace: this tick's read stops at %zu bytes of text (at most %ld, the bound of omci_trace.log): the records after #%ld follow at the next slow tick\n",
			          b->n - b0, budget, kept_to);
			break;
		}
	}
	if (masked) sb_printf(b, "# omci-trace: %ld personal attribute value(s) masked (no consent)\n", masked);
	if (blanked || unknown) sb_printf(b, "# omci-trace: %ld credential attribute value(s) blanked by pon_watch, %ld line(s) of no known shape left out\n", blanked, unknown);
}

#define OT_LOG_NAME "omci_trace.log"
#define KLOG_NAME "kernel.log"
#define SLOG_NAME "syslog.log"
#define MIB_LOG_NAME "mib.log"
#define CHANGE_LOG_NAME "change.log"
static char run_dir[512];                                     /* (defined with the run state below) */
static char dl_full_for[5][512];                              /* per file: the run whose log got its "full" line */
static long delta_log_max(void)
{
	long m = 512L * 1024;
	if (O.cap_kb > 0 && (long)O.cap_kb * 1024 / 8 < m) m = (long)O.cap_kb * 1024 / 8;
	return m;
}
/* change.log: one change pass is up to CHANGE_PASS_MAX of /proc tables plus ~100 getters, so its bound is min(1 MiB, cap/4) —
   1 MiB at the default 4 MB cap: one whole pass always fits, a later one when the first was smaller */
static long change_log_max(void)
{
	long m = 1024L * 1024;
	if (O.cap_kb > 0 && (long)O.cap_kb * 1024 / 4 < m) m = (long)O.cap_kb * 1024 / 4;
	return m;
}
static int dl_payload(const char *sec, size_t n, int trace)   /* 1 = the section carries data (see above) */
{
	for (const char *l = sec; l && l < sec + n; ) {
		if (trace ? (l[0] == '#' && isdigit((unsigned char)l[1])) : (l[0] != '\n' && strncmp(l, "==", 2))) return 1;
		const char *nl = memchr(l, '\n', (size_t)(sec + n - l));
		l = nl ? nl + 1 : NULL;
	}
	return 0;
}
static int delta_log(int which, long tick, const char *sec, size_t n)
{
	static const char *const name[5] = { OT_LOG_NAME, KLOG_NAME, SLOG_NAME, MIB_LOG_NAME, CHANGE_LOG_NAME };
	if (which < 0 || which > 4 || !run_dir[0] || !sec || !n || (which < 3 && !dl_payload(sec, n, which == 0))) return 0;
	long max = which == 4 ? change_log_max() : delta_log_max();
	char p[600]; snprintf(p, sizeof p, "%s/%s", run_dir, name[which]);
	struct stat st; long have = stat(p, &st) ? 0 : (long)st.st_size;
	struct sb t = { 0 };
	sb_printf(&t, "# pon_watch tick=%ld uptime=%.2f\n", tick, uptime_s());
	sb_add(&t, sec, n);
	pd_mask(&t);                            /* the same masking as the snapshot the section came from */
	int full = 0;
	if (have + (long)t.n > max) {
		if (strcmp(dl_full_for[which], run_dir)) {
			long room = max - have - 256;     /* (the closing line's room) */
			size_t keep = 0, hdr = strcspn(t.s, "\n") + 1;
			long last_rec = -1, rec = -1;
			for (const char *l = t.s + hdr; which < 3 && room > 0 && l < t.s + t.n; ) {
				const char *nl = memchr(l, '\n', (size_t)(t.s + t.n - l));
				size_t at = (size_t)(l - t.s), end = nl ? (size_t)(nl + 1 - t.s) : t.n;
				if (which == 0 && l[0] == '#' && isdigit((unsigned char)l[1])) {
					if ((long)at > room) break;
					if (rec >= 0) { keep = at; last_rec = rec; }
					rec = strtol(l + 1, NULL, 10);
				} else if (which != 0) {
					if ((long)end > room) break;
					keep = end;
				}
				l = t.s + end;
			}
			if (keep > hdr) {
				t.n = keep; t.s[t.n] = 0;
				if (which == 0) sb_printf(&t, "# %s is full (%ld bytes at most): cut here, after record #%ld — the rest of tick %ld and every later tick are in the snapshots only\n",
				                         name[which], max, last_rec, tick);
				else sb_printf(&t, "# %s is full (%ld bytes at most): cut here — the rest of tick %ld and every later tick are in the snapshots only\n",
				               name[which], max, tick);
			} else {
				free(t.s); t.s = NULL; t.n = t.cap = 0;
				sb_printf(&t, "# %s is full (%ld bytes at most): from tick %ld on, this stream is in the snapshots only\n",
				          name[which], max, tick);
			}
			snprintf(dl_full_for[which], sizeof dl_full_for[which], "%s", run_dir);
			full = 1;
		} else { free(t.s); return 0; }
	}
	int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644), ok = 0;
	if (fd >= 0) {
		size_t off = 0;
		while (off < t.n) { ssize_t w = write(fd, t.s + off, t.n - off); if (w <= 0) break; off += (size_t)w; }
		ok = off == t.n && !full;
		close(fd);
	}
	free(t.s);
	return ok;
}
static void ot_log(long tick, const char *sec, size_t n) { delta_log(0, tick, sec, n); }

#define KEPT_N 3
/* = omci-utils-ng omci_keep.h's OKEEP_*_PATH under the omci-ng dir (a copy: this package builds alone); the run's copies take
   the same names */
#define KEPT_FIRST_NAME "omci_first.log"
#define KEPT_LATEST_NAME "omci_latest.log"
#define KEPT_REFUSED_NAME "omci_refused.log"
static const char *const KEPT_NAME[KEPT_N] = { KEPT_FIRST_NAME, KEPT_LATEST_NAME, KEPT_REFUSED_NAME };
#define KEPT_MAX_BYTES (512 * 1024)                           /* one read's text: a full 128-KiB pin with --hex fits */
struct kept_key { dev_t dev; ino_t ino; uint32_t head, state, not_kept, wpos; char run[512]; };
static struct kept_key kept_last[KEPT_N];
static int kept_name(const char *f) { for (int i = 0; i < KEPT_N; i++) if (!strcmp(f, KEPT_NAME[i])) return 1; return 0; }
static long kept_runs;                                        /* omci_trace runs for the kept logs (the selftest counts them) */
static void emit_kept(struct sb *b, long tick)
{
	if (!omng_dir || !*omng_dir || !ot_path || !*ot_path) return;
	for (int i = 0; i < KEPT_N; i++) {
		char src[600]; snprintf(src, sizeof src, "%s/%s", omng_dir, KEPT_NAME[i]);
		uint32_t h[16]; struct stat st; struct kept_key k; memset(&k, 0, sizeof k);
		int fd = open(src, O_RDONLY | O_CLOEXEC);
		if (fd < 0) continue;                                 /* none kept yet (no MIB reset / no refusal since the boot) */
		ssize_t got = fstat(fd, &st) ? -1 : pread(fd, h, sizeof h, 0);
		close(fd);
		if (got != (ssize_t)sizeof h || h[0] != 0x4F4D4C47u || h[1] != 3u || h[12] != (uint32_t)i + 1u) {
			sb_printf(b, "== omci-kept NOT COLLECTED: %s is not a log omcid keeps (its header)\n", src);
			continue;
		}
		k.dev = st.st_dev; k.ino = st.st_ino; k.head = h[5]; k.wpos = h[6]; k.state = h[13]; k.not_kept = h[15];
		snprintf(k.run, sizeof k.run, "%s", run_dir);
		if (!memcmp(&k, &kept_last[i], sizeof k)) continue;  /* unchanged since this run's copy */
		char why[160]; char *argv[6] = { (char *)ot_path, "--mask", "--file", src, i == 2 ? "--hex" : NULL, NULL };
		struct sb out = { 0 }; int to = 0;
		kept_runs++;
		int rc = run_capture(argv, &out, KEPT_MAX_BYTES, 10000, &to, why, sizeof why, "omci_trace");
		int rcut = 0;
		if (rc && run_big && out.s) {
			char *e = strrchr(out.s, '\n');        /* (the last line it printed may be cut: it goes) */
			out.n = e ? (size_t)(e + 1 - out.s) : 0; out.s[out.n] = 0;
			rc = 0; rcut = 1;
		}
		if (!rc && (!out.s || strncmp(out.s, "# omci_trace: ", 14))) { snprintf(why, sizeof why, "omci_trace printed no header line"); rc = -1; }
		if (rc) { sb_printf(b, "== omci-kept NOT COLLECTED: %s: %s\n", KEPT_NAME[i], why); free(out.s); continue; }
		struct sb t = { 0 }; struct ot_ctx cx = { 0 };
		long masked = 0, blanked = 0, unknown = 0, hexout = 0, recs = 0;
		sb_printf(&t, "# pon_watch tick=%ld uptime=%.2f\n", tick, uptime_s());
		sb_printf(&t, "===== omci-kept: %s --mask --file %s%s (%s) =====\n", ot_path, src, i == 2 ? " --hex" : "",
		          O.personal ? "the full text, with the user's consent" : "the service structure: identity and address values masked (no consent)");
		long max = delta_log_max(), cut = 0;
		for (char *l = out.s; l && *l; ) {
			char *nl = strchr(l, '\n');
			if (nl) *nl = 0;
			size_t before = t.n;
			int kk = ot_filter_line(&cx, l, &t);
			if (kk == 1) blanked++; else if (kk == 2) unknown++; else if (kk == 3) masked++; else if (kk == 4) hexout++;
			if (l[0] == '#' && isdigit((unsigned char)l[1])) recs++;
			if ((long)t.n > max - 512) { t.n = before; t.s[t.n] = 0; cut = 1; break; }   /* (the last line that fits stays whole) */
			l = nl ? nl + 1 : NULL;
		}
		free(out.s);
		if (cut) sb_printf(&t, "# omci-kept: %s cut at %ld bytes, the rest is on the unit (omci_trace --file %s)\n", KEPT_NAME[i], max, src);
		else if (rcut) sb_printf(&t, "# omci-kept: %s cut at %d bytes of omci_trace's text, the rest is on the unit (omci_trace --file %s)\n",
		                         KEPT_NAME[i], KEPT_MAX_BYTES, src);
		if (masked) sb_printf(&t, "# omci-kept: %ld personal attribute value(s) masked (no consent)\n", masked);
		if (hexout) sb_printf(&t, "# omci-kept: %ld message byte line(s) left out (personal or credential values in them)\n", hexout);
		if (blanked || unknown) sb_printf(&t, "# omci-kept: %ld credential attribute value(s) blanked by pon_watch, %ld line(s) left out\n", blanked, unknown);
		pd_mask(&t);                            /* the same masking as every other file of the report */
		int ok = 0;
		if (run_dir[0]) {
			char p[600], tp[620]; snprintf(p, sizeof p, "%s/%s", run_dir, KEPT_NAME[i]); snprintf(tp, sizeof tp, "%s.tmp", p);
			int wfd = open(tp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
			if (wfd >= 0) {
				size_t off = 0;
				while (off < t.n) { ssize_t w = write(wfd, t.s + off, t.n - off); if (w <= 0) break; off += (size_t)w; }
				ok = off == t.n;
				if (close(wfd)) ok = 0;
				if (ok && rename(tp, p)) ok = 0;
				if (!ok) unlink(tp);
			}
		}
		if (ok) {
			sb_printf(b, "== omci-kept: %s — %ld record(s), %s%s -> %s (%zu bytes%s)\n", KEPT_NAME[i], recs,
			          i == 2 ? "kept since the boot" : h[13] ? "ended" : "still open", h[15] ? ", some not kept (it was full)" : "",
			          KEPT_NAME[i], t.n, cut || rcut ? ", cut: the rest is on the unit" : "");
			kept_last[i] = k;
		} else {                                /* --once (no run directory) or not writable: the copy is this snapshot's */
			sb_add(b, t.s, t.n);
			if (run_dir[0]) kept_last[i] = k;
		}
		free(t.s);
	}
}

/* ------------------------------------------------------------------ an OMCI log that is NOT this unit's
 * --scrub-omci FILE: the original ONT's session a user hands to the module (gh_issue foreign: frames written as a format-3 OMCI
 * log) leaves it only through THIS export — the one a PON Logger report made WITHOUT personal data gets, whatever the logger's
 * own setting: `omci_trace --mask --file FILE --hex` (every byte the recorder's rule marks is blanked before it prints), each line
 * through ot_filter_line() with consent OFF (the credential rule; attribute lines by ME_STRUCT; a message's bytes only when every
 * value it carries is service structure — ot_hex_ok), then pd_mask() (this unit's credentials and identity, MACs, addresses, in
 * every spelling). Printed on stdout after two header lines — the second INDEX.txt's own personal-data line (omng_report.h), by
 * which gh_issue judges the text. Bounded by SCRUB_MAX_BYTES of omci_trace's text (cut at a line, said so). Touches no device.
 * Exit 0 · 2 BROKEN PROBE (omci_trace could not read FILE). */
#define SCRUB_MAX_BYTES (512 * 1024)
static long scrub_counts[5];                                  /* kept, blanked, left out, masked, hex left out (the selftest reads them) */
static int scrub_omci_to(const char *path, struct sb *t)
{
	O.personal = 0;                                           /* the no-consent export */
	memset(scrub_counts, 0, sizeof scrub_counts);
	char why[160]; char *argv[] = { (char *)ot_path, "--mask", "--file", (char *)path, "--hex", NULL };
	struct sb out = { 0 }; int to = 0;
	int rc = run_capture(argv, &out, SCRUB_MAX_BYTES, 30000, &to, why, sizeof why, "omci_trace"), cut = 0;
	if (rc && run_big && out.s) {                             /* over the bound: cut at a line, never dropped whole */
		char *e = strrchr(out.s, '\n');
		out.n = e ? (size_t)(e + 1 - out.s) : 0; out.s[out.n] = 0;
		rc = 0; cut = 1;
	}
	if (!rc && (!out.s || strncmp(out.s, "# omci_trace: ", 14))) { snprintf(why, sizeof why, "omci_trace printed no header line"); rc = -1; }
	if (rc) { fprintf(stderr, "[pon_watch] BROKEN PROBE: --scrub-omci %s: %s\n", path, why); free(out.s); return 2; }
	struct sb body = { 0 }; struct ot_ctx cx = { 0 };
	for (char *l = out.s; l && *l; ) {
		char *nl = strchr(l, '\n');
		if (nl) *nl = 0;
		scrub_counts[ot_filter_line(&cx, l, &body)]++;
		l = nl ? nl + 1 : NULL;
	}
	free(out.s);
	if (scrub_counts[3]) sb_printf(&body, "# scrub-omci: %ld personal attribute value(s) masked (no consent)\n", scrub_counts[3]);
	if (scrub_counts[4]) sb_printf(&body, "# scrub-omci: %ld message byte line(s) left out (personal or credential values in them)\n", scrub_counts[4]);
	if (scrub_counts[1] || scrub_counts[2])
		sb_printf(&body, "# scrub-omci: %ld credential attribute value(s) blanked by pon_watch, %ld line(s) left out\n", scrub_counts[1], scrub_counts[2]);
	if (cut) sb_printf(&body, "# scrub-omci: cut at %d bytes of omci_trace's text\n", SCRUB_MAX_BYTES);
	pd_mask(&body);                                           /* the same masking as every file of a report */
	sb_printf(t, "# pon_watch --scrub-omci: an OMCI log read with `%s --mask --file … --hex` and exported "
	          "as a PON Logger report made without personal data. %s\n", ot_path, CRED_NOTICE);
	sb_printf(t, OMNG_REPORT_PD_KEY "\"%s\"\n", pd_header());
	if (body.s) sb_add(t, body.s, body.n);
	free(body.s);
	return 0;
}
/* the attributes of every class that may leave without consent, as omci_trace --keep takes them ("CLASS:MASK,…"): struct_masked()
   and cred_attr() asked for each, the rule of the text above */
static void keep_list(struct sb *k)
{
	for (size_t i = 0; i < NELEM(ME_STRUCT); i++) {
		unsigned m = 0;
		for (unsigned a = 1; a <= 16; a++)
			if (!struct_masked(ME_STRUCT[i].cls, a) && !cred_attr(ME_STRUCT[i].cls, a, 0)) m |= 1u << (16 - a);
		sb_printf(k, "%s%u:%04x", i ? "," : "", ME_STRUCT[i].cls, m);
	}
}
/* --scrub-omci FILE --pcap: the same rule on the messages' bytes, a libpcap file for Wireshark into `t` (omci_trace masks what the
   list does not name and makes each checksum anew). Then every frame is looked at as the text is: one that still spells a value
   this unit's report hides (pd_mask changes its hex) is left out, counted on stderr. 0, or 2: nothing in `t` */
static int scrub_pcap_to(const char *path, struct sb *t)
{
	O.personal = 0;
	char why[160]; struct sb k = { 0 }, out = { 0 }, a = { 0 }, b = { 0 }; int to = 0; long gone = 0;
	keep_list(&k);
	char *argv[] = { (char *)ot_path, "--mask", "--keep", k.s, "--pcap", "-", "--file", (char *)path, NULL };
	int rc = run_capture(argv, &out, SCRUB_MAX_BYTES, 30000, &to, why, sizeof why, "omci_trace");
	free(k.s);
	#define PC_BE32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
	const unsigned char *d = (const unsigned char *)out.s;
	if (!rc && (out.n < 24 || PC_BE32(d) != 0xa1b2c3d4u)) { snprintf(why, sizeof why, "omci_trace printed no pcap file"); rc = -1; }
	for (size_t i = 24, l; !rc && i < out.n; i += 16 + l) {
		l = out.n - i >= 16 ? PC_BE32(d + i + 8) : 0;
		if (l < 14 || l > out.n - i - 16) { snprintf(why, sizeof why, "omci_trace's pcap file is cut"); rc = -1; break; }
		for (size_t j = 14; j < l; j++) sb_printf(&a, "%02x", d[i + 16 + j]);
		sb_puts(&a, "\n");
	}
	if (rc) { fprintf(stderr, "[pon_watch] BROKEN PROBE: --scrub-omci %s: %s\n", path, why); free(out.s); free(a.s); return 2; }
	if (a.s) sb_add(&b, a.s, a.n);
	pd_mask(&b);
	sb_add(t, out.s, 24);
	const char *x = a.s, *y = b.s;
	for (size_t i = 24, l; i < out.n; i += 16 + l) {
		l = PC_BE32(d + i + 8);
		size_t n = 2 * (l - 14) + 1;                          /* the frame's line of hex */
		if (y && !strncmp(x, y, n)) sb_add(t, out.s + i, 16 + l); else gone++;
		x += n; y = y ? strchr(y, '\n') : NULL; if (y) y++;
	}
	#undef PC_BE32
	if (gone) fprintf(stderr, "[pon_watch] --scrub-omci: %ld message(s) left out: a value of this module in them\n", gone);
	free(out.s); free(a.s); free(b.s);
	return 0;
}
static int scrub_omci(const char *path, int pcap)
{
	cred_learn(0);                                            /* this unit's serial digits and credential values (no device) */
	pd_learn();                                               /* ... its MACs, addresses and names (in memory only) */
	struct sb t = { 0 };
	int rc = pcap ? scrub_pcap_to(path, &t) : scrub_omci_to(path, &t);
	if (!rc && t.s && (fwrite(t.s, 1, t.n, stdout) != t.n || fflush(stdout))) rc = 2;
	free(t.s);
	return rc;
}

static char mib_drop_run[512]; static long mib_dropped;            /* collections dropped from this run's mib.log */
static int mib_log_put(long tick, const char *sec, size_t n)
{
	if (!run_dir[0] || !sec || !n) return 0;
	if (strcmp(mib_drop_run, run_dir)) { snprintf(mib_drop_run, sizeof mib_drop_run, "%s", run_dir); mib_dropped = 0; }
	long max = delta_log_max();
	char p[600], tp[620]; snprintf(p, sizeof p, "%s/%s", run_dir, MIB_LOG_NAME); snprintf(tp, sizeof tp, "%s.tmp", p);
	struct sb t = { 0 };
	sb_printf(&t, "# pon_watch tick=%ld uptime=%.2f\n", tick, uptime_s());
	sb_add(&t, sec, n);
	pd_mask(&t);                            /* the same masking as the snapshot the section came from */
	struct stat st; long have = stat(p, &st) ? 0 : (long)st.st_size;
	int ok = 0;
	if ((long)t.n > max) { free(t.s); return 0; }
	if (have + (long)t.n <= max) {
		int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
		if (fd >= 0) {
			size_t off = 0;
			while (off < t.n) { ssize_t w = write(fd, t.s + off, t.n - off); if (w <= 0) break; off += (size_t)w; }
			ok = off == t.n;
			close(fd);
		}
		free(t.s);
		return ok;
	}
	/* the section starts (`# pon_watch tick=` at a line start) of the file as it is */
	static const char HDR[] = "# pon_watch tick=";
	long offs[64]; int no = 0;
	FILE *f = fopen(p, "re");
	if (f) {
		char buf[16384]; size_t r; long pos = 0; int ls = 1, mi = -1; long cand = 0;
		while ((r = fread(buf, 1, sizeof buf, f)) > 0)
			for (size_t i = 0; i < r; i++, pos++) {
				if (ls) { mi = 0; cand = pos; ls = 0; }
				if (mi >= 0) { if (buf[i] == HDR[mi]) { if (++mi == (int)sizeof HDR - 1) { if (no < (int)NELEM(offs)) offs[no++] = cand; mi = -1; } } else mi = -1; }
				if (buf[i] == '\n') ls = 1;
			}
	}
	char note[200]; int k = 0;
	long from = have;                        /* the offset the kept tail starts at (have: nothing kept) */
	for (; k < no; k++) {
		int nn = snprintf(note, sizeof note, "# mib.log: %ld older collection(s) dropped to keep the newest within %ld bytes (their "
		                  "snapshots carry them while they last)\n", mib_dropped + k, max);
		if ((have - offs[k]) + nn + (long)t.n <= max) { from = offs[k]; break; }
	}
	mib_dropped += k;                        /* k = no: every section before the new one goes */
	int nn = snprintf(note, sizeof note, "# mib.log: %ld older collection(s) dropped to keep the newest within %ld bytes (their "
	                  "snapshots carry them while they last)\n", mib_dropped, max);
	int fd = open(tp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		ok = write(fd, note, (size_t)nn) == nn;
		if (ok && f && from < have && !fseek(f, from, SEEK_SET)) {
			char buf[16384]; size_t r;
			while (ok && (r = fread(buf, 1, sizeof buf, f)) > 0) ok = write(fd, buf, r) == (ssize_t)r;
		}
		size_t off = 0;
		while (ok && off < t.n) { ssize_t w = write(fd, t.s + off, t.n - off); if (w <= 0) ok = 0; else off += (size_t)w; }
		if (close(fd)) ok = 0;
		if (ok && rename(tp, p)) ok = 0;
		if (!ok) unlink(tp);
	}
	if (f) fclose(f);
	free(t.s);
	return ok;
}

static const char *mib_cli = "/usr/bin/omci_mib";            /* --omci-mib PATH ('' = no build; --selftest: a fake) */
#define MIB_DOC_NAME "mib.json"
#define MIB_DOC_MAX (1024 * 1024)                             /* the stripper's own input limit (omng_strip STRIP_MAX_FILE) */
#define MIB_BUILD_MS 90000                                    /* omci_mib --build: a cold build is up to ~22 s on the unit */
#define CHANGE_FORCE_SLOW 10                                  /* a change-tier pass at the latest at the 10th slow tick */
static char mib_prev_key[96], mib_done_key[96];
static int mib_have_prev, mib_dumps;
static long mib_builds;                                       /* omci_mib runs (the selftest counts them) */
static dev_t mibdoc_dev; static ino_t mibdoc_ino; static long long mibdoc_mt = -1; static off_t mibdoc_size;

/* omci_mib's exit when it deferred the reading (src/mib/omci_mib.uc: omcid's mib.state says its MIB was reset < 15 s ago —
   nothing read, nothing written). */
#define MIB_CLI_DEFERRED 5
static int mib_key_doc(char *key, size_t kn)
{
	if (!omng_dir || !*omng_dir) return -1;
	char path[600]; snprintf(path, sizeof path, "%s/omcid.json", omng_dir);
	struct sb t = { 0 }; sb_file_max(&t, path, 64 * 1024);
	if (!t.s) return -1;
	int rc = -1;
	const char *pp = strstr(t.s, "\"pid\":"), *ms = strstr(t.s, "\"mib_state\":{");
	long pid = pp ? strtol(pp + 6, NULL, 10) : 0;
	if (pid > 0 && ms) {
		char cp[64], cl[256] = { 0 }; snprintf(cp, sizeof cp, "/proc/%ld/cmdline", pid);
		FILE *f = fopen(cp, "re");
		if (f) { size_t n = fread(cl, 1, sizeof cl - 1, f); cl[n] = 0; fclose(f); }
		const char *b = strrchr(cl, '/'); b = b ? b + 1 : cl;          /* argv[0] (NUL-terminated in the cmdline) */
		const char *ds = strstr(ms, "\"data_sync\":"), *rs = strstr(ms, "\"resets\":{");
		const char *ol = rs ? strstr(rs, "\"olt\":") : NULL;
		if (!strcmp(b, "omcid") && ds && ol && ds - ms < 200 && ol - rs < 40) {
			long sync = strtol(ds + 12, NULL, 10), olt = strtol(ol + 6, NULL, 10);
			snprintf(key, kn, "sync=0x%02lx resets=%ld", sync & 0xff, olt);
			rc = 0;
		}
	}
	free(t.s);
	return rc;
}
static long mib_doc_keys;                                     /* keys read from omcid.json (the selftest counts them) */
/* omci_mib --build: 0 done (built or confirmed), 4 another build holds the lock, 5 deferred: omcid's MIB was reset moments
   ago (nothing read, nothing written), TOOL_MEM_SHORT not run: the unit short of memory (nothing read, nothing written), else -1
   with `why` */
static int mib_build(char *why, size_t whyn)
{
	char *argv[] = { (char *)mib_cli, "--build", NULL };
	struct sb o = { 0 }; int to = 0;
	mib_builds++;
	int rc = run_capture(argv, &o, 64 * 1024, MIB_BUILD_MS, &to, why, whyn, "omci_mib");
	free(o.s);
	if (!rc) return 0;
	if (run_exit == 4) return 4;
	if (run_exit == MIB_CLI_DEFERRED) return MIB_CLI_DEFERRED;
	if (run_exit == TOOL_MEM_SHORT) return TOOL_MEM_SHORT;
	if (run_exit == 2) snprintf(why, whyn, "omci_mib: omcid did not answer the MIB request (exit 2)");
	return -1;
}
static int mib_doc_strip(const char *path, off_t size, struct sb *txt, char *why, size_t whyn, long *blanked)
{
	if (size > MIB_DOC_MAX) { snprintf(why, whyn, "%lld bytes, over %d", (long long)size, MIB_DOC_MAX); return -1; }
	struct sb out = { 0 }, j = { 0 };
	omng_strips++;
	int rc = strip_run("mib", path, &out, MIB_DOC_MAX, why, whyn);
	if (!rc && (out.n < 3 || out.s[0] != '{' || out.s[out.n - 1] != '\n' || out.s[out.n - 2] != '}' || memchr(out.s, '\n', out.n) != out.s + out.n - 1)) {
		snprintf(why, whyn, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	/* the hex exemption follows what the stripper kept in THIS mode: diagnostic values always, personal ones with consent */
	int hexmode = HEXOK_DIAG | (O.personal ? HEXOK_PERSONAL : 0);
	if (!rc && json_blank_x(out.s, out.n, &j, blanked, hexmode)) { snprintf(why, whyn, "the stripper's output does not parse as JSON"); rc = -1; }
	size_t outn = out.n;
	free(out.s);
	if (!rc) {
		sb_printf(txt, "===== omci-ng %s (tool mib; %s %s%s; %zu bytes; %ld credential value(s) blanked) =====\n", MIB_DOC_NAME,
		          O.personal ? "personal values KEPT (user consent), secret values removed by" : "only the values classed diagnostic kept by", STRIP_LABEL,
		          O.personal ? " --keep-personal" : ", no consent", outn, *blanked);
		sb_add(txt, j.s, j.n); sb_puts(txt, "\n");
	}
	free(j.s);
	return rc ? -1 : 0;
}
static void mib_collect(struct sb *b, long tick, const char *key, int settled)
{
	if (!omng_dir || !*omng_dir) return;
	char path[600]; struct stat st;
	snprintf(path, sizeof path, "%s/%s", omng_dir, MIB_DOC_NAME);
	if (lstat(path, &st) || !S_ISREG(st.st_mode)) {
		if (settled) sb_printf(b, "== omci-mib: no %s after the build (key %s) — NOT COLLECTED\n", path, key ? key : "-");
		return;
	}
	long long mt = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
	if (st.st_dev == mibdoc_dev && st.st_ino == mibdoc_ino && mt == mibdoc_mt && st.st_size == mibdoc_size) {
		if (settled) sb_printf(b, "== omci-mib: key %s settled; %s unchanged since collection %d\n", key ? key : "-", MIB_DOC_NAME, mib_dumps);
		return;
	}
	char why[200]; long bl = 0;
	mib_dumps++;
	struct sb sec = { 0 };
	sb_printf(&sec, "# omci-mib: collection %d at tick %ld (%s%s%s)\n", mib_dumps, tick, settled ? "the MIB key settled: " : "mib.json changed",
	          settled ? "key " : "", settled && key ? key : "");
	size_t pre = sec.n;
	if (mib_doc_strip(path, st.st_size, &sec, why, sizeof why, &bl)) {
		sb_printf(b, "== omci-mib: %s collection %d NOT COLLECTED: %s — only the stripper's output is ever stored\n", MIB_DOC_NAME, mib_dumps, why);
		if (!stop_flag) { mibdoc_dev = st.st_dev; mibdoc_ino = st.st_ino; mibdoc_mt = mt; mibdoc_size = st.st_size; }   /* a stop: next tick */
		free(sec.s);
		return;
	}
	mibdoc_dev = st.st_dev; mibdoc_ino = st.st_ino; mibdoc_mt = mt; mibdoc_size = st.st_size;
	if (mib_log_put(tick, sec.s, sec.n))
		sb_printf(b, "== omci-mib: %s collection %d (%s): %zu bytes, %ld credential value(s) blanked -> %s\n", MIB_DOC_NAME, mib_dumps,
		          settled && key ? key : "changed", sec.n - pre, bl, MIB_LOG_NAME);
	else { sb_puts(b, "== omci-mib: mib.log is full or not writable — the collection is in this snapshot\n"); sb_add(b, sec.s, sec.n); }
	free(sec.s);
}
/* One slow tick. Returns 1 when the MIB key SETTLED on a new value this tick (the change tier is due). */
static int emit_mib(struct sb *b, long tick)
{
	char key[96], why[200];
	int settled = 0;
	if (!omng_dir || !*omng_dir) return 0;                    /* --omci-ng-dir '': no key, no collection */
	if (mib_key_doc(key, sizeof key)) { sb_puts(b, "== omci-mib: no MIB key (omcid not running)\n"); mib_have_prev = 0; }
	else {
		mib_doc_keys++;
		int stable = mib_have_prev && !strcmp(key, mib_prev_key), due = stable && strcmp(key, mib_done_key);
		snprintf(mib_prev_key, sizeof mib_prev_key, "%s", key); mib_have_prev = 1;
		if (!due)
			sb_printf(b, "== omci-mib: key %s %s\n", key, !stable ? "(changed since the last slow tick: waiting for it to settle)"
			          : "(unchanged since the last collection)");
		else {
			settled = 1;
			snprintf(mib_done_key, sizeof mib_done_key, "%s", key);
			int br = (mib_cli && *mib_cli) ? (access(mib_cli, X_OK) ? -2 : mib_build(why, sizeof why)) : -3;
			if (br == 4) { mib_done_key[0] = 0; sb_printf(b, "== omci-mib: key %s settled; omci_mib --build: another build holds its lock — retried at the next slow tick\n", key); }
			else if (br == MIB_CLI_DEFERRED) { mib_done_key[0] = 0; sb_printf(b, "== omci-mib: key %s settled; omci_mib --build: omcid's MIB was reset moments ago — retried at the next slow tick\n", key); }
			else if (br == TOOL_MEM_SHORT) { mib_done_key[0] = 0; sb_printf(b, "== omci-mib: key %s settled; omci_mib --build: not run, the unit is short of memory (MemAvailable %ld kB) — retried at the next slow tick\n", key, mem_avail_read()); }
			else if (br == -2) sb_printf(b, "== omci-mib: key %s settled; %s is not installed (omci-utils-ng-assist) — the last mib.json is collected if it changed\n", key, mib_cli);
			else if (br == -1) sb_printf(b, "== omci-mib: key %s settled; the build failed: %s\n", key, why);
		}
	}
	mib_collect(b, tick, settled ? key : NULL, settled);
	return settled;
}
/* the change tier: due when the MIB settled (emit_mib returned 1), at the latest at the CHANGE_FORCE_SLOW-th slow tick of the
   run, and — with no MIB key at all (omcid down) — at the second slow tick and every CHANGE_FORCE_SLOW after */
static long change_passes;
static void pin(long t);
static void change_pass_in_snapshot(struct sb *body, long tick, const char *pass, size_t n)
{
	sb_printf(body, "== change tier, pass %ld: %s is full or not writable — the pass is in this snapshot (kept from rotation)\n",
	          change_passes, CHANGE_LOG_NAME);
	sb_add(body, pass, n);
	pin(tick);
}
static const char *change_due(long slow_idx, int mib_settled, int have_key)
{
	if (mib_settled) return "the MIB settled on a new key";
	if (!change_passes && slow_idx >= CHANGE_FORCE_SLOW) return "no settled MIB by the 10th slow tick";
	if (!have_key && slow_idx >= 1 && (slow_idx - 1) % CHANGE_FORCE_SLOW == 0) return "no MIB key: periodic";
	return NULL;
}

#define SYS_MAX_BYTES (64 * 1024)
static const struct { const char *path; int every, consent; } SYSFILES[] = {
	{ "/proc/meminfo", 1, 0 }, { "/proc/vmstat", 1, 0 }, { "/proc/softirqs", 1, 0 }, { "/proc/loadavg", 1, 0 },
	{ "/proc/stat", 1, 0 }, { "/proc/net/dev", 1, 0 }, { "/proc/net/snmp", 1, 0 }, { "/proc/net/softnet_stat", 1, 0 },
	{ "/proc/sys/net/netfilter/nf_conntrack_count", 1, 0 }, { "/proc/sys/fs/file-nr", 1, 0 }, { "/proc/net/arp", 1, 0 },
	{ "/proc/net/netstat", 10, 0 }, { "/proc/net/snmp6", 10, 0 }, { "/proc/buddyinfo", 10, 0 },
	{ "/proc/zoneinfo", 10, 0 }, { "/proc/net/route", 10, 1 }, { "/proc/net/ipv6_route", 10, 1 },
	{ "/proc/net/if_inet6", 10, 1 }, { "/proc/iomem", 10, 0 } };
static const struct { const char *path, *absent; } OURFILES[] = {
	{ "/proc/gpon_island", "no GPON island in this kernel (a single-CPU kernel, or a build without it)" },
	{ "/proc/driver/sfp_i2c/stats", "mod_sfp_i2c is not loaded, or its stats view was not created" } };
static const char *sys_root = "";                            /* --selftest points it at a fixture tree */
static void emit_ourfiles(struct sb *b)
{
	for (size_t i = 0; i < NELEM(OURFILES); i++) {
		char p[600]; snprintf(p, sizeof p, "%s%s", sys_root, OURFILES[i].path);
		if (access(p, R_OK)) { sb_printf(b, "== %s not present: %s\n", OURFILES[i].path, OURFILES[i].absent); continue; }
		sb_printf(b, "===== %s =====\n", OURFILES[i].path);
		size_t n0 = b->n;
		if (sb_file_max(b, p, SYS_MAX_BYTES)) sb_printf(b, "\n# (cut at %d bytes)\n", SYS_MAX_BYTES);
		else if (b->n > n0 && b->s[b->n - 1] != '\n') sb_puts(b, "\n");
	}
}
static char rxev_key[256];                                   /* the counts of the copy last written whole: `kind=count;` per kind */
static long rxev_key_tick = -1;                              /* the tick that carried it */
static int rxev_absent_said;
static void rxev_counts(const char *s, char *key, size_t cap)
{
	size_t n = 0; key[0] = 0;
	for (const char *l = s; l && *l;) {
		const char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
		if (len > 5 && !strncmp(l, "kind=", 5)) {
			const char *c = memmem(l, len, " count=", 7);
			int kl = (int)strcspn(l + 5, " \n"), cl = c ? (int)strcspn(c + 7, " \n") : 0;
			int w = snprintf(key + n, cap - n, "%.*s=%.*s;", kl, l + 5, cl, c ? c + 7 : "");
			if (w < 0 || (size_t)w >= cap - n) break;
			n += (size_t)w;
		}
		l = e ? e + 1 : NULL;
	}
}
static void emit_rx_events(struct sb *b, long tick, int whole)
{
	char p[600]; snprintf(p, sizeof p, "%s/optic/rx_events", proc_root);
	if (access(p, R_OK)) {
		if (!rxev_absent_said || whole) sb_printf(b, "== %s not present: the optic driver has no receive-path event counters (a build without them)\n", p);
		rxev_absent_said = 1;
		return;
	}
	struct sb t = { 0 }; sb_file(&t, p);
	char key[sizeof rxev_key]; rxev_counts(t.s ? t.s : "", key, sizeof key);
	if (!whole && rxev_key_tick >= 0 && !strcmp(key, rxev_key))
		sb_printf(b, "== %s: counts unchanged since tick %ld\n", p, rxev_key_tick);
	else {
		sb_printf(b, "===== %s =====\n", p);
		if (t.s) { sb_add(b, t.s, t.n); if (t.n && t.s[t.n - 1] != '\n') sb_puts(b, "\n"); }
		snprintf(rxev_key, sizeof rxev_key, "%s", key); rxev_key_tick = tick;
	}
	free(t.s);
}
static void emit_sysfiles(struct sb *b, long slow_idx)
{
	emit_ourfiles(b);
	for (size_t i = 0; i < NELEM(SYSFILES); i++) {
		if (slow_idx % SYSFILES[i].every) continue;
		char p[600]; snprintf(p, sizeof p, "%s%s", sys_root, SYSFILES[i].path);
		if (access(p, R_OK)) {
			sb_printf(b, "== %s not present: %s\n", SYSFILES[i].path, errno == ENOENT ? "this kernel has no such file" : strerror(errno));
			continue;
		}
		if (SYSFILES[i].consent && !O.personal) { sb_printf(b, "== %s NOT COLLECTED: addresses as hex words (personal) — only with the user's consent\n", SYSFILES[i].path); continue; }
		sb_printf(b, "===== %s =====\n", SYSFILES[i].path);
		size_t n0 = b->n;
		if (sb_file_max(b, p, SYS_MAX_BYTES)) sb_printf(b, "\n# (cut at %d bytes)\n", SYS_MAX_BYTES);
		else if (b->n > n0 && b->s[b->n - 1] != '\n') sb_puts(b, "\n");
	}
}
/* every interface's whole /sys/class/net/<if>/statistics directory and its link attributes, one line each (slow tier) */
static void emit_netstat(struct sb *b)
{
	char base[600]; snprintf(base, sizeof base, "%s/sys/class/net", sys_root);
	DIR *d = opendir(base); if (!d) return;
	char *names[64]; int n = 0; struct dirent *de;
	while ((de = readdir(d)) && n < 64) if (de->d_name[0] != '.') names[n++] = xstrdup(de->d_name);
	closedir(d);
	qsort(names, (size_t)n, sizeof names[0], cmp_cstr);
	for (int i = 0; i < n; i++) {
		static const char *const attr[] = { "mtu", "speed", "duplex", "flags", "tx_queue_len", "carrier_changes", "carrier_up_count", "carrier_down_count", "link_mode", "type" };
		sb_printf(b, "netstat %s", names[i]);
		for (size_t k = 0; k < NELEM(attr); k++) {
			char p[900], v[64]; snprintf(p, sizeof p, "%s/%s/%s", base, names[i], attr[k]); read_str(p, v, sizeof v);
			if (v[0]) sb_printf(b, " %s=%s", attr[k], v);
		}
		char sd[800]; snprintf(sd, sizeof sd, "%s/%s/statistics", base, names[i]);
		DIR *s = opendir(sd); char *st[64]; int ns = 0;
		while (s && (de = readdir(s)) && ns < 64) if (de->d_name[0] != '.') st[ns++] = xstrdup(de->d_name);
		if (s) closedir(s);
		qsort(st, (size_t)ns, sizeof st[0], cmp_cstr);
		for (int k = 0; k < ns; k++) { char p[1200], v[64]; snprintf(p, sizeof p, "%s/%s", sd, st[k]); read_str(p, v, sizeof v); sb_printf(b, " %s=%s", st[k], v); free(st[k]); }
		sb_puts(b, "\n"); free(names[i]);
	}
}
static const char *ubus_path;                                /* ubusd's socket (NULL: libubus's default); "" = no ubus (the selftest, the host harnesses) */
struct ub_reply { struct sb *out; size_t cap; int big, bad; };
static void ub_got_data(struct ubus_request *req, int type, struct blob_attr *msg)
{
	(void)type;
	struct ub_reply *r = req->priv;
	if (!msg || r->big || r->bad) return;
	char *s = blobmsg_format_json_indent(msg, true, 0);
	if (!s) { r->bad = 1; return; }
	size_t n = strlen(s);
	if (r->out->n + n + 1 > r->cap) r->big = 1;
	else { sb_add(r->out, s, n); sb_puts(r->out, "\n"); }
	free(s);
}
static int ub_call(const char *obj, const char *method, struct sb *out, size_t cap, int ms, char *why, size_t whyn)
{
	if (stop_flag) {                                         /* as run_capture: stopping — the stop path's work first */
		long left = stop_phase ? stop_left_ms() - stop_reserve_ms : 0;
		if (left <= 0) { snprintf(why, whyn, "ubus not run: the logger is stopping"); return -1; }
		if (left < ms) ms = (int)left;
	}
	static struct blob_buf empty;
	blob_buf_init(&empty, 0);
	struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
	struct ubus_context *ctx = ub_begin(ubus_path, ms);
	struct ub_reply r = { out, cap, 0, 0 };
	uint32_t id; int rc = -1, ex = 255;
	if (ctx && !ub_alarm) {
		if ((rc = ubus_lookup_id(ctx, obj, &id))) ex = rc & 0xff;
		else {
			long left = ms - ms_since(&t0);
			rc = ubus_invoke(ctx, id, method, empty.head, ub_got_data, &r, left > 0 ? (int)left : 1);
			if (rc) ex = (256 - rc) & 0xff;
		}
	}
	int late = rc && (ub_alarm || rc == UBUS_STATUS_TIMEOUT);    /* (an answer complete before a late alarm stands) */
	ub_end(ctx);
	if (late) { snprintf(why, whyn, "ubus did not answer within %d ms", ms); return -1; }
	if (rc) { snprintf(why, whyn, "ubus refused it (exit %d)", ex); return -1; }
	if (r.big) { snprintf(why, whyn, "ubus printed more than %zu bytes", cap); return -1; }
	if (r.bad) { snprintf(why, whyn, "the reply could not be printed as JSON"); return -1; }
	return 0;
}
/* ubus documents (netifd's and procd's view), CHANGE tier: one ub_call each; masked by pd_mask like everything (addresses, MACs,
   the host name); with consent as printed. Credentials: blanked by json_blank() too. */
static void emit_ubus(struct sb *b)
{
	static const char *const call[][3] = { { "network.interface", "dump", "snapshot: ubus network.interface dump" },
	                                       { "network.device", "status", "snapshot: ubus network.device status" },
	                                       { "system", "board", "snapshot: ubus system board" },
	                                       { "system", "info", "snapshot: ubus system info" } };   /* not `service list`: it prints
	                                                         every daemon's argv, where a credential has no name for json_blank to see */
	if (ubus_path && !*ubus_path) return;
	for (size_t i = 0; i < NELEM(call); i++) {
		struct sb o = { 0 }, j = { 0 }; char why[160]; long bl = 0;
		PW_DOING(call[i][2]);
		int rc = ub_call(call[i][0], call[i][1], &o, 128 * 1024, 5000, why, sizeof why);
		if (rc) sb_printf(b, "== ubus call %s %s NOT COLLECTED: %s\n", call[i][0], call[i][1], why);
		else if (json_blank(o.s ? o.s : "", o.n, &j, &bl)) sb_printf(b, "== ubus call %s %s NOT COLLECTED: not one JSON document (fail closed)\n", call[i][0], call[i][1]);
		else sb_printf(b, "===== ubus call %s %s (%ld credential value(s) blanked) =====\n%s\n", call[i][0], call[i][1], bl, j.s ? j.s : "");
		free(o.s); free(j.s);
	}
}

/* copy the value of `<key>=` from a space-separated key=value reply into dst (empty if absent) */
static void reply_field(char *dst, size_t cap, const char *reply, const char *key)
{
	dst[0] = 0;
	size_t kl = strlen(key);
	for (const char *p = strstr(reply, key); p; p = strstr(p + kl, key)) {
		if ((p == reply || p[-1] == ' ' || p[-1] == '\n') && p[kl] == '=') {
			const char *v = p + kl + 1; size_t i = 0;
			while (v[i] && v[i] != ' ' && v[i] != '\n' && i + 1 < cap) { dst[i] = v[i]; i++; }
			dst[i] = 0; return;
		}
	}
}
static void emit_gem_traffic(struct sb *b)
{
	struct sb t = { 0 }; slow_table(b, "gpe_gem_port", &t);       /* the slow tier's own capture of this tick */
	if (!t.s || !t.n) { free(t.s); return; }
	sb_puts(b, "===== per-GEM traffic (gpegtcg <i>) =====\n");
	char *save = NULL;
	for (char *ln = strtok_r(t.s, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
		char *q = ln; while (*q == ' ' || *q == '\t') q++;
		if (!isdigit((unsigned char)*q)) continue;            /* skip the header; data rows start with the GEM PORT ID */
		char *end; long id = strtol(q, &end, 10);
		q = end; while (*q == ' ' || *q == '\t') q++;
		if (!isdigit((unsigned char)*q)) continue;            /* 2nd column = GEM PORT IDX; gpegtcg is keyed on the index */
		long idx = strtol(q, NULL, 10);
		char cmd[32]; snprintf(cmd, sizeof cmd, "gpegtcg %ld", idx);
		const char *r = cli(K_ONU, cmd);
		if (!r || !*r) { sb_printf(b, "gem idx=%ld port_id=%ld status=missing\n", idx, id); continue; }
		char rb[48], tb[48], rf[48], tf[48], ec[16];
		reply_field(rb, sizeof rb, r, "rx_bytes"); reply_field(tb, sizeof tb, r, "tx_bytes");
		reply_field(rf, sizeof rf, r, "rx_frames"); reply_field(tf, sizeof tf, r, "tx_frames");
		reply_field(ec, sizeof ec, r, "errorcode");
		sb_printf(b, "gem idx=%ld port_id=%ld rx_bytes=%s tx_bytes=%s rx_frames=%s tx_frames=%s errorcode=%s\n",
		          idx, id, rb[0] ? rb : "?", tb[0] ? tb : "?", rf[0] ? rf : "?", tf[0] ? tf : "?", ec[0] ? ec : "?");
	}
	free(t.s);
}

static void emit_bp_traffic(struct sb *b)
{
	struct sb t = { 0 }; slow_table(b, "gpe_bridgeport", &t);     /* the slow tier's own capture of this tick */
	if (!t.s || !t.n) { free(t.s); return; }
	int c_no = -1, c_tt = -1, c_tp = -1, c_efm = -1, nports = 0;
	char *save = NULL;
	sb_puts(b, "===== per-bridge-port traffic (gpebptcg <i>) =====\n");
	for (char *ln = strtok_r(t.s, "\n", &save); ln && nports < 16; ln = strtok_r(NULL, "\n", &save)) {
		char *f[48]; int nf = 0;                              /* split on ';' keeping EMPTY fields (blank = 0 in this dump) */
		for (char *p = ln; nf < 48; ) { f[nf++] = p; char *e = strchr(p, ';'); if (!e) break; *e = 0; p = e + 1; }
		if (c_no < 0) {                                       /* the header names the columns: find ours by name */
			for (int i = 0; i < nf; i++) {
				if (!strcmp(f[i], "no")) c_no = i;
				else if (!strcmp(f[i], "tp_type")) c_tt = i;
				else if (!strcmp(f[i], "tp_pointer")) c_tp = i;
				else if (!strcmp(f[i], "egress_filter_mask")) c_efm = i;
			}
			continue;
		}
		if (c_no >= nf || !isdigit((unsigned char)*f[c_no])) continue;
		long no = strtol(f[c_no], NULL, 10), tt = c_tt >= 0 && c_tt < nf ? strtol(f[c_tt], NULL, 10) : -1;
		long tp = c_tp >= 0 && c_tp < nf ? strtol(f[c_tp], NULL, 10) : -1;
		long efm = c_efm >= 0 && c_efm < nf ? strtol(f[c_efm], NULL, 10) : -1;
		const char *role = tt == 0 && tp == 4 ? "ip-host" : tt == 0 ? "lan" : tt == 3 ? "gem" : tt == 2 ? "pmapper" : "?";
		char cmd[32]; snprintf(cmd, sizeof cmd, "gpebptcg %ld", no);
		const char *r = cli(K_ONU, cmd);
		nports++;
		if (!r || !*r) { sb_printf(b, "bp idx=%ld role=%s tp_type=%ld tp=%ld status=missing\n", no, role, tt, tp); continue; }
		char ld[32], ig[32], id[32], eg[32], ed[32], ec[16];
		reply_field(ld, sizeof ld, r, "learning_discard"); reply_field(ig, sizeof ig, r, "ibp_good");
		reply_field(id, sizeof id, r, "ibp_discard"); reply_field(eg, sizeof eg, r, "ebp_good");
		reply_field(ed, sizeof ed, r, "ebp_discard"); reply_field(ec, sizeof ec, r, "errorcode");
		sb_printf(b, "bp idx=%ld role=%s tp_type=%ld tp=%ld egress_filter_mask=0x%03lx ibp_good=%s ibp_discard=%s ebp_good=%s "
		          "ebp_discard=%s learning_discard=%s errorcode=%s\n", no, role, tt, tp, efm < 0 ? 0L : efm,
		          ig[0] ? ig : "?", id[0] ? id : "?", eg[0] ? eg : "?", ed[0] ? ed : "?", ld[0] ? ld : "?", ec[0] ? ec : "?");
	}
	free(t.s);
}

static void emit_mgmt_probe(struct sb *b)
{
	char *argv[4] = { "/usr/sbin/omng", "mgmt_probe", "--json", NULL };
	struct sb out = { 0 };
	char why[160];
	int to = 0;
	if (access(argv[0], X_OK)) return;                         /* omng not installed: nothing to say */
	if (run_capture(argv, &out, 8 * 1024, 5000, &to, why, sizeof why, "mgmt_probe"))
		sb_printf(b, "== mgmt-probe NOT COLLECTED: %s\n", why);
	else {
		sb_puts(b, "===== mgmt VLAN probe (omng mgmt_probe) =====\n");
		sb_add(b, out.s, out.n);
	}
	free(out.s);
}

/* the active GEM port IDs (1st column of this tick's gpe_gem_port table) as a --gem-ids list in ids[cap]: how many (0 = none
   known). vlan_hw and qos_hw walk exactly these, so neither walks all 4096 IDs; read once per slow tick for both */
static int active_gem_ids(const struct sb *b, char *ids, size_t cap)
{
	size_t il = 0; int nids = 0;
	struct sb t = { 0 }; slow_table(b, "gpe_gem_port", &t);       /* the same capture emit_gem_traffic walked */
	char *save = NULL;
	ids[0] = 0;
	for (char *ln = t.s ? strtok_r(t.s, "\n", &save) : NULL; ln && nids < 64; ln = strtok_r(NULL, "\n", &save)) {
		char *q = ln; while (*q == ' ' || *q == '\t') q++;
		if (!isdigit((unsigned char)*q)) continue;             /* skip the header; data rows start with the GEM PORT ID */
		long id = strtol(q, NULL, 10);
		int w = snprintf(ids + il, cap - il, "%s%ld", il ? "," : "", id);
		if (w < 0 || (size_t)w >= cap - il) { ids[il] = 0; break; }
		il += (size_t)w; nids++;
	}
	free(t.s);
	return nids;
}

/* omng <tool> --gem-ids <ids> (or --gem-max 0 with none known: the other tables still print) */
static void gem_argv(char *argv[6], const char *tool, const char *ids, int nids)
{
	int k = 0;
	argv[k++] = "/usr/sbin/omng"; argv[k++] = (char *)tool;
	if (nids) { argv[k++] = "--gem-ids"; argv[k++] = (char *)ids; }
	else { argv[k++] = "--gem-max"; argv[k++] = "0"; }
	argv[k] = NULL;
}

static void emit_vlan_hw(struct sb *b, const char *ids, int nids)
{
	if (access("/usr/sbin/omng", X_OK)) return;                /* omng not installed: nothing to say */
	char *argv[6];
	gem_argv(argv, "vlan_hw", ids, nids);
	struct sb out = { 0 }; char why[160]; int to = 0;
	if (run_capture(argv, &out, VLAN_HW_MAX, 8000, &to, why, sizeof why, "vlan_hw"))
		sb_printf(b, "== vlan_hw NOT COLLECTED: %s\n", why);
	else {
		sb_puts(b, "===== VLAN hardware tables (omng vlan_hw) =====\n");
		struct sb j = { 0 }; long bl = 0;
		if (!json_blank(out.s, out.n, &j, &bl)) {              /* every field is diagnostic; json_blank is defence only */
			sb_add(b, j.s, j.n);
			if (out.n && j.n && j.s[j.n - 1] != '\n') sb_puts(b, "\n");
			if (bl) sb_printf(b, "# vlan_hw: %ld credential-shaped value(s) blanked\n", bl);
		} else sb_add(b, out.s, out.n);                        /* not one JSON object: store as read (pd_mask still runs) */
		free(j.s);
	}
	free(out.s);
}

/* The packet engine's QoS hardware read back (omng qos_hw): the T-CONTs, the egress queues with their scheduler paths, shapers
 * and thresholds, the meters, each GEM port's queue — and every queue's OWN discards per colour (frames dropped because that
 * queue's threshold was exceeded; cumulative since the driver started: difference two slow ticks), with their sums per direction
 * in `drops` (up = the T-CONTs' queues, down = the router port's). The whole document (~50 KB) only when `full` — a run's first
 * slow tick and every QOS_HW_FULL_EVERY-th, so a MIB reset's new set-up shows within that span —, else `omng qos_hw --drops`
 * (`drops` and only the queues that dropped: a few hundred bytes), so the slow ticks a report keeps cover as long a time as
 * before. Read-only (getters on its own /dev/onu0 handle); every field is a number or a fixed word, all diagnostic: stored as
 * read. The GEM walk is bounded like vlan_hw's. Slow tier; outside the provisioned view a change pass copies (the discards move
 * every tick). */
#define QOS_HW_MAX (512 * 1024)                     /* = qos_hw's own document bound (omci-utils-ng src/qos_hw/qos_hw.c) */
#define QOS_HW_FULL_EVERY 30                        /* slow ticks: the whole document at index 0, 30, 60 … (30 min at 60 s) */
static void emit_qos_hw(struct sb *b, const char *ids, int nids, int full)
{
	if (access("/usr/sbin/omng", X_OK)) return;                /* omng not installed: nothing to say */
	char *argv[6];
	if (full) gem_argv(argv, "qos_hw", ids, nids);
	else { argv[0] = "/usr/sbin/omng"; argv[1] = "qos_hw"; argv[2] = "--drops"; argv[3] = NULL; }
	struct sb out = { 0 }; char why[160]; int to = 0;
	if (run_capture(argv, &out, QOS_HW_MAX, 8000, &to, why, sizeof why, "qos_hw"))
		sb_printf(b, "== qos_hw NOT COLLECTED: %s\n", why);
	else {
		sb_puts(b, full ? "===== QoS hardware and queue discards (omng qos_hw) =====\n"
		               : "===== queue discards (omng qos_hw --drops) =====\n");
		sb_add(b, out.s, out.n);
		if (out.n && out.s[out.n - 1] != '\n') sb_puts(b, "\n");
	}
	free(out.s);
}

/* ------------------------------------------------------------------ the snapshot */
static int once_mode;                                          /* --once: every tier, the change tier included */
/* WHICH ticks run the slow tier — slow_due() (beside track(), it reads the timeline): every --slow-every-th tick, or with the
   slow tier off ONE tick per dark stretch, the dark baseline. snapshot() decides once and says what it did in snap_slow, which the
   daemon loop hands to track() and the pack schedule (one decision, never two that could disagree). tick_up = the uptime the loop
   reads before the snapshot (track()'s `up`); -1 outside the loop (selftests, --once): uptime_s() then. */
static int slow_due(long tick, double up);
static int snap_slow;
static long slow_extra;                                       /* pulled-forward slow ticks this run (track() counts them) */
static long slow_index(long tick, int slow) { return O.slow_every > 0 ? tick / O.slow_every + slow_extra + (slow == 2) : 0; }
static double tick_up = -1;
static void emit_netifs(struct sb *b)
{
	char base[600]; snprintf(base, sizeof base, "%s/sys/class/net", sys_root);       /* (sys_root: the selftest's fixture tree) */
	DIR *d = opendir(base); if (!d) return;
	char *names[64]; int n = 0; struct dirent *de;
	while ((de = readdir(d)) && n < 64) if (de->d_name[0] != '.' && strcmp(de->d_name, "lo")) names[n++] = xstrdup(de->d_name);
	closedir(d);
	for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (strcmp(names[i], names[j]) > 0) { char *t = names[i]; names[i] = names[j]; names[j] = t; }
	/* the four counters from ONE /proc/net/dev read (the same dev_get_stats() values sysfs' statistics/ files print, both as
	   decimal): 2 opens per netdev + 1 instead of 6 per netdev every tick. A netdev that has no line there (gone between the two
	   reads, a fixture tree without the file) reads its sysfs files as before */
	char pd[640]; snprintf(pd, sizeof pd, "%s/proc/net/dev", sys_root);
	struct sb nd = { 0 }; sb_file(&nd, pd);
	for (int i = 0; i < n; i++) {
		static const char *const f[] = { "carrier", "operstate", "statistics/rx_packets", "statistics/tx_packets", "statistics/rx_errors", "statistics/tx_errors" };
		static const char *const k[] = { "carrier", "operstate", "rx", "tx", "rxe", "txe" };
		char st[4][24]; int have = 0;                         /* rx_packets, tx_packets, rx_errors, tx_errors from /proc/net/dev */
		size_t nl = strlen(names[i]);
		for (char *ln = nd.s; ln && *ln && !have; ln = strchr(ln, '\n') ? strchr(ln, '\n') + 1 : NULL) {
			char *q = ln; while (*q == ' ') q++;
			if (strncmp(q, names[i], nl) || q[nl] != ':') continue;   /* "  <name>: rx_bytes rx_packets rx_errs …" (a name has no ':') */
			char tok[16][24]; int nt = 0; q += nl + 1;
			while (nt < 16) {
				while (*q == ' ') q++;
				size_t w = strspn(q, "0123456789");
				if (!w || w >= sizeof tok[0]) break;
				memcpy(tok[nt], q, w); tok[nt][w] = 0; nt++; q += w;
			}
			if (nt < 11) break;                               /* not the layout: sysfs below */
			strcpy(st[0], tok[1]); strcpy(st[1], tok[9]); strcpy(st[2], tok[2]); strcpy(st[3], tok[10]);
			have = 1;
		}
		sb_printf(b, "netif %s", names[i]);
		for (size_t j = 0; j < NELEM(f); j++) {
			char p[1200], v[64];
			if (j >= 2 && have) snprintf(v, sizeof v, "%s", st[j - 2]);
			else { snprintf(p, sizeof p, "%s/%s/%s", base, names[i], f[j]); read_str(p, v, sizeof v); }
			sb_printf(b, " %s=%s", k[j], v);
		}
		sb_puts(b, "\n"); free(names[i]);
	}
	free(nd.s);
}
#define PROC_OFF_WHY "the /proc tier is off in this run (--no-proc; the logger's setting proc_dumps '0'): the /proc/driver dumps, the " \
                     "receive-path event counters, the kernel counter files, the interface statistics and the ubus documents are not read"
#define SYS_LOG_NAME "system.log"
#define SYS_LOG_EVERY 5                                        /* slow ticks between two lines (the first slow tick writes one) */
#define SYS_TOP 8                                              /* the largest processes named per line */
#define SYS_RPCD_MS 3000                                       /* rpcd's answer time budget (ub_call's bound) */
static long sys_log_max(void)
{
	long m = 256L * 1024;
	if (O.cap_kb > 0 && (long)O.cap_kb * 1024 / 16 < m) m = (long)O.cap_kb * 1024 / 16;
	return m;
}
/* the number after `key` at a line start of text ("MemAvailable:" … / "pgmajfault " …); -1 when absent */
static long sys_field(const char *text, const char *key)
{
	size_t kl = strlen(key);
	for (const char *l = text; l && *l; ) {
		if (!strncmp(l, key, kl)) { char *e; long v = strtol(l + kl, &e, 10); return e != l + kl ? v : -1; }
		const char *nl = strchr(l, '\n');
		l = nl ? nl + 1 : NULL;
	}
	return -1;
}
struct sysp { char comm[32]; long rss, anon; int fds; };
static int sys_fds(const char *pid)                            /* entries of /proc/<pid>/fd, -1 unreadable */
{
	char p[900]; snprintf(p, sizeof p, "%s/proc/%s/fd", sys_root, pid);
	DIR *d = opendir(p); if (!d) return -1;
	int n = 0; struct dirent *de;
	while ((de = readdir(d))) if (de->d_name[0] != '.') n++;
	closedir(d);
	return n;
}
static int cmp_sysp(const void *a, const void *b)
{
	const struct sysp *x = a, *y = b;
	return (x->rss < y->rss) - (x->rss > y->rss);
}
/* every user process (a kernel thread has no resident memory: left out) -> *out (the caller frees it); their count */
static int sys_procs(struct sysp **out)
{
	char base[600]; snprintf(base, sizeof base, "%s/proc/", sys_root);   /* (a directory: the trailing slash) */
	DIR *d = opendir(base); struct dirent *de;
	struct sysp *rows = NULL; int n = 0, cap = 0;
	long pagekb = sysconf(_SC_PAGESIZE) / 1024; if (pagekb <= 0) pagekb = 4;
	while (d && (de = readdir(d))) {
		if (!isdigit((unsigned char)de->d_name[0])) continue;
		char p[900], st[512], sm[128];
		snprintf(p, sizeof p, "%s%s/stat", base, de->d_name);
		int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) continue;
		ssize_t r = read(fd, st, sizeof st - 1); close(fd);
		if (r <= 0) continue;
		st[r] = 0;
		char *lp = strchr(st, '('), *rp = strrchr(st, ')'); if (!lp || !rp || rp < lp) continue;
		snprintf(p, sizeof p, "%s%s/statm", base, de->d_name);
		if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0) continue;
		r = read(fd, sm, sizeof sm - 1); close(fd);
		if (r <= 0) continue;
		sm[r] = 0;
		unsigned long size_pg, res_pg, shr_pg;
		if (sscanf(sm, "%lu %lu %lu", &size_pg, &res_pg, &shr_pg) != 3 || !res_pg) continue;
		if (n == cap) { cap = cap ? cap * 2 : 64; rows = xrealloc(rows, sizeof *rows * (size_t)cap); }
		struct sysp *s = &rows[n++];
		memset(s, 0, sizeof *s);
		snprintf(s->comm, sizeof s->comm, "%.*s", (int)(rp - lp - 1), lp + 1);
		for (char *c = s->comm; *c; c++) if (!isgraph((unsigned char)*c) || *c == ',' || *c == ':' || *c == '=') *c = '_';
		s->rss = (long)res_pg * pagekb;
		s->anon = (long)(res_pg > shr_pg ? res_pg - shr_pg : 0) * pagekb;
		s->fds = (!strcmp(s->comm, "uhttpd") || !strcmp(s->comm, "rpcd") || !strcmp(s->comm, "ubusd")) ? sys_fds(de->d_name) : -1;
	}
	if (d) closedir(d);
	*out = rows;
	return n;
}
/* the largest user processes as "comm rss/anon kB, …" (the memory-low kernel-log line) */
static void sys_top_text(char *out, size_t cap, int k)
{
	struct sysp *rows = NULL; int n = sys_procs(&rows);
	size_t o = 0; out[0] = 0;
	qsort(rows, (size_t)n, sizeof *rows, cmp_sysp);
	for (int i = 0; i < n && i < k && o + 1 < cap; i++) {
		int w = snprintf(out + o, cap - o, "%s%s %ld/%ld kB", i ? ", " : "", rows[i].comm, rows[i].rss, rows[i].anon);
		if (w < 0 || (size_t)w >= cap - o) { out[o] = 0; break; }
		o += (size_t)w;
	}
	free(rows);
}
static void sys_line(struct sb *t)
{
	struct sb m = { 0 }, v = { 0 }; char p[600];
	snprintf(p, sizeof p, "%s/proc/meminfo", sys_root); sb_file_max(&m, p, 8192);
	snprintf(p, sizeof p, "%s/proc/vmstat", sys_root); sb_file_max(&v, p, 16384);
	const char *mt = m.s ? m.s : "", *vt = v.s ? v.s : "";
	sb_printf(t, "up=%.0f avail=%ld free=%ld cached=%ld shmem=%ld slab=%ld sunreclaim=%ld", uptime_s(), sys_field(mt, "MemAvailable:"),
	          sys_field(mt, "MemFree:"), sys_field(mt, "Cached:"), sys_field(mt, "Shmem:"), sys_field(mt, "Slab:"), sys_field(mt, "SUnreclaim:"));
	struct statvfs sv; snprintf(p, sizeof p, "%s/tmp/", sys_root);
	if (!statvfs(p, &sv) && sv.f_frsize)
		sb_printf(t, " tmp_used=%llu tmp_free=%llu", (unsigned long long)(sv.f_blocks - sv.f_bfree) * sv.f_frsize / 1024,
		          (unsigned long long)sv.f_bavail * sv.f_frsize / 1024);
	else sb_puts(t, " tmp_used=-1 tmp_free=-1");
	char la[64]; snprintf(p, sizeof p, "%s/proc/loadavg", sys_root); read_str(p, la, sizeof la);
	sb_printf(t, " load1=%.*s", la[0] ? (int)strcspn(la, " ") : 1, la[0] ? la : "-");
	long rf = sys_field(vt, "workingset_refault_file ");
	if (rf < 0) rf = sys_field(vt, "workingset_refault ");
	sb_printf(t, " majflt=%ld refault=%ld oom_kill=%ld", sys_field(vt, "pgmajfault "), rf, sys_field(vt, "oom_kill "));
	free(m.s); free(v.s);
	struct sysp *rows = NULL; int n = sys_procs(&rows);
	sb_printf(t, " procs=%d", n);
	if (ubus_path && !*ubus_path) sb_puts(t, " rpcd_ms=off");
	else {
		struct sb o = { 0 }; char why[160]; struct timespec t0;
		PW_DOING("system.log: rpcd's answer time");
		clock_gettime(CLOCK_MONOTONIC, &t0);
		int rc = ub_call("uci", "configs", &o, 16384, SYS_RPCD_MS, why, sizeof why);
		long ms = ms_since(&t0);
		if (!rc) sb_printf(t, " rpcd_ms=%ld", ms);
		else sb_puts(t, strstr(why, "did not answer") ? " rpcd_ms=timeout" : " rpcd_ms=error");
		free(o.s);
	}
	static const char *const WEB[] = { "uhttpd", "rpcd", "ubusd" };
	sb_puts(t, " web=");
	for (size_t w = 0; w < NELEM(WEB); w++) {
		int cnt = 0, fdm = -1; long rss = 0, anon = 0;
		for (int i = 0; i < n; i++)
			if (!strcmp(rows[i].comm, WEB[w])) { cnt++; rss += rows[i].rss; anon += rows[i].anon; if (rows[i].fds > fdm) fdm = rows[i].fds; }
		sb_printf(t, "%s%s:%d:%ld:%ld:%d", w ? "," : "", WEB[w], cnt, rss, anon, fdm);
	}
	qsort(rows, (size_t)n, sizeof *rows, cmp_sysp);
	sb_puts(t, " top=");
	for (int i = 0; i < n && i < SYS_TOP; i++) sb_printf(t, "%s%s:%ld:%ld", i ? "," : "", rows[i].comm, rows[i].rss, rows[i].anon);
	if (!n) sb_puts(t, "-");
	sb_puts(t, "\n");
	free(rows);
}
/* one line into <run>/system.log every SYS_LOG_EVERY slow ticks of a run; a line that does not fit drops the file's OLDER half
   first (rewritten: temp + rename). Returns 1 when the line was written. */
static char sys_run[512]; static long sys_n;
static int sys_trend(long tick)
{
	if (!run_dir[0] || once_mode) return 0;
	if (strcmp(sys_run, run_dir)) { snprintf(sys_run, sizeof sys_run, "%s", run_dir); sys_n = 0; }
	if (sys_n++ % SYS_LOG_EVERY) return 0;
	struct sb t = { 0 };
	sb_printf(&t, "tick=%ld ", tick);
	sys_line(&t);
	pd_mask(&t);
	char p[600], tp[620]; snprintf(p, sizeof p, "%s/%s", run_dir, SYS_LOG_NAME); snprintf(tp, sizeof tp, "%s.tmp", p);
	long max = sys_log_max();
	struct stat st; long have = stat(p, &st) ? -1 : (long)st.st_size;
	int ok = 0;
	if (have < 0 || have + (long)t.n <= max) {
		struct sb w = { 0 };
		if (have < 0)
			sb_printf(&w, "# system.log: one line every %d slow tick(s) — memory and /tmp (kB), load, the cumulative major faults, "
			          "page-cache refaults and out-of-memory kills, rpcd's answer time, the web server's processes and the largest "
			          "processes (the reader's guide: system.log)\n", SYS_LOG_EVERY);
		sb_add(&w, t.s, t.n);
		int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
		if (fd >= 0) {
			size_t off = 0;
			while (off < w.n) { ssize_t x = write(fd, w.s + off, w.n - off); if (x <= 0) break; off += (size_t)x; }
			ok = off == w.n;
			close(fd);
		}
		free(w.s);
	} else {
		struct sb old = { 0 };
		sb_file_max(&old, p, (size_t)max + 4096);
		const char *cut = old.s ? strchr(old.s + old.n / 2, '\n') : NULL;
		cut = cut ? cut + 1 : (old.s ? old.s + old.n : NULL);
		char note[160];
		int nn = snprintf(note, sizeof note, "# system.log: older lines dropped to keep the newest within %ld bytes\n", max);
		int fd = open(tp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (fd >= 0) {
			ok = write(fd, note, (size_t)nn) == nn;
			size_t keep = cut ? (size_t)(old.s + old.n - cut) : 0;
			if (ok && keep) ok = write(fd, cut, keep) == (ssize_t)keep;
			if (ok) ok = write(fd, t.s, t.n) == (ssize_t)t.n;
			if (close(fd)) ok = 0;
			if (ok && rename(tp, p)) ok = 0;
			if (!ok) unlink(tp);
		}
		free(old.s);
	}
	free(t.s);
	return ok;
}

#define SYS_KMSG_GAP_S 600
static void sys_kmsg_low(long avail, long drop)
{
	static struct timespec last; static int have;
	if (!pw_daemon || (have && ms_since(&last) < SYS_KMSG_GAP_S * 1000L)) return;
	clock_gettime(CLOCK_MONOTONIC, &last); have = 1;
	char top[160]; sys_top_text(top, sizeof top, 4);
	char m[256];
	int n = snprintf(m, sizeof m, "<5>pon_watch: memory is low: MemAvailable %ld kB (%ld kB less than a second ago); largest: %s\n",
	                 avail, drop > 0 ? drop : 0, top[0] ? top : "-");
	if (n <= 0) return;
	if (n >= (int)sizeof m) { n = (int)sizeof m - 1; m[n - 1] = '\n'; }
	int fd = open(kmsg_path, O_WRONLY | O_APPEND | O_CLOEXEC);   /* never O_CREAT: no /dev/kmsg = no line */
	if (fd < 0) return;
	if (write(fd, m, (size_t)n) != n) { /* best effort: the line is a note, the memory rules go on */ }
	close(fd);
}

/* Build one snapshot; returns the number of MISSING verbs. */
static int snapshot(const struct plan *p, long tick, const char *body_path)
{
	struct sb body = { 0 }, out = { 0 };
	size_t ot0 = 0, ot1 = 0, dm0 = 0, dm1 = 0, lr0 = 0, lr1 = 0;   /* the delta sections' spans in body (delta_log) */
	char ts[32]; utc_now(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ");
	got = miss = 0; nkv = 0;
	slow_cap_reset();
	cred_refresh(1);                        /* a credential written since the last tick (every tick where nothing is watched) */
	sb_printf(&body, "# pon_watch snapshot %s tick=%ld uptime=%.2f\n", ts, tick, uptime_s());
	sb_puts(&body, "# ⚠ fibre-less readings are EXPECTED to show PLOAM O1, ranging unset, LOS asserted.\n");
	PW_DOING("snapshot: core tier"); emit_tier(&body, p, T_CORE, K_ONU); mem_service(0); emit_tier(&body, p, T_CORE, K_OPTIC); emit_tier(&body, p, T_CORE, K_REG); mem_service(0);
	int slow = snap_slow = slow_due(tick, tick_up >= 0 ? tick_up : uptime_s());   /* after the core tier: THIS tick's PLOAM / ds_state */
	if (O.proc) emit_rx_events(&body, tick, slow || once_mode);   /* every tick, a /proc read of memory only */
	if (slow) {
		sb_puts(&body, O.slow_every <= 0 ? "# --- slow tier (the dark baseline: the slow tier is off, one per dark stretch, never while lit)\n"
		               : slow == 2 ? "# --- slow tier (pulled forward: an O5 reading while no slow snapshot in O5 was recent; the schedule restarts here)\n"
		               : "# --- slow tier\n");
		PW_DOING("snapshot: slow tier"); emit_tier(&body, p, T_SLOW, K_ONU); mem_service(0); emit_tier(&body, p, T_SLOW, K_OPTIC); emit_tier(&body, p, T_SLOW, K_REG); mem_service(0);
		if (O.latch) { sb_puts(&body, "# --- LATCH tier: gtcag CLEARS DSISTAT/USISTAT/BWMSTAT bits (see header)\n"); emit_tier(&body, p, T_LATCH, K_ONU); }
		PW_DOING("snapshot: process table"); emit_proc_table(&body); mem_service(0);
		PW_DOING("snapshot: system.log"); sys_trend(tick); mem_service(0);   /* the memory trend, every SYS_LOG_EVERY slow ticks */
		PW_DOING("snapshot: /proc/driver dumps");
		if (O.proc) { emit_tier(&body, p, T_SLOW, K_PROC_ONU); mem_service(0); emit_tier(&body, p, T_SLOW, K_PROC_OPTIC); mem_service(0); }
		else sb_printf(&body, "== proc-tier NOT COLLECTED: %s\n", PROC_OFF_WHY);
		size_t pv0 = body.n;                   /* this tick's provisioned view (traffic, vlan_hw, mgmt_probe) — a change pass copies it */
		PW_DOING("snapshot: traffic, vlan_hw, mgmt_probe"); emit_gem_traffic(&body);                /* per-GEM cumulative byte counters, one gpegtcg per active GEM (slow) */
		mem_service(0); emit_bp_traffic(&body);
		char gem_ids[400]; int n_gem_ids = active_gem_ids(&body, gem_ids, sizeof gem_ids);   /* vlan_hw's and qos_hw's GEM walk */
		emit_vlan_hw(&body, gem_ids, n_gem_ids);
		slow_cap_reset();                      /* the captures are spans of THIS body: never read past its slow tier */
		mem_service(0); emit_mgmt_probe(&body);                 /* the management-VLAN IP-host path verdict (omng mgmt_probe, read-only) */
		size_t pv1 = body.n;
		long slow_idx = slow_index(tick, slow);
		mem_service(0); PW_DOING("snapshot: qos_hw");                /* the queues and their discards */
		emit_qos_hw(&body, gem_ids, n_gem_ids, once_mode || slow_idx % QOS_HW_FULL_EVERY == 0);
		PW_DOING("snapshot: counter files, netstat");
		if (O.proc) { emit_sysfiles(&body, slow_idx); mem_service(0); emit_netstat(&body); mem_service(0); }   /* the kernel's counters (LOGGER_COVERAGE) */
		PW_DOING("snapshot: omci-ng documents"); emit_omng(&body);                       /* only the stripper's output (--keep-personal with consent) */
		mem_service(0); PW_DOING("snapshot: omcid stall, OMCI trace"); emit_omcid_stall(&body);                /* a new omcid stall capture, once (code addresses only) */
		ot0 = body.n;
		emit_omci_trace(&body);                 /* the OMCI recording (--mask); without consent its structure only */
		ot1 = body.n;
		PW_DOING("snapshot: the kept OMCI logs"); emit_kept(&body, tick);   /* the provisioning pins, the refused requests */
		mem_service(0); PW_DOING("snapshot: MIB"); int settled = emit_mib(&body, tick);
		const char *why = once_mode ? "a one-shot snapshot" : change_due(slow_idx, settled, mib_have_prev);
		if (why) {                              /* static configuration: when the provider's set-up has settled */
			change_passes++; change_pass_bytes = 0;
			struct sb chg = { 0 };
			sb_printf(&chg, "# --- change tier, pass %ld: %s\n", change_passes, why);
			size_t hdr = chg.n;
			PW_DOING("snapshot: change tier"); emit_tier(&chg, p, T_CHANGE, K_ONU); mem_service(0); emit_tier(&chg, p, T_CHANGE, K_OPTIC); emit_tier(&chg, p, T_CHANGE, K_REG); mem_service(0);
			if (O.proc) { emit_tier(&chg, p, T_CHANGE, K_PROC_ONU); emit_tier(&chg, p, T_CHANGE, K_PROC_OPTIC); emit_ubus(&chg); }
			/* the decoded view of the set-up the pass records — vlan_hw's GEM / bridge / VID / UNI wiring, the
			   per-GEM and per-bridge-port traffic, the management probe — copied from THIS tick's slow tier (no second run): change.log
			   is never evicted, the tick is, and a report made in the first minutes held them only from tick 0 (O2, nothing provisioned) */
			if (run_dir[0] && pv1 > pv0) {
				sb_puts(&chg, "# the provisioned view at this pass: this tick's traffic, vlan_hw and mgmt_probe sections, as in its snapshot\n");
				sb_add(&chg, body.s + pv0, pv1 - pv0);
			}
			sb_add(&body, chg.s, hdr);
			if (!run_dir[0]) sb_add(&body, chg.s + hdr, chg.n - hdr);
			else if (delta_log(4, tick, chg.s, chg.n))
				sb_printf(&body, "== change tier, pass %ld: %zu bytes -> %s\n", change_passes, chg.n, CHANGE_LOG_NAME);
			else change_pass_in_snapshot(&body, tick, chg.s + hdr, chg.n - hdr);
			free(chg.s);
		}
	}
	mem_service(0); PW_DOING("snapshot: interrupts"); sb_puts(&body, "===== /proc/interrupts =====\n"); sb_file(&body, "/proc/interrupts");
	PW_DOING("snapshot: netifs"); emit_netifs(&body); mem_service(0);
	PW_DOING("snapshot: kernel log");
	if (O.dmesg) { dm0 = body.n; dmesg_delta(&body); dm1 = body.n; }
	PW_DOING("snapshot: syslog");
	if (O.logread) { lr0 = body.n; logread_delta(&body); lr1 = body.n; }
	PW_DOING("snapshot: health, mask, write");
	sb_printf(&body, "# captured=%d missing=%d\n", got, miss);

	/* the one-line health summary FIRST, built from the rows just emitted (it cannot disagree with them) */
	const char *goi = NULL; char fsm[16] = "";
	for (char *l = strstr(body.s, "RAW goiesg "); l; l = NULL) { goi = strstr(l, "state_history=\""); if (goi && strchr(goi, '\n') > goi) { goi += 15; size_t d = 0; while (isdigit((unsigned char)goi[d]) && d < sizeof fsm - 1) { fsm[d] = goi[d]; d++; } fsm[d] = 0; } }
	const char *dn = strstr(body.s, "== dmesg total="); long dnew = -1;
	if (dn) { const char *q = strstr(dn, "new="); if (q) dnew = atol(q + 4); }
	char dnews[24] = ""; if (dnew >= 0) snprintf(dnews, sizeof dnews, "%ld", dnew);
	sb_printf(&out, "HEALTH PLOAM=%s prev=%s onu_id=%s ds_state=%s ranged=%s/%s optic_fsm=%s los=%s lol=%s tx_en=%s p1490=%s psm=%s synce=%s dmesg_new=%s missing=%d\n",
	          kv_get("ploamsg", "curr_state"), kv_get("ploamsg", "previous_state"), kv_get("gtcsg", "onu_id"),
	          kv_get("gtcsg", "ds_state"), kv_get("gtcrg", "ranged_delay_enable"), kv_get("gtcrg", "ranged_delay"),
	          fsm, kv_get("bosarsg", "loss_of_signal"), kv_get("bosarsg", "loss_of_lock"), kv_get("bosatsg", "tx_enable"),
	          kv_get("goiesg", "meas_power_1490_rssi"), kv_get("psmfsg", "state_curr"), kv_get("lanssg", "synce_lock_status"),
	          dnews, miss);
	if (ot1 > ot0) ot_log(tick, body.s + ot0, ot1 - ot0);   /* the delta streams' own files: rotation must not lose them */
	if (dm1 > dm0) delta_log(1, tick, body.s + dm0, dm1 - dm0);
	if (lr1 > lr0) delta_log(2, tick, body.s + lr0, lr1 - lr0);
	sb_grow(&body, out.n);
	memmove(body.s + out.n, body.s, body.n + 1);
	memcpy(body.s, out.s, out.n);
	body.n += out.n;
	free(out.s);
	pd_mask(&body);                         /* nothing personal reaches the file without consent (header of pd_mask) */
	if (write_file(body_path, body.s, body.n)) fprintf(stderr, "[pon_watch] cannot write %s: %s\n", body_path, strerror(errno));

	free(body.s);
	return miss;
}

#define BASELINE_S    300.0
#define DP2_S         300.0
#define DP3_S        1200.0
#define PIN_LIT_TICKS   12
#define MAX_PINS        48
/* the slow tier IN O5 on a line whose O5 never settles — slow_due_at() and track() below */
#define O5_SLOW_PINS     3          /* the first slow snapshots of an attempt whose own reading is O5 are pinned */
#define O5_SLOW_REFRESH 10          /* after this many slow intervals without one, an in-O5 slow snapshot is owed again */

enum rstate { R_STARTING, R_BASELINE, R_WAIT_FIBRE, R_RANGING, R_NO_O5, R_O5_SETTLING, R_READY, R_N };
static const char *const RSTATE_NAME[R_N] = { "starting", "baseline", "wait_fibre", "ranging", "no_o5", "o5_settling", "ready" };

struct runst {
	double started_up, now_up;
	long tick;                                   /* last completed tick, -1 before the first */
	int ploam, max_ploam;                        /* -1 = unknown */
	int in_light;
	double dark_since;                           /* first tick of the current dark stretch, -1 if not dark */
	long last_dark_tick, last_dark_slow_tick;
	double last_dark_slow_up;
	int attempts;
	double light_up; long light_tick;            /* current attempt; -1 = no light seen in this run */
	double dark_before_s;
	double o5_first_up;
	double o5_since, o5_total_s;
	int o5_entries, o5_losses;
	char o5_stamp[16];                           /* the PLOAM state's change stamp at the last tick in O5 ("" = none) */
	/* the slow tier's schedule: the last slow tick (and whether it read O5), the phase its schedule runs on (a pulled-forward
	   tick moves it), and this attempt's slow ticks whose own reading was O5 */
	long last_slow_tick, slow_phase, last_o5_slow_tick;
	int last_slow_o5, o5_slow; long o5_slow_t[O5_SLOW_PINS];
	/* rotation / pack, filled by rotate() and pack() */
	long tree_kb, tree_kb0, evicted, evicted_max_tick;
	int pins_honoured;
	double history_from_up;
	double pack_up; long pack_seq, pack_kb; int pack_fail;
	int pack_agent;                              /* the last pack holds agent.json (1) / does not (0) / no pack yet (-1) */
	long pack_ms_max;                            /* the longest pack */
	long pack_aborts;                            /* scheduled packs that gave way to memory (pack_watch) */
	int missing;
	/* memory: filled by mem_check() and rotate_mem() */
	long mem_avail_kb, mem_min_avail_kb;         /* MemAvailable at the last reading / the lowest seen; -1 = not read */
	int mem_low;                                 /* 1 = the last reading had a shortfall (under the yield level or the floor) */
	int mem_dip;                                 /* 1 = the last reading was too low for a re-pack (pack_gate) */
	long mem_low_ticks, mem_trims, mem_trim_kb;
	long mem_reads, mem_gap_max_ms;              /* MemAvailable readings; the longest time between two (the logger's
	                                                reaction time: a pack, a slow driver query) */
	const char *mem_gap_from, *mem_gap_to;       /* what the logger was doing at the two looks around that gap */
	long mem_drop_max_kb;                        /* the largest fall between two consecutive readings */
	long yield_reqs, yield_freed_kb;             /* requests answered; KiB given back for them */
	double mem_first_trim_up, mem_last_trim_up;  /* -1 = none */
	long pack_deferred;                          /* re-packs put off while memory was low */
	long old_files, old_runs_removed;            /* an earlier run's own non-.txt files deleted by rotation; its directories */
	/* the dark baseline: which snapshot it is, and whether rotation took it */
	long att_base_tick;                          /* the attempt's pinned last dark slow-tier snapshot; -1 = none (no light yet / none) */
	long base_cand;                              /* while dark: this dark stretch's newest slow-tier snapshot — the baseline the next
	                                                light will pin; protected like a pin; -1 = none */
	long base_lost_tick; int base_lost;          /* the baseline snapshot rotation deleted, and why: 1 the size cap, 2 memory */
};
static struct runst R;
static int pk_off, pk_fails;                  /* the report pack (pack()): segmented writer off for the run; checks failed in a row */
static long pk_copied_kb, pk_verify_failed;   /* last pack: KiB copied from the previous archive; checks failed since start */
static long island_released;
static long pins[MAX_PINS]; static int npins;
static char run_dir[512];
static struct { long tick; double up; } tl[1024];     /* tick -> uptime, for "history kept since" */

static void runst_reset(double up)
{
	memset(&R, 0, sizeof R);
	R.started_up = R.now_up = up; R.tick = -1; R.ploam = R.max_ploam = -1;
	R.dark_since = R.last_dark_slow_up = R.light_up = R.dark_before_s = R.o5_first_up = R.o5_since = R.history_from_up = R.pack_up = -1;
	R.pack_agent = -1;
	R.last_dark_tick = R.last_dark_slow_tick = R.light_tick = R.evicted_max_tick = -1;
	R.last_slow_tick = R.last_o5_slow_tick = -1; slow_extra = 0;
	R.mem_avail_kb = R.mem_min_avail_kb = -1; R.mem_first_trim_up = R.mem_last_trim_up = -1;
	R.pins_honoured = 1;
	R.att_base_tick = R.base_cand = R.base_lost_tick = -1;
	npins = 0;
	for (size_t i = 0; i < NELEM(tl); i++) tl[i].tick = -1;
}
static void pin(long t)
{
	if (t < 0) return;
	for (int i = 0; i < npins; i++) if (pins[i] == t) return;
	if (npins == MAX_PINS) { memmove(pins + 1, pins + 2, sizeof pins[0] * (MAX_PINS - 2)); npins--; }   /* keep 0000 */
	pins[npins++] = t;
}
static int is_pin(long t) { for (int i = 0; i < npins; i++) if (pins[i] == t) return 1; return 0; }
/* THE DARK BASELINE's snapshot — the one `dark_ok` speaks of (readiness()): once the run has seen light, the attempt's
   pinned last dark slow-tier snapshot; before that, this dark stretch's newest slow-tier snapshot (base_cand). -1 = none yet. */
static long base_tick(void) { return R.light_up >= 0 ? R.att_base_tick : R.base_cand; }

/* LIGHT / DARK from one tick's PLOAM curr_state and gtcsg ds_state (the definition above): 1 lit, 0 dark, -1 neither (unknown) */
static int line_state(const char *ploam_s, const char *ds)
{
	int p = (ploam_s && isdigit((unsigned char)ploam_s[0])) ? atoi(ploam_s) : -1;
	int ds_set = ds && *ds, ds_zero = ds_set && !strcmp(ds, "0");
	if (p >= 2 || (ds_set && !ds_zero)) return 1;
	return p == 1 ? 0 : -1;
}
static int slow_due_at(long tick, double up, const char *ploam_s, const char *ds)
{
	if (O.slow_every > 0) {
		long N = O.slow_every;
		if (((tick - R.slow_phase) % N + N) % N == 0) return 1;
		int owed = (R.o5_slow < O5_SLOW_PINS && !R.last_slow_o5) || (R.last_o5_slow_tick >= 0 && tick - R.last_o5_slow_tick >= O5_SLOW_REFRESH * N);
		int o5 = ploam_s && !strcmp(ploam_s, "5");
		return owed && o5 && R.last_slow_tick >= 0 && tick - R.last_slow_tick >= (N + 3) / 4 ? 2 : 0;
	}
	return line_state(ploam_s, ds) == 0 && R.dark_since >= 0 && up - R.dark_since >= BASELINE_S && R.last_dark_slow_up < R.dark_since;
}
static int slow_due(long tick, double up) { return slow_due_at(tick, up, kv_get("ploamsg", "curr_state"), kv_get("gtcsg", "ds_state")); }

/* the tick's PLOAM state change stamp (ploamsg elapsed_msec: the driver stamps every change of state, never a stay in one); the
   daemon loop sets it before track(), NULL = not read. Two ticks in O5 with different stamps = an exit from O5 undone within
   the tick, which the state alone cannot show */
static const char *track_stamp;
/* One tick's worth of state: the inputs are explicit so --selftest can drive it without a driver. `slow` = what slow_due_at()
   answered for the tick (0 none, 1 scheduled, 2 pulled forward). */
static void track(double up, long n, int slow, const char *ploam_s, const char *ds)
{
	int p = (ploam_s && isdigit((unsigned char)ploam_s[0])) ? atoi(ploam_s) : -1;
	int ls = line_state(ploam_s, ds), lit = ls == 1, dark = ls == 0;
	R.now_up = up; R.tick = n; R.ploam = p;
	if (slow && O.slow_every > 0) {                    /* a pulled-forward tick restarts the schedule from itself */
		if (slow == 2) { slow_extra++; R.slow_phase = n % O.slow_every; }
		R.last_slow_tick = n; R.last_slow_o5 = p == 5;
	}
	tl[n % (long)NELEM(tl)].tick = n; tl[n % (long)NELEM(tl)].up = up;
	if (n == 0) pin(0);
	if (dark) {
		if (R.dark_since < 0) R.dark_since = up;
		R.last_dark_tick = n;
		if (slow) { R.last_dark_slow_tick = n; R.last_dark_slow_up = up; R.base_cand = n; }
		if (R.o5_since >= 0) { R.o5_total_s += up - R.o5_since; R.o5_since = -1; R.o5_losses++; }
		R.in_light = 0;
	} else if (lit) {
		if (!R.in_light) {
			double dark_len = R.dark_since >= 0 ? up - R.dark_since : 0;
			if (R.light_up < 0 || dark_len >= BASELINE_S) {             /* a new fibre attempt */
				R.attempts++;
				R.light_up = up; R.light_tick = n; R.dark_before_s = dark_len;
				R.o5_first_up = -1; R.o5_since = -1; R.o5_total_s = 0;
				R.o5_entries = R.o5_losses = 0; R.max_ploam = -1; R.o5_slow = 0;
				R.att_base_tick = R.dark_since >= 0 && R.last_dark_slow_up >= R.dark_since ? R.last_dark_slow_tick : -1;
				if (R.att_base_tick >= 0) pin(R.att_base_tick);
				if (R.dark_since >= 0) pin(R.last_dark_tick);
			}
			R.in_light = 1;
		}
		R.dark_since = -1; R.base_cand = -1;
		if (p > R.max_ploam) R.max_ploam = p;
		if (p == 5) {
			const char *el = track_stamp && *track_stamp ? track_stamp : "";
			if (R.o5_since >= 0 && *el && R.o5_stamp[0] && strcmp(el, R.o5_stamp)) { R.o5_losses++; R.o5_entries++; }
			if (*el || R.o5_since < 0) snprintf(R.o5_stamp, sizeof R.o5_stamp, "%s", el);
			if (R.o5_since < 0) { R.o5_since = up; R.o5_entries++; }
			if (R.o5_first_up < 0) { R.o5_first_up = up; pin(n); }
			if (slow) {                                /* an in-O5 slow snapshot — the attempt's first O5_SLOW_PINS are pinned */
				R.last_o5_slow_tick = n;
				if (R.o5_slow < O5_SLOW_PINS) { R.o5_slow_t[R.o5_slow++] = n; pin(n); }
			}
		} else if (R.o5_since >= 0) { R.o5_total_s += up - R.o5_since; R.o5_since = -1; R.o5_losses++; }
	}
	if (R.light_tick >= 0 && n - R.light_tick < PIN_LIT_TICKS) pin(n);
}

struct verdict { enum rstate state; double ready_at, baseline_at; int dark_ok, ready; };
/* ready_at / baseline_at are UPTIMES (the unit's wall clock is often 1970 on a fibre day), -1 = not yet known */
static void readiness(const struct runst *r, double now, struct verdict *v)
{
	v->ready_at = v->baseline_at = -1;
	if (r->light_up >= 0) v->dark_ok = r->dark_before_s >= BASELINE_S;
	else v->dark_ok = r->dark_since >= 0 && now - r->dark_since >= BASELINE_S && r->last_dark_slow_up >= r->dark_since;
	if (r->tick < 0) v->state = R_STARTING;
	else if (r->light_up < 0) {
		if (r->dark_since >= 0) v->baseline_at = r->dark_since + BASELINE_S;
		v->state = v->dark_ok ? R_WAIT_FIBRE : R_BASELINE;
	} else if (r->o5_first_up < 0) {
		v->ready_at = r->light_up + DP2_S;
		v->state = now >= v->ready_at ? R_NO_O5 : R_RANGING;
	} else {
		v->ready_at = r->light_up + DP3_S;
		v->state = now >= v->ready_at ? R_READY : R_O5_SETTLING;
	}
	v->ready = v->state == R_NO_O5 || v->state == R_READY;
}

static void json_str(struct sb *b, const char *s)
{
	sb_puts(b, "\"");
	for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
		if (*p == '"' || *p == '\\') sb_printf(b, "\\%c", *p);
		else if (*p < 0x20) sb_printf(b, "\\u%04x", *p);
		else sb_add(b, (const char *)p, 1);
	}
	sb_puts(b, "\"");
}
/* whether time sync has set the wall clock: the kernel's NTP status (busybox ntpd clears STA_UNSYNC at each update it makes;
   omng agent's clock.synced reads the same) -> 1 set · 0 not set (a media converter without NTP: every wall time and run tag
   may be wrong) · -1 unknown */
static int clock_synced(void)
{
	struct timex tx; memset(&tx, 0, sizeof tx);
	int st = adjtimex(&tx);
	return st < 0 ? -1 : (st != TIME_ERROR && !(tx.status & STA_UNSYNC)) ? 1 : 0;
}
static void status_json(struct sb *o, int running)          /* the document; also the source of INDEX.txt's timeline */
{
	struct verdict v; readiness(&R, R.now_up, &v);
	struct sb b = { 0 };
	int pins_present = 0;
	for (int i = 0; i < npins; i++) { char f[600]; snprintf(f, sizeof f, "%s/%04ld.txt", run_dir, pins[i]); if (!access(f, F_OK)) pins_present++; }
	sb_printf(&b, "{\"running\":%d,\"pid\":%d,\"run_dir\":", running, (int)getpid()); json_str(&b, run_dir);
	sb_puts(&b, ",\"pack_file\":"); json_str(&b, O.pack ? O.pack : "");
	sb_printf(&b, ",\"interval\":%d,\"slow_every\":%d,\"pack_every\":%d,\"cap_kb\":%d,\"latch\":%d",
	          O.interval, O.slow_every, O.pack_every, O.cap_kb, O.latch);
	sb_printf(&b, ",\"started_up\":%.1f,\"now_up\":%.1f,\"tick\":%ld,\"missing\":%d", R.started_up, R.now_up, R.tick, R.missing);
	{ int cs = clock_synced();          /* the PON Logger page names a download by the browser's clock when this is false */
	  sb_printf(&b, ",\"clock_synced\":%s", cs > 0 ? "true" : cs == 0 ? "false" : "null"); }
	sb_printf(&b, ",\"ploam\":%d,\"max_ploam\":%d", R.ploam, R.max_ploam);
	sb_printf(&b, ",\"lit\":%d,\"dark_since_up\":%.1f,\"attempts\":%d,\"light_up\":%.1f,\"dark_before_s\":%.1f",
	          R.in_light, R.dark_since, R.attempts, R.light_up, R.dark_before_s);
	sb_printf(&b, ",\"o5_first_up\":%.1f,\"o5_total_s\":%.1f,\"o5_entries\":%d,\"o5_losses\":%d",
	          R.o5_first_up, R.o5_total_s + (R.o5_since >= 0 ? R.now_up - R.o5_since : 0), R.o5_entries, R.o5_losses);
	{   /* this attempt's pinned in-O5 slow snapshots, "36/48/60" ("-" none) — '/' because json_get stops at ',' */
		char ot[O5_SLOW_PINS * 12 + 2] = "-"; int w = 0;
		for (int i = 0; i < R.o5_slow; i++) w += snprintf(ot + w, sizeof ot - (size_t)w, "%s%ld", i ? "/" : "", R.o5_slow_t[i]);
		sb_printf(&b, ",\"o5_slow_ticks\":\"%s\"", ot);
	}
	sb_printf(&b, ",\"tree_kb\":%ld,\"tree_kb0\":%ld,\"evicted\":%ld,\"history_from_up\":%.1f", R.tree_kb, R.tree_kb0, R.evicted, R.history_from_up);
	sb_printf(&b, ",\"pins\":%d,\"pins_present\":%d", npins, pins_present);
	/* the dark baseline's snapshot and whether it is still in the tree — `dark_ok` says the capture HAPPENED, these say it is
	   KEPT: baseline_kept 1 = in the tree · 0 = deleted (baseline_lost: "cap" the size cap, "memory" the memory floor, "other" not by
	   this logger) · -1 = no baseline snapshot yet */
	{
		long bt = base_tick(); int kept = -1; const char *lost = "";
		if (bt >= 0) {
			char f[600]; snprintf(f, sizeof f, "%s/%04ld.txt", run_dir, bt); kept = !access(f, F_OK);
			if (!kept) lost = R.base_lost_tick == bt ? (R.base_lost == 2 ? "memory" : "cap") : "other";
		}
		sb_printf(&b, ",\"baseline_tick\":%ld,\"baseline_kept\":%d,\"baseline_lost\":\"%s\"", bt, kept, lost);
	}
	sb_printf(&b, ",\"pack_up\":%.1f,\"pack_seq\":%ld,\"pack_fail\":%d,\"pack_agent\":%d", R.pack_up,
	          R.pack_seq, R.pack_fail, R.pack_agent);   /* (pack_agent: `omng agent report` says "the experiments are in it" only on a 1) */
	sb_printf(&b, ",\"pack_copied_kb\":%ld,\"pack_verify_fail\":%ld,\"pack_incremental\":%d,\"pack_island_released\":%ld",
	          pk_copied_kb, pk_verify_failed, !pk_off, island_released);
	sb_printf(&b, ",\"mem_yield_kb\":%d,\"mem_avail_kb\":%ld,\"mem_low\":%d,\"mem_trims\":%ld,\"mem_trim_kb\":%ld,\"pack_deferred\":%ld"
	          ",\"older_run_files\":%ld,\"older_runs_removed\":%ld",
	          O.mem_yield_kb, R.mem_avail_kb, R.mem_low, R.mem_trims, R.mem_trim_kb, R.pack_deferred, R.old_files, R.old_runs_removed);
	sb_printf(&b, ",\"mem_gap_from\":\"%s\",\"mem_gap_to\":\"%s\"", R.mem_gap_from ? R.mem_gap_from : "", R.mem_gap_to ? R.mem_gap_to : "");
	sb_printf(&b, ",\"mem_reads\":%ld,\"mem_gap_max_ms\":%ld,\"mem_drop_max_kb\":%ld,\"pack_ms_max\":%ld,\"pack_aborts\":%ld,\"yield_requests\":%ld",
	          R.mem_reads, R.mem_gap_max_ms, R.mem_drop_max_kb, R.pack_ms_max, R.pack_aborts, R.yield_reqs);
	sb_printf(&b, ",\"state\":\"%s\",\"ready\":%d,\"ready_at_up\":%.1f,\"baseline_at_up\":%.1f,\"dark_ok\":%d",
	          RSTATE_NAME[v.state], v.ready, v.ready_at, v.baseline_at, v.dark_ok);
	sb_printf(&b, ",\"personal\":%d}\n", O.personal);
	*o = b;
}
static void status_write(int running)
{
	if (!O.status || !*O.status) return;
	struct sb b = { 0 };
	status_json(&b, running);
	if (write_file(O.status, b.s, b.n)) fprintf(stderr, "[pon_watch] cannot write %s: %s\n", O.status, strerror(errno));
	free(b.s);
}

/* ------------------------------------------------------------------ rotation (tmpfs is RAM: the cap is a memory bound) */
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
struct flist { char **v; long *kb; int n, cap; };             /* kb[i]: v[i]'s KiB as walk() counted it */
static void fl_add(struct flist *l, const char *s)
{
	if (l->n == l->cap) {
		l->cap = l->cap ? l->cap * 2 : 256;
		l->v = xrealloc(l->v, sizeof(char *) * (size_t)l->cap); l->kb = xrealloc(l->kb, sizeof(long) * (size_t)l->cap);
	}
	l->kb[l->n] = 0; l->v[l->n++] = xstrdup(s);
}
static void fl_free(struct flist *l) { for (int i = 0; i < l->n; i++) free(l->v[i]); free(l->v); free(l->kb); memset(l, 0, sizeof *l); }
static long walk(const char *dir, struct flist *files, struct flist *dirs)   /* returns KiB, du-style */
{
	long kb = 0; DIR *d = opendir(dir); if (!d) return 0;
	struct dirent *de; struct stat st; char p[512];
	if (dirs) fl_add(dirs, dir);
	while ((de = readdir(d))) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
		snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
		if (lstat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) kb += walk(p, files, dirs);
		else if (S_ISREG(st.st_mode)) { kb += (long)(st.st_blocks / 2); if (files) { fl_add(files, p); files->kb[files->n - 1] = (long)(st.st_blocks / 2); } }
	}
	closedir(d);
	return kb;
}
static long snap_tick(const char *base)                 /* "0123.txt" -> 123, anything else -> -1 */
{
	const char *p = base; long t = 0;
	if (!isdigit((unsigned char)*p)) return -1;
	while (isdigit((unsigned char)*p)) { if (t > 100000000L) return -1; t = t * 10 + (*p - '0'); p++; }
	return strcmp(p, ".txt") ? -1 : t;
}
static long trace_tick(const char *base)                /* "steptrace_0123.txt" -> 123, anything else -> -1 */
{
	return strncmp(base, "steptrace_", 10) ? -1 : snap_tick(base + 10);
}
enum run_kind { RK_NONE, RK_SNAP, RK_TRACE, RK_TXT, RK_LOG, RK_CONSENT, RK_TMP };
static const struct { const char *name; enum run_kind kind; int old; } RUN_NAMED[] = {
	{ "BUILD.txt", RK_TXT, -1 }, { "PLAN.txt", RK_TXT, -1 }, { "once.txt", RK_TXT, -1 },
	{ CHANGE_LOG_NAME, RK_LOG, 1 }, { MIB_LOG_NAME, RK_LOG, 2 }, { OT_LOG_NAME, RK_LOG, 3 }, { SLOG_NAME, RK_LOG, 4 },
	{ KLOG_NAME, RK_LOG, 5 }, { SYS_LOG_NAME, RK_LOG, 5 }, { "CONSENT", RK_CONSENT, 6 },
};
static enum run_kind run_file(const char *base, long *tick, int *old)   /* tick: a snapshot's / trace's, else -1; old: see above */
{
	long t = snap_tick(base); enum run_kind k = RK_NONE; int o = -1;
	if (t >= 0) k = RK_SNAP;
	else if ((t = trace_tick(base)) >= 0) k = RK_TRACE;
	else if (kept_name(base)) { k = RK_LOG; o = 1; }
	else {
		for (size_t i = 0; i < NELEM(RUN_NAMED); i++) if (!strcmp(base, RUN_NAMED[i].name)) { k = RUN_NAMED[i].kind; o = RUN_NAMED[i].old; break; }
		size_t l = strlen(base);
		if (k == RK_NONE && l > 4 && !strcmp(base + l - 4, ".tmp")) { k = RK_TMP; o = 0; }
	}
	if (tick) *tick = t;
	if (old) *old = o;
	return k;
}
static long age_key(const char *base)                   /* the age order's tick key: trace of tick t = 2t, snapshot = 2t + 1; -1 */
{
	long t; enum run_kind k = run_file(base, &t, NULL);
	return k == RK_SNAP ? 2 * t + 1 : k == RK_TRACE ? 2 * t : -1;
}
#ifdef PW_SELFTEST                                          /* (the selftest's only) */
static int cmp_age(const void *a, const void *b)
{
	const char *x = *(char *const *)a, *y = *(char *const *)b;
	const char *sx = strrchr(x, '/'), *sy = strrchr(y, '/');
	size_t dx = sx ? (size_t)(sx - x) : 0, dy = sy ? (size_t)(sy - y) : 0;
	int c = strncmp(x, y, dx < dy ? dx : dy);
	if (c || dx != dy) return c ? c : (dx < dy ? -1 : 1);
	const char *bx = sx ? sx + 1 : x, *by = sy ? sy + 1 : y;
	long tx = age_key(bx), ty = age_key(by);
	if (tx >= 0 && ty >= 0) return (tx > ty) - (tx < ty);
	if (tx >= 0) return -1;
	if (ty >= 0) return 1;
	return strcmp(bx, by);
}
#endif
/* the tick of a snapshot of the CURRENT run, or -1 */
static long run_tick(const char *path)
{
	size_t l = strlen(run_dir);
	if (!l || strncmp(path, run_dir, l) || path[l] != '/') return -1;
	return snap_tick(path + l + 1);
}
static int run_dir_name(const char *b);
static int old_file_prio(const char *base)       /* the eviction order of an earlier run's own non-.txt file; -1 = not one */
{
	int o; run_file(base, NULL, &o);
	return o;
}
struct rot_file { char *path; const char *base; long kb, tick; int dir, rank, txt, gone, cur, old, trace; };   /* tick: age_key() */
struct rot_dir { const char *s; size_t n; };
static int rot_dir_cmp(const struct rot_dir *x, const struct rot_dir *y)   /* cmp_age's directory rule */
{
	int c = strncmp(x->s, y->s, x->n < y->n ? x->n : y->n);
	if (c || x->n != y->n) return c ? c : (x->n < y->n ? -1 : 1);
	return 0;
}
static int cmp_rot(const void *a, const void *b)             /* cmp_age on the precomputed keys */
{
	const struct rot_file *x = a, *y = b;
	if (x->rank != y->rank) return x->rank < y->rank ? -1 : 1;
	if (x->tick >= 0 && y->tick >= 0) return (x->tick > y->tick) - (x->tick < y->tick);
	if (x->tick >= 0) return -1;
	if (y->tick >= 0) return 1;
	return strcmp(x->base, y->base);
}
static struct sb *rot_trace;                                   /* --selftest: every deleted path, in order */
/* the next earlier-run file to delete (old_file_prio() above): oldest run first, only from a directory with no .txt left */
static struct rot_file *rot_old_pick(struct rot_file *list, int nl, const int *txt_left)
{
	struct rot_file *b = NULL;
	for (int i = 0; i < nl; i++) {
		struct rot_file *r = &list[i];
		if (r->gone || r->old < 0 || txt_left[r->dir]) continue;
		if (!b || r->rank < b->rank || (r->rank == b->rank && (r->old < b->old || (r->old == b->old && strcmp(r->base, b->base) < 0)))) b = r;
	}
	return b;
}
static int rot_quiet;   /* the last rotation for the cap alone deleted nothing (rotate_mem: the next one counts before it lists) */
static void rotate_mem(long deficit, long keep, int pins_ok)
{
	/* pinned KiB, and whether the pins still fit in half the cap */
	long pkb = 0;
	for (int i = 0; i < npins; i++) { char f[600]; struct stat st; snprintf(f, sizeof f, "%s/%04ld.txt", run_dir, pins[i]); if (!stat(f, &st)) pkb += (long)(st.st_blocks / 2); }
	R.pins_honoured = O.cap_kb <= 0 || pkb * 2 <= O.cap_kb;
	struct flist f = { 0 };
	/* the file list (a copy of every path) is what an eviction ranks. After a rotation that deleted nothing, with no memory asked
	   for, the tree is counted first and listed only when it is over the cap; a tree at the cap, which loses a file at most
	   ticks, is listed at once (one walk, as before) */
	int listed = !(rot_quiet && deficit <= 0);
	long kb = walk(O.dir, listed ? &f : NULL, NULL);
	long lim = O.cap_kb > 0 ? O.cap_kb : -1;                   /* -1 = no bound */
	if (deficit > 0 && (lim < 0 || kb - deficit < lim)) lim = kb - deficit > 0 ? kb - deficit : 0;
	if (!listed && lim >= 0 && kb > lim) kb = walk(O.dir, &f, NULL);   /* (deficit 0 here: lim does not depend on kb) */
	struct rot_file *list = NULL; int nl = 0, nd = 0; int *txt_left = NULL;
	char **dname = NULL;
	if (lim >= 0 && kb > lim && f.n) {
		list = xcalloc((size_t)f.n, sizeof *list);
		struct rot_dir *dv = xcalloc((size_t)f.n, sizeof *dv);
		txt_left = xcalloc((size_t)f.n, sizeof *txt_left);
		size_t rl = strlen(run_dir);
		for (int i = 0; i < f.n; i++) {
			struct rot_file *r = &list[nl++];
			r->path = f.v[i];
			const char *sl = strrchr(r->path, '/');
			struct rot_dir d = { r->path, sl ? (size_t)(sl - r->path) : 0 };
			r->base = sl ? sl + 1 : r->path;
			r->tick = age_key(r->base);
			r->trace = run_file(r->base, NULL, NULL) == RK_TRACE;
			size_t l = strlen(r->path);
			r->txt = l > 4 && !strcmp(r->path + l - 4, ".txt");
			r->kb = f.kb[i];
			int k = 0; while (k < nd && rot_dir_cmp(&dv[k], &d)) k++;
			if (k == nd) dv[nd++] = d;
			r->dir = k;
			r->cur = rl && d.n == rl && !strncmp(r->path, run_dir, rl);
			/* an earlier run's own file: in a run directory (by name) that is not this run's, directly */
			const char *pb = d.n ? r->path + d.n : NULL; const char *ps = pb; while (ps > r->path && ps[-1] != '/') ps--;
			char dn[256] = ""; if (pb && (size_t)(pb - ps) < sizeof dn) { memcpy(dn, ps, (size_t)(pb - ps)); dn[pb - ps] = 0; }
			r->old = !r->cur && !r->txt && run_dir_name(dn) ? old_file_prio(r->base) : -1;
			if (r->txt) txt_left[k]++;
		}
		for (int i = 0; i < nl; i++) {                       /* a directory's rank = how many directories sort before it */
			int rk = 0;
			for (int k = 0; k < nd; k++) if (rot_dir_cmp(&dv[k], &dv[list[i].dir]) < 0) rk++;
			list[i].rank = rk;
		}
		dname = xcalloc((size_t)nd, sizeof *dname);
		for (int k = 0; k < nd; k++) dname[k] = xstrndup(dv[k].s, dv[k].n);
		free(dv);
		qsort(list, (size_t)nl, sizeof *list, cmp_rot);
	}
	int touched_old = 0, deleted = 0;
	for (;;) {
		R.tree_kb = kb;
		if (lim < 0 || kb <= lim) break;
		int mem = !(O.cap_kb > 0 && kb > O.cap_kb);           /* this deletion is for memory alone */
		struct rot_file *victim = NULL;
		for (int pass = R.pins_honoured ? 0 : 1; pass < 2 && !victim; pass++) {   /* pass 0 spares the pins (and the baseline) */
			if (pass == 1 && R.pins_honoured && mem && !pins_ok) break;   /* never for the yield level alone (above) */
			for (int i = 0; i < nl && !victim; i++) {
				if (list[i].gone || !list[i].txt) continue;
				long t = run_tick(list[i].path);
				if (pass == 0 && t >= 0 && (is_pin(t) || t == R.base_cand)) continue;
				if (mem && !pins_ok && list[i].cur && t < 0 && !list[i].trace) continue;
				if (mem && t >= 0 && t == keep) continue;
				victim = &list[i];
				if (victim->cur) { struct rot_file *o = rot_old_pick(list, nl, txt_left); if (o) victim = o; }
			}
		}
		if (!victim) victim = rot_old_pick(list, nl, txt_left);
		if (!victim) break;
		long t = run_tick(victim->path);
		if (t >= 0) { R.evicted++; if (t > R.evicted_max_tick) R.evicted_max_tick = t; }
		if (t >= 0 && t == base_tick()) { R.base_lost_tick = t; R.base_lost = mem ? 2 : 1; }
		if (victim->old >= 0) { R.old_files++; touched_old = 1; }
		if (mem) {
			R.mem_trims++; R.mem_trim_kb += victim->kb;
			if (R.mem_first_trim_up < 0) R.mem_first_trim_up = R.now_up;
			R.mem_last_trim_up = R.now_up;
		}
		if (rot_trace) { sb_puts(rot_trace, victim->path); sb_puts(rot_trace, "\n"); }
		unlink(victim->path);
		victim->gone = 1; deleted++;
		if (victim->txt) txt_left[victim->dir]--;
		kb -= victim->kb;
	}
	if (deficit <= 0) rot_quiet = !deleted;
	for (int k = 0; touched_old && dname && k < nd; k++) {      /* an earlier run emptied: its directory goes too */
		const char *b = strrchr(dname[k], '/'); b = b ? b + 1 : dname[k];
		if (strcmp(dname[k], run_dir) && run_dir_name(b) && !rmdir(dname[k])) R.old_runs_removed++;
	}
	for (int k = 0; dname && k < nd; k++) free(dname[k]);
	free(dname); free(txt_left);
	free(list);
	fl_free(&f);
	/* continuous history of this run starts after the newest evicted snapshot */
	long from = R.evicted_max_tick + 1;
	R.history_from_up = (from <= R.tick && tl[from % (long)NELEM(tl)].tick == from) ? tl[from % (long)NELEM(tl)].up
	                    : (R.evicted_max_tick < 0 ? R.started_up : -1);
}
#ifdef PW_SELFTEST                                          /* (the selftest's only) */
static void rotate(void) { rotate_mem(0, -1, 0); }            /* the size cap alone */
#endif

static long mem_avail_read(void)                              /* kB, -1 = unreadable */
{
	char p[600]; snprintf(p, sizeof p, "%s/proc/meminfo", sys_root);
	FILE *f = fopen(p, "re"); if (!f) return -1;
	char line[160]; long v = -1;
	while (fgets(line, sizeof line, f)) if (!strncmp(line, "MemAvailable:", 13)) { char *e; long x = strtol(line + 13, &e, 10); if (e != line + 13 && x >= 0) v = x; break; }
	fclose(f);
	return v;
}
static long mem_floor(void) { return O.mem_yield_kb < MEM_FLOOR_KB ? O.mem_yield_kb : MEM_FLOOR_KB; }
/* an OLT-image capture is held (its file exists): the level is the reserve its admission promised (MEM_RESERVE_KB above) */
static int mem_capture_held(void)
{
	char p[600]; struct stat st;
	snprintf(p, sizeof p, "%s" CAPTURE_PART, sys_root); if (!stat(p, &st)) return 1;
	snprintf(p, sizeof p, "%s" CAPTURE_FILE, sys_root); return !stat(p, &st);
}
static int mem_leaving;                                       /* mem_leave() — the level of a tree no logger will give back */
static long mem_level(long drop)                              /* the level a reading is kept at: the yield level (the reserve while
                                                                 a capture is held, or while the logger leaves), or the floor + a
                                                                 fall since the last reading steeper than the measured step */
{
	long l = O.mem_yield_kb;
	if ((mem_held || mem_leaving) && l < MEM_RESERVE_KB) l = MEM_RESERVE_KB;
	if (drop > 0 && mem_floor() + drop > l) l = mem_floor() + drop;
	return l;
}
static long mem_deficit(long avail, long drop)               /* KiB the tree must give back now; 0 = none (or off, or unread) */
{
	if (O.mem_yield_kb <= 0 || avail < 0) return 0;
	long l = mem_level(drop);
	return avail < l ? l - avail : 0;
}
static int mem_episode;                                       /* 1 = a deletion for memory was announced, "back" not yet */
static long mem_ep_trims, mem_ep_kb, mem_ep_deferred;         /* the counts when the episode started */
static long mem_floor_deficit(long avail)                    /* the part of the shortfall that is under the floor */
{
	return O.mem_yield_kb > 0 && avail >= 0 && avail < mem_floor() ? mem_floor() - avail : 0;
}
static struct timespec mem_t;                                 /* the last reading (CLOCK_MONOTONIC); tv_sec 0 = none yet */
static struct timespec mem_look;                              /* the last time anything looked at MemAvailable (mem_check, or a
                                                                 pack's pack_watch): mem_gap_max_ms is the longest time between two */
static void mem_look_mark(void)
{
	if (mem_look.tv_sec) {
		long g = ms_since(&mem_look);
		if (g > R.mem_gap_max_ms) { R.mem_gap_max_ms = g; R.mem_gap_from = mem_look_doing; R.mem_gap_to = pw_doing; }
	}
	clock_gettime(CLOCK_MONOTONIC, &mem_look);
	mem_look_doing = pw_doing;
}
static long mem_prev = -1;                                    /* the last reading + what the tree gave back after it; -1 none */
static void mem_read(long keep, int walk_always)
{
	long avail = mem_avail_read(), gap = mem_t.tv_sec ? ms_since(&mem_t) : 0;
	clock_gettime(CLOCK_MONOTONIC, &mem_t);
	/* the fall since the last reading: only between readings close enough to be one burst's (a stalled logger's long gap is no step) */
	long drop = mem_prev >= 0 && avail >= 0 && gap <= 3 * MEM_POLL_MS ? mem_prev - avail : 0;
	R.mem_reads++;
	mem_look_mark();
	if (drop > R.mem_drop_max_kb) R.mem_drop_max_kb = drop;
	mem_held = O.mem_yield_kb > 0 && mem_capture_held();
	long d = mem_deficit(avail, drop), df = mem_floor_deficit(avail);
	R.mem_avail_kb = avail;
	{ char sm[24]; snprintf(sm, sizeof sm, "%ld kB", avail); st_add('m', "MemAvailable", sm); }
	if (avail >= 0 && (R.mem_min_avail_kb < 0 || avail < R.mem_min_avail_kb)) R.mem_min_avail_kb = avail;
	int was_low = R.mem_low;
	R.mem_low = d > 0;
	if (R.mem_low && !was_low) sys_kmsg_low(avail, drop);       /* the one line a later watchdog reset keeps (pstore) */
	R.mem_dip = O.mem_yield_kb > 0 && avail >= 0 && (avail < (long)O.mem_yield_kb || drop > MEM_BACK_KB);
	if (d > 0) R.mem_low_ticks++;
	long t0 = R.mem_trims, k0 = R.mem_trim_kb;
	if (walk_always || d > 0 || df > 0)
		rotate_mem(d, keep, 0);                               /* the shortfall; the pins and the dark baseline stay (rotate_mem) */
	if (df > R.mem_trim_kb - k0) rotate_mem(df - (R.mem_trim_kb - k0), keep, 1);   /* still under the floor: they go too, last */
	long freed = R.mem_trim_kb - k0;
	if (freed) { char sm[24]; snprintf(sm, sizeof sm, "%ld kB", freed); st_add('M', "trimmed", sm); }
	mem_prev = avail >= 0 ? avail + freed : -1;               /* the next fall is measured from what this reading left */
	if (R.mem_trims > t0 && !mem_episode) {
		mem_episode = 1; mem_ep_trims = t0; mem_ep_kb = k0; mem_ep_deferred = R.pack_deferred;
		printf("[pon_watch] memory is low (%ld kB available, %ld kB less than a second ago; the logger gives its history back under "
		       "%d kB): deleted its %ld oldest file(s), %ld KB — the report lists what is missing\n", avail, drop > 0 ? drop : 0,
		       O.mem_yield_kb, R.mem_trims - t0, freed);
		fflush(stdout);
	} else if (mem_episode && avail >= (long)O.mem_yield_kb + MEM_BACK_KB) {
		mem_episode = 0;
		printf("[pon_watch] memory is back (%ld kB available): %ld file(s), %ld KB deleted while it was low; %ld report pack(s) put off\n",
		       avail, R.mem_trims - mem_ep_trims, R.mem_trim_kb - mem_ep_kb, R.pack_deferred - mem_ep_deferred);
		fflush(stdout);
	}
}
static void mem_check(long keep) { mem_read(keep, 1); }
static void mem_tick(long keep) { mem_check(keep); }           /* the end of a tick: the cap, and memory */
#ifdef PW_SELFTEST                                          /* (the selftest's only) */
static void mem_reset(void) { mem_episode = 0; mem_prev = -1; mem_held = 0; mem_leaving = 0; memset(&mem_t, 0, sizeof mem_t); memset(&mem_look, 0, sizeof mem_look); }   /* --selftest */
#endif
static long mem_leave(void)
{
	if (O.mem_yield_kb <= 0) return 0;
	long k0 = R.mem_trim_kb, t0 = R.mem_trims;
	int ep = mem_episode;
	mem_episode = 1;                                           /* (its own line below, not "memory is low") */
	mem_leaving = 1;
	mem_check(R.tick);
	mem_leaving = 0;
	mem_episode = ep;
	long freed = R.mem_trim_kb - k0;
	if (freed) {
		printf("[pon_watch] stopping: deleted its %ld oldest file(s), %ld KB, so that the unit keeps %d kB free while no logger "
		       "runs to give memory back (it had %ld kB)\n", R.mem_trims - t0, freed, MEM_RESERVE_KB, R.mem_avail_kb);
		fflush(stdout);
	}
	return freed;
}

/* ---- ON REQUEST: a program about to take a lot of /tmp asks first. The door is a directory (--yield-dir, YIELD_DIR, made
 * by the daemon): the requester writes <name>.req = "pon_watch-yield 1 <id> <kB>\n" (temp + rename), the daemon — woken by inotify
 * at its next wait point, i.e. within milliseconds unless a pack runs — deletes up to <kB> of its HISTORY (rotate_mem, pins_ok 0:
 * never a pin, the dark baseline, BUILD/PLAN, the newest snapshot or the run's logs), removes the.req, and answers <name>.ack =
 * "pon_watch-yield 1 <id> <asked> <freed> <MemAvailable after>\n" (temp + rename). The requester waits a bounded time, re-reads
 * MemAvailable itself, and removes the answer (omci-utils-ng src/common/omng_yield.c). Names are [a-z0-9_]{1,15}; anything else in
 * the directory is never read nor touched. Why files + inotify and not ubus: this program has no ubus and no event loop — its
 * waits are poll() on its children's pipes, which the inotify descriptor joins with no new library. */
static int yield_ifd = -1;                                     /* inotify on the door; -1 = none (then looked at once a second) */
static int yield_flag;                                         /* a request may be waiting */
static int yield_name_ok(const char *n, size_t l)
{
	if (l < 1 || l > 15) return 0;
	for (size_t i = 0; i < l; i++) if (!((n[i] >= 'a' && n[i] <= 'z') || (n[i] >= '0' && n[i] <= '9') || n[i] == '_')) return 0;
	return 1;
}
static void yield_start(void)
{
	if (!O.yield_dir || !*O.yield_dir) return;
	if (mkdir(O.yield_dir, 0755) && errno != EEXIST) {
		fprintf(stderr, "[pon_watch] cannot make %s (%s): no program can ask the logger for memory\n", O.yield_dir, strerror(errno));
		return;
	}
	DIR *d = opendir(O.yield_dir);                             /* an earlier logger's answers: a requester must never read them */
	struct dirent *e;
	while (d && (e = readdir(d))) {
		size_t l = strlen(e->d_name);
		if (l > 4 && !strcmp(e->d_name + l - 4, ".ack") && yield_name_ok(e->d_name, l - 4)) {
			char p[600]; snprintf(p, sizeof p, "%s/%s", O.yield_dir, e->d_name); unlink(p);
		}
	}
	if (d) closedir(d);
	yield_ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (yield_ifd >= 0 && inotify_add_watch(yield_ifd, O.yield_dir, IN_MOVED_TO | IN_CLOSE_WRITE) < 0) { close(yield_ifd); yield_ifd = -1; }
	if (yield_ifd < 0) fprintf(stderr, "[pon_watch] no inotify on %s: memory requests are looked for once a second\n", O.yield_dir);
	yield_flag = 1;                                            /* a request written before the watch existed */
}
static int yield_poll(int ready)                              /* drain the descriptor; 1 = a request may be waiting */
{
	if (!O.yield_dir || !*O.yield_dir) return 0;
	if (yield_ifd < 0) return yield_flag;                      /* no inotify: mem_service() looks once a second */
	if (!ready && !yield_flag) return 0;
	char buf[2048] __attribute__((aligned(__alignof__(struct inotify_event))));
	ssize_t n;
	while ((n = read(yield_ifd, buf, sizeof buf)) > 0)
		for (char *p = buf; p + sizeof(struct inotify_event) <= buf + n; ) {
			const struct inotify_event *ev = (const struct inotify_event *)(void *)p;
			size_t l = ev->len ? strnlen(ev->name, ev->len) : 0;
			if ((ev->mask & IN_Q_OVERFLOW) || (l > 4 && !strcmp(ev->name + l - 4, ".req"))) yield_flag = 1;
			p += sizeof *ev + ev->len;
		}
	return yield_flag;
}
static void yield_answer(const char *name, unsigned long id, long asked, long freed, long avail)
{
	char t[600], a[600], b[128];
	snprintf(t, sizeof t, "%s/.%s.ack.tmp", O.yield_dir, name);
	snprintf(a, sizeof a, "%s/%s.ack", O.yield_dir, name);
	int n = snprintf(b, sizeof b, YIELD_MAGIC " %lu %ld %ld %ld\n", id, asked, freed, avail);
	int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd < 0) return;
	int ok = write(fd, b, (size_t)n) == n;
	if (close(fd)) ok = 0;
	if (!ok || rename(t, a)) unlink(t);
}
static void yield_serve(long keep)
{
	yield_flag = 0;
	DIR *d = opendir(O.yield_dir);
	if (!d) return;
	struct dirent *e;
	while ((e = readdir(d))) {
		size_t l = strlen(e->d_name);
		if (l < 5 || strcmp(e->d_name + l - 4, ".req") || !yield_name_ok(e->d_name, l - 4)) continue;
		char name[16]; memcpy(name, e->d_name, l - 4); name[l - 4] = 0;
		char p[600], b[128]; snprintf(p, sizeof p, "%s/%s", O.yield_dir, e->d_name);
		int fd = open(p, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
		ssize_t n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
		if (fd >= 0) close(fd);
		unlink(p);
		b[n > 0 ? n : 0] = 0;
		size_t ml = strlen(YIELD_MAGIC);
		char *q = NULL; unsigned long id = 0; long kb = -1;
		if (n > 0 && !strncmp(b, YIELD_MAGIC " ", ml + 1)) {
			errno = 0; id = strtoul(b + ml + 1, &q, 10);
			if (!errno && q && *q == ' ' && id <= 0xffffffffUL) { char *r; kb = strtol(q + 1, &r, 10); if (r == q + 1 || (*r && *r != '\n') || kb < 1) kb = -1; }
		}
		if (kb < 1) { fprintf(stderr, "[pon_watch] a memory request from %s could not be read; it is ignored\n", name); continue; }
		if (kb > 1 << 20) kb = 1 << 20;
		struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
		long k0 = R.mem_trim_kb, f0 = R.mem_trims;
		if (O.mem_yield_kb > 0) rotate_mem(kb, keep, 0);
		long freed = R.mem_trim_kb - k0;
		if (freed && mem_prev >= 0) mem_prev += freed;
		long avail = mem_avail_read();
		yield_answer(name, id, kb, freed, avail);
		R.yield_reqs++; R.yield_freed_kb += freed;
		printf("[pon_watch] %s asked for %ld KB of memory: gave back %ld KB (%ld file(s)) in %ld ms; %ld kB available now\n",
		       name, kb, freed, R.mem_trims - f0, ms_since(&t0), avail);
		fflush(stdout);
	}
	closedir(d);
}
static int mem_busy;
static int mem_due_ms(int left)
{
	if (!pw_daemon || mem_busy || (stop_flag && !stop_phase)) return left;   /* no reading taken there (mem_service): never a 0-ms spin */
	long d = mem_t.tv_sec ? MEM_POLL_MS - ms_since(&mem_t) : 0;
	if (d < 0) d = 0;
	return d < left ? (int)d : left;
}
static void mem_service(int ifd_ready)
{
	if (!pw_daemon || mem_busy || (stop_flag && !stop_phase)) return;
	int req = yield_poll(ifd_ready);
	int due = !mem_t.tv_sec || ms_since(&mem_t) >= MEM_POLL_MS;
	if (!req && !due) return;
	mem_busy = 1;
	if (req) yield_serve(R.tick);                              /* R.tick: the newest snapshot on disk (the one being made is not) */
	if (due) mem_read(R.tick, 0);                              /* (the tree walked for a shortfall only: mem_read) */
	mem_busy = 0;
}
/* the report pack under memory pressure: a pack due while the reading is too low (R.mem_dip) is put off (not dropped) and made at
   the first tick out of it; an explicit one (SIGUSR1: LuCI's download) and the last word of a stop are never put off */
static int pack_owed;
static int pack_gate(int due, int explicit_now)
{
	if (due && R.mem_dip && !explicit_now) { if (!pack_owed) R.pack_deferred++; pack_owed = 1; return 0; }
	if (!due && pack_owed && !R.mem_dip) due = 1;
	if (due) pack_owed = 0;
	return due;
}

/* ------------------------------------------------------------------ consent per run directory
 * Every run directory carries CONSENT (not.txt, so rotation never deletes it) saying which mode it was recorded in. With
 * consent OFF, a directory that says "included" — or says nothing, i.e. was written before this switch existed — holds
 * unmasked data: the daemon deletes it at start (consent_purge) and pack() leaves it out, so withdrawing consent also
 * withdraws what was recorded under it. Only our own names are touched: a run directory is <UTC tag>-<boot id> or "once",
 * and only the files of a run (run_file(): the one rule the ageing and the pack read too) are removed, its CONSENT last — so a
 * directory holding anything else (a file that is not the logger's, one that cannot be removed) keeps its mark and stays out of
 * every consent-off report, and the start says so. */
static void consent_mark(const char *rundir)
{
	char p[600]; snprintf(p, sizeof p, "%s/CONSENT", rundir);
	char t[128]; int n = snprintf(t, sizeof t, "%s\n", pd_header());
	write_file(p, t, (size_t)n);
}
static int run_dir_name(const char *b)                  /* 20260925T101500Z-0123abcd, or once */
{
	if (!strcmp(b, "once")) return 1;
	size_t l = strlen(b);
	if (l < 18 || b[8] != 'T' || b[15] != 'Z' || b[16] != '-') return 0;
	for (int i = 0; i < 15; i++) if (i != 8 && !isdigit((unsigned char)b[i])) return 0;
	for (size_t i = 17; i < l; i++) if (!isxdigit((unsigned char)b[i])) return 0;
	return 1;
}
static int run_is_personal(const char *rundir)          /* 1 = recorded with (or without knowledge of) consent */
{
	char p[600], v[128]; snprintf(p, sizeof p, "%s/CONSENT", rundir);
	read_str(p, v, sizeof v);
	return strcmp(v, PD_MASKED) != 0;
}
static int consent_purge(const char *keep)
{
	DIR *d = opendir(O.dir); if (!d) return 0;
	struct dirent *de; int gone = 0;
	while ((de = readdir(d))) {
		char rd[512]; snprintf(rd, sizeof rd, "%s/%s", O.dir, de->d_name);
		struct stat st;
		if (!run_dir_name(de->d_name) || (keep && !strcmp(rd, keep)) || lstat(rd, &st) || !S_ISDIR(st.st_mode) || !run_is_personal(rd)) continue;
		DIR *r = opendir(rd); struct dirent *fe; int left = !r;
		while (r && (fe = readdir(r))) {
			const char *f = fe->d_name;
			if (!strcmp(f, ".") || !strcmp(f, "..")) continue;
			enum run_kind k = run_file(f, NULL, NULL);
			if (k == RK_CONSENT) continue;                     /* last: the directory says what it holds until it is empty */
			char fp[800]; snprintf(fp, sizeof fp, "%s/%s", rd, f);
			if (k == RK_NONE || unlink(fp)) left++;
		}
		if (r) closedir(r);
		if (!left) { char cp[600]; snprintf(cp, sizeof cp, "%s/CONSENT", rd); unlink(cp); }
		if (!left && !rmdir(rd)) gone++;
		else fprintf(stderr, "[pon_watch] %s was recorded with personal data and consent is off now, but it holds a file that is "
		             "not the logger's or cannot be removed: it stays, left out of every report made without consent\n", rd);
	}
	closedir(d);
	return gone;
}
static int report_purge(void)
{
	if (O.personal || !O.pack || !*O.pack) return 0;
	struct stat st;
	if (lstat(O.pack, &st)) return 0;                          /* no report */
	int v = OMNG_REP_UNREADABLE;
	int fd = S_ISREG(st.st_mode) ? open(O.pack, O_RDONLY | O_CLOEXEC | O_NOFOLLOW) : -1;
	if (fd >= 0) {
		static char ix[OMNG_REPORT_JUDGED + 1];
		static char buf[16384];
		struct omng_rep_judge j;
		omng_rep_judge_init(&j, ix, sizeof ix);
		ssize_t n;
		while (j.verdict == OMNG_REP_PENDING && (n = read(fd, buf, sizeof buf)) > 0) omng_rep_judge_feed(&j, buf, (size_t)n);
		v = omng_rep_judge_end(&j);
		close(fd);
	}
	if (v == OMNG_REP_MASKED) return 0;
	if (unlink(O.pack) && errno != ENOENT) {
		fprintf(stderr, "[pon_watch] the report %s %s, and consent is off now, but it cannot be removed: %s\n", O.pack,
		        omng_rep_why(v), strerror(errno));
		return 0;
	}
	printf("[pon_watch] removed the report %s: it %s, and consent is off now\n", O.pack, omng_rep_why(v));
	return 1;
}
static int pack_writer_alive(long pid)
{
	char p[64], comm[32] = ""; snprintf(p, sizeof p, "/proc/%ld/comm", pid);
	read_str(p, comm, sizeof comm);
	return !strcmp(comm, "pon_watch");
}
static int pack_tmp_sweep(void)
{
	if (!O.pack || !*O.pack) return 0;
	const char *sl = strrchr(O.pack, '/'), *base = sl ? sl + 1 : O.pack;
	char dir[512];
	if (!sl) snprintf(dir, sizeof dir, ".");
	else if (sl == O.pack) snprintf(dir, sizeof dir, "/");
	else snprintf(dir, sizeof dir, "%.*s", (int)(sl - O.pack), O.pack);
	size_t bl = strlen(base);
	DIR *d = opendir(dir); if (!d) return 0;
	struct dirent *de; int gone = 0;
	while ((de = readdir(d))) {
		const char *f = de->d_name; size_t l = strlen(f);
		if (!bl || l <= bl + 5 || strncmp(f, base, bl) || f[bl] != '.' || strcmp(f + l - 4, ".tmp")) continue;
		const char *q = f + bl + 1; size_t k = 0;
		while (q + k < f + l - 4 && isdigit((unsigned char)q[k])) k++;
		if (!k || q + k != f + l - 4 || k > 9) continue;                 /* <pack>.<digits>.tmp only */
		long pid = atol(q);
		if (pid == (long)getpid() || pack_writer_alive(pid)) continue;
		char fp[1100]; snprintf(fp, sizeof fp, "%s/%s", dir, f);
		if (!unlink(fp)) gone++;
	}
	closedir(d);
	if (gone) printf("[pon_watch] removed %d unfinished report file(s) left by a logger stopped while it was packing\n", gone);
	return gone;
}
static int excluded(const struct flist *excl, const char *path)
{
	for (int k = 0; k < excl->n; k++) { size_t l = strlen(excl->v[k]); if (!strncmp(path, excl->v[k], l) && (path[l] == 0 || path[l] == '/')) return 1; }
	return 0;
}

/* ------------------------------------------------------------------ the report archive (ustar + gzip, in-process) */
static void tar_header(char h[512], const char *name, const struct stat *st, char type)
{
	memset(h, 0, 512);
	snprintf(h, 100, "%s", name);
	snprintf(h + 100, 8, "%07o", type == '5' ? 0755 : 0644);
	snprintf(h + 108, 8, "%07o", 0); snprintf(h + 116, 8, "%07o", 0);
	snprintf(h + 124, 12, "%011llo", type == '5' ? 0ULL : (unsigned long long)st->st_size);
	snprintf(h + 136, 12, "%011llo", (unsigned long long)st->st_mtime);
	memset(h + 148, ' ', 8); h[156] = type;
	memcpy(h + 257, "ustar", 6); memcpy(h + 263, "00", 2);
	snprintf(h + 265, 32, "root"); snprintf(h + 297, 32, "root");
	unsigned sum = 0; for (int i = 0; i < 512; i++) sum += (unsigned char)h[i];
	snprintf(h + 148, 8, "%06o", sum); h[154] = 0; h[155] = ' ';
}
#define GUIDE_NAME "README.md"
#define INDEX_NAME "INDEX.txt"
static int pw_daemon;                                          /* 1 = R and run_dir are this process's live run */
static void tar_mem(struct sb *z, const char *name, const char *data, size_t n)   /* a member from memory, into the archive's head */
{
	struct stat st; memset(&st, 0, sizeof st);
	st.st_size = (off_t)n; st.st_mtime = time(NULL);
	char h[512]; tar_header(h, name, &st, '0'); sb_add(z, h, 512);
	if (n) sb_add(z, data, n);
	char pad[512] = { 0 }; size_t r = (512 - n % 512) % 512; if (r) sb_add(z, pad, r);
}
#define OWN_REBOOT "omci-ng: reboot requested by "
static void pstore_last(const char *t, size_t n, const char *needle, char *out, size_t cap)
{
	out[0] = 0;
	const char *p = t, *hit = NULL; size_t nl = strlen(needle);
	while (p && p < t + n && (p = memmem(p, (size_t)(t + n - p), needle, nl))) { hit = p; p += nl; }
	if (!hit) return;
	const char *e = memchr(hit, '\n', (size_t)(t + n - hit));
	size_t len = e ? (size_t)(e - hit) : (size_t)(t + n - hit);
	snprintf(out, cap, "%.*s", (int)(len < cap - 1 ? len : cap - 1), hit);
	for (char *c = out; *c; c++) if ((unsigned char)*c < 0x20 || *c == '"' || *c == 0x7f) *c = *c == '"' ? '\'' : ' ';
}
/* the last line of the console that says somebody asked for this module to go down: ours (it says why), and after it procd's, where
 * that one came later — the request itself, or the only one there is */
static void pstore_request(const char *t, size_t n, char *out, size_t cap)
{
	static const char *const procd[] = { "procd: - reboot requested by ", "procd: - halt requested by ",
	                                     "procd: - poweroff requested by ", "procd: - sysupgrade requested by " };
	const char *own = NULL, *pd = NULL, *p;
	for (p = t; p && p < t + n && (p = memmem(p, (size_t)(t + n - p), OWN_REBOOT, sizeof OWN_REBOOT - 1)); p++) own = p;
	for (size_t i = 0; i < sizeof procd / sizeof procd[0]; i++)
		for (p = t; p && p < t + n && (p = memmem(p, (size_t)(t + n - p), procd[i], strlen(procd[i]))); p++) if (!pd || p > pd) pd = p;
	out[0] = 0;
	if (own) pstore_last(own, (size_t)(t + n - own), OWN_REBOOT, out, cap);
	if (pd && (!own || pd > own)) {
		size_t k = strlen(out);
		if (k) k += (size_t)snprintf(out + k, cap - k, " | ");
		if (k < cap) pstore_last(pd, (size_t)(t + n - pd), "procd: - ", out + k, cap - k);
	}
}
static long pstore_count(const char *t, size_t n, const char *needle)
{
	long k = 0; size_t nl = strlen(needle);
	for (const char *p = t; p && p < t + n && (p = memmem(p, (size_t)(t + n - p), needle, nl)); p += nl) k++;
	return k;
}
static void index_previous_boot(struct sb *ix)
{
	char dir[600]; snprintf(dir, sizeof dir, "%s/sys/fs/pstore", sys_root);
	DIR *d = opendir(dir); struct dirent *de;
	char con[900] = ""; int dmesg_n = 0;
	while (d && (de = readdir(d))) {
		if (!strncmp(de->d_name, "dmesg-ramoops-", 14)) dmesg_n++;
		else if (!strncmp(de->d_name, "console-ramoops", 15) && !con[0]) snprintf(con, sizeof con, "%s/%s", dir, de->d_name);
	}
	if (d) closedir(d);
	struct sb c = { 0 };
	if (con[0]) sb_file_max(&c, con, 64 * 1024);
	char rc[32] = ""; char p[600]; snprintf(p, sizeof p, "%s/tmp/rebootcause", sys_root); read_str(p, rc, sizeof rc);
	for (char *x = rc; *x; x++) if (!isalnum((unsigned char)*x)) *x = '_';
	char req[440], low[240], last[200] = "";
	const char *ct = c.s ? c.s : "";
	pstore_request(ct, c.n, req, sizeof req);
	pstore_last(ct, c.n, "pon_watch: memory is low", low, sizeof low);
	long ooms = pstore_count(ct, c.n, "Out of memory: Killed process") + pstore_count(ct, c.n, "oom-kill:constraint");
	if (c.n) {                                                  /* the console's last non-empty line */
		size_t e = c.n; while (e && (ct[e - 1] == '\n' || ct[e - 1] == '\r' || ct[e - 1] == 0)) e--;
		size_t s = e; while (s && ct[s - 1] != '\n') s--;
		snprintf(last, sizeof last, "%.*s", (int)(e - s < sizeof last - 1 ? e - s : sizeof last - 1), ct + s);
		for (char *x = last; *x; x++) if ((unsigned char)*x < 0x20 || *x == '"' || *x == 0x7f) *x = *x == '"' ? '\'' : ' ';
	}
	const char *verdict = !con[0] ? "no_console" : req[0] ? "requested" : dmesg_n ? "panic" : "unrequested";
	sb_printf(ix, "previous_boot=%s console=%s dmesg_records=%d rebootcause=%s oom_kills=%ld", verdict, con[0] ? "kept" : "none", dmesg_n,
	          rc[0] ? rc : "none", ooms);
	if (req[0]) sb_printf(ix, " requested=\"%s\"", req);
	if (low[0]) sb_printf(ix, " memory_low=\"%s\"", low);
	if (last[0]) sb_printf(ix, " last_line=\"%s\"", last);
	sb_puts(ix, "\n");
	free(c.s);
}
static void guide_text(struct sb *g)
{
	if (O.guide && *O.guide) sb_file_max(g, O.guide, 256 * 1024);
	if (!g->n) sb_printf(g, "# pon_watch report: the reader's guide (%s) is not installed on this unit; INDEX.txt lists what the archive holds.\n",
	                     O.guide && *O.guide ? O.guide : "--guide ''");
}
/* "a-b,c,…" of a sorted tick list */
static void tick_ranges(struct sb *o, const long *t, int n)
{
	for (int i = 0; i < n; ) {
		int j = i; while (j + 1 < n && t[j + 1] == t[j] + 1) j++;
		sb_printf(o, "%s%04ld", i ? "," : "", t[i]); if (j > i) sb_printf(o, "-%04ld", t[j]);
		i = j + 1;
	}
	if (!n) sb_puts(o, "none");
}
static int cmp_long(const void *a, const void *b) { long x = *(const long *)a, y = *(const long *)b; return (x > y) - (x < y); }
/* `"key":value` of a one-line JSON object -> out (quotes dropped); "?" when absent */
static void json_get(const char *j, const char *key, char *out, size_t n)
{
	char pat[64]; snprintf(pat, sizeof pat, "\"%s\":", key);
	const char *p = j ? strstr(j, pat) : NULL;
	if (!p) { snprintf(out, n, "?"); return; }
	p += strlen(pat); if (*p == '"') p++;
	size_t k = 0; while (p[k] && p[k] != '"' && p[k] != ',' && p[k] != '}' && k + 1 < n) k++;
	snprintf(out, n, "%.*s", (int)k, p);
}
#define RT_MIB_RESET 15
struct rt_rec { long seq, t; unsigned tci, cls, inst; int type, down; };
static const struct { const char *name; int type; } RT_ACT[] = {      /* omci_trace's action names (trace_dec.c trc_text) */
	{ "Create", 4 }, { "Delete", 6 }, { "Set", 8 }, { "Get", 9 }, { "Get all alarms", 11 }, { "Get all alarms next", 12 },
	{ "MIB upload", 13 }, { "MIB upload next", 14 }, { "MIB reset", 15 }, { "Alarm", 16 }, { "Attribute value change", 17 },
	{ "AVC", 17 }, { "Test", 18 }, { "Synchronize time", 24 }, { "Reboot", 25 }, { "Get next", 26 }, { "Test result", 27 },
	{ "Get current data", 28 }, { "Set table", 29 } };
/* one header line of omci_trace's text (`#SEQ t=Ts down|up OLT>ONU tci=0xTCI <action> [request|response] class C (…) inst 0xI …
   [result R (…)] [mask 0xMMMM]`) -> r; 0 = not a message header */
static int rt_parse(const char *l, struct rt_rec *r)
{
	char *e;
	if (l[0] != '#' || !isdigit((unsigned char)l[1])) return 0;
	memset(r, 0, sizeof *r);
	r->seq = strtol(l + 1, &e, 10);
	if (strncmp(e, " t=", 3)) return 0;
	r->t = strtol(e + 3, &e, 10);
	if (*e != 's' || e[1] != ' ') return 0;
	e += 2;
	if (!strncmp(e, "down ", 5)) r->down = 1; else if (strncmp(e, "up ", 3)) return 0;
	const char *p = strstr(e, " tci=0x");
	if (!p) return 0;
	r->tci = (unsigned)strtoul(p + 7, &e, 16);
	if (*e != ' ') return 0;
	const char *act = e + 1, *c = strstr(act, " class ");
	if (!c || !isdigit((unsigned char)c[7])) return 0;
	size_t al = (size_t)(c - act);
	if (al > 8 && !strncmp(c - 8, " request", 8)) al -= 8;
	else if (al > 9 && !strncmp(c - 9, " response", 9)) al -= 9;
	r->type = -1;
	for (size_t i = 0; i < NELEM(RT_ACT); i++) if (strlen(RT_ACT[i].name) == al && !strncmp(act, RT_ACT[i].name, al)) r->type = RT_ACT[i].type;
	if (r->type < 0) return 0;
	r->cls = (unsigned)strtoul(c + 7, NULL, 10);
	const char *in = strstr(c, " inst 0x");
	if (!in) return 0;
	r->inst = (unsigned)strtoul(in + 8, &e, 16);
	return 1;
}
struct rt_run { long recs, first_seq, last_seq, first_t, last_t, restarts, messages, newest_seq, newest_t, segments; };
/* the whole omci_trace.log of one run */
static void rt_scan(const char *path, struct rt_run *u)
{
	memset(u, 0, sizeof *u); u->first_seq = -1;
	FILE *f = fopen(path, "re");
	if (!f) return;
	char line[1024]; long last_seq = -1; int new_ring = 0, last_down_reset = 0;
	u->segments = 1;
	while (fgets(line, sizeof line, f)) {
		if (!strncmp(line, "# omci_trace: ", 14)) {           /* a read's first line: a ring re-created = its written count went back */
			long w = ot_head(line);
			if (w >= 0 && last_seq >= 0 && w < last_seq) new_ring = 1;
			continue;
		}
		struct rt_rec r;
		if (!rt_parse(line, &r)) continue;
		if (last_seq >= 0 && r.seq <= last_seq) {
			if (!new_ring) continue;                           /* read twice (an overlapping read): once */
			last_down_reset = 0; u->segments++;                /* a new ring: a new recording */
		}
		new_ring = 0; last_seq = r.seq;
		if (u->first_seq < 0) { u->first_seq = r.seq; u->first_t = r.t; }
		u->last_seq = r.seq; u->last_t = r.t; u->recs++;
		if (r.down) {
			int burst = r.type == RT_MIB_RESET && last_down_reset;
			last_down_reset = r.type == RT_MIB_RESET;
			if (r.type == RT_MIB_RESET) {
				u->messages++;
				if (!burst) { u->restarts++; u->newest_seq = r.seq; u->newest_t = r.t; }
			}
		}
	}
	fclose(f);
}
static void index_resets(struct sb *ix, const struct flist *files, const struct flist *dirs, const struct flist *excl, size_t skip)
{
	sb_puts(ix, "## mib resets (the OLT's MIB reset requests in each run's omci_trace.log; what made it restart: assist.json's "
	            "omci.reset_loop finding; README.md section 9)\n");
	for (int d = 0; d < dirs->n; d++) {
		const char *dn = dirs->v[d];
		if (excluded(excl, dn)) continue;
		char p[600]; snprintf(p, sizeof p, "%s/omci_trace.log", dn);
		int have = 0;
		for (int i = 0; i < files->n && !have; i++) have = !strcmp(files->v[i], p);
		if (!have) continue;
		struct rt_run u;
		rt_scan(p, &u);
		char win[120] = "", rg[24] = "", nw[64] = "";
		if (u.recs) snprintf(win, sizeof win, " seq=%ld-%ld t=%ld-%lds", u.first_seq, u.last_seq, u.first_t, u.last_t);
		if (u.recs && u.segments > 1) snprintf(rg, sizeof rg, " rings=%ld", u.segments);
		if (u.restarts) snprintf(nw, sizeof nw, " newest_restart=#%ld t=%lds", u.newest_seq, u.newest_t);
		sb_printf(ix, "run %s records=%ld%s%s restarts=%ld reset_messages=%ld%s\n", dn + skip, u.recs, win, rg, u.restarts,
		          u.messages, nw);
	}
}

#define ASSIST_NAME "assist.json"
#define ASSIST_MAX (256 * 1024)
static const char *as_path = OMNG_BIN_OMCI_ASSIST;       /* --assist PATH ('' = off; --selftest: a fake) */
static int as_ms = 20000;
static long as_runs;
static char as_note[240];
static char lr_note[400];
static void last_resort_note(const char *doc)
{
	/* (the object always holds `line`, written first; its `settings` items hold key / by only: the first `"line":"` after it is
	 * its own) */
	const char *p = doc ? strstr(doc, "\"last_resort\":{") : NULL, *q = p ? strstr(p, "\"line\":\"") : NULL;
	const char *e = q ? strchr(q + 8, '"') : NULL;
	if (!q || !e) { snprintf(lr_note, sizeof lr_note, "unknown"); return; }
	snprintf(lr_note, sizeof lr_note, "%.*s", (int)(e - (q + 8)), q + 8);
}
/* `tool` over an in-memory document: as strip_run */
static int strip_doc(const char *tool, const char *doc, size_t dn, struct sb *out, size_t cap, char *why, size_t whyn)
{
#ifdef PW_SELFTEST
	if (strip_hook) {                                          /* (the stand-in strippers read a file) */
		char tp[] = "/tmp/pon_watch_assist.XXXXXX"; int fd = mkstemp(tp);
		if (fd < 0) { snprintf(why, whyn, "mkstemp: %s", strerror(errno)); return -1; }
		int bad = write(fd, doc, dn) != (ssize_t)dn; close(fd);
		int rc = bad ? -1 : strip_run(tool, tp, out, cap, why, whyn);
		if (bad) snprintf(why, whyn, "write: %s", strerror(errno));
		unlink(tp);
		return rc;
	}
#endif
	if (stop_flag && (!stop_phase || stop_left_ms() - stop_reserve_ms <= 0)) { snprintf(why, whyn, "the stripper not run: the logger is stopping"); return -1; }
	char *o = NULL; size_t on = 0; const char *err = NULL;
	const struct omng_strip_schema *sc = strip_schema_get(O.personal ? 1 : 0);
	if (!sc || omng_strip_doc(sc, tool, doc, dn, &o, &on, &err)) { free(o); snprintf(why, whyn, "the stripper refused it (exit 2)"); return -1; }
	if (on > cap) { free(o); snprintf(why, whyn, "the stripper printed more than %zu bytes", cap); return -1; }
	sb_add(out, o, on); free(o);
	return 0;
}
static int assist_doc(struct sb *out)
{
	as_note[0] = 0;
	lr_note[0] = 0;
	if (!as_path || !*as_path) { snprintf(as_note, sizeof as_note, "not collected: off (--assist '')"); return -1; }
	if (stop_flag) { snprintf(as_note, sizeof as_note, "not collected: the logger is stopping"); return -1; }
	char *argv[] = { (char *)as_path, "--json", NULL }, why[200]; int to = 0;
	struct sb raw = { 0 }, o = { 0 };
	as_runs++;
	PW_DOING("pack: assistant");
	int rc = run_capture(argv, &raw, ASSIST_MAX, as_ms, &to, why, sizeof why, "omci_assist");
	if (rc && run_spawn_err == ENOENT) snprintf(why, sizeof why, "the assistant is not installed (%s)", as_path);
	else if (rc && run_exit == TOOL_MEM_SHORT)                 /* a background run, the unit short of memory */
		snprintf(why, sizeof why, "not run, the unit is short of memory (MemAvailable %ld kB) — tried again at the next report", mem_avail_read());
	if (!rc) rc = strip_doc("assist", raw.s ? raw.s : "", raw.n, &o, ASSIST_MAX, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	if (!rc && json_blank(o.s, o.n, out, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; out->n = 0; }
	free(o.s);
	if (rc) { snprintf(as_note, sizeof as_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	last_resort_note(out->s);
	snprintf(as_note, sizeof as_note, "%s bytes=%zu (tool assist; %s; %ld credential value(s) blanked)", ASSIST_NAME, out->n,
	         O.personal ? "personal fields KEPT (user consent), secret fields removed" : "personal fields stripped, no consent", bl);
	return 0;
}
#define SVCMAP_NAME "service_map.json"
static char sm_note[240];
static int svcmap_doc(struct sb *out)
{
	sm_note[0] = 0;
	if (!omng_dir || !*omng_dir) { snprintf(sm_note, sizeof sm_note, "not collected: off (--omci-ng-dir '')"); return -1; }
	if (stop_flag) { snprintf(sm_note, sizeof sm_note, "not collected: the logger is stopping"); return -1; }
	char path[400], why[200]; struct sb raw = { 0 }, o = { 0 };
	snprintf(path, sizeof path, "%s/%s", omng_dir, SVCMAP_NAME);
	PW_DOING("pack: service map");
	struct stat fs_;
	int rc = 0;
	if (stat(path, &fs_)) { snprintf(why, sizeof why, "omcid has not written %s (no compile yet, or an omcid without the Service Map)", path); rc = -1; }
	else if (sb_file_max(&raw, path, OMNG_MAX_BYTES)) { snprintf(why, sizeof why, "%s is larger than %d bytes", path, OMNG_MAX_BYTES); rc = -1; }
	if (!rc) rc = strip_doc("service_map", raw.s ? raw.s : "", raw.n, &o, OMNG_MAX_BYTES, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	if (!rc && json_blank(o.s, o.n, out, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; out->n = 0; }
	free(o.s);
	if (rc) { snprintf(sm_note, sizeof sm_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	snprintf(sm_note, sizeof sm_note, "%s bytes=%zu (tool service_map; every field diagnostic: the same in both consent modes)",
	         SVCMAP_NAME, out->n);
	return 0;
}
#define LIBRARY_NAME "library.json"
#define LIBRARY_MAX (128 * 1024)                    /* = omci-utils-ng src/omcid/omcid_library.h OMCID_LIB_DOC_MAX (its bound) */
#define PROFILE_NAME "profile.json"
#define EXPORT_TEXT_MAX (480 * 1024)                /* = omci-utils-ng src/profile/pf.h PF_FILE_MAX (= omcid_library.h OMCID_LIB_EXPORT_MAX) */
#define PROFILE_MAX (2 * EXPORT_TEXT_MAX + 4096)    /* = omci-utils-ng src/profile/profile.c cmd_export's reply buffer */
static char lb_note[240], pe_note[240];
static const char *pe_path = OMNG_PROGRAM_PATH;                 /* omng (--selftest: a fake or ''; a test build: PW_TEST_OMNG) */
static int pe_ms = 15000;
static long pe_runs;
static int library_doc(struct sb *out)
{
	lb_note[0] = 0;
	if (!omng_dir || !*omng_dir) { snprintf(lb_note, sizeof lb_note, "not collected: off (--omci-ng-dir '')"); return -1; }
	if (stop_flag) { snprintf(lb_note, sizeof lb_note, "not collected: the logger is stopping"); return -1; }
	char path[400], why[200]; struct sb raw = { 0 }, o = { 0 };
	snprintf(path, sizeof path, "%s/%s", omng_dir, LIBRARY_NAME);
	PW_DOING("pack: library");
	struct stat fs_;
	int rc = 0;
	if (stat(path, &fs_)) { snprintf(why, sizeof why, "omcid has not written %s (not started yet, or an omcid without it)", path); rc = -1; }
	else if (sb_file_max(&raw, path, LIBRARY_MAX)) { snprintf(why, sizeof why, "%s is larger than %d bytes", path, LIBRARY_MAX); rc = -1; }
	if (!rc) rc = strip_doc("library", raw.s ? raw.s : "", raw.n, &o, LIBRARY_MAX, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	if (!rc && json_blank(o.s, o.n, out, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; out->n = 0; }
	free(o.s);
	if (rc) { snprintf(lb_note, sizeof lb_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	snprintf(lb_note, sizeof lb_note, "%s bytes=%zu (tool library; %s; %ld credential value(s) blanked)", LIBRARY_NAME, out->n,
	         O.personal ? "personal fields KEPT (user consent), secret fields removed" : "personal fields stripped, no consent", bl);
	return 0;
}
/* ---- a JSON walk over a document json_blank's scanner accepts (jb_val with emit 0: it reads, never writes) */
struct jx { size_t ka, kb, va, vb; };                           /* a member: the key's text (no quotes), the value's token */
static size_t jx_end(const char *s, size_t n, size_t i, int *err)  /* the end of the JSON value at i */
{
	struct jbk j = { s, n, 0, 0, 0, NULL, 0 };
	size_t e = jb_val(&j, i, 0, 0, 0);
	if (j.err) *err = 1;
	return e;
}
/* the members of the object at s[i] into m (at most cap): their count, or -1 (not an object, malformed, or more than cap) */
static int jx_obj(const char *s, size_t n, size_t i, struct jx *m, int cap)
{
	struct jbk j = { s, n, 0, 0, 0, NULL, 0 };
	int nm = 0, err = 0;
	i = jb_ws(&j, i);
	if (i >= n || s[i] != '{') return -1;
	i = jb_ws(&j, i + 1);
	if (i < n && s[i] == '}') return 0;
	for (;;) {
		i = jb_ws(&j, i);
		if (i >= n || s[i] != '"' || nm == cap) return -1;
		size_t ka = i, kb = jb_str_end(&j, i);
		i = jb_ws(&j, kb);
		if (j.err || i >= n || s[i] != ':') return -1;
		size_t va = jb_ws(&j, i + 1), vb = jx_end(s, n, va, &err);
		if (err) return -1;
		m[nm].ka = ka + 1; m[nm].kb = kb - 1; m[nm].va = va; m[nm].vb = vb; nm++;
		i = jb_ws(&j, vb);
		if (i < n && s[i] == ',') { i++; continue; }
		if (i < n && s[i] == '}') return nm;
		return -1;
	}
}
static int jx_is(const char *s, const struct jx *m, const char *key) { return m->kb - m->ka == strlen(key) && !strncmp(s + m->ka, key, m->kb - m->ka); }
static const struct jx *jx_get(const char *s, const struct jx *m, int nm, const char *key)
{
	for (int k = 0; k < nm; k++) if (jx_is(s, &m[k], key)) return &m[k];
	return NULL;
}
/* a scalar token: a string, a number, true, false or null (never an object or a list) */
static int jx_scalar(const char *s, const struct jx *m) { return m->vb > m->va && s[m->va] != '{' && s[m->va] != '['; }
/* a string token's text when it holds no escape (the names this reads are plain words): 1 and [*a, *b) */
static int jx_plain(const char *s, const struct jx *m, size_t *a, size_t *b)
{
	if (m->vb - m->va < 2 || s[m->va] != '"' || memchr(s + m->va + 1, '\\', m->vb - m->va - 2)) return 0;
	*a = m->va + 1; *b = m->vb - 1;
	return 1;
}
/* the JSON string token at s[i] decoded into o (\uXXXX and its surrogate pairs as UTF-8): 0, or -1 (not a string token) */
static int jx_unstr(const char *s, size_t n, size_t i, struct sb *o)
{
	if (i >= n || s[i] != '"') return -1;
	for (i++; i < n; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c == '"') return 0;
		if (c < 0x20) return -1;
		if (c != '\\') { sb_add(o, s + i, 1); continue; }
		if (jx_esc(s, n, &i, o)) return -1;
	}
	return -1;
}
/* the OLT's identity — every member of omcid.json's `olt` object that the status schema
   classes personal (read from the schema the stripper uses, so the SCHEMA decides which), learned again whenever omcid.json
   changed (its inode, size, mtime: omcid replaces it by rename) and kept for the run like every learned value */
static int olt_doc_get(const char *s, size_t n, const char *const *path, int depth, struct jx *out)
{
	struct jx m[96]; size_t i = 0;
	for (int d = 0; d < depth; d++) {
		int nm = jx_obj(s, n, i, m, (int)NELEM(m));
		const struct jx *v = nm > 0 ? jx_get(s, m, nm, path[d]) : NULL;
		if (!v || s[v->va] != '{') return 0;
		*out = *v; i = v->va;
	}
	return 1;
}

static void olt_schema_names(void)
{
	nolt_pers = 0;
	struct sb t = { 0 };
	sb_file(&t, strip_schema);
	static const char *const path[] = { "tools", "omcid", "olt" };
	struct jx o, m[16];
	int nm = t.s && olt_doc_get(t.s, t.n, path, 3, &o) ? jx_obj(t.s, t.n, o.va, m, (int)NELEM(m)) : -1;
	if (nm < 0) nolt_pers = -2;                            /* no schema, or none naming `olt`: every string member (fail closed) */
	for (int k = 0; k < nm && nolt_pers < (int)NELEM(olt_pers); k++) {
		size_t a, b;
		if (!jx_plain(t.s, &m[k], &a, &b) || !memmem(t.s + a, b - a, "|personal", 9) || m[k].kb - m[k].ka >= sizeof olt_pers[0]) continue;
		memcpy(olt_pers[nolt_pers], t.s + m[k].ka, m[k].kb - m[k].ka); olt_pers[nolt_pers][m[k].kb - m[k].ka] = 0; nolt_pers++;
	}
	free(t.s);
}
static void olt_learn(void)
{
	char path[600]; struct stat st;
	if (!omng_dir || !*omng_dir) return;
	snprintf(path, sizeof path, "%s/omcid.json", omng_dir);
	if (stat(path, &st)) return;
	if (olt_have && st.st_ino == olt_st.st_ino && st.st_size == olt_st.st_size && st.st_mtim.tv_sec == olt_st.st_mtim.tv_sec &&
	    st.st_mtim.tv_nsec == olt_st.st_mtim.tv_nsec) return;
	olt_st = st; olt_have = 1;
	if (nolt_pers == -1) olt_schema_names();
	struct sb t = { 0 };
	if (sb_file_max(&t, path, OMNG_MAX_BYTES) || !t.s) { free(t.s); return; }
	static const char *const dpath[] = { "omcid", "olt" };
	struct jx o, m[16];
	int nm = olt_doc_get(t.s, t.n, dpath, 2, &o) ? jx_obj(t.s, t.n, o.va, m, (int)NELEM(m)) : -1;
	for (int k = 0; k < nm; k++)
		for (int j = 0; j < (nolt_pers == -2 ? 1 : nolt_pers); j++) {
			if ((nolt_pers != -2 && !jx_is(t.s, &m[k], olt_pers[j])) || t.s[m[k].va] != '"' || m[k].kb - m[k].ka > 30) continue;
			struct sb v = { 0 }; char ph[44];
			snprintf(ph, sizeof ph, "<olt.%.*s>", (int)(m[k].kb - m[k].ka), t.s + m[k].ka);
			if (!jx_unstr(t.s, t.n, m[k].va, &v) && v.s) lv_learn_val(v.s, ph);
			free(v.s);
		}
	free(t.s);
}
static int profile_field_diag(const char *f, size_t fl)
{
	for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
		if (strlen(PROFILE_FIELDS[i].id) == fl && !strncmp(PROFILE_FIELDS[i].id, f, fl))
			return PROFILE_FIELDS[i].report && !strcmp(PROFILE_FIELDS[i].report, "diagnostic");
	return 0;
}
/* the elements of the list token [va, vb) of t: calls each(t, n, element start, element end, ctx); -1 = malformed */
static int jx_list(const char *t, size_t n, const struct jx *v, void (*each)(const char *, size_t, size_t, size_t, void *), void *ctx);
/* GKF_PERSONA's names for THE validator — the devices of the library omcid loaded (library.json's
   devices[].name, '|' separated: gk_persona_devices_set, as config_onu learns them from omcid); no document = none known (the
   validator then takes auto, generic and a well-formed u_NAME only). And an INSTALLED model's label is its file's
   author's text, which omcid's start lines print ("The device persona is <label> …", omcid_config.c): learned personal, masked
   in any text without consent */
static void pdev_each(const char *t, size_t n, size_t a, size_t e, void *ctx)
{
	struct sb *l = ctx; struct jx m[32]; size_t x, y;
	(void)e;
	int nm = jx_obj(t, n, a, m, (int)NELEM(m));
	const struct jx *v = nm > 0 ? jx_get(t, m, nm, "name") : NULL, *in = nm > 0 ? jx_get(t, m, nm, "installed") : NULL,
	                *lb = nm > 0 ? jx_get(t, m, nm, "label") : NULL;
	if (v && jx_plain(t, v, &x, &y) && y > x && y - x < 32) { if (l->n) sb_puts(l, "|"); sb_add(l, t + x, y - x); }
	if (in && in->vb - in->va == 4 && !strncmp(t + in->va, "true", 4) && lb && t[lb->va] == '"') {
		struct sb s = { 0 };
		if (!jx_unstr(t, n, lb->va, &s) && s.s) lv_learn_val(s.s, "<model.label>");
		free(s.s);
	}
}
static void persona_devices_learn(void)
{
	char path[600]; struct sb raw = { 0 }, l = { 0 }; struct jx top[16];
	snprintf(path, sizeof path, "%s/library.json", omng_dir && *omng_dir ? omng_dir : "/nonexistent");
	sb_file(&raw, path);
	/* a BARE document (omcid_main.c lib_doc_write: {"v":1,"devices":[…],…}, no envelope) */
	int nt = raw.s ? jx_obj(raw.s, raw.n, 0, top, (int)NELEM(top)) : -1;
	const struct jx *d = nt > 0 ? jx_get(raw.s, top, nt, "devices") : NULL;
	if (d && raw.s[d->va] == '[' && !jx_list(raw.s, raw.n, d, pdev_each, &l) && l.n) { gk_persona_devices_set(l.s); pdev_known = 1; }
	else { gk_persona_devices_set(NULL); pdev_known = 0; }
	free(raw.s); free(l.s);
}
static int jx_list(const char *t, size_t n, const struct jx *v, void (*each)(const char *, size_t, size_t, size_t, void *), void *ctx)
{
	struct jbk j = { t, n, 0, 0, 0, NULL, 0 };
	int err = 0;
	size_t i = jb_ws(&j, v->va + 1);
	while (i < v->vb && t[i] != ']') {
		size_t e = jx_end(t, n, i, &err);
		if (err) return -1;
		each(t, n, i, e, ctx);
		i = jb_ws(&j, e);
		if (i < v->vb && t[i] == ',') i = jb_ws(&j, i + 1);
	}
	return 0;
}
struct pdg { struct sb *o; int first; long rows, held; };
static void pdg_change(const char *t, size_t n, size_t a, size_t e, void *ctx)   /* one `changes` row */
{
	struct pdg *g = ctx;
	struct jx m[16];
	size_t fa, fb;
	(void)e;
	int nr = jx_obj(t, n, a, m, 16);
	const struct jx *f = nr > 0 ? jx_get(t, m, nr, "field") : NULL;
	if (!f || !jx_plain(t, f, &fa, &fb) || !profile_field_diag(t + fa, fb - fa)) { g->held++; return; }
	static const char *const RK[] = { "field", "from", "to", "row" };
	int fm = 1;
	sb_puts(g->o, g->first ? "{" : ",{");
	for (size_t q = 0; q < NELEM(RK); q++) {
		const struct jx *r = jx_get(t, m, nr, RK[q]);
		if (!r || !jx_scalar(t, r)) continue;
		sb_printf(g->o, "%s\"%s\":", fm ? "" : ",", RK[q]); sb_add(g->o, t + r->va, r->vb - r->va); fm = 0;
	}
	sb_puts(g->o, "}"); g->first = 0; g->rows++;
}
static int profile_digest(const char *t, size_t n, struct sb *o, long *rows, long *held)
{
	struct jx top[32], m[16];
	int err = 0, nt = jx_obj(t, n, 0, top, 32);
	*rows = *held = 0;
	if (nt < 0) return -1;
	{ struct jbk j = { t, n, 0, 0, 0, NULL, 0 }; if (jb_ws(&j, jx_end(t, n, jb_ws(&j, 0), &err)) != n || err) return -1; }
	const struct jx *v = jx_get(t, top, nt, "kind");
	size_t a, b;
	if (!v || !jx_plain(t, v, &a, &b) || b - a != 6 || strncmp(t + a, "export", 6)) return -1;
	struct pdg g = { o, 1, 0, 0 };
	sb_puts(o, "{\"kind\":\"export\",\"consent\":false");
	if ((v = jx_get(t, top, nt, "format")) && isdigit((unsigned char)t[v->va])) { sb_puts(o, ",\"format\":"); sb_add(o, t + v->va, v->vb - v->va); }
	if ((v = jx_get(t, top, nt, "made_with")) && jx_plain(t, v, &a, &b)) { sb_puts(o, ",\"made_with\":"); sb_add(o, t + v->va, v->vb - v->va); }
	sb_puts(o, ",\"based_on\":");
	int nb = (v = jx_get(t, top, nt, "based_on")) ? jx_obj(t, n, v->va, m, 16) : -1;
	if (nb < 0) sb_puts(o, "null");
	else {
		static const char *const BK[] = { "name", "key" };
		int first = 1;
		sb_puts(o, "{");
		for (size_t q = 0; q < NELEM(BK); q++) {
			const struct jx *k = jx_get(t, m, nb, BK[q]);
			if (!k || (t[k->va] != '"' && !(k->vb - k->va == 4 && !strncmp(t + k->va, "null", 4)))) continue;
			sb_printf(o, "%s\"%s\":", first ? "" : ",", BK[q]); sb_add(o, t + k->va, k->vb - k->va); first = 0;
		}
		sb_puts(o, "}");
	}
	sb_puts(o, ",\"changes\":[");
	if ((v = jx_get(t, top, nt, "changes")) && t[v->va] == '[' && jx_list(t, n, v, pdg_change, &g)) return -1;
	for (int k = 0; k < nt; k++)                               /* the device entry, its model, `line`, `verdict`, anything new */
		if (!jx_is(t, &top[k], "format") && !jx_is(t, &top[k], "kind") && !jx_is(t, &top[k], "made_with") && !jx_is(t, &top[k], "based_on")
		    && !jx_is(t, &top[k], "changes")) g.held++;
	sb_printf(o, "],\"withheld\":%ld}", g.held);
	*rows = g.rows; *held = g.held;
	return 0;
}
/* the KIND of value the exporter's refusal names (its `why`), from a CLOSED list: the exporter's own fixed sentences (omng profile
   pf_scan.c view_needles / pf_shape / unreadable, the needle names of profile.c gather) — never its text copied, so a reason that
   ever held a value cannot leave the unit; NULL = a reason not in the list (INDEX.txt then names the field alone) */
static const char *profile_refusal_kind(const char *s, size_t n)
{
	static const char own[] = "this unit's own value: ";
	static const char *const names[] = {
		"the GPON serial", "the factory serial", "the PLOAM password", "the LOID", "the LOID password", "the MAC address",
		"a MAC address of this unit", "an address of this unit", "the EEPROM's serial number (A0h)", "a card value of this unit",
	};
	static const char *const whys[] = {
		"what looks like a GPON serial number (4 letters and 8 hex digits)", "what looks like a MAC address",
		"a long run of encoded data (base64)", "a text that cannot be read whole",
	};
	static char k[96];
	size_t ol = sizeof own - 1;
	if (n > ol && !strncmp(s, own, ol))
		for (size_t i = 0; i < NELEM(names); i++)
			if (strlen(names[i]) == n - ol && !strncmp(s + ol, names[i], n - ol)) {
				snprintf(k, sizeof k, "this unit's own value: %s", names[i]);
				return k;
			}
	for (size_t i = 0; i < NELEM(whys); i++)
		if (n >= strlen(whys[i]) && !strncmp(s, whys[i], strlen(whys[i]))) return whys[i];
	return NULL;
}
static int profile_doc(struct sb *out)
{
	pe_note[0] = 0;
	if (!pe_path || !*pe_path) { snprintf(pe_note, sizeof pe_note, "not collected: no exporter (omng)"); return -1; }
	if (stop_flag) { snprintf(pe_note, sizeof pe_note, "not collected: the logger is stopping"); return -1; }
	char *argv[] = { (char *)pe_path, "profile", "export", "--json", NULL }, why[200]; int to = 0;
	struct sb raw = { 0 }, text = { 0 }, d = { 0 };
	pe_runs++;
	PW_DOING("pack: profile export");
	int rc = run_capture(argv, &raw, PROFILE_MAX, pe_ms, &to, why, sizeof why, "omng profile export");
	int ex = run_exit;
	if (rc && run_spawn_err == ENOENT) snprintf(why, sizeof why, "omng is not installed (%s)", pe_path);
	else if (rc && ex == 6) snprintf(why, sizeof why, "omcid is not running (the export is what omcid applied)");
	else if (rc && ex > 0 && raw.n) rc = 0;                    /* a refusal still prints its reply: read why below */
	struct jx m[8], r[4];
	const char *rs = raw.s ? raw.s : "";
	int nm = !rc ? jx_obj(rs, raw.n, 0, m, 8) : -1;
	const struct jx *ok = nm > 0 ? jx_get(rs, m, nm, "ok") : NULL, *tx = nm > 0 ? jx_get(rs, m, nm, "text") : NULL,
	                *rf = nm > 0 ? jx_get(rs, m, nm, "refused") : NULL;
	if (!rc && nm < 0) { snprintf(why, sizeof why, "the exporter's reply is not one JSON object (exit %d)", ex); rc = -1; }
	if (!rc && (!ok || ok->vb - ok->va != 4 || strncmp(rs + ok->va, "true", 4))) {
		int nr = rf ? jx_obj(rs, raw.n, rf->va, r, 4) : -1;
		const struct jx *fl = nr > 0 ? jx_get(rs, r, nr, "field") : NULL, *wy = nr > 0 ? jx_get(rs, r, nr, "why") : NULL;
		size_t a, b, wa, wb;
		const char *kind = wy && jx_plain(rs, wy, &wa, &wb) ? profile_refusal_kind(rs + wa, wb - wa) : NULL;
		if (fl && jx_plain(rs, fl, &a, &b) && b - a < 64 && strspn(rs + a, "abcdefghijklmnopqrstuvwxyz0123456789_.[]") >= b - a)
			snprintf(why, sizeof why, "the exporter's credential check refused it at %.*s (exit %d)%s%s", (int)(b - a), rs + a, ex,
			         kind ? ": it holds " : "", kind ? kind : "");
		else snprintf(why, sizeof why, "the exporter refused it (exit %d)", ex);
		rc = -1;
	}
	if (!rc && (!tx || jx_unstr(rs, raw.n, tx->va, &text) || !text.n)) { snprintf(why, sizeof why, "the exporter's reply holds no export text"); rc = -1; }
	free(raw.s);
	long bl = 0, rows = 0, held = 0;
	if (!rc && !O.personal && profile_digest(text.s, text.n, &d, &rows, &held)) { snprintf(why, sizeof why, "the export is not one JSON document of its shape"); rc = -1; }
	if (!rc && json_blank(O.personal ? text.s : d.s, O.personal ? text.n : d.n, out, &bl)) {
		snprintf(why, sizeof why, "the export does not parse as JSON"); rc = -1; out->n = 0;
	}
	free(text.s); free(d.s);
	if (rc) { snprintf(pe_note, sizeof pe_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	if (O.personal)
		snprintf(pe_note, sizeof pe_note, "%s bytes=%zu (the export, whole: user consent; %ld credential value(s) blanked)", PROFILE_NAME, out->n, bl);
	else
		snprintf(pe_note, sizeof pe_note, "%s bytes=%zu (no consent: based_on and %ld change row(s); %ld left out: personal values, the device entry and its model, the line)",
		         PROFILE_NAME, out->n, rows, held);
	return 0;
}
#define AGENT_NAME "agent.json"
static char ag_note[240];
static int agent_doc(struct sb *out)
{
	ag_note[0] = 0;
	if (!omng_dir || !*omng_dir) { snprintf(ag_note, sizeof ag_note, "not collected: off (--omci-ng-dir '')"); return -1; }
	if (stop_flag) { snprintf(ag_note, sizeof ag_note, "not collected: the logger is stopping"); return -1; }
	char path[400], why[200]; struct sb raw = { 0 }, o = { 0 };
	snprintf(path, sizeof path, "%s/%s", omng_dir, AGENT_NAME);
	PW_DOING("pack: agent");
	struct stat fs_;
	int rc = 0;
	if (stat(path, &fs_)) { snprintf(why, sizeof why, "no %s (no experiment recorded on this module since it started)", path); rc = -1; }
	else if (sb_file_max(&raw, path, OMNG_MAX_BYTES)) { snprintf(why, sizeof why, "%s is larger than %d bytes", path, OMNG_MAX_BYTES); rc = -1; }
	if (!rc) rc = strip_doc("agent", raw.s ? raw.s : "", raw.n, &o, OMNG_MAX_BYTES, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	if (!rc && json_blank(o.s, o.n, out, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; out->n = 0; }
	free(o.s);
	if (rc) { snprintf(ag_note, sizeof ag_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	snprintf(ag_note, sizeof ag_note, "%s bytes=%zu (tool agent; %s; %ld credential value(s) blanked)", AGENT_NAME, out->n,
	         O.personal ? "personal fields KEPT (user consent): old and new values in" : "personal fields stripped, no consent: no old or new value", bl);
	return 0;
}
#define DROPS_NAME "drops.json"
#define DROPS_MAX (384 * 1024)
static char dr_note[240];
static int drops_doc(struct sb *out)
{
	dr_note[0] = 0;
	if (!omng_dir || !*omng_dir) { snprintf(dr_note, sizeof dr_note, "not collected: off (--omci-ng-dir '')"); return -1; }
	if (stop_flag) { snprintf(dr_note, sizeof dr_note, "not collected: the logger is stopping"); return -1; }
	char path[400], why[200]; struct sb raw = { 0 }, o = { 0 };
	snprintf(path, sizeof path, "%s/%s", omng_dir, DROPS_NAME);
	PW_DOING("pack: drops");
	struct stat fs_;
	int rc = 0;
	if (stat(path, &fs_)) { snprintf(why, sizeof why, "no %s (omci_ngd not running, or one older than the drop recorder)", path); rc = -1; }
	else if (sb_file_max(&raw, path, DROPS_MAX)) { snprintf(why, sizeof why, "%s is larger than %d bytes", path, DROPS_MAX); rc = -1; }
	if (!rc) rc = strip_doc("drops", raw.s ? raw.s : "", raw.n, &o, DROPS_MAX, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	if (!rc && json_blank(o.s, o.n, out, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; out->n = 0; }
	free(o.s);
	if (rc) { snprintf(dr_note, sizeof dr_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	{   /* how many records, for INDEX.txt (the document's own count) */
		const char *k = strstr(out->s, "\"recorded\":");
		long nrec = k ? strtol(k + 11, NULL, 10) : -1;
		snprintf(dr_note, sizeof dr_note, "%s bytes=%zu recorded=%ld (tool drops; every field diagnostic: the same in both consent modes)",
		         DROPS_NAME, out->n, nrec);
	}
	return 0;
}
#define FLASH_NAME "flash_health.json"
#define FLASH_MAX (32 * 1024)                                  /* omng flash_health's own output buffer (flash_health.c out[]) */
static const char *fh_path = OMNG_PROGRAM_PATH;                 /* omng (--selftest: a fake, or '' = none) */
static int fh_ms = 15000;
static long fh_runs;
static char fh_note[240];
static struct sb fh_cache;                                     /* the stripped, blanked document of this process's first read */
static int fh_cache_mode = -1;                                 /* the consent mode it was stripped for (-1 = none yet) */
static void fh_field(const char *doc, const char *key, char *v, size_t vn)   /* "key":"value" of the stripped one-line document */
{
	char k[40]; snprintf(k, sizeof k, "\"%s\":", key);
	const char *p = strstr(doc, k);
	v[0] = 0;
	if (!p) { snprintf(v, vn, "?"); return; }
	p += strlen(k);
	if (*p != '"') { snprintf(v, vn, "%.*s", (int)strcspn(p, ",}"), p); return; }   /* null / true / false */
	p++;
	size_t i = 0;
	while (*p && *p != '"' && i + 1 < vn) { if (isalnum((unsigned char)*p) || *p == '_' || *p == '-' || *p == '.') v[i++] = *p; p++; }
	v[i] = 0;
}
static int flash_doc(struct sb *out)
{
	if (fh_cache_mode == O.personal && fh_cache.s) { sb_add(out, fh_cache.s, fh_cache.n); return 0; }   /* once per process */
	fh_note[0] = 0;
	if (!fh_path || !*fh_path) { snprintf(fh_note, sizeof fh_note, "not collected: no flash_health program"); return -1; }
	if (stop_flag) { snprintf(fh_note, sizeof fh_note, "not collected: the logger is stopping"); return -1; }
	char *argv[] = { (char *)fh_path, "flash_health", "--json", "--scan", "none", NULL }, why[200]; int to = 0;
	struct sb raw = { 0 }, o = { 0 };
	fh_runs++;
	PW_DOING("pack: flash part");
	int rc = run_capture(argv, &raw, FLASH_MAX, fh_ms, &to, why, sizeof why, "omng flash_health");
	if (rc && run_spawn_err == ENOENT) snprintf(why, sizeof why, "omng is not installed (%s)", fh_path);
	else if (rc && run_exit == 1 && raw.n) rc = 0;              /* exit 1 = the door is absent or the part has no ECC: the document is whole */
	if (!rc) rc = strip_doc("flash_health", raw.s ? raw.s : "", raw.n, &o, FLASH_MAX, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	struct sb b = { 0 };
	if (!rc && json_blank(o.s, o.n, &b, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; }
	free(o.s);
	if (rc) { free(b.s); snprintf(fh_note, sizeof fh_note, "not collected: %s", why); return -1; }
	sb_puts(&b, "\n");
	char part[40], jedec[40], sysp[40], sup[8];
	fh_field(b.s, "part", part, sizeof part); fh_field(b.s, "jedec", jedec, sizeof jedec);
	fh_field(b.s, "sysfs_part", sysp, sizeof sysp); fh_field(b.s, "supported", sup, sizeof sup);
	snprintf(fh_note, sizeof fh_note, "%s bytes=%zu part=%s jedec=%s sysfs_part=%s ecc_supported=%s (tool flash_health, read once per run; %s)",
	         FLASH_NAME, b.n, part, jedec, sysp, sup,
	         O.personal ? "the part's unique ID kept (user consent) unless 32+ hex digits" : "the part's unique ID stripped, no consent");
	free(fh_cache.s); fh_cache = b; fh_cache_mode = O.personal;
	sb_add(out, fh_cache.s, fh_cache.n);
	return 0;
}
#define MODEL_NAME "model.json"
#define MODEL_MAX (64 * 1024)
static const char *mr_path = OMNG_PROGRAM_PATH;                 /* omng (--selftest: a fake, or '' = none) */
static int mr_ms = 10000;
static long mr_runs;
static char mr_note[240];
static int model_doc(struct sb *out)
{
	mr_note[0] = 0;
	if (!mr_path || !*mr_path) { snprintf(mr_note, sizeof mr_note, "not collected: no omng"); return -1; }
	if (stop_flag) { snprintf(mr_note, sizeof mr_note, "not collected: the logger is stopping"); return -1; }
	char *argv[] = { (char *)mr_path, "agent", "model_report", "--json", O.personal ? "--personal" : NULL, NULL }, why[200]; int to = 0;
	struct sb raw = { 0 }, o = { 0 };
	mr_runs++;
	PW_DOING("pack: model");
	int rc = run_capture(argv, &raw, MODEL_MAX, mr_ms, &to, why, sizeof why, "omng agent model_report");
	if (rc && run_spawn_err == ENOENT) snprintf(why, sizeof why, "omng is not installed (%s)", mr_path);
	if (!rc) rc = strip_doc("model_report", raw.s ? raw.s : "", raw.n, &o, MODEL_MAX, why, sizeof why);
	free(raw.s);
	if (!rc && (o.n < 3 || o.s[0] != '{' || o.s[o.n - 1] != '\n' || o.s[o.n - 2] != '}' || memchr(o.s, '\n', o.n) != o.s + o.n - 1)) {
		snprintf(why, sizeof why, "the stripper printed something that is not one JSON object line"); rc = -1;
	}
	long bl = 0;
	if (!rc && json_blank(o.s, o.n, out, &bl)) { snprintf(why, sizeof why, "the stripper's output does not parse as JSON"); rc = -1; out->n = 0; }
	free(o.s);
	if (rc) { snprintf(mr_note, sizeof mr_note, "not collected: %s", why); return -1; }
	sb_puts(out, "\n");
	snprintf(mr_note, sizeof mr_note, "%s bytes=%zu (tool model_report; %s)", MODEL_NAME, out->n,
	         O.personal ? "the OLT's version and equipment id KEPT (user consent)" : "no consent: without the OLT's version and equipment id");
	return 0;
}
static void index_build(struct sb *ix, const struct flist *files, const struct flist *dirs, const struct flist *excl, size_t skip)
{
	char ts[32], v[256]; utc_now(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ");
	sb_printf(ix, "# pon_report INDEX — what this archive holds, written by pon_watch when it packed it. Read README.md first.\n");
	{ int cs = clock_synced();
	  sb_printf(ix, "packed_utc=%s packed_uptime_s=%.1f by=%s pon_watch=%s clock_synced=%s\n", ts, uptime_s(), pw_daemon ? "daemon" : "pack-only",
	            PW_VERSION, cs > 0 ? "yes" : cs == 0 ? "no" : "unknown"); }
	/* the serial's 4-letter maker code (never the rest: a credential) — always here, both consent modes */
	sb_printf(ix, "serial_vendor=%s\n", sn_vendor[0] ? sn_vendor : "-");
	sb_puts(ix, "release:");
	{ char p[600]; static const char *const rel[] = { "/etc/peterpon_release", "/etc/openwrt_release" };
	  static const char *const want[] = { "PETERPON_NAME=", "PETERPON_REVISION=", "PETERPON_BUILD_DATE=", "DISTRIB_REVISION=" };
	  int any = 0;
	  for (size_t f = 0; f < NELEM(rel); f++) {
		snprintf(p, sizeof p, "%s%s", sys_root, rel[f]);
		struct sb t = { 0 }; sb_file_max(&t, p, 8192);
		for (char *l = t.s; l && *l; ) { char *nl = strchr(l, '\n'); if (nl) *nl = 0;
			for (size_t w = 0; w < NELEM(want); w++) if (!strncmp(l, want[w], strlen(want[w]))) { sb_printf(ix, " %s", l); any = 1; }
			l = nl ? nl + 1 : NULL; }
		free(t.s);
	  }
	  if (!any) sb_puts(ix, " (no release file)");
	  struct utsname u; if (!uname(&u)) sb_printf(ix, " kernel=%s", u.release); }
	/* THE line the report is judged by (omng_report.h: gh_issue uploads, and a consent-off logger keeps, only an archive whose
	   FIRST such line says PD_MASKED). Every line above is the logger's own text — nothing the owner types can start a line here */
	sb_printf(ix, "\n" OMNG_REPORT_PD_KEY "\"%s\"\n", pd_header());
	sb_printf(ix, "archive_never_included=\"%s\"\n", CRED_NOTICE);
	if (excl->n) sb_printf(ix, "left_out_runs=%d (recorded with personal data; consent is off now, so they are not in this archive)\n", excl->n);
	sb_puts(ix, "## runs (oldest first; a run's tag = the logger's start, UTC by the unit's clock, which may be wrong, + boot id)\n");
	for (int d = 0; d < dirs->n; d++) {
		const char *dn = dirs->v[d];
		if (excluded(excl, dn)) continue;
		size_t dl = strlen(dn);
		long *t = NULL; int nt = 0, cap = 0; long long snap_bytes = 0; const char *first = NULL, *last = NULL; long tf = -1, tl2 = -1;
		struct sb other = { 0 }; int nfiles = 0;
		for (int i = 0; i < files->n; i++) {
			const char *f = files->v[i];
			if (strncmp(f, dn, dl) || f[dl] != '/' || strchr(f + dl + 1, '/')) continue;
			size_t fl = strlen(f); if (fl > 4 && !strcmp(f + fl - 4, ".tmp")) continue;
			struct stat st; if (stat(f, &st)) continue;
			nfiles++;
			long tk = snap_tick(f + dl + 1);
			if (tk >= 0) {
				if (nt == cap) { cap = cap ? cap * 2 : 256; t = xrealloc(t, sizeof *t * (size_t)cap); }
				t[nt++] = tk; snap_bytes += st.st_size;
				if (tf < 0 || tk < tf) { tf = tk; first = f; }
				if (tk > tl2) { tl2 = tk; last = f; }
			} else sb_printf(&other, "  file %s %lld\n", f + dl + 1, (long long)st.st_size);
		}
		if (!nfiles) { free(t); free(other.s); continue; }
		const char *b = strrchr(dn, '/'); b = b ? b + 1 : dn;
		char cons[600], cv[128]; snprintf(cons, sizeof cons, "%s/CONSENT", dn); read_str(cons, cv, sizeof cv);
		sb_printf(ix, "%s %s consent=\"%s\" current=%d\n", run_dir_name(b) ? "run" : "dir", dn + skip, cv[0] ? cv : "?",
		          pw_daemon && !strcmp(dn, run_dir));
		if (nt) {
			qsort(t, (size_t)nt, sizeof *t, cmp_long);
			sb_printf(ix, "  snapshots=%d bytes=%lld present=", nt, snap_bytes); tick_ranges(ix, t, nt);
			sb_puts(ix, " rotated_out=");                         /* the holes: evicted by the size cap */
			int holes = 0;
			for (int i = 1; i < nt; i++) if (t[i] != t[i - 1] + 1) {
				sb_printf(ix, "%s%04ld", holes++ ? "," : "", t[i - 1] + 1);
				if (t[i] - 1 > t[i - 1] + 1) sb_printf(ix, "-%04ld", t[i] - 1);
			}
			sb_puts(ix, holes ? "\n" : "none\n");
			for (int k = 0; k < 2; k++) {
				const char *f = k ? last : first; char line[600] = "";
				FILE *fp = f ? fopen(f, "re") : NULL; if (fp) { if (!fgets(line, sizeof line, fp)) line[0] = 0; fclose(fp); }
				line[strcspn(line, "\n")] = 0;
				sb_printf(ix, "  %s %04ld: %s\n", k ? "last" : "first", k ? tl2 : tf, !strncmp(line, "HEALTH ", 7) ? line : "(no HEALTH line)");
			}
		}
		if (other.s) sb_add(ix, other.s, other.n);
		free(t); free(other.s);
	}
	/* the fibre timeline: this process's own state (daemon), else the status document the last daemon left (--pack-only) */
	struct sb j = { 0 };
	if (pw_daemon) status_json(&j, 1);
	else if (O.status && *O.status) sb_file_max(&j, O.status, 16384);
	sb_puts(ix, "## timeline (the logger's own computation for its run; uptimes in s, -1 = not yet; README.md explains each key)\n");
	if (!j.s) sb_printf(ix, "status=none (no %s)\n", O.status && *O.status ? O.status : "status file");
	else {
		static const char *const k[] = { "run_dir", "running", "state", "ready", "ploam", "max_ploam", "lit", "attempts", "light_up",
		                                 "dark_before_s", "dark_ok", "baseline_tick", "baseline_kept", "baseline_lost", "o5_first_up", "o5_total_s", "o5_entries", "o5_losses", "o5_slow_ticks", "ready_at_up",
		                                 "now_up", "tick", "evicted", "history_from_up", "pack_seq" };
		const char *rd = strstr(j.s, "\"run_dir\":");
		int shown = 1;
		if (!pw_daemon && rd) { json_get(j.s, "run_dir", v, sizeof v); for (int i = 0; i < excl->n; i++) if (!strcmp(v, excl->v[i])) shown = 0; }
		if (!shown) sb_puts(ix, "status=of a run left out of this archive\n");
		else {
			sb_printf(ix, "source=%s", pw_daemon ? "this daemon" : O.status);
			for (size_t i = 0; i < NELEM(k); i++) {
				json_get(j.s, k[i], v, sizeof v);
				if (!strcmp(k[i], "run_dir")) { const char *bs = strrchr(v, '/'); sb_printf(ix, " run=%s", bs ? bs + 1 : v); }
				else sb_printf(ix, " %s=%s", k[i], v);
			}
			sb_puts(ix, "\n");
		}
	}
	free(j.s);
	/* what rotation deleted beyond the size cap: only when it deleted something for memory, put a pack off, or removed an
	   earlier run's files — an archive without the line had none of the three */
	if (pw_daemon && (R.mem_trims || R.pack_deferred || R.old_files))
		sb_printf(ix, "memory yield_kb=%d trims=%ld trimmed_kb=%ld first_trim_up=%.1f last_trim_up=%.1f low_reads=%ld "
		          "min_avail_kb=%ld pack_deferred=%ld older_run_files=%ld older_runs_removed=%ld requests=%ld given_kb=%ld\n",
		          O.mem_yield_kb, R.mem_trims, R.mem_trim_kb, R.mem_first_trim_up, R.mem_last_trim_up, R.mem_low_ticks,
		          R.mem_min_avail_kb, R.pack_deferred, R.old_files, R.old_runs_removed, R.yield_reqs, R.yield_freed_kb);
	index_previous_boot(ix);                                   /* how the previous boot ended (pstore + the monitor's code) */
	sb_printf(ix, "assist=%s\n", as_note[0] ? as_note : "not collected");   /* the Connection assistant's document */
	sb_printf(ix, "last_resort=%s\n", lr_note[0] ? lr_note : "not collected");
	sb_printf(ix, "service_map=%s\n", sm_note[0] ? sm_note : "not collected");   /* omcid's Service Map */
	sb_printf(ix, "profile=%s\n", pe_note[0] ? pe_note : "not collected");       /* the identity's export */
	sb_printf(ix, "library=%s\n", lb_note[0] ? lb_note : "not collected");       /* the identity library */
	sb_printf(ix, "agent=%s\n", ag_note[0] ? ag_note : "not collected");          /* the agent API's experiments */
	sb_printf(ix, "drops=%s\n", dr_note[0] ? dr_note : "not collected");          /* the frozen drop records */
	sb_printf(ix, "flash=%s\n", fh_note[0] ? fh_note : "not collected");         /* the stick's SPI flash part */
	sb_printf(ix, "model=%s\n", mr_note[0] ? mr_note : "not collected");         /* the model section */
	index_resets(ix, files, dirs, excl, skip);                 /* the OLT's MIB resets per run (the cause: assist.json) */
	pd_mask(ix);
}
#define PK_CHUNK (64 * 1024)
#define PK_IO (16 * 1024)
static int pk_abortable, pk_abort;
static struct timespec pk_look_t;
static long pk_look_prev = -1;
static const char *pk_tmp_path;                               /* the pack's temporary (its size is the pack's own memory) */
static int pack_watch(void)
{
	if (!pk_abortable || pk_abort) return pk_abort;
	if (pk_look_t.tv_sec && ms_since(&pk_look_t) < MEM_POLL_MS) return 0;
	clock_gettime(CLOCK_MONOTONIC, &pk_look_t);
	mem_look_mark();
	long avail = mem_avail_read();
	struct stat ts;
	if (avail >= 0 && pk_tmp_path && !stat(pk_tmp_path, &ts)) avail += (long)(ts.st_blocks / 2);   /* as if the pack wrote nothing */
	long fall = pk_look_prev >= 0 && avail >= 0 ? pk_look_prev - avail : 0;
	pk_look_prev = avail;
	if (avail >= 0 && O.mem_yield_kb > 0 && (avail < (long)O.mem_yield_kb || fall > MEM_BACK_KB)) pk_abort = 1;
	if (yield_poll(1)) pk_abort = 1;                          /* a request: the history goes before the report does */
	return pk_abort;
}
struct pk_seg {
	const char *mem; size_t memn;                 /* a segment from memory (the head, the end), or */
	const char *name; off_t fsize; time_t fmtime; int has_hdr;   /* a file member's tar header (made when read), then */
	char *path; off_t off; size_t n, pad;         /* bytes [off, off+n) of the file, then pad zero bytes */
	uint64_t key, dkey;                           /* what it holds; what it was compressed against (0 = no dictionary) */
	int stable;                                   /* may be the next segment's dictionary */
	uint32_t crc; uint64_t ulen;                  /* its uncompressed bytes */
	off_t coff; size_t clen;                      /* its compressed bytes in the archive */
};
struct pk_prev_seg { uint64_t key, dkey; uint32_t crc; uint64_t ulen; off_t coff; size_t clen; };
static struct pk_prev_seg *pk_prev; static int npk_prev;          /* the segments of the archive this process wrote last */
static struct { dev_t dev; ino_t ino; off_t size; long long mt; int ok; } pk_prev_id;
static int pk_force_legacy;                                        /* --selftest: the full gz writer */
static void (*pk_tamper)(void);                                    /* --selftest: damages the copy, the check must catch it */

static uint64_t pk_fnv(uint64_t h, const void *p, size_t n)
{
	const unsigned char *b = p;
	for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
	return h;
}
static uint64_t pk_len(const struct pk_seg *g) { return g->mem ? g->memn : (g->has_hdr ? 512 : 0) + g->n + g->pad; }
struct pk_rd { const struct pk_seg *g; int fd; uint64_t pos; };
static ssize_t (*pk_pread)(int, void *, size_t, off_t) = pread;   /* --selftest: a file that fails to read */
static int pk_rd_err;                                              /* this pack's first read error (an errno), 0 = none */
static char pk_rd_why[640];                                        /* … and the file it was reading */
static void pk_rd_fail(const struct pk_seg *g, int e)
{
	if (pk_rd_err) return;
	pk_rd_err = e ? e : EIO;
	snprintf(pk_rd_why, sizeof pk_rd_why, "%s: %s", g->path, strerror(pk_rd_err));
}
/* the next bytes of a segment's uncompressed content. A file that shrank since it was listed reads as zeros up to the size its
   header promised, and so does one that is gone (a daemon's rotation while --pack-only reads); an interrupted or short read is
   continued. Any other error returns 0 and sets pk_rd_err: the pack fails, never a member with zeros in place of its bytes
   (the check reads through here too, so the same error in both passes would compare equal) */
static size_t pk_read(struct pk_rd *r, char *buf, size_t want)
{
	if (pk_rd_err) return 0;
	const struct pk_seg *g = r->g; size_t got = 0; uint64_t len = pk_len(g);
	while (got < want && r->pos < len) {
		uint64_t p = r->pos; size_t k;
		if (g->mem) { k = (size_t)(len - p) < want - got ? (size_t)(len - p) : want - got; memcpy(buf + got, g->mem + p, k); }
		else {
			size_t h = g->has_hdr ? 512 : 0;
			if (p < h) {
				char hb[512]; struct stat st; memset(&st, 0, sizeof st); st.st_size = g->fsize; st.st_mtime = g->fmtime;
				tar_header(hb, g->name, &st, '0');
				k = h - (size_t)p < want - got ? h - (size_t)p : want - got; memcpy(buf + got, hb + p, k);
			}
			else if (p < h + g->n) {
				size_t fo = (size_t)(p - h); k = g->n - fo < want - got ? g->n - fo : want - got;
				if (r->fd < 0) {
					do r->fd = open(g->path, O_RDONLY | O_CLOEXEC); while (r->fd < 0 && errno == EINTR);
					if (r->fd < 0 && errno != ENOENT) { pk_rd_fail(g, errno); return 0; }
				}
				ssize_t x = -1;
				if (r->fd >= 0) {
					do x = pk_pread(r->fd, buf + got, k, g->off + (off_t)fo); while (x < 0 && errno == EINTR);
					if (x < 0) { pk_rd_fail(g, errno); return 0; }
				}
				if (x > 0) k = (size_t)x; else memset(buf + got, 0, k);   /* 0: the file shrank; no descriptor: it is gone */
			} else { k = (size_t)(len - p) < want - got ? (size_t)(len - p) : want - got; memset(buf + got, 0, k); }
		}
		got += k; r->pos += k;
	}
	return got;
}
static void pk_rd_close(struct pk_rd *r) { if (r->fd >= 0) close(r->fd); r->fd = -1; }
struct pk_out { int fd, err; off_t at; char buf[PK_IO]; size_t n; };
static void pk_put(struct pk_out *o, const void *p, size_t n)
{
	const char *c = p;
	while (n && !o->err) {
		size_t k = sizeof o->buf - o->n < n ? sizeof o->buf - o->n : n;
		memcpy(o->buf + o->n, c, k); o->n += k; c += k; n -= k; o->at += (off_t)k;
		if (o->n == sizeof o->buf) { size_t w = 0; while (w < o->n) { ssize_t x = write(o->fd, o->buf + w, o->n - w); if (x <= 0) { o->err = 1; break; } w += (size_t)x; } o->n = 0; }
	}
}
static void pk_flush(struct pk_out *o)
{
	size_t w = 0;
	while (w < o->n && !o->err) { ssize_t x = write(o->fd, o->buf + w, o->n - w); if (x <= 0) o->err = 1; else w += (size_t)x; }
	o->n = 0;
}
/* compress one segment (dictionary: the previous segment's last 32 KB when it is stable) */
static int pk_deflate(z_stream *zs, struct pk_out *o, struct pk_seg *g, const struct pk_seg *prev)
{
	char in[PK_IO], out[PK_IO];
	if (deflateReset(zs) != Z_OK) return -1;
	g->dkey = 0;
	if (prev && prev->stable) {
		static char dict[32768];
		uint64_t pl = pk_len(prev), dl = pl < sizeof dict ? pl : sizeof dict;
		struct pk_rd d = { prev, -1, pl - dl };
		size_t got = 0, k;
		while (got < dl && (k = pk_read(&d, dict + got, (size_t)(dl - got))) > 0) got += k;
		pk_rd_close(&d);
		if (pk_rd_err) return -1;
		if (got && deflateSetDictionary(zs, (const Bytef *)dict, (uInt)got) != Z_OK) return -1;
		g->dkey = prev->key;
	}
	struct pk_rd r = { g, -1, 0 };
	uLong crc = crc32(0L, Z_NULL, 0); uint64_t len = pk_len(g), done = 0;
	g->coff = o->at;
	for (;;) {
		size_t n = pk_read(&r, in, sizeof in);
		if (pk_rd_err) { pk_rd_close(&r); return -1; }
		crc = crc32(crc, (const Bytef *)in, (uInt)n); done += n;
		int flush = done >= len ? Z_SYNC_FLUSH : Z_NO_FLUSH;
		zs->next_in = (Bytef *)in; zs->avail_in = (uInt)n;
		do {
			zs->next_out = (Bytef *)out; zs->avail_out = sizeof out;
			int rc = deflate(zs, flush);
			if (rc != Z_OK && rc != Z_BUF_ERROR) { pk_rd_close(&r); return -1; }
			pk_put(o, out, sizeof out - zs->avail_out);
		} while (zs->avail_out == 0);
		if (flush == Z_SYNC_FLUSH || !n) break;
	}
	pk_rd_close(&r);
	g->crc = (uint32_t)crc; g->ulen = len; g->clen = (size_t)(o->at - g->coff);
	return o->err ? -1 : 0;
}
static int cmp_pkprev(const void *a, const void *b)
{
	const struct pk_prev_seg *x = a, *y = b;
	return (x->key > y->key) - (x->key < y->key);
}
/* the archive from the segments, copying what the previous archive holds; 0 = written */
static int pk_write(const char *tmp, struct pk_seg *g, int ng)
{
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) return -1;
	int old = -1;
	if (npk_prev && pk_prev_id.ok) {                /* the previous archive, if it is still the one this process wrote */
		struct stat st;
		old = open(O.pack, O_RDONLY | O_CLOEXEC);
		if (old >= 0 && (fstat(old, &st) || st.st_dev != pk_prev_id.dev || st.st_ino != pk_prev_id.ino || st.st_size != pk_prev_id.size
		                 || (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec != pk_prev_id.mt)) { close(old); old = -1; }
	}
	static struct pk_out o; memset(&o, 0, sizeof o); o.fd = fd;
	z_stream zs; memset(&zs, 0, sizeof zs);
	if (deflateInit2(&zs, O.pack_level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) { close(fd); if (old >= 0) close(old); return -1; }
	static const unsigned char gzh[10] = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3 };   /* as zlib's gz writer: no name, mtime 0, Unix */
	unsigned char h[10]; memcpy(h, gzh, 10); h[8] = O.pack_level == 9 ? 2 : O.pack_level < 2 ? 4 : 0;
	pk_put(&o, h, 10);
	uLong crc = crc32(0L, Z_NULL, 0); uint64_t total = 0; long long copied = 0;
	int rc = 0;
	for (int i = 0; i < ng && !rc && !o.err && !pack_watch(); i++) {
		const struct pk_prev_seg *p = NULL;
		if (old >= 0) {
			struct pk_prev_seg k = { g[i].key, 0, 0, 0, 0, 0 };
			p = bsearch(&k, pk_prev, (size_t)npk_prev, sizeof *pk_prev, cmp_pkprev);
			if (p && (p->ulen != pk_len(&g[i]) || (p->dkey && (!i || !g[i - 1].stable || p->dkey != g[i - 1].key)))) p = NULL;
		}
		if (p) {                                            /* the same bytes, decodable here: copy them */
			char buf[PK_IO]; size_t left = p->clen; off_t at = p->coff;
			g[i].coff = o.at; g[i].clen = p->clen; g[i].crc = p->crc; g[i].ulen = p->ulen; g[i].dkey = p->dkey;
			while (left && !rc) {
				ssize_t x = pread(old, buf, left < sizeof buf ? left : sizeof buf, at);
				if (x <= 0) rc = -1; else { pk_put(&o, buf, (size_t)x); left -= (size_t)x; at += x; }
			}
			copied += (long long)p->ulen;
		} else rc = pk_deflate(&zs, &o, &g[i], i ? &g[i - 1] : NULL);
		crc = crc32_combine(crc, g[i].crc, (z_off_t)g[i].ulen); total += g[i].ulen;
	}
	deflateEnd(&zs);
	if (old >= 0) close(old);
	static const unsigned char fin[2] = { 0x03, 0x00 };        /* an empty final block: the stream's end */
	unsigned char tr[8];
	for (int k = 0; k < 4; k++) { tr[k] = (unsigned char)(crc >> (8 * k)); tr[4 + k] = (unsigned char)(total >> (8 * k)); }
	pk_put(&o, fin, 2); pk_put(&o, tr, 8); pk_flush(&o);
	if (close(fd)) o.err = 1;
	pk_copied_kb = (long)(copied / 1024);
	return rc || o.err ? -1 : 0;
}
/* inflate the whole archive and compare it with the segments' bytes; 0 = identical (and the gzip CRC and size hold) */
static int pk_verify(const char *path, const struct pk_seg *g, int ng)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
	z_stream zi; memset(&zi, 0, sizeof zi);
	if (inflateInit2(&zi, 16 + 15) != Z_OK) { close(fd); return -1; }
	char in[PK_IO], out[PK_IO], want[PK_IO];
	int seg = 0, bad = 0, end = 0; struct pk_rd r = { ng ? &g[0] : NULL, -1, 0 };
	while (!bad && !end) {
		if (pack_watch()) { bad = 1; break; }              /* memory needed — the pack gives up */
		ssize_t n = read(fd, in, sizeof in);
		if (n < 0 && errno == EINTR) continue;
		if (n < 0) { bad = 1; break; }
		if (n == 0) { bad = 1; break; }                       /* the file ended before the gzip stream did */
		zi.next_in = (Bytef *)in; zi.avail_in = (uInt)n;
		do {                                                   /* until this input is used up and no output is pending */
			zi.next_out = (Bytef *)out; zi.avail_out = sizeof out;
			int rc = inflate(&zi, Z_NO_FLUSH);
			if (rc != Z_OK && rc != Z_STREAM_END && !(rc == Z_BUF_ERROR && !zi.avail_in)) { bad = 1; break; }
			size_t have = sizeof out - zi.avail_out, at = 0;
			while (at < have && !bad) {                        /* the same bytes the segments give, in order */
				size_t k = 0;
				while (seg < ng && !(k = pk_read(&r, want, have - at < sizeof want ? have - at : sizeof want)) && !pk_rd_err) {
					pk_rd_close(&r); if (++seg < ng) { r.g = &g[seg]; r.pos = 0; }
				}
				if (!k || memcmp(want, out + at, k)) bad = 1;
				at += k;
			}
			if (rc == Z_STREAM_END) end = 1;
		} while (!bad && !end && (zi.avail_in || !zi.avail_out));
		if (end && (zi.avail_in || read(fd, in, 1) != 0)) bad = 1;   /* nothing after the gzip trailer */
	}
	if (!bad) {                                                /* and nothing the segments hold is missing from it */
		char c;
		while (seg < ng && !pk_rd_err) { if (pk_read(&r, &c, 1)) { bad = 1; break; } pk_rd_close(&r); if (++seg < ng) { r.g = &g[seg]; r.pos = 0; } }
	}
	pk_rd_close(&r);
	inflateEnd(&zi); close(fd);
	return bad || pk_rd_err ? -1 : 0;
}
static int pk_legacy(const char *tmp, const struct pk_seg *g, int ng)
{
	char mode[8]; snprintf(mode, sizeof mode, "wb%de", O.pack_level);
	gzFile z = gzopen(tmp, mode); if (!z) return -1;
	char buf[PK_IO]; int werr = 0;
	for (int i = 0; i < ng && !werr && !pk_rd_err && !pack_watch(); i++) {
		struct pk_rd r = { &g[i], -1, 0 }; size_t k;
		while (!werr && (k = pk_read(&r, buf, sizeof buf)) > 0) if (gzwrite(z, buf, (unsigned)k) != (int)k) werr = 1;
		pk_rd_close(&r);
	}
	return gzclose(z) == Z_OK && !werr && !pk_rd_err && !pk_abort ? 0 : -1;
}
static void pk_keep(const struct pk_seg *g, int ng)        /* the table of the archive just renamed into place */
{
	free(pk_prev); pk_prev = NULL; npk_prev = 0; pk_prev_id.ok = 0;
	struct stat st;
	if (!ng || stat(O.pack, &st) || !(pk_prev = malloc(sizeof *pk_prev * (size_t)ng))) return;
	for (int i = 0; i < ng; i++) {
		pk_prev[i].key = g[i].key; pk_prev[i].dkey = g[i].dkey; pk_prev[i].crc = g[i].crc; pk_prev[i].ulen = g[i].ulen;
		pk_prev[i].coff = g[i].coff; pk_prev[i].clen = g[i].clen;
	}
	npk_prev = ng;
	qsort(pk_prev, (size_t)npk_prev, sizeof *pk_prev, cmp_pkprev);
	pk_prev_id.dev = st.st_dev; pk_prev_id.ino = st.st_ino; pk_prev_id.size = st.st_size;
	pk_prev_id.mt = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec; pk_prev_id.ok = 1;
}
static cpu_set_t aff_start;
static int aff_start_ok;
static void island_mask_save(void) { CPU_ZERO(&aff_start); aff_start_ok = !sched_getaffinity(0, sizeof aff_start, &aff_start); }
static int island_release(void)
{
	cpu_set_t cur; CPU_ZERO(&cur);
	if (!aff_start_ok || CPU_COUNT(&aff_start) < 2 || sched_getaffinity(0, sizeof cur, &cur)) return 0;
	if (CPU_COUNT(&cur) != 1 || !CPU_ISSET(0, &cur)) return 0;      /* not the island's pin: the user's mask stays */
	if (sched_setaffinity(0, sizeof aff_start, &aff_start)) return 0;
	island_released++;
	return 1;
}

static int pack_tree(void);
/* no deletion for memory and no memory request served while a pack walks the tree and reads its files (mem_service); a
   request waits for the pack's end — which is why the longest pack is in the status document (pack_ms_max) */
static int pack(void)
{
	struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
	mem_busy++;
	pk_abort = 0; pk_look_prev = -1; memset(&pk_look_t, 0, sizeof pk_look_t);
	pack_watch();                                              /* the first look: the baseline a fall is measured from */
	int r = pk_abort ? -2 : pack_tree();
	pk_tmp_path = NULL;
	mem_busy--;
	long ms = ms_since(&t0);
	if (ms > R.pack_ms_max) R.pack_ms_max = ms;
	if (r == -2) { R.pack_aborts++; pack_owed = 1; r = -1; }   /* given way to memory — made at the first tick out of it */
	pk_abort = 0;
	return r;
}
static int pack_tree(void)
{
	if (!O.pack || !*O.pack) return 0;
	PW_DOING("pack: credentials");
	if (cred_mode) cred_learn(1);              /* the backstop read of the credentials, once per pack (the logger's run only) */
	PW_DOING("pack: island release");
	island_release();                          /* off CPU0 for the pack; the next driver ioctl re-pins */
	PW_DOING("pack: tree");
	/* pid-unique temporary: `--pack-only` (the LuCI page, logger stopped) and a daemon must never share one */
	char tmp[512]; snprintf(tmp, sizeof tmp, "%s.%d.tmp", O.pack, (int)getpid());
	pk_tmp_path = tmp;                                         /* pack_watch adds its size back (cleared in pack()) */
	struct flist files = { 0 }, dirs = { 0 };
	walk(O.dir, &files, &dirs);
	{
		int k = 0;
		for (int i = 0; i < files.n; i++) {
			const char *b = strrchr(files.v[i], '/');
			if (run_file(b ? b + 1 : files.v[i], NULL, NULL) != RK_NONE) { files.v[k] = files.v[i]; files.kb[k++] = files.kb[i]; }
			else free(files.v[i]);
		}
		files.n = k;
	}
	qsort(files.v, (size_t)files.n, sizeof(char *), cmp_str); qsort(dirs.v, (size_t)dirs.n, sizeof(char *), cmp_str);
	/* archive paths are relative to dir's PARENT: each member is named <basename of dir>/<file>, as `tar czf … -C $(dirname dir) $(basename dir)` names them */
	const char *base = strrchr(O.dir, '/'); size_t skip = base ? (size_t)(base - O.dir) + 1 : 0;
	struct stat st; char name[160];
	/* without consent, a run recorded WITH it (or before the switch existed) is left out — see consent_purge() */
	struct flist excl = { 0 };
	if (!O.personal)
		for (int i = 0; i < dirs.n; i++) {
			const char *b = strrchr(dirs.v[i], '/');
			if (b && run_dir_name(b + 1) && strcmp(dirs.v[i], run_dir) && run_is_personal(dirs.v[i])) fl_add(&excl, dirs.v[i]);
		}
	struct sb head = { 0 }, *z = &head;                       /* the archive's head: README.md, INDEX.txt, the directories */
	int has_ag = 0, has_dr = 0;
	{   /* the reader's guide and the index first, at the archive root */
		struct sb g = { 0 }, ix = { 0 }, as = { 0 }, sm = { 0 }, pf = { 0 }, lb = { 0 }, ag = { 0 }, dr = { 0 }, fh = { 0 }, md = { 0 };
		int has_as = !assist_doc(&as);                         /* first, so INDEX.txt can say what became of it */
		int has_sm = !svcmap_doc(&sm);                         /* the Service Map, likewise */
		int has_pf = !profile_doc(&pf);                        /* the identity in force, as its export, likewise */
		int has_lb = !library_doc(&lb);                        /* the library the identity is chosen from, likewise */
		has_ag = !agent_doc(&ag);                              /* the agent API's experiments, likewise */
		has_dr = !drops_doc(&dr);                              /* the frozen drop records, likewise */
		int has_fh = !flash_doc(&fh);                          /* the flash part (read once per run), likewise */
		int has_md = !model_doc(&md);                          /* the model section, likewise */
		guide_text(&g); tar_mem(z, GUIDE_NAME, g.s, g.n);
		index_build(&ix, &files, &dirs, &excl, skip); tar_mem(z, INDEX_NAME, ix.s ? ix.s : "", ix.n);
		if (has_as) { pd_mask(&as); tar_mem(z, ASSIST_NAME, as.s, as.n); }
		if (has_sm) { pd_mask(&sm); tar_mem(z, SVCMAP_NAME, sm.s, sm.n); }
		if (has_pf) { pd_mask(&pf); tar_mem(z, PROFILE_NAME, pf.s, pf.n); }
		if (has_lb) { pd_mask(&lb); tar_mem(z, LIBRARY_NAME, lb.s, lb.n); }
		if (has_ag) { pd_mask(&ag); tar_mem(z, AGENT_NAME, ag.s, ag.n); }
		if (has_dr) { pd_mask(&dr); tar_mem(z, DROPS_NAME, dr.s, dr.n); }
		if (has_fh) { pd_mask(&fh); tar_mem(z, FLASH_NAME, fh.s, fh.n); }
		if (has_md) { pd_mask(&md); tar_mem(z, MODEL_NAME, md.s, md.n); }
		free(g.s); free(ix.s); free(as.s); free(sm.s); free(pf.s); free(lb.s); free(ag.s); free(dr.s); free(fh.s); free(md.s);
	}
	for (int i = 0; i < dirs.n; i++) if (!excluded(&excl, dirs.v[i]) && !stat(dirs.v[i], &st)) { char h[512]; snprintf(name, sizeof name, "%s/", dirs.v[i] + skip); tar_header(h, name, &st, '5'); sb_add(z, h, 512); }
	static const char zeros[1024];
	int cap = 2 + files.n, ng = 0;
	struct pk_seg *g = xcalloc((size_t)cap, sizeof *g);
	g[ng].mem = head.s; g[ng].memn = head.n; g[ng].key = pk_fnv(14695981039346656037ULL, head.s, head.n); ng++;
	for (int i = 0; i < files.n; i++) {
		size_t l = strlen(files.v[i]);
		if (l > 4 && !strcmp(files.v[i] + l - 4, ".tmp")) continue;         /* a file mid-write */
		if (excluded(&excl, files.v[i])) continue;
		int fd = open(files.v[i], O_RDONLY | O_CLOEXEC); if (fd < 0 || fstat(fd, &st)) { if (fd >= 0) close(fd); continue; }
		close(fd);
		int log = l > 4 && !strcmp(files.v[i] + l - 4, ".log");     /* append-only: its chunks below the old end never change */
		size_t size = (size_t)st.st_size, pad = (size_t)((512 - st.st_size % 512) % 512);
		long long mt = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
		uint64_t id = pk_fnv(14695981039346656037ULL, files.v[i], l);
		id = pk_fnv(id, &st.st_dev, sizeof st.st_dev); id = pk_fnv(id, &st.st_ino, sizeof st.st_ino);
		int nchunk = log ? (int)((size + PK_CHUNK - 1) / PK_CHUNK) : 0;
		if (ng + 2 + nchunk > cap) { cap = ng + 2 + nchunk + files.n; g = xrealloc(g, sizeof *g * (size_t)cap); memset(g + ng, 0, sizeof *g * (size_t)(cap - ng)); }
		struct pk_seg *m = &g[ng++];
		m->name = files.v[i] + skip; m->fsize = st.st_size; m->fmtime = st.st_mtime; m->has_hdr = 1; m->path = files.v[i];
		char hb[512]; tar_header(hb, m->name, &st, '0');
		uint64_t k = pk_fnv(id, hb, 512);
		k = pk_fnv(k, &st.st_size, sizeof st.st_size); k = pk_fnv(k, &mt, sizeof mt);
		if (!log) { m->off = 0; m->n = size; m->pad = pad; m->key = k; m->stable = 1; continue; }
		m->key = k;                                            /* a log: its header alone (it changes as the log grows) … */
		for (int c = 0; c < nchunk; c++) {                     /* … then its chunks */
			struct pk_seg *q = &g[ng++];
			q->path = files.v[i]; q->off = (off_t)c * PK_CHUNK; q->n = size - (size_t)q->off < PK_CHUNK ? size - (size_t)q->off : PK_CHUNK;
			q->pad = c == nchunk - 1 ? pad : 0;
			q->stable = q->n == PK_CHUNK && !q->pad;
			uint64_t ck = pk_fnv(id, &q->off, sizeof q->off); ck = pk_fnv(ck, &q->n, sizeof q->n); ck = pk_fnv(ck, &q->pad, sizeof q->pad);
			q->key = ck;
		}
		if (!nchunk && pad) g[ng - 1].pad = pad;             /* (an empty log has no padding: 0 % 512 = 0) */
	}
	g[ng].mem = zeros; g[ng].memn = sizeof zeros; g[ng].key = pk_fnv(14695981039346656037ULL, zeros, sizeof zeros); ng++;
	int rc = -1, seg_ok = 0;
	pk_rd_err = 0; pk_rd_why[0] = 0;
	if (!pk_off && !pk_force_legacy) {
		if (!pk_write(tmp, g, ng)) {
			if (pk_tamper) pk_tamper();
			seg_ok = !pk_verify(tmp, g, ng);
		}
		if (pk_abort) goto gave_way;                           /* not a failed check — memory was needed */
		if (seg_ok) { pk_fails = 0; rc = 0; }
		else if (!pk_rd_err) {                                 /* a failed check: the full repack below, and a fresh table */
			pk_verify_failed++; pk_fails++; npk_prev = 0;
			if (pk_fails >= 2) pk_off = 1;
			fprintf(stderr, "[pon_watch] the incremental report pack failed its check — full repack%s\n", pk_off ? " (incremental packing off for this run)" : "");
		}   /* a file that could not be read is not the writer's failure: no repack (it reads the same file), the pack fails below */
	}
	if (!seg_ok && !pk_rd_err) { pk_copied_kb = 0; rc = pk_legacy(tmp, g, ng); if (pk_abort) goto gave_way; }
	if (pk_rd_err) {
		rc = -1;
		fprintf(stderr, "[pon_watch] the report pack failed: cannot read %s — the previous report is kept\n", pk_rd_why);
	}
	if (!rc && rename(tmp, O.pack)) rc = -1;                  /* a concurrent scp never sees a torso */
	if (rc) { unlink(tmp); R.pack_fail = 1; npk_prev = 0; }
	else {
		if (seg_ok) pk_keep(g, ng); else { free(pk_prev); pk_prev = NULL; npk_prev = 0; pk_prev_id.ok = 0; }
		if (!stat(O.pack, &st)) R.pack_kb = (long)((st.st_size + 1023) / 1024);
		R.pack_up = uptime_s(); R.pack_seq++; R.pack_fail = 0;
		R.pack_agent = has_ag;
	}
	free(g); free(head.s);
	fl_free(&files); fl_free(&dirs); fl_free(&excl);
	return rc ? -1 : 0;
gave_way:                                                      /* the archive as it was; this pack owed again */
	unlink(tmp);
	free(g); free(head.s);
	fl_free(&files); fl_free(&dirs); fl_free(&excl);
	return -2;
}

/* ------------------------------------------------------------------ plan / build info */
static void print_plan(FILE *f, const struct plan *p)
{
	int proc_slow = plan_count(p, T_SLOW, K_PROC_ONU) + plan_count(p, T_SLOW, K_PROC_OPTIC);
	int proc_chg = plan_count(p, T_CHANGE, K_PROC_ONU) + plan_count(p, T_CHANGE, K_PROC_OPTIC);
	int core_n = plan_count(p, T_CORE, -1), slow_n = plan_count(p, T_SLOW, -1) - (O.proc ? 0 : proc_slow);
	char pw_s[48], pw_c[48];
	if (O.proc) { snprintf(pw_s, sizeof pw_s, "proc=%d", proc_slow); snprintf(pw_c, sizeof pw_c, "proc=%d", proc_chg); }
	else { snprintf(pw_s, sizeof pw_s, "proc=0 (%d in the plan, off)", proc_slow); snprintf(pw_c, sizeof pw_c, "proc=0 (%d in the plan, off)", proc_chg); }
	fprintf(f, "pon_watch verb plan (counts COMPUTED from the loaded plan%s%s):\n", O.plan_file ? ": " : ", built-in", O.plan_file ? O.plan_file : "");
	fprintf(f, "  CORE  onu=%d optic=%d regs=%d  + /proc/interrupts, netifs%s%s%s — every tick\n",
	        plan_count(p, T_CORE, K_ONU), plan_count(p, T_CORE, K_OPTIC), plan_count(p, T_CORE, K_REG),
	        O.proc ? ", the optic receive-path event counters" : "", O.dmesg ? ", the dmesg delta" : "", O.logread ? ", the logread delta" : "");
	char sw[96];                                                  /* "every 0th tick" said nothing true with the tier off */
	if (O.slow_every > 0) snprintf(sw, sizeof sw, "every %dth tick (sooner on an O5 reading while one in O5 is owed)", O.slow_every);
	else snprintf(sw, sizeof sw, "once per dark stretch, after %ds of dark (the dark baseline)", (int)BASELINE_S);
	fprintf(f, "  SLOW  onu=%d optic=%d regs=%d %s  + process table — %s\n",
	        plan_count(p, T_SLOW, K_ONU), plan_count(p, T_SLOW, K_OPTIC), plan_count(p, T_SLOW, K_REG), pw_s, sw);
	fprintf(f, "  CHANGE onu=%d optic=%d %s%s — when the MIB settles (static configuration; -> change.log)\n",
	        plan_count(p, T_CHANGE, K_ONU), plan_count(p, T_CHANGE, K_OPTIC), pw_c, O.proc ? "  + ubus network/system documents" : "");
	if (O.latch) fprintf(f, "  LATCH %d (latch=1 — gtcag CLEARS latched alarm bits)\n", plan_count(p, T_LATCH, -1));
	else fprintf(f, "  LATCH 0 (%d in the plan, off: --latch not given — gtcag CLEARS latched alarm bits)\n", plan_count(p, T_LATCH, -1));
	if (!O.proc) fprintf(f, "  OFF   %s\n", PROC_OFF_WHY);
	if (!O.dmesg) fputs("  OFF   the kernel-log delta (--no-dmesg; the logger's setting dmesg_delta '0'): no kernel line is read\n", f);
	if (!O.logread) fputs("  OFF   the syslog delta (--no-logread; the logger's setting logread_delta '0'): no syslog line is read\n", f);
	fprintf(f, "  NEVER  passwords (gtcpg, gtccg, wolcg) and aes_dekey (GTC 0x040-0x04C): refused in every tier; log lines redacted;\n"
	           "         credentials in the OMCI recording, the MIB dump, the omci-ng documents, UCI and the U-Boot env blanked (both modes);\n"
	           "         serial -> vendor code + ********, LOID -> <loid>, the unit's own LOID / passwords -> <credential> (both modes)\n"
	           "         %s\n", CRED_NOTICE);
	if (omng_dir && *omng_dir)
		fprintf(f, "  OMCI-MIB %s/omcid.json: the MIB key every slow tick (the running omcid's mib_state); on a settled key `%s --build`; mib.json collected into mib.log when it changes (%s)\n",
		        omng_dir, mib_cli && *mib_cli ? mib_cli : "(no omci_mib)",
		        O.personal ? "the stripper --keep-personal: personal values kept, secret ones removed (consent)" : "the stripper: the values classed diagnostic only (no consent)");
	fprintf(f, "  %s%s\n", pd_header(), O.personal ? " — --collect-personal: MACs, IPs, host names recorded as read"
	                                                  : " — MAC -> OUI:xx:xx:xx, IP -> role/<ip-N>, DUID/host names -> <…>");
	if (omng_dir && *omng_dir)
		fprintf(f, "  OMCI-NG %s/*.json every slow tick: %s\n", omng_dir, O.personal
		        ? "only the stripper's output with --keep-personal (personal fields kept, secret ones removed: consent); a failure is a one-line note, never the raw file"
		        : "only the stripper's output (personal and unclassed fields removed); a failure is a one-line note, never the raw file");
	if (ot_path && *ot_path)
		fprintf(f, "  OMCI-TRACE %s every slow tick (new messages since the last read; the first time the last %d): %s\n", ot_path, OT_LAST,
		        O.personal ? "the full text (consent)" : "the service structure, identity/address values masked (no consent)"); /* --mask, both */
	fprintf(f, "  interval=%ds cap=%dKB dir=%s pack=%s (level %d, every %d slow tick(s))\n", O.interval, O.cap_kb, O.dir,
	        O.pack && *O.pack ? O.pack : "none", O.pack_level, O.pack_every);
	if (O.slow_every > 0)
		fprintf(f, "  ⇒ %d ioctls every %ds, %d more every %ds; no process is started per core tick (a slow tick runs omci_trace and the per-minute omng steps; a settled MIB omci_mib).\n", core_n, O.interval, slow_n, O.interval * O.slow_every);
	else   /* with the slow tier off its %d ioctls never run (this line said "every <interval>s") */
		fprintf(f, "  ⇒ %d ioctls every %ds; the slow tier (%d more, and the MIB and change tiers it carries) is off — it runs once per dark stretch after %ds of dark (the dark baseline), never while the fibre is lit; no process is started per core tick.\n", core_n, O.interval, slow_n, (int)BASELINE_S);
}
static int plan_entry_off(const struct entry *e)
{
	return (!O.proc && (e->kind == K_PROC_ONU || e->kind == K_PROC_OPTIC)) || (!O.latch && e->tier == T_LATCH);
}
static void dump_plan(FILE *f, const struct plan *p, int mark_off)
{
	for (int i = 0; i < p->n; i++)
		fprintf(f, "%s%s %s %s\n", mark_off && plan_entry_off(&p->e[i]) ? "# off: " : "", TIER_NAME[p->e[i].tier], KIND_NAME[p->e[i].kind], p->e[i].text);
}
static void plan_write(const char *dir, const struct plan *pl)
{
	char *m = NULL; size_t mn = 0;
	FILE *f = open_memstream(&m, &mn);
	if (!f) pw_oom();
	print_plan(f, pl);
	fputs("\n# the plan itself (load an edited copy with --plan-file; a line `# off: …` is in the plan and does not run in this run, an OFF line above says why):\n", f);
	dump_plan(f, pl, 1);
	if (fclose(f)) pw_oom();
	struct sb b = { m, mn, mn + 1 };
	pd_mask(&b);
	char p[600]; snprintf(p, sizeof p, "%s/PLAN.txt", dir);
	if (write_file(p, b.s, b.n)) fprintf(stderr, "[pon_watch] cannot write %s: %s\n", p, strerror(errno));
	free(b.s);
}
/* { title, command, filter }: filter "cred" = every NAME=VALUE line through cred_kv_filter() (credential names and >= 32-hex
   values blanked, in BOTH modes; a line of another shape left out) — the UCI configs and the whole U-Boot environment */
static const char *const BUILD_CMDS[][3] = {
		{ "uname -a", "uname -a", "" }, { "/proc/version", "cat /proc/version", "" }, { "/proc/cmdline", "cat /proc/cmdline", "" },
		{ "userland md5s", "L=$(cat " OMNG_APK_LISTS "/omci-utils-ng*.list " OMNG_APK_LISTS "/gpon-*.list 2>/dev/null | "
		                   "grep -E '/usr/(s?bin|libexec/omci-ng)/' | sort -u); "
		                   "set -- $(for f in $L; do readlink -f \"$f\"; done | sort -u); "
		                   "if [ $# -gt 0 ]; then md5sum \"$@\" 2>/dev/null; else echo \"(no GPON package file list in " OMNG_APK_LISTS ")\"; fi; "
		                   "for f in $L; do [ -L \"$f\" ] && echo \"$f -> $(readlink \"$f\")\"; done; true", "" },
		{ "/proc/mtd", "cat /proc/mtd", "" }, { "/etc/fw_env.config", "cat /etc/fw_env.config 2>/dev/null", "" },
		{ "fw_printenv slot variables", "for v in committed_image image0_is_valid image1_is_valid max_kernel_size reboottry; do /usr/sbin/fw_printenv $v 2>/dev/null; done", "" },
		{ "/proc/cpuinfo", "cat /proc/cpuinfo", "" }, { "/etc/rc.d", "ls /etc/rc.d/ | tr '\\n' ' '; echo", "" },
		{ "mount", "mount", "" }, { "df", "df", "" }, { "ifconfig -a", "ifconfig -a", "" },
		{ "uci show network", "uci -q show network", "cred" },
		/* LOGGER_COVERAGE_2026-10-01: once per run, everything static the unit can say about itself */
		{ "fw_printenv (whole environment; credentials and calibration blanked)", "/usr/sbin/fw_printenv 2>/dev/null", "cred" },
		{ "/etc/omci-ng state (the OLT type, the OLT's emergency stop)",
		  "for f in /etc/omci-ng/olt_type /etc/omci-ng/ploam_emergency_stop_state; do if [ -r $f ]; then echo \"$f: $(cat $f)\"; "
		  "else echo \"$f: absent\"; fi; done", "" },
		{ "uci show (gpon sfp_eeprom sfp_pins nmea synce synce_pins pon_watch system dhcp firewall uhttpd; credentials blanked)",
		  "for c in gpon sfp_eeprom sfp_pins nmea synce synce_pins pon_watch system dhcp firewall uhttpd; do uci -q show $c; done", "cred" },
		{ "release files", "for f in /etc/openwrt_release /etc/peterpon_release /etc/openwrt_version; do [ -r $f ] && { echo \"-- $f\"; cat $f; }; done", "" },
		{ "installed packages", "apk list -I 2>/dev/null", "" },
		{ "flash slots (omng slot_inspect, read-only)", "for m in $(sed -n 's/^\\(mtd[0-9]*\\):.*\"\\(linux\\|image0\\|image1\\)\"$/\\1/p' /proc/mtd); do echo \"-- /dev/$m\"; /usr/sbin/omng slot_inspect /dev/$m 2>&1; done", "" },
		{ "which module (omng stick_id, read-only)", "/usr/sbin/omng stick_id 2>&1", "" },
		/* the SoC's pads as the kernel set them: each pin's function (`mux N`, pinconf-pins), who holds it (pinmux-pins), the
		   GPIO ranges, and every GPIO line in use with its direction and level (debugfs). A GPIO request switches its pad to
		   GPIO, so a pin a board's line needs (RX_LOS, a write protect, a module-present or tx_fault line) shows here as taken
		   or not. Pin and line names only: nothing personal. Read once per run, a few KB; debugfs not mounted says so */
		{ "SoC pads and GPIO lines (debugfs: pinctrl pinconf-pins, pinmux-pins, gpio-ranges; gpio)",
		  "n=0; for f in /sys/kernel/debug/pinctrl/*/pinconf-pins /sys/kernel/debug/pinctrl/*/pinmux-pins "
		  "/sys/kernel/debug/pinctrl/*/gpio-ranges /sys/kernel/debug/gpio; do [ -r \"$f\" ] || continue; n=1; echo \"-- $f\"; "
		  "cat \"$f\"; done; [ $n = 1 ] || echo '(none readable: debugfs is not mounted at /sys/kernel/debug, or this kernel has no "
		  "pin controller there)'", "" },
		/* every sysctl like `sysctl -a`, minus net.ipv6.neigh.<dev>.{base_reachable_time,retrans_time} —
		   6.12's ndisc_ifinfo_sysctl_change() logs "process `sysctl' is using deprecated sysctl" (kern.warn) on ANY access to
		   those two, a READ included; their *_ms twins carry the same values and stay. busybox find walks /proc/sys in the
		   same readdir order as sysctl -a, and a name given as a/b/c.d (slash before any dot) is used raw, so the lines are
		   sysctl -a's, in its order. */
		{ "sysctl -a (without the two deprecated ipv6 neigh aliases)",
		  "cd /proc/sys && sysctl $(find . -type f ! -path './net/ipv6/neigh/*/base_reachable_time' ! -path './net/ipv6/neigh/*/retrans_time' | sed 's#^\\./##') 2>/dev/null", "cred" },
		{ "/proc/driver/optic/rx_events (receive-path events since the optic driver loaded)",
		  "cat /proc/driver/optic/rx_events 2>/dev/null || echo '(not present: the optic driver has no receive-path event counters)'", "" },
		{ "/var/run/omci-ng and /tmp", "ls -la /var/run/omci-ng /tmp 2>&1", "" },
		/* the PREVIOUS boot's last kernel messages, kept in RAM across a watchdog reset by ramoops (DT reserved-memory
		   0x3800000, 64 KiB: console-ramoops-0, plus dmesg-ramoops-N after an oops/panic) — empty after a power-up */
		{ "previous boot's kept kernel log (/sys/fs/pstore)",
		  "for f in /sys/fs/pstore/*; do [ -f \"$f\" ] && { echo \"-- $f\"; cat \"$f\"; }; done 2>/dev/null; true", "" },
		{ "flash chip (spi-nor probe, SFDP) and how Linux reads it (EBUCC, SFTIME, SFCON)",
		  "d=/sys/bus/spi/devices/spi0.0/spi-nor; for k in partname manufacturer jedec_id; do echo \"$k: $(cat $d/$k 2>/dev/null)\"; done; "
		  "[ -r $d/sfdp ] && { echo \"sfdp ($(wc -c < $d/sfdp) bytes):\"; hexdump -C $d/sfdp; }; "
		  "for a in 0x1ef000c4:EBUCC 0x18000084:SFTIME 0x18000080:SFCON; do echo \"${a#*:} $(" OMNG_BIN_ONU " onurg 32 ${a%:*} 2>/dev/null)\"; done", "" },
};
static void build_info_cmds(const char *path, const char *const (*cmds)[3], size_t n)
{
	struct sb b = { 0 }; char ts[32]; utc_now(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ");
	sb_printf(&b, "# pon_watch build info %s\n# %s\n# %s\n", ts, pd_header(), CRED_NOTICE);
	for (size_t i = 0; i < n; i++) {
		sb_printf(&b, "===== %s =====\n", cmds[i][0]);
		if (!strcmp(cmds[i][2], "cred")) { struct sb t = { 0 }; sb_cmd(&t, cmds[i][1]); cred_kv_filter(&b, t.s ? t.s : ""); free(t.s); }
		else sb_cmd(&b, cmds[i][1]);
	}
	pd_mask(&b);
	write_file(path, b.s, b.n); free(b.s);
}
static void build_info(const char *path) { build_info_cmds(path, BUILD_CMDS, NELEM(BUILD_CMDS)); }
static void (*build_fn)(const char *) = build_info;            /* --selftest: a stub that writes a marker file */
static int build_done = 1;                                     /* 1 = nothing owed (--pack-only, --once); the daemon sets 0 */
static void build_ensure(void)
{
	if (build_done || !run_dir[0]) return;
	PW_DOING("BUILD.txt");
	char p[600]; snprintf(p, sizeof p, "%s/BUILD.txt", run_dir);
	build_fn(p); build_done = 1;
}
static int pack_report(void) { build_ensure(); return pack(); }
static void stop_last_word(void)
{
	stop_phase = 1;
	if (O.pack && *O.pack) {
		if (!build_done) { stop_reserve_ms = STOP_PACK_MS; build_ensure(); stop_reserve_ms = 0; }
		long ab = R.pack_aborts;
		pk_abortable = O.mem_yield_kb > 0;
		pack_report();
		pk_abortable = 0;
		if (R.pack_aborts > ab) { mem_leave(); pack_report(); }   /* it gave way: the tree to the reserve, then the rest, whole */
	}
	mem_leave();                                              /* the tree it leaves holds the unit at the reserve */
}
/* Is a pack due after this tick? `sched` = the regular schedule (a slow tick, every pack_every-th); `first_done` = a pack has
   been written by this daemon; `since_s` = seconds since the daemon started. The first pack waits for the deferral; a
   SIGUSR1 (`now`) never waits. */
#define BUILD_WAIT_X 10
static int build_due(double since_s)
{
	if (build_done || since_s < O.defer_s) return 0;
	return !(O.mem_yield_kb > 0 && R.mem_dip) || since_s >= (double)O.defer_s * BUILD_WAIT_X;
}
static void pack_refresh_text(char *out, size_t n)
{
	if (O.slow_every > 0)
		snprintf(out, n, "refreshed every %ds", O.interval * O.slow_every * O.pack_every);
	else
		snprintf(out, n, "refreshed at each download and when the logger stops; no timed refresh while the slow tier is off");
}
static int pack_due(int sched, int first_done, double since_s, int now)
{
	if (now) return 1;
	if (!first_done) return since_s >= O.defer_s;
	return sched;
}

#ifdef PW_SELFTEST
static int st_fail;
static void st(int ok, const char *what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) st_fail = 1; }
static int plan_errors(const char *text)
{
	struct plan p = { 0 };
	FILE *null = fopen("/dev/null", "w");
	int bad = plan_parse(&p, text, "selftest", null ? null : stderr) + plan_validate(&p, null ? null : stderr);
	if (null) fclose(null);
	free(p.e);
	return bad;
}
static const char *st_cli(enum kind k, const char *cmd)
{
	(void)k;
	if (!strcmp(cmd, "gtcsng")) return "errorcode=0 serial_number=SYNT5a6b7c11";      /* the driver's own format */
	if (!strcmp(cmd, "lanssg")) return "errorcode=0 synce_lock_status=0 note=SYNT5A6B7C11 mac=02:1a:2b:3c:4d:11 ip=192.0.2.11 ip6=2001:db8:0:11::11";
	return NULL;
}
static void st_put(const char *path, const char *text) { write_file(path, text, strlen(text)); }
static char *st_slurp(const char *path) { struct sb t = { 0 }; sb_file(&t, path); if (!t.s) { t.s = strdup(""); } return t.s; }
static int st_count(const char *hay, const char *needle) { int n = 0; size_t l = strlen(needle); for (const char *p = hay; l && (p = strstr(p, needle)); p += l) n++; return n; }
static void st_logd_msg(struct sb *out, const char *msg, uint32_t prio, uint32_t src, uint64_t ms, int drop_time);
static void st_pd_run(const char *td, const char *tag, const struct plan *pl, int kfd_w, int lr_w)
{
	char rec[512], snap[600], build[600];
	snprintf(rec, sizeof rec, "6,1,1000000,-;[onu] serial number: SYNT5A6B7C13 eth 02:1a:2b:3c:4d:13 ip=192.0.2.13 fe 2001:db8:0:13::13 password=SECRETPW1\n");
	if (write(kfd_w, rec, strlen(rec)) < 0) { /* the clause below reports it */ }
	struct sb lg = { 0 };
	st_logd_msg(&lg, "syslog: [config_onu] Setting GPON SN: SYNT5A6B7C14. mac 02:1a:2b:3c:4d:14 from 192.0.2.14 "
	            "and [2001:db8:0:14::14]:22 again 192.0.2.11 hex 53594E545A6B7C11 password=SECRETPW2", (1 << 3) | 5, 1, 1790330400000ULL, 0);
	st_logd_msg(&lg, "dnsmasq-dhcp[9]: DHCPACK(lct0) 192.0.2.44 02:1a:2b:3c:4d:44 synth-phone", (3 << 3) | 6, 1, 1790330401000ULL, 0);
	st_logd_msg(&lg, "syslog: [config_onu] Setting LOID: SYNTHLOID1", (1 << 3) | 5, 1, 1790330402000ULL, 0);
	if (write(lr_w, lg.s, lg.n) < 0) { /* idem */ }
	free(lg.s);
	snprintf(snap, sizeof snap, "%s/snap%s.txt", td, tag); snprintf(build, sizeof build, "%s/build%s.txt", td, tag);
	snapshot(pl, 0, snap);
	char c[5][2][300]; const char *cmds[5][3];
	static const char *const nm[5] = { "uname -a", "/proc/cmdline", "ifconfig -a", "uci show network", "controls" };
	for (int i = 0; i < 5; i++) { snprintf(c[i][0], sizeof c[i][0], "%s", nm[i]); snprintf(c[i][1], sizeof c[i][1], "cat '%s/b%d.txt'", td, i); cmds[i][0] = c[i][0]; cmds[i][1] = c[i][1]; cmds[i][2] = ""; }
	build_info_cmds(build, (const char *const (*)[3])cmds, 5);
	status_write(1);
}
static void st_personal(void)
{
	char tmpl[] = "/tmp/pon_watch_pd_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "personal data: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *save_dir = O.dir, *save_status = O.status, *save_pack = O.pack, *save_proc = proc_root;
	int save_slow = O.slow_every; O.slow_every = 12;          /* the fixture plan's slow /proc dumps, whatever the run's setting */
	char p[700], procroot[600], status[600], sn[5][16], mac[5][20], ip4[5][16], ip6[5][24];
	for (int k = 0; k < 5; k++) {
		snprintf(sn[k], sizeof sn[k], "SYNT5A6B7C1%d", k + 1); snprintf(mac[k], sizeof mac[k], "02:1a:2b:3c:4d:1%d", k + 1);
		snprintf(ip4[k], sizeof ip4[k], "192.0.2.1%d", k + 1); snprintf(ip6[k], sizeof ip6[k], "2001:db8:0:1%d::1%d", k + 1, k + 1);
	}
	snprintf(procroot, sizeof procroot, "%s/procdrv", td); mkdir(procroot, 0755);
	snprintf(p, sizeof p, "%s/onu", procroot); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/onu/status", procroot);
	st_put(p, "OMCI downstream = 0\nlan mac 02:1a:2b:3c:4d:12 sn SYNT5A6B7C12 peer 192.0.2.12 v6 2001:db8:0:12::12\n");
	snprintf(p, sizeof p, "%s/onu/ssb", procroot);
	st_put(p, "link\nctrl:  00000000 00000000 00000010 \nlen:     00000010 00000010 00000010 \nlsa table\n"
	          "bf210000:  000000fc 021a2b3c 00000000 c0000211 33330000 00000000 \nbf210440:  00000000 00000000 5eed1e55 \n");
	static const char *const bfix[5] = {
		"Linux synth-host 6.18.67 #0 Thu Sep 10 13:56:04 2026 mips GNU/Linux\n",
		"rootfstype=squashfs ip=192.0.2.15:192.0.2.1:192.0.2.1:255.255.255.0:synth-host::off ethaddr=02:1a:2b:3c:4d:15 machtype=SFP\n",
		"lct0      Link encap:Ethernet  HWaddr 02:1A:2B:3C:4D:15\n          inet addr:192.0.2.15  Bcast:192.0.2.255  Mask:255.255.255.0\n"
		"          inet6 addr: 2001:db8:0:15::15/64 Scope:Global\n          inet6 addr: fe80::1a:2bff:fe3c:4d15/64 Scope:Link\n",
		"network.lct.ipaddr='192.0.2.15'\nnetwork.lct.macaddr='02:1a:2b:3c:4d:15'\nnetwork.lct.gateway='192.0.2.1'\n"
		"network.globals.dhcp_default_duid='0004deadbeef0000'\nnetwork.globals.ula_prefix='2001:db8:0:15::/64'\nnote SN SYNT5A6B7C15 raw 021a2b3c4d15\n",
		"FALC(tm) ON Base Driver, Version 7.5.1.0 (c) 2017; PE firmware loaded v9.90.6.1; U-Boot 2015.04-lantiq-gpon-1.3.6.1; lo 127.0.0.1 Mask:255.0.0.0 ::1 ; "
		"22:14:07 HWaddr 00:00:00:00:00:00 bcast ff:ff:ff:ff:ff:ff 00-00-00-00-00-00-00-00-00-00-00-00-00-00-00-00 [   76.653789] 1.2.3.4.5\n" };
	for (int i = 0; i < 5; i++) { snprintf(p, sizeof p, "%s/b%d.txt", td, i); st_put(p, bfix[i]); }
	struct plan pl = { 0 };
	FILE *null = fopen("/dev/null", "w");
	int perr = plan_parse(&pl, "core onu gtcsng\ncore onu lanssg\nslow proc-onu status\nslow proc-onu ssb\n", "selftest-pd", null ? null : stderr) + plan_validate(&pl, null ? null : stderr);
	if (null) fclose(null);
	int kp[2], lp[2];
	if (perr || pipe2(kp, O_CLOEXEC) || pipe2(lp, O_CLOEXEC)) { st(0, "personal data: fixture plan or pipes (BROKEN PROBE)"); free(pl.e); O.slow_every = save_slow; return; }
	fcntl(kp[0], F_SETFL, O_NONBLOCK); fcntl(lp[0], F_SETFL, O_NONBLOCK);
	kmsg_fd = kp[0]; lr_fd = lp[0]; lr_raw.n = 0;
	cli_hook = st_cli; proc_root = procroot;
	snprintf(status, sizeof status, "%s/status.json", td); O.status = status;
	snprintf(run_dir, sizeof run_dir, "%s/RUN", td); runst_reset(0);
	/* ---- consent OFF (the default): learn the unit as pd_learn() does on the unit, from the same fixtures */
	O.personal = 0; pd_reset();
	pd_learn_uci(bfix[3]); pd_learn_cmdline(bfix[1]); pd_learn_serial(st_cli(K_ONU, "gtcsng")); pd_learn_mac("02:1a:2b:3c:4d:15");
	snprintf(pd_host, sizeof pd_host, "synth-host");
	mkdir(run_dir, 0755); memset(dl_full_for, 0, sizeof dl_full_for);
	st_pd_run(td, "M", &pl, kp[1], lp[1]);
	{
		char kl[800], sl[800]; snprintf(kl, sizeof kl, "%s/%s", run_dir, KLOG_NAME); snprintf(sl, sizeof sl, "%s/%s", run_dir, SLOG_NAME);
		char *k = st_slurp(kl), *y = st_slurp(sl);
		st(k && !strncmp(k, "# pon_watch tick=0 uptime=", 26) && strstr(k, "[onu] serial number: SYNT********") && !strcasestr(k, "5a6b7c13")
		   && !strstr(k, "02:1a:2b:3c:4d:13") && !strstr(k, "192.0.2.13") && !strstr(k, "SECRETPW1"),
		   "kernel.log: the tick's dmesg lines, masked like the snapshot (serial, MAC, IP, password)");
		st(y && strstr(y, "Setting GPON SN: SYNT********") && !strstr(y, "SYNTHLOID1") && !strstr(y, "02:1a:2b:3c:4d:14") && !strstr(y, "192.0.2.14")
		   && !strstr(y, "SECRETPW2") && !strstr(y, "synth-phone"),
		   "syslog.log: the tick's logread lines, masked like the snapshot (serial, LOID, MAC, IP, password, DHCP name)");
		free(k); free(y);
		unlink(kl); unlink(sl);                 /* the consent-ON run below writes its own */
	}
	char *sM, *bM, *jM, *sC, *bC, *jC;
	snprintf(p, sizeof p, "%s/snapM.txt", td); sM = st_slurp(p);
	snprintf(p, sizeof p, "%s/buildM.txt", td); bM = st_slurp(p);
	jM = st_slurp(status);
	/* ---- consent ON */
	O.personal = 1; pd_reset();
	st_pd_run(td, "C", &pl, kp[1], lp[1]);
	snprintf(p, sizeof p, "%s/snapC.txt", td); sC = st_slurp(p);
	snprintf(p, sizeof p, "%s/buildC.txt", td); bC = st_slurp(p);
	jC = st_slurp(status);
	static const char *const pathname[5] = { "CLI reply", "/proc dump", "kernel log", "syslog", "BUILD.txt" };
	int pd_ok = 0, pd_n = 0;
	for (int k = 0; k < 5; k++) {
		const char *M = k < 4 ? sM : bM, *C = k < 4 ? sC : bC;
		char vssn[9], nic[10], m[160];
		memcpy(vssn, sn[k] + 4, 8); vssn[8] = 0; snprintf(nic, sizeof nic, "%s", mac[k] + 9);
		int a[4] = { !strcasestr(M, sn[k]) && !strcasestr(M, vssn) && strstr(M, "SYNT********"),
		             !strcasestr(M, mac[k]) && !strcasestr(M, nic) && strcasestr(M, "02:1a:2b:xx:xx:xx"),
		             !strstr(M, ip4[k]),
		             !strstr(M, ip6[k]) };
		/* the serial is a CREDENTIAL — with consent too only its vendor code is left */
		int b[4] = { !strcasestr(C, sn[k]) && strstr(C, "SYNT********") != NULL, strcasestr(C, mac[k]) != NULL, strstr(C, ip4[k]) != NULL,
		             strstr(C, ip6[k]) != NULL };
		static const char *const cls[4] = { "serial (and its 8 hex digits)", "MAC (and its NIC part)", "IPv4", "IPv6" };
		for (int c = 0; c < 4; c++) {
			snprintf(m, sizeof m, "personal OFF: %s — the planted %s is absent", pathname[k], cls[c]); st(a[c], m);
			if (c == 0) snprintf(m, sizeof m, "personal ON:  %s — the planted serial keeps only its vendor code (a credential)", pathname[k]);
			else snprintf(m, sizeof m, "personal ON:  %s — the planted %s is present", pathname[k], cls[c]);
			st(b[c], m);
			pd_ok += a[c] + b[c]; pd_n += 2;
		}
	}
	st(!strcasestr(sM, "2001:db8") && !strcasestr(bM, "2001:db8") && !strstr(sM, "192.0.2.") && !strstr(bM, "192.0.2.") && !strcasestr(sM, "5a6b7c1") && !strcasestr(bM, "5a6b7c1"),
	   "personal OFF: no fragment of any planted address or serial is left anywhere (2001:db8 / 192.0.2. / 5a6b7c1)");
	st(strstr(sM, "53594E54********") != NULL && strstr(bM, "021a2bxxxxxx") != NULL,
	   "personal OFF: the unit's own serial digits inside the 16-hex form and its own MAC as 12 hex are masked, prefix kept");
	st(!strstr(sM, "synth-phone") && strstr(sM, "<client-name>") && !strstr(sM, "SYNTHLOID1") && strstr(sM, "<loid>")
	   && !strstr(bM, "synth-host") && st_count(bM, "<hostname>") == 2 && !strstr(bM, "deadbeef") && strstr(bM, "<duid>"),
	   "personal OFF: dnsmasq client name, LOID, uname/ip= host name and DUID become <client-name> <loid> <hostname> <duid>");
	st(strstr(sC, "synth-phone") && !strstr(sC, "SYNTHLOID1") && strstr(sC, "<loid>") && strstr(bC, "synth-host") && strstr(bC, "deadbeef"),
	   "personal ON: the client name, host name and DUID are recorded; the LOID is <loid> (a credential, never included)");
	{
		static const char vs[] = "sfp_eeprom.default.a0_vendor_sn='SYNVSN7Q'\nsfp_eeprom.default.serial_no='SYNVSN8Q'\n"
		                         "sfp_eeprom.default.a0_vendor_name='ACMEKEEP'\n[onu] serial_number=HWTC0000ABCD keep\n";
		struct sb t = { 0 };
		O.personal = 0; pd_reset(); sb_puts(&t, vs); pd_mask(&t);
		int off = t.s && !strstr(t.s, "SYNVSN") && strstr(t.s, "a0_vendor_sn='<vendor-sn>'") && strstr(t.s, "serial_no='<vendor-sn>'")
		          && strstr(t.s, "a0_vendor_name='ACMEKEEP'") && strstr(t.s, "serial_number=HWTC********");
		free(t.s); t.s = NULL; t.n = t.cap = 0;
		O.personal = 1; pd_reset(); sb_puts(&t, vs); pd_mask(&t);
		int on = t.s && strstr(t.s, "SYNVSN7Q") && strstr(t.s, "SYNVSN8Q");
		free(t.s);
		st(off && on, "personal OFF: the A0h vendor serial (uci a0_vendor_sn, serial_no) becomes <vendor-sn>, the vendor name and the GPON "
		   "serial's own rule are untouched; personal ON: both recorded");
	}
	{ /* an SSH key's fingerprint; what the owner typed in the configuration; the network configuration's keys */
		static const char K1[] = "SHA256:ZqAbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbC", K2[] = "SHA256:YqAbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbC";
		static const char cfg[] =
			"system.@system[0].description='ZqText one'\nsystem.@system[0].notes=''\nsystem.@system[0].zonename='Europe/Lisbon'\n"
			"dhcp.@dnsmasq[0].domain='lan'\ndhcp.@host[0]=host\ndhcp.@host[0].name='ZqText-two'\ndhcp.@domain[0].name='ZqText-three'\n"
			"network.wan.clientid='ZqText4'\nnetwork.lct.device='lct0'\nnetwork.wg0.private_key='ZqKey5'\nnetwork.@wireguard_wg0[0].preshared_key='ZqKey6'\n"
			"firewall.@zone[0]=zone\nfirewall.@zone[0].name='upstream'\nfirewall.@rule[0]=rule\nfirewall.@rule[0].name='Allow-DHCP-Renew'\n"
			"firewall.@rule[1]=rule\nfirewall.@rule[1].name='ZqText7'\nfirewall.@redirect[0]=redirect\nfirewall.@redirect[0].name='ZqText8'\n";
		int sp = O.personal;
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 }, k = { 0 };
			O.personal = mode; pd_reset();
			sb_printf(&t, "key %s from a\nkey %s from b\nkey %s from c\nsum SHA256:%064d\n", K1, K2, K1, 0); pd_mask(&t);
			cred_kv_filter(&k, cfg); pd_mask(&k);
			if (!mode) {
				st(strstr(t.s, "key <ssh-key-1> from a\nkey <ssh-key-2> from b\nkey <ssh-key-1> from c\nsum SHA256:0000") != NULL,
				   "personal OFF: an SSH key's fingerprint becomes <ssh-key-N>, the same number for the same key; a file's checksum stays");
				st(!strstr(k.s, "ZqText") && strstr(k.s, "description='<owner-text>'") && strstr(k.s, "notes=''") && strstr(k.s, "domain='lan'")
				   && strstr(k.s, "@host[0].name='<owner-text>'") && strstr(k.s, "@domain[0].name='<owner-text>'") && strstr(k.s, "clientid='<owner-text>'")
				   && strstr(k.s, "@zone[0].name='upstream'") && strstr(k.s, "'Allow-DHCP-Renew'") && strstr(k.s, "zonename='Europe/Lisbon'")
				   && strstr(k.s, "device='lct0'") && strstr(k.s, "@rule[1].name='<owner-text>'") && strstr(k.s, "@redirect[0].name='<owner-text>'"),
				   "personal OFF: descriptions, notes, names and client ids the owner typed become <owner-text>; zones, an empty value and OpenWrt's names stay");
			} else st(strstr(t.s, K1) && st_count(k.s, "ZqText") == 6, "personal ON: the fingerprint and the owner's texts are recorded");
			st(!strstr(k.s, "ZqKey") && strstr(k.s, "private_key=<blanked>") && strstr(k.s, "preshared_key=<blanked>"),
			   "the network configuration's private and preshared keys are blanked, both modes");
			free(t.s); free(k.s);
		}
		O.personal = sp;
	}
	st(!strstr(sM, "021a2b3c") && !strstr(sM, "c0000211") && !strstr(sM, "33330000") && !strstr(sM, "5eed1e55") && !strstr(sM, "000000fc")
	   && strstr(sM, "bf210000:  ******** ******** 00000000 ******** ******** 00000000 \nbf210440:  00000000 00000000 ******** \n")
	   && strstr(sM, "ctrl:  00000000 00000000 00000010 \nlen:     00000010 00000010 00000010 \nlsa table\n"),
	   "personal OFF: the ssb segment words (a MAC's first 4 bytes, an IPv4 address, IPv6 multicast) are blanked, zeros and the register lines kept");
	st(strstr(sC, "bf210000:  000000fc 021a2b3c 00000000 c0000211 33330000 00000000 ") != NULL,
	   "personal ON: the ssb segment words are recorded as the driver prints them");
	st(strstr(bM, "inet addr:<lct-ip>") && strstr(bM, "ip=<lct-ip>:<lct-gw>:<lct-gw>:255.255.255.0:<hostname>:") && strstr(bM, "ula_prefix='<globals-ula>/64'")
	   && strstr(bM, "inet6 addr: <ip6-"),
	   "personal OFF: addresses get their ROLE (uci: <lct-ip>, <lct-gw>, <globals-ula>; the same address is the same role everywhere), others <ip6-N>");
	{ /* stability: 192.0.2.11 appears in the CLI reply AND the syslog line; its placeholder must appear exactly as often */
		O.personal = 0; pd_reset(); pd_learn_uci(bfix[3]);
		struct sb t = { 0 }; sb_puts(&t, sC); pd_mask(&t);
		int i = pm_key("4c000020b"); const char *ph = i >= 0 ? pm[i].ph : "<none>";
		st(i >= 0 && st_count(sC, "192.0.2.11") >= 2 && st_count(t.s, ph) == st_count(sC, "192.0.2.11"),
		   "personal OFF: one address = one placeholder for the whole run (192.0.2.11 in the CLI reply and in syslog -> the same <ip-N>)");
		free(t.s);
	}
	st(!strstr(sM, "SECRETPW") && !strstr(sC, "SECRETPW"), "credentials: password= values are redacted in BOTH modes (sb_redacted is independent of consent)");
	st(cred_attr(247, 10, 0) && cred_attr(247, 2, 1) && !cred_attr(247, 3, 0) && cred_attr(250, 5, 0) && cred_attr(250, 6, 0)
	   && cred_attr(65296, 2, 0) && cred_attr(65296, 3, 0) && cred_attr(65317, 4, 0) && cred_attr(256, 3, 0) && !cred_attr(131, 1, 0),
	   "credentials: ZTE's — ME 247 attribute 10 (and an extended 247 message), the WHOLE of 250 / 65296 / 65317 — blanked; 247 a3 kept");
	st(cred_attr(65323, 1, 0) && cred_attr(65323, 2, 0) && cred_attr(65323, 3, 0) && cred_attr(65323, 4, 0) && cred_attr(65323, 5, 0)
	   && cred_attr(65323, 16, 0) && cred_attr(65323, 3, 1) && !cred_attr(65322, 2, 0) && !cred_attr(65329, 1, 0),
	   "credentials: FiberHome's PPPoE configuration — the WHOLE of ME 65323 (user names, passwords) blanked; 65322 / 65329 not");
	st(cred_attr(65349, 1, 0) && cred_attr(65349, 8, 0) && cred_attr(65349, 15, 0) && cred_attr(65349, 16, 0) && cred_attr(65349, 2, 1)
	   && !cred_attr(65348, 1, 0) && !cred_attr(65350, 1, 0),
	   "credentials: FiberHome's class 65349 (fifteen strings of unknown content) — the WHOLE class blanked; 65348 / 65350 not");
	st(cred_attr(6, 3, 0) && cred_attr(6, 1, 1) && cred_attr(6, 15, 0) && !cred_attr(6, 1, 0) && !cred_attr(6, 4, 0) && !cred_attr(6, 5, 0)
	   && !cred_attr(6, 9, 0) && !cred_attr(6, 14, 0),
	   "credentials: the circuit pack's serial number (ME 6 attribute 3 = the GTC serial) blanked, also past its 14 attributes and in an extended 6 message; its type / version / vendor id / equipment id kept");
	st(strstr(bM, "\n# " PD_MASKED "\n# " CRED_NOTICE "\n") && strstr(bC, "\n# " PD_INCLUDED "\n# " CRED_NOTICE "\n"),
	   "header: BUILD.txt says in one sentence, in both modes, that the serial, the PLOAM password, the LOID and the LOID password are never included");
	st(strstr(bM, "\n# " PD_MASKED "\n") && strstr(bC, "\n# " PD_INCLUDED "\n") && strstr(jM, "\"personal\":0}")
	   && strstr(jC, "\"personal\":1}"),
	   "header: BUILD.txt says 'personal data: masked (no consent)' / 'included (user consent)', the status JSON personal 0 / 1");
	{
		static const char env[] = "nSerial=ZQTC1A2B3C4D\nnPassword=0x5a 0x51 0x50 0x57 0x44 0x43 0x41 0x4e 0x34 0x52\n"
		                          "omci_loid=ZQLOIDCANARY77\nomci_lpwd=ZQLPWD88\nbootdelay=5\n"
		                          "gpon.onu.ploam_password='0000000000'\ngpon.onu.omci_lpwd='0000'\n";
		static const char txt[] = "a ZQLOIDCANARY77 b 5a514c4f494443414e4152593737 c zqlpwd88 d ZQPWDCAN4R e 5A5150574443414E3452 "
		                          "g ZQTC1A2B3C4D h 5a5154431a2b3c4d i 02:1a:2b:3c:4d:99 j 0000000000 k bootdelay=5\n";
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(env); sb_puts(&t, txt); pd_mask(&t);
			int gone = t.s && !strcasestr(t.s, "ZQLOID") && !strcasestr(t.s, "5a514c4f4944") && !strcasestr(t.s, "ZQLPWD")
			           && !strcasestr(t.s, "ZQPWDCAN4R") && !strstr(t.s, "1A2B3C4D") && !strcasestr(t.s, "1a2b3c4d")
			           && strstr(t.s, "g ZQTC********") && strstr(t.s, "h 5a515443********");
			int kept = t.s && strstr(t.s, "j 0000000000") && strstr(t.s, "k bootdelay=5") && (mode ? strstr(t.s, "02:1a:2b:3c:4d:99") != NULL
			                                                                                     : strstr(t.s, "02:1a:2b:xx:xx:xx") != NULL);
			st(gone && kept, mode ? "credentials consent ON: the unit's LOID, LOID password and PLOAM password (clear, decoded, hex) and "
			                        "its serial digits are gone, the serial keeps its vendor code; the MAC, zeros and other values are kept"
			                      : "credentials consent OFF: the same credentials gone; the MAC masked as personal");
			if (!(gone && kept)) printf("    got: %s", t.s ? t.s : "(null)\n");
			free(t.s);
		}
	}
	{
		static const char env[] = "omci_loid=user\nomci_lpwd=Default\nnPassword=0x70 0x61 0x73 0x73 0x77 0x6f 0x72 0x64 0x00 0x00\n"
		                          "onu_ploam=ZQFS9PLOAM\nonu_loid=10000\n";
		static const char txt[] =
			"Thu Nov  5 17:32:40 2026 user.notice : Added device handler\n"
			"Ip: Forwarding DefaultTTL InReceives ForwardingDefaultTTL userlocal\n"
			"only with the user's consent; PLOAM password unchanged; vendor default; pid_max: default: 32768; max 10000 entries\n"
			"A \"omci_lpwd\":\"Default\" B fw_setenv omci_lpwd 'default' C Setting LOID Password: password. D ploam_password='password' "
			"E secret=10000 F\nG free ZQFS9PLOAM text H dump 70617373776f7264 end J hex 3130303030 end K pwd=Defaults L\n";
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 }, k = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(env); sb_puts(&t, txt); pd_mask(&t);
			cred_kv_filter(&k, "onu_ploam=ZQFS9PLOAM\nbootdelay=5\n");
			int kept = t.s && strstr(t.s, "2026 user.notice : Added")
			           && strstr(t.s, "Ip: Forwarding DefaultTTL InReceives ForwardingDefaultTTL userlocal\n")
			           && strstr(t.s, "only with the user's consent; PLOAM password unchanged; vendor default; pid_max: default: 32768; max 10000 entries\n")
			           && strstr(t.s, " K pwd=Defaults L\n");
			int gone = t.s && strstr(t.s, "A \"omci_lpwd\":\"<credential>\" B fw_setenv omci_lpwd '<credential>' C Setting LOID Password: "
			                              "<credential>. D ploam_password='<credential>' E secret=<credential> F\n")
			           && strstr(t.s, "G free <credential> text H dump <credential> end J hex <credential> end K");
			int kv = k.s && strstr(k.s, "onu_ploam=<blanked>\n") && strstr(k.s, "bootdelay=5\n");
			st(kept && gone && kv, mode ? "credentials consent ON: a learned word or number is masked only where it is printed as a "
			                              "credential — ordinary text keeps its words; its hex and other values masked everywhere; onu_ploam learned and blanked"
			                            : "credentials consent OFF: the same");
			if (!(kept && gone && kv)) printf("    got: %s    kv: %s", t.s ? t.s : "(null)\n", k.s ? k.s : "(null)\n");
			free(t.s); free(k.s);
		}
	}
	{
		static const char uci[] = "gpon.onu.olt_image_sink='ftp://zquser:ZQSINKPW9@192.0.2.7:2121/up/'\ngpon.onu.olt_fw_guard='1'\n";
		static const char txt[] = "{\"target\":\"uci:gpon.onu.olt_image_sink\",\"old\":null,\"new\":\"ftp://zquser:ZQSINKPW9@192.0.2.7:2121/up/\"}\n";
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 }, k = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(uci);
			cred_kv_filter(&k, uci); sb_puts(&t, txt); pd_mask(&t);
			int kv = k.s && strstr(k.s, "gpon.onu.olt_image_sink=<blanked>\n") && strstr(k.s, "gpon.onu.olt_fw_guard='1'\n");
			int gone = t.s && !strstr(t.s, "ZQSINKPW9") && !strstr(k.s ? k.s : "", "ZQSINKPW9")
			           && strstr(t.s, "\"target\":\"uci:gpon.onu.olt_image_sink\"");
			st(kv && gone, mode ? "credentials consent ON: gpon.onu.olt_image_sink's line reads <blanked> and its URL (an ftp "
			                      "password) is masked in any other text; the option's name and the next line are kept"
			                    : "credentials consent OFF: the same");
			if (!(kv && gone)) printf("    got: %s    kv: %s", t.s ? t.s : "(null)\n", k.s ? k.s : "(null)\n");
			free(t.s); free(k.s);
		}
	}
	{
		static const char uci[] = "gpon.onu=onu\ngpon.onu.vendor_id='ZQVN'\ngpon.onu.equipment_id='ZQEQ123'\n"
		                          "gpon.onu.ont_version='ZQVNZQEQ123v1'\ngpon.onu.omcid_version='ZQSW9V1.2.3'\ngpon.onu.omcid_version2=''\n";
		static const char schema[] = "{\"tools\":{\"omcid\":{\"olt\":{\"known\":\"bool|diagnostic\",\"vendor_id\":\"str?|diagnostic\","
		                             "\"equipment_id\":\"str?|personal\",\"version\":\"str?|personal\",\"note\":\"str?|diagnostic\"}}}}";
		static const char doc[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"omcid\":{\"version\":1,\"olt\":{\"known\":true,"
		                          "\"vendor_id\":\"ZQOV\",\"equipment_id\":\"ZQOLTEQ77\",\"version\":\"ZQOLTV9\",\"note\":\"ZQDIAGNOTE7\"}}}";
		static const char txt[] =
			"A [omcid] Patching MIB identity: vendor=ZQVN hw_ver=ZQVNZQEQ123v1 equip=ZQEQ123 B\n"
			"C gpon.onu.vendor_id='ZQVN' D gpon.onu.omcid_version='ZQSW9V1.2.3' E\n"
			"F [omcid] the OLT's vendor id 5a514f56 is remembered G olt_vendor=ZQOV H \"vendor_id\":\"ZQOV\" I\n"
			"J free ZQOLTEQ77 and ZQOLTV9 text K note ZQDIAGNOTE7 L a ZQVN word M the OLT last seen is ZQOV N\n";
		char dir[] = "/tmp/pw_st_ident_XXXXXX", sp[96], dp[96];
		const char *sod = omng_dir, *ssch = strip_schema;
		int dok = mkdtemp(dir) != NULL;
		snprintf(sp, sizeof sp, "%s/schema.json", dir); snprintf(dp, sizeof dp, "%s/omcid.json", dir);
		if (dok) { write_file(sp, schema, strlen(schema)); write_file(dp, doc, strlen(doc)); omng_dir = dir; strip_schema = sp; }
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(uci); cred_learn_kv("nSerial=ZQTC1A2B3C4D\n"); sb_puts(&t, txt); pd_mask(&t);
			st(!strcmp(sn_vendor, "ZQTC"), "identity: the learned serial's maker code is kept for INDEX.txt's serial_vendor= line");
			int ok = dok && t.s && (mode ? !strcmp(t.s, txt)
			    : strstr(t.s, "A [omcid] Patching MIB identity: vendor=ZQVN hw_ver=<ont_version> equip=<equipment_id> B\n")
			      && strstr(t.s, "C gpon.onu.vendor_id='ZQVN' D gpon.onu.omcid_version='<sw_version_0>' E\n")
			      && strstr(t.s, "F [omcid] the OLT's vendor id 5a514f56 is remembered G olt_vendor=ZQOV H \"vendor_id\":\"ZQOV\" I\n")
			      && strstr(t.s, "J free <olt.equipment_id> and <olt.version> text K note ZQDIAGNOTE7 L a ZQVN word M the OLT last seen is ZQOV N\n"));
			st(ok, mode ? "identity consent ON: the owner's and the OLT's identity values are kept as read"
			            : "identity consent OFF: the owner's personal label values (PROFILE_FIELDS' report class, from UCI) and the OLT's personal members "
			              "(omcid.json, by the schema's class) become role placeholders in any line, their hex too; the maker codes (diagnostic "
			              "in both tables) and a member the schema calls diagnostic stay");
			if (!ok) printf("    got: %s", t.s ? t.s : "(null)\n");
			free(t.s);
		}
		{   /* no schema to say which members are personal: every string member of `olt` is masked (fail closed) */
			struct sb t = { 0 };
			strip_schema = "/nonexistent/status_schema_v1.json";
			O.personal = 0; pd_reset(); sb_puts(&t, txt); pd_mask(&t);
			int ok = dok && t.s && strstr(t.s, "K note <olt.note> L") && strstr(t.s, "J free <olt.equipment_id> and");
			st(ok, "identity without a readable schema every string member of omcid.json's `olt` is masked (fail closed)");
			if (!ok) printf("    got: %s", t.s ? t.s : "(null)\n");
			free(t.s);
		}
		omng_dir = sod; strip_schema = ssch; pd_reset();
		if (dok) { unlink(sp); unlink(dp); rmdir(dir); }
	}
	{
		static const char uci[] =
			"gpon.onu=onu\ngpon.onu.persona='u_zqhouse'\n"
			"gpon.u_zqhouse=profile\ngpon.u_zqhouse.label='Casa ZQLABEL77'\ngpon.u_zqhouse.base='auto'\n"
			"gpon.u_zqhouse.cell='256.4=1' '257.3=4242' '7.0.5=ZQPRODCODE9' '257.1=ZQEQCELL5' '99.9=ZQNOROW3' 'ZQNOEQ8'\n"
			"gpon.u_zqhouse.policy='unsupported=refuse' 'iop_mask=32'\ngpon.u_zqhouse.fact='+model.policy'\n"
			"gpon.u_zqhouse.zq_new='ZQNEWOPT6'\n"
			"gpon.u_zqspare=profile\ngpon.u_zqspare.base='auto'\n";       /* (a section gpon.onu.persona does not name) */
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 }, k = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(uci); cred_kv_filter(&k, uci); sb_add(&t, k.s, k.n);
			sb_puts(&t, "omcid: cells ZQEQCELL5 ZQNOROW3\n");    /* (a personal item's value in any text: learned, masked) */
			pd_mask(&t);
			/* an item THE validator refuses — a common cell (257.1), a coordinate no row has, an item with no '=' — is never
			   quoted, in both modes */
			int ok = t.s && (mode ? strstr(t.s, "gpon.onu.persona='u_zqhouse'\ngpon.u_zqhouse=profile\ngpon.u_zqhouse.label='Casa ZQLABEL77'\n"
			                  "gpon.u_zqhouse.base='auto'\n"
			                  "gpon.u_zqhouse.cell='256.4=1' '257.3=4242' '7.0.5=ZQPRODCODE9' '<refused>' '<refused>' '<refused>'\n"
			                  "gpon.u_zqhouse.policy='unsupported=refuse' 'iop_mask=32'\ngpon.u_zqhouse.fact='+model.policy'\n"
			                  "gpon.u_zqhouse.zq_new='ZQNEWOPT6'\ngpon.u_zqspare=profile\ngpon.u_zqspare.base='auto'\n")
			      && !strstr(t.s, "ZQNOEQ") && strstr(t.s, "omcid: cells ZQEQCELL5 ZQNOROW3\n")
			    : strstr(t.s, "gpon.onu.persona='<profile.name>'\ngpon.<profile.name>=profile\ngpon.<profile.name>.label='<profile.label>'\n"
			                  "gpon.<profile.name>.base='auto'\n"
			                  "gpon.<profile.name>.cell='256.4=1' '257.3=4242' '7.0.5=ZQPRODCODE9' '<refused>' '<refused>' "
			                  "'<refused>'\ngpon.<profile.name>.policy='unsupported=refuse' 'iop_mask=32'\n"
			                  "gpon.<profile.name>.fact='+model.policy'\ngpon.<profile.name>.zq_new='<profile.zq_new>'\n"
			                  "gpon.<profile.name>=profile\ngpon.<profile.name>.base='auto'\n")
			      && !strstr(t.s, "ZQLABEL") && !strstr(t.s, "ZQEQCELL") && !strstr(t.s, "ZQNOROW") && !strstr(t.s, "ZQNOEQ")
			      && strstr(t.s, "omcid: cells <equipment_id> <profile.cell>\n") && !strstr(t.s, "zqhouse") && !strstr(t.s, "zqspare") && !strstr(t.s, "ZQNEWOPT"));
			st(ok, mode ? "custom profile consent ON: a profile section in `uci show gpon` as read, but the items THE validator "
			              "refuses (a common cell, a coordinate no row has, an item with no '='): <refused>"
			            : "custom profile consent OFF: the label, the section's name and an option the registry does not name become "
			              "placeholders by position, the refused items <refused>; a diagnostic row's cell item (256.4, 257.3, 7.0.5), base, "
			              "policy and fact stay");
			if (!ok) printf("    got: %s", t.s ? t.s : "(null)\n");
			free(t.s); free(k.s);
		}
	}
	{
		static const char uci[] = "gpon.onu=onu\ngpon.onu.unit_cell='5.257.5=ZQCARDEQUIP77' '6.257.3=ZQ\\x00\\x01CRDS' '6.257.5=ZQVN'\n";
		static const char txt[] = "A omcid: card ZQCARDEQUIP77 B\nC upload 5A514341524445515549503737 D\nE serial 5a51000143524453 F\n"
		                          "G vendor ZQVN H\n";
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 }, k = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(uci); cred_kv_filter(&k, uci); sb_add(&t, k.s, k.n); sb_puts(&t, txt);
			pd_mask(&t);
			int ok = t.s && (mode ? strstr(t.s, "gpon.onu.unit_cell='5.257.5=ZQCARDEQUIP77' '6.257.3=ZQ\\x00\\x01CRDS' '6.257.5=ZQVN'\n")
			                        && strstr(t.s, txt)
			    : !strstr(t.s, "ZQCARDEQUIP") && !strcasestr(t.s, "5a514341524445515549503737") && !strcasestr(t.s, "5a51000143524453")
			      && !strstr(t.s, "CRDS") && strstr(t.s, "A omcid: card <unit_cell> B\n") && strstr(t.s, "E serial <unit_cell> F\n")
			      && strstr(t.s, "G vendor ZQVN H\n") && strstr(t.s, "'6.257.5=ZQVN'"));
			st(ok, mode ? "unit card values consent ON: gpon.onu.unit_cell and its values in any text as read"
			            : "unit card values consent OFF: every card value of gpon.onu.unit_cell becomes <unit_cell> — in the uci "
			              "line, a log line, the hex of its bytes (a serial with a zero byte inside) —; the vendor id stays");
			if (!ok) printf("    got: %s", t.s ? t.s : "(null)\n");
			free(t.s); free(k.s);
		}
		O.personal = 0; pd_reset();
	}
	{ /* a custom profile's NAME is personal wherever it stands — gpon.onu.persona naming a section that is not there
	     (a name the resolver cannot find is still the owner's text) is masked like a section's own name, in a status document's
	     member and a log line too; a library model's name there stays (diagnostic) */
		static const char uci[] = "gpon.onu=onu\ngpon.onu.persona='u_zqgone'\n";
		static const char lib[] = "gpon.onu=onu\ngpon.onu.persona='zq_lib_model'\n";
		static const char txt[] = "{\"base\":{\"option\":{\"value\":\"u_zqgone\"}}} the custom profile u_zqgone is not in the "
			"configuration; zq_lib_model answers\n";
		for (int mode = 0; mode < 2; mode++) {
			struct sb t = { 0 }, k = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(uci); cred_learn_kv(lib); cred_kv_filter(&k, uci); sb_add(&k, txt, strlen(txt));
			sb_add(&t, k.s, k.n); pd_mask(&t);
			int ok = t.s && (mode ? strstr(t.s, "u_zqgone") && strstr(t.s, "zq_lib_model")
			    : strstr(t.s, "gpon.onu.persona='<profile.name>'\n") && strstr(t.s, "{\"base\":{\"option\":{\"value\":\"<profile.name>\"}}} "
			                  "the custom profile <profile.name> is not in the configuration; zq_lib_model answers") && !strstr(t.s, "zqgone"));
			st(ok, mode ? "custom profile consent ON: gpon.onu.persona's custom profile name as read"
			            : "custom profile consent OFF: gpon.onu.persona naming a custom profile with no section is masked "
			              "(<profile.name>) in the UCI line, a document member and a log line; a library model's name stays");
			if (!ok) printf("    got: %s", t.s ? t.s : "(null)\n");
			free(t.s); free(k.s);
		}
	}
	{ /* a CREDENTIAL the owner typed into a custom profile — a label, a cell, the section's name — is the credential's in
	     BOTH modes, whatever its shape: here an ordinary NUMBER (the LOID 1234567890), which the ordinary-word rule masks only where it
	     is printed as a credential. The UCI line goes (cred_kv_filter), a status document's `label` / `value` / `hex` go (json_blank),
	     the value is masked in any text (learned as a credential). The profile section comes BEFORE the credential's own option (both
	     are read before either is used). Positive control: the same texts with another LOID — kept with consent, so the probe sees
	     them */
		static const char *const uci[2] = {
			"gpon.u_zqcred=profile\ngpon.u_zqcred.label='my line 1234567890'\ngpon.u_zqcred.cell='7.0.5=1234567890' '256.4=2'\n"
			"gpon.u_zq1234567890=profile\ngpon.u_zq1234567890.base='auto'\ngpon.onu=onu\ngpon.onu.omci_loid='1234567890'\n",
			"gpon.u_zqcred=profile\ngpon.u_zqcred.label='my line 1234567890'\ngpon.u_zqcred.cell='7.0.5=1234567890' '256.4=2'\n"
			"gpon.u_zq1234567890=profile\ngpon.u_zq1234567890.base='auto'\ngpon.onu=onu\ngpon.onu.omci_loid='ZQOTHERLOID'\n" };
		/* (the re-attack: the document's label holds it INSIDE a longer word — only the owner-typed member's test, cred_in_any,
		   sees it there; every other string takes it as a whole token) */
		static const char doc[] = "{\"persona\":{\"base\":{\"profile\":{\"name\":\"u_zqcred\",\"label\":\"my line zq1234567890\",\"base\":\"auto\"}},"
			"\"cells\":[{\"id\":\"sw_product_0\",\"in_force\":{\"value\":\"1234567890\",\"hex\":\"31323334353637383930\",\"from\":\"profile\"}},"
			"{\"id\":\"tm_option\",\"in_force\":{\"value\":\"2\",\"hex\":\"02\",\"from\":\"profile\"}}]}}";
		static const char txt[] = "omcid: the custom profile my line 1234567890 is in force\n";
		for (int ctl = 0; ctl < 2; ctl++)
			for (int mode = 0; mode < 2; mode++) {
				struct sb t = { 0 }, k = { 0 }, j = { 0 };
				O.personal = mode; pd_reset(); cred_learn_kv(uci[ctl]);
				cred_kv_filter(&k, uci[ctl]); pd_mask(&k);
				json_blank(doc, strlen(doc), &j, NULL); pd_mask(&j);
				sb_puts(&t, txt); pd_mask(&t);
				int ok;
				if (!ctl)
					ok = k.s && j.s && t.s && !strstr(k.s, "1234567890") && !strstr(j.s, "1234567890") && !strstr(t.s, "1234567890")
					     && !strcasestr(j.s, "31323334353637383930")
					     && strstr(k.s, ".label='<blanked>'\n") && strstr(k.s, ".cell='<blanked>' '256.4=2'\n")
					     && strstr(k.s, "gpon.<credential>=profile\ngpon.<credential>.base='auto'\n")
					     && strstr(j.s, "\"label\":\"<blanked>\"") && strstr(j.s, "\"value\":\"<blanked>\",\"hex\":\"<blanked>\"")
					     && strstr(j.s, "{\"value\":\"2\",\"hex\":\"02\"") && strstr(t.s, "custom profile <credential> is in force");
				else if (mode)
					ok = k.s && j.s && t.s && strstr(k.s, "gpon.u_zqcred.label='my line 1234567890'\n")
					     && strstr(k.s, "gpon.u_zqcred.cell='7.0.5=1234567890' '256.4=2'\n") && strstr(k.s, "gpon.u_zq1234567890.base='auto'")
					     && strstr(j.s, doc) && !strcmp(t.s, txt);
				else
					ok = k.s && j.s && t.s && strstr(k.s, "gpon.<profile.name>.label='<profile.label>'\n")
					     && strstr(k.s, "'7.0.5=1234567890' '256.4=2'\n") && strstr(j.s, "\"value\":\"1234567890\"")
					     && strstr(t.s, "custom profile <profile.label> is in force");
				st(ok, ctl ? (mode ? "custom profile positive control, consent ON: the same label, cell, name and document with another "
				                     "LOID are kept as read"
				                   : "custom profile positive control, consent OFF: with another LOID the label and the names are "
				                     "personal placeholders, the cell value (a diagnostic row's) stays")
				           : (mode ? "custom profile consent ON: a credential typed into a label, a cell and a section's name — an "
				                     "ordinary number — is blanked in the UCI lines, in a document's label / value / hex, and masked in any text"
				                   : "custom profile consent OFF: the same"));
				if (!ok) printf("    got: %s    %s\n    %s", k.s ? k.s : "(null)\n", j.s ? j.s : "(null)", t.s ? t.s : "(null)\n");
				free(t.s); free(k.s); free(j.s);
			}
		pd_reset();
	}
	{ /* false positives: what is nobody's personal data, and has debug value, is left alone */
		O.personal = 0; pd_reset();
		struct sb t = { 0 }; sb_puts(&t, bfix[4]); pd_mask(&t);
		st(t.s && !strcmp(t.s, bfix[4]), "personal OFF: kept as-is — version numbers, 127/8, netmasks, ::1, times, 00:…:00, ff:…:ff, a 16-byte hw address, kernel timestamps, 1.2.3.4.5");
		free(t.s);
	}
	/* the report archive and the purge: a run recorded WITH consent (or before the switch existed) never leaves the unit
	   once consent is off; directories that are not ours are never touched */
	{
		char tree[600], pk[600]; snprintf(tree, sizeof tree, "%s/tree", td); mkdir(tree, 0755); snprintf(pk, sizeof pk, "%s/r.tgz", td);
		static const char *const rd[5] = { "20260925T101500Z-0000aaaa", "20260925T101600Z-0000bbbb", "20260925T101700Z-0000cccc", "keepme",
		                                   "20260925T101800Z-0000dddd" };
		static const char *const body[5] = { "PERSONALRUN\n", "MASKEDRUN\n", "LEGACYRUN\n", "NOTOURS\n", "HELDRUN\n" };
		for (int i = 0; i < 5; i++) {
			snprintf(p, sizeof p, "%s/%s", tree, rd[i]); mkdir(p, 0755);
			snprintf(p, sizeof p, "%s/%s/0000.txt", tree, rd[i]); st_put(p, body[i]);
			if (i < 2 || i == 4) { snprintf(p, sizeof p, "%s/%s/CONSENT", tree, rd[i]); st_put(p, i == 1 ? PD_MASKED "\n" : PD_INCLUDED "\n"); }
			if (i == 0) for (int f = 0; f < 14; f++) { static const char *const L5[14] = { OT_LOG_NAME, KLOG_NAME, SLOG_NAME, SYS_LOG_NAME, MIB_LOG_NAME, CHANGE_LOG_NAME, KEPT_FIRST_NAME, KEPT_LATEST_NAME, KEPT_REFUSED_NAME, "steptrace_0001.txt", "BUILD.txt", "PLAN.txt", "0001.txt.tmp", "once.txt" }; snprintf(p, sizeof p, "%s/%s/%s", tree, rd[i], L5[f]); st_put(p, "PERSONALRUN\n"); }
			if (i == 1 || i == 4) { snprintf(p, sizeof p, "%s/%s/notes.bin", tree, rd[i]); st_put(p, "FOREIGNFILE\n"); }
		}
		O.dir = tree; O.pack = pk; run_dir[0] = 0;
		struct sb z[2] = { { 0 }, { 0 } };
		for (int mode = 0; mode < 2; mode++) {
			O.personal = mode; pack();
			gzFile g = gzopen(pk, "rb"); char buf[4096]; int r;
			while (g && (r = gzread(g, buf, sizeof buf)) > 0) sb_add(&z[mode], buf, (size_t)r);
			if (g) gzclose(g);
		}
		#define IN_TGZ(i, w) (z[i].s && memmem(z[i].s, z[i].n, w, strlen(w)) != NULL)   /* ustar is binary: memmem, not strstr */
		st(IN_TGZ(0, "MASKEDRUN") && IN_TGZ(0, "NOTOURS") && !IN_TGZ(0, "PERSONALRUN") && !IN_TGZ(0, "LEGACYRUN") && !IN_TGZ(0, "0000aaaa") && !IN_TGZ(0, "0000cccc"),
		   "consent OFF: the report archive leaves out a run recorded with consent and a pre-switch run (no CONSENT file)");
		st(IN_TGZ(1, "MASKEDRUN") && IN_TGZ(1, "NOTOURS") && IN_TGZ(1, "PERSONALRUN") && IN_TGZ(1, "LEGACYRUN"), "consent ON: the report archive carries every run");
		st(!IN_TGZ(0, "FOREIGNFILE") && !IN_TGZ(1, "FOREIGNFILE") && !IN_TGZ(1, "notes.bin") && IN_TGZ(1, "HELDRUN") && IN_TGZ(1, "steptrace_0001.txt"),
		   "both modes: the report archive ships the files of a run (run_file: the step trace included) and no other file of the tree");
		#undef IN_TGZ
		free(z[0].s); free(z[1].s);
		O.personal = 0;
		int gone = consent_purge(NULL);
		int a = 0; for (int i = 0; i < 5; i++) { snprintf(p, sizeof p, "%s/%s", tree, rd[i]); if (!access(p, F_OK)) a |= 1 << i; }
		st(gone == 2 && a == (2 | 8 | 16), "consent OFF: the daemon's start purges the consented and the pre-switch runs (every file of a run: the step traces, omci_trace.log, kernel.log, syslog.log, system.log, mib.log, change.log, the kept OMCI logs' copies, a file mid-write), keeps the masked run and a directory that is not a run");
		{
			char c4[700], f4[700], s4[700]; snprintf(c4, sizeof c4, "%s/%s/CONSENT", tree, rd[4]); snprintf(f4, sizeof f4, "%s/%s/notes.bin", tree, rd[4]);
			snprintf(s4, sizeof s4, "%s/%s/0000.txt", tree, rd[4]);
			char *cv = st_slurp(c4);
			st(cv && !strcmp(cv, PD_INCLUDED "\n") && !access(f4, F_OK) && access(s4, F_OK),
			   "consent OFF: a consented run holding a file that is not the logger's loses its own files and keeps that file and its CONSENT mark (removed last), so it stays out of the report");
			free(cv);
		}
		O.personal = 1; pack();
		int on_kept = !report_purge() && !access(pk, F_OK);
		O.personal = 0;
		int cons_gone = report_purge() == 1 && access(pk, F_OK) != 0;
		pack();
		int masked_kept = !report_purge() && !access(pk, F_OK);
		st_put(pk, "not the logger's archive\n");
		O.personal = 1;
		int on_kept2 = !report_purge() && !access(pk, F_OK);
		O.personal = 0;
		int bad_gone = report_purge() == 1 && access(pk, F_OK) != 0;
		int none_ok = !report_purge();
		st(on_kept && cons_gone && masked_kept && on_kept2 && bad_gone && none_ok,
		   "consent OFF: the report file goes unless its own INDEX.txt says it was made without consent (a consent archive, a "
		   "file that is not the logger's archive); a no-consent archive stays; consent ON: nothing goes");
		{
			long dead = 0; char pm[32] = ""; read_str("/proc/sys/kernel/pid_max", pm, sizeof pm); dead = atol(pm) + 7;
			char t1[700], t2[700], t3[700], t4[700], t5[700];
			snprintf(t1, sizeof t1, "%s.%ld.tmp", pk, dead); snprintf(t2, sizeof t2, "%s.1.tmp", pk);
			snprintf(t3, sizeof t3, "%s.%d.tmp", pk, (int)getpid()); snprintf(t4, sizeof t4, "%s.x1.tmp", pk);
			snprintf(t5, sizeof t5, "%s/other.%ld.tmp", td, dead);
			int ok = 1;
			for (int mode = 1; mode >= 0; mode--) {
				O.personal = mode;
				st_put(t1, "PARTIAL\n"); st_put(t2, "PARTIAL\n"); st_put(t3, "MINE\n"); st_put(t4, "NOTOURS\n"); st_put(t5, "NOTOURS\n");
				int g = pack_tmp_sweep();
				ok = ok && g == 2 && access(t1, F_OK) && access(t2, F_OK) && !access(t3, F_OK) && !access(t4, F_OK) && !access(t5, F_OK);
			}
			O.personal = 0; unlink(t3); unlink(t4); unlink(t5);
			st(ok, "a pack killed mid-write: its <pack>.<pid>.tmp goes at the start in both consent modes (a dead pid, a live process "
			   "that is no pon_watch); this logger's own, another name and <pack>.x1.tmp stay");
		}
	}
	/* restore */
	cli_hook = NULL; proc_root = save_proc; O.dir = save_dir; O.status = save_status; O.pack = save_pack; O.personal = 0; O.slow_every = save_slow;
	close(kp[1]); close(kp[0]); kmsg_fd = -1; close(lp[1]); close(lr_fd); lr_fd = -1; lr_raw.n = 0; lr_partial.n = 0;
	run_dir[0] = 0; runst_reset(0); pd_reset(); free(pl.e);
	free(sM); free(bM); free(jM); free(sC); free(bC); free(jC);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
	printf("  (personal data: %d of %d path x class x mode clauses hold)\n", pd_ok, pd_n);
}
static void st_blob_attr(struct sb *b, int type, const char *name, const void *v, size_t vl)
{
	size_t nl = strlen(name), hl = (2 + nl + 1 + 3) & ~(size_t)3, raw = 4 + hl + vl;
	unsigned char h[4] = { (unsigned char)(0x80 | type), (unsigned char)(raw >> 16), (unsigned char)(raw >> 8), (unsigned char)raw };
	sb_add(b, (const char *)h, 4);
	unsigned char n2[2] = { (unsigned char)(nl >> 8), (unsigned char)nl };
	sb_add(b, (const char *)n2, 2); sb_add(b, name, nl);
	for (size_t i = 2 + nl; i < hl; i++) sb_add(b, "", 1);
	sb_add(b, (const char *)v, vl);
	for (size_t i = raw; i & 3; i++) sb_add(b, "", 1);
}
static void st_logd_msg(struct sb *out, const char *msg, uint32_t prio, uint32_t src, uint64_t ms, int drop_time)
{
	struct sb a = { 0 };
	unsigned char u[8];
	st_blob_attr(&a, 3, "msg", msg, strlen(msg) + 1);
	uint32_t vals[3] = { 7, prio, src }; const char *nm[3] = { "id", "priority", "source" };
	for (int i = 0; i < 3; i++) { u[0] = (unsigned char)(vals[i] >> 24); u[1] = (unsigned char)(vals[i] >> 16); u[2] = (unsigned char)(vals[i] >> 8); u[3] = (unsigned char)vals[i]; st_blob_attr(&a, 5, nm[i], u, 4); }
	for (int i = 0; i < 8; i++) u[i] = (unsigned char)(ms >> (56 - 8 * i));
	if (!drop_time) st_blob_attr(&a, 4, "time", u, 8);
	size_t raw = a.n + 4;
	unsigned char h[4] = { 0, (unsigned char)(raw >> 16), (unsigned char)(raw >> 8), (unsigned char)raw };
	sb_add(out, (const char *)h, 4); sb_add(out, a.s, a.n);
	free(a.s);
}
static void st_logd(void)
{
	int pp[2];
	if (pipe2(pp, O_CLOEXEC)) { st(0, "logd stream: pipe (BROKEN PROBE)"); return; }
	fcntl(pp[0], F_SETFL, O_NONBLOCK);
	char *otz = getenv("TZ") ? strdup(getenv("TZ")) : NULL;
	setenv("TZ", "UTC0", 1); tzset();
	int sfd = lr_fd; long stot = lr_total;
	char *ohc = getenv("PW_HOST_LOGD_CMD") ? strdup(getenv("PW_HOST_LOGD_CMD")) : NULL;
	unsetenv("PW_HOST_LOGD_CMD");                      /* the host build's logd: unreachable for the clauses below */
	lr_fd = pp[0]; lr_raw.n = 0; lr_partial.n = 0;
	struct sb m = { 0 }, o1 = { 0 }, o2 = { 0 }, o3 = { 0 };
	st_logd_msg(&m, "procd: hello", (3 << 3) | 5, 1, 1000, 0);                 /* daemon.notice */
	st_logd_msg(&m, "[    1.000000] eth0: link up", 4, 0, 61500, 0);         /* kern.warn, from the kernel */
	size_t half = m.n + 10;                                                    /* the cut: 10 bytes into the third message */
	st_logd_msg(&m, "odd", (25 << 3) | 3, 2, 3723000, 0);                      /* an unnamed facility, err */
	st_logd_msg(&m, "no time", (1 << 3) | 6, 1, 5000, 1);                      /* logread prints nothing for it */
	if (write(pp[1], m.s, half) != (ssize_t)half) { /* best effort */ }
	logread_delta(&o1);
	if (write(pp[1], m.s + half, m.n - half) != (ssize_t)(m.n - half)) { /* best effort */ }
	logread_delta(&o2);
	st(o1.s && strstr(o1.s, "== logread total=") && strstr(o1.s, " new=2\n")
	   && strstr(o1.s, "Thu Jan  1 00:00:01 1970 daemon.notice procd: hello\n")
	   && strstr(o1.s, "Thu Jan  1 00:01:01 1970 kern.warn kernel: [    1.000000] eth0: link up\n") && !strstr(o1.s, "odd"),
	   "logd stream: each message is logread's line (ctime, facility.priority, ' kernel:' for the kernel's lines); a message cut "
	   "between two reads waits for its rest");
	st(o2.s && strstr(o2.s, " new=1\n") && strstr(o2.s, "Thu Jan  1 01:02:03 1970 <unknown>.err odd\n") && !strstr(o2.s, "no time"),
	   "logd stream: an unnamed facility is <unknown> (logread's getcodetext); a message without its time prints nothing (as logread)");
	{   /* a message as long as logd allows (LOG_LINE_SIZE 1024 - 1) fits logread's 1,152-byte buffer whole; a longer one (no logd
	       writes it) is cut where that buffer cuts it */
		struct sb big = { 0 }, l = { 0 }, big2 = { 0 }, l2 = { 0 }; char msg[1200]; memset(msg, 'x', sizeof msg - 1); msg[1023] = 0;
		st_logd_msg(&big, msg, (1 << 3) | 6, 1, 1000, 0);
		logd_line(&l, (const unsigned char *)big.s, big.n);
		msg[1023] = 'x'; msg[sizeof msg - 1] = 0;
		st_logd_msg(&big2, msg, (1 << 3) | 6, 1, 1000, 0);
		logd_line(&l2, (const unsigned char *)big2.s, big2.n);
		st(l.n == 35 + 1023 + 1 && l.s[l.n - 1] == '\n' && !strncmp(l.s, "Thu Jan  1 00:00:01 1970 user.info xxx", 38)
		   && l2.n == 1151 && l2.s[l2.n - 1] == 'x',
		   "logd stream: a 1,023-byte message (logd's longest) prints whole; a longer one is cut at logread's buffer (1,151 bytes)");
		free(big.s); free(l.s); free(big2.s); free(l2.s);
	}
	close(pp[1]);                                       /* logd gone; none to ask again (unreachable): the retry window */
	struct sb o3b = { 0 }, o4 = { 0 };
	lr_retry_ms = 60000;
	logread_delta(&o3); logread_delta(&o3b);
	st(o3.s && o3b.s && !strstr(o3.s, "follower ended") && !strstr(o3b.s, "follower ended") && !strstr(o3b.s, "UNAVAILABLE")
	   && strstr(o3b.s, "== logread total=") && strstr(o3b.s, " new=0\n") && lr_fd < 0,
	   "logd stream: logd's end of the stream is followed by LR_RETRY_MS of silent asking (`new=0` ticks, no line), as the logread "
	   "child's own 10 retries were");
	free(o3b.s); o3b = (struct sb){ 0 };
	lr_retry_ms = 0;
	logread_delta(&o3b);
	logread_delta(&o4);
	int o4_ok = o4.s && !strcmp(o4.s, "== logread UNAVAILABLE\n");
	st(o3b.s && strstr(o3b.s, "== logread follower ended") && o4_ok,
	   "logd stream: once the window passes it is `== logread follower ended`; each later tick logd cannot be asked is `== logread UNAVAILABLE`");
	free(o3b.s); free(o4.s);
	lr_retry_ms = LR_RETRY_MS; lr_lost.tv_sec = 0;
	if (lr_fd >= 0) { close(lr_fd); lr_fd = -1; }
	free(m.s); free(o1.s); free(o2.s); free(o3.s);
	lr_fd = sfd; lr_total = stot; lr_raw.n = 0; lr_partial.n = 0;
	if (ohc) { setenv("PW_HOST_LOGD_CMD", ohc, 1); free(ohc); }
	if (otz) { setenv("TZ", otz, 1); free(otz); } else unsetenv("TZ");
	tzset();
}
static int st_hook_bad(const char *tool, const char *path, int keep, struct sb *out)
{
	(void)keep;
	struct sb raw = { 0 }; sb_file(&raw, path);
	if (raw.s) sb_add(out, raw.s, raw.n);
	free(raw.s);
	if (!strcmp(tool, "sfp_i2c")) return -1;                    /* printed the raw file, then refused it */
	sb_puts(out, "trailer\n");                                  /* exit 0, but not one JSON object line */
	return 0;
}
static void st_omng(void)
{
	char tmpl[] = "/tmp/pon_watch_omng_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "omci-ng: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char dir[600], sch[600], p[700], tmp[700];
	snprintf(dir, sizeof dir, "%s/omci-ng", td); mkdir(dir, 0755);
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	static const char *const SCH = "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {"
		"\"monitor\": {\"tick\": \"int|diagnostic\", \"olt_vendor\": \"str|personal\", \"pw\": \"str|secret\", \"big\": [\"list\", \"int|diagnostic\"]},"
		" \"sfp_i2c\": {\"x\": \"int|diagnostic\", \"identity\": {\"vendor_sn\": \"str|personal\"}},"
		" \"omci_ngd\": {\"olt\": {\"hex\": \"str|personal\"}}, \"ngd_events\": {\"ploam\": {\"ident\": \"str|personal\"}},"
		" \"mib\": {\"n\": \"int|diagnostic\", \"who\": \"str|personal\"}}}\n";
	st_put(sch, SCH);
	static const char *const files[5][2] = {
		{ "monitor.json", "{\"schema\":\"omci-ng/1\",\"tool\":\"monitor\",\"monitor\":{\"tick\":4242,\"olt_vendor\":\"ZZPWPERSONAL1\",\"pw\":\"ZZPWSECRET1\"},\"zz\":1}\n" },
		{ "sfp_i2c.json", "{\"schema\":\"omci-ng/1\",\"tool\":\"sfp_i2c\",\"sfp_i2c\":{\"x\":1,\"identity\":{\"vendor_sn\":\"ZZPWPERSONAL2\"}}}\n" },
		{ "ngd.json", "{\"schema\":\"omci-ng/1\",\"tool\":\"omci_ngd\",\"omci_ngd\":{\"olt\":{\"hex\":\"ZZPWPERSONAL3\"}}}\n" },
		{ "events.json", "{\"schema\":\"omci-ng/1\",\"tool\":\"ngd_events\",\"ngd_events\":{\"ploam\":{\"ident\":\"ZZPWPERSONAL4\"}}}\n" },
		{ "future.json", "{\"schema\":\"omci-ng/1\",\"tool\":\"future\",\"future\":{\"who\":\"ZZPWPERSONAL5\"}}\n" } };
	for (int i = 0; i < 5; i++) { snprintf(p, sizeof p, "%s/%s", dir, files[i][0]); st_put(p, files[i][1]); }
	snprintf(p, sizeof p, "%s/ngd.json.tmp", dir); st_put(p, "ZZPWPERSONAL6 a write in progress\n");
	snprintf(p, sizeof p, "%s/state", dir); st_put(p, "ZZPWPERSONAL7 omci_ngd's restart memory\n");
	snprintf(p, sizeof p, "%s/trace", dir); st_put(p, "OMTR ZZPWTRACERING the recorder's ring (holds credentials)\n");
	snprintf(p, sizeof p, "%s/omci.log", dir); st_put(p, "OMLG ZZPWTRACELOG omcid's OMCI log (holds credentials)\n");
	const char *sod = omng_dir, *ssch = strip_schema; int sper = O.personal;
	omng_dir = dir; strip_schema = sch;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0; strip_compiles = 0;
	struct sb m = { 0 }, m2 = { 0 }, c = { 0 }, x = { 0 };
	/* consent OFF */
	int sse = O.slow_every; O.slow_every = 12;
	O.personal = 0; omng_reset(); omng_strips = 0;
	emit_omng(&m);
	long strips1 = omng_strips;
	emit_omng(&m2);                                      /* nothing changed: nothing is stripped again */
	long strips2 = omng_strips - strips1;
	{ /* the slow tier off — no text is kept (the next slow snapshot is a dark stretch away), so the next one strips again */
		O.slow_every = 0; omng_reset(); struct sb z = { 0 }, z2 = { 0 };
		long z0 = omng_strips; emit_omng(&z); int kept = 0; for (int i = 0; i < nomc; i++) if (omc[i].text) kept++;
		long z1 = omng_strips; emit_omng(&z2);
		st(z1 - z0 == 4 && omng_strips - z1 == 4 && !kept && z.s && z2.s && !strcmp(z.s, z2.s),
		   "omci-ng: with the slow tier off no document text is kept between slow snapshots (each strips anew, the same output)");
		free(z.s); free(z2.s); O.slow_every = 12;
	}
	/* consent ON */
	O.personal = 1; omng_reset();
	emit_omng(&c);
	int off_clean = m.s && !strstr(m.s, "ZZPWPERSONAL") && !strstr(m.s, "ZZPWSECRET"), on_all = c.s != NULL;
	for (int i = 1; i <= 4; i++) { char mk[20]; snprintf(mk, sizeof mk, "ZZPWPERSONAL%d", i); if (!c.s || !strstr(c.s, mk)) on_all = 0; }
	st(off_clean, "omci-ng consent OFF: no planted personal or secret value from any status document is stored (5 files, 5 markers)");
	st(on_all && strstr(c.s, " file(s), personal fields kept, secret fields removed by omng_strip --keep-personal (user consent) =====")
	   && strstr(c.s, "personal fields KEPT (user consent), secret fields removed by omng_strip --keep-personal;") && !strstr(c.s, "ZZPWSECRET1")
	   && strstr(c.s, "===== omci-ng future.json (tool unknown; raw, unknown to the schema, consent;") && strstr(c.s, "ZZPWPERSONAL5"),
	   "omci-ng consent ON: every schema document goes through the stripper with --keep-personal (4 markers kept, the secret gone); one unknown to the schema (future.json here) is collected raw");
	st(m.s && strstr(m.s, " file(s), personal fields stripped by omng_strip (no consent) =====")
	   && strstr(m.s, "===== omci-ng monitor.json (tool monitor; personal fields stripped by omng_strip, no consent; 64 bytes; 0 credential value(s) blanked) =====\n"
	                  "{\"schema\":\"omci-ng/1\",\"tool\":\"monitor\",\"monitor\":{\"tick\":4242}}\n"),
	   "omci-ng consent OFF: the stripper's output is what is stored (diagnostic kept; personal, secret and unknown keys gone), both headers name omng_strip");
	st(m.s && strstr(m.s, "== omci-ng future.json NOT COLLECTED: left out: unknown to the schema, no consent") && !strstr(m.s, "ZZPWPERSONAL5"),
	   "omci-ng consent OFF: a file with no tool mapping is never stripped and never stored");
	st(m.s && c.s && !strstr(m.s, "ZZPWPERSONAL6") && !strstr(c.s, "ZZPWPERSONAL6") && !strstr(c.s, "ZZPWPERSONAL7") && strstr(m.s, "5 file(s)")
	   && !strstr(m.s, "ZZPWTRACERING") && !strstr(c.s, "ZZPWTRACERING") && !strstr(m.s, "ZZPWTRACELOG") && !strstr(c.s, "ZZPWTRACELOG"),
	   "omci-ng: only *.json is collected (not a *.tmp write in progress, the internal `state` file, nor the recordings `trace` / `omci.log`)");
	st(omng_skip("mib.json") && omng_skip("agent.json") && omng_skip("drops.json") && !omng_skip("live_slow.json") &&
	   !omng_skip("monitor.json"),
	   "omci-ng: mib.json is left to emit_mib, agent.json and drops.json to the pack (OMNG_SKIP), and nothing else is skipped");
	st(omng_tool("live_now.json") && !strcmp(omng_tool("live_now.json"), "live") && omng_tool("live_inv.json") &&
	   !strcmp(omng_tool("live_inv.json"), "live_inv"),
	   "omci-ng: live_now.json / live_inv.json map to their schema tools");
	st(omng_tool("boot.json") && !strcmp(omng_tool("boot.json"), "boot") && !omng_skip("boot.json"),
	   "omci-ng: boot.json (the bring-up's steps) maps to its schema tool and is collected");
	st(omng_tool("agent.json") && !strcmp(omng_tool("agent.json"), "agent") && NELEM(OMNG_TOOL) <= OMNG_MAX_FILES,
	   "omci-ng: agent.json (the agent API's experiments) maps to its schema tool; every tool fits the cache");
	st(omng_tool("cred_change.json") && !strcmp(omng_tool("cred_change.json"), "cred_change") && !omng_skip("cred_change.json"),
	   "omci-ng: cred_change.json (did a credential change since the previous boot) maps to its schema tool and is collected");
	st(omng_tool("uboot_env.json") && !strcmp(omng_tool("uboot_env.json"), "uboot_env") && !omng_skip("uboot_env.json"),
	   "omci-ng: uboot_env.json (the boot loader settings' copies and writes) maps to its schema tool and is collected");
	st(strips1 == 4 && strips2 == 0 && m2.s && strstr(m2.s, "tick\":4242") && strip_compiles == 2,
	   "omci-ng: the stripper runs only for a file that changed (4, then 0); the schema is compiled once per consent mode (2 for the three passes)");
	{   /* a file replaced by rename (a new inode) is stripped again */
		O.personal = 0; omng_reset(); struct sb t = { 0 };
		emit_omng(&t); free(t.s); t.s = NULL; t.n = t.cap = 0;          /* the cache as a consent-off run left it */
		long s0 = omng_strips;
		snprintf(p, sizeof p, "%s/monitor.json", dir); snprintf(tmp, sizeof tmp, "%.690s.tmp", p);
		st_put(tmp, "{\"schema\":\"omci-ng/1\",\"tool\":\"monitor\",\"monitor\":{\"tick\":4343,\"olt_vendor\":\"ZZPWPERSONAL1\"}}\n");
		rename(tmp, p);
		emit_omng(&t);
		st(omng_strips - s0 == 1 && t.s && strstr(t.s, "\"monitor\":{\"tick\":4343}}\n"),
		   "omci-ng: a document replaced by rename is stripped again (and only it)");
		free(t.s);
	}
	{   /* a schema file replaced (new inode / mtime) is compiled again and its rule applies; none at all = every document refused */
		struct sb e = { 0 }, f = { 0 };
		long k0 = strip_compiles;
		snprintf(tmp, sizeof tmp, "%s/schema.json.new", td);
		{ struct sb ns = { 0 }; sb_puts(&ns, SCH); char *q = strstr(ns.s, "\"tick\": \"int|diagnostic\""); if (q) memcpy(q + 1, "tock", 4);
		  write_file(tmp, ns.s, ns.n); free(ns.s); }
		rename(tmp, sch);
		snprintf(p, sizeof p, "%s/monitor.json", dir);
		st_put(p, "{\"schema\":\"omci-ng/1\",\"tool\":\"monitor\",\"monitor\":{\"tick\":1,\"tock\":2}}\n");
		omng_reset(); emit_omng(&e);
		st(e.s && strstr(e.s, "\"monitor\":{\"tock\":2}}\n") && strip_compiles == k0 + 1,
		   "omci-ng: a schema file replaced (a new inode / mtime) is compiled again and its rule applies");
		unlink(sch); omng_reset();
		emit_omng(&f);
		st(f.s && strstr(f.s, "== omci-ng monitor.json NOT COLLECTED: the stripper refused it (exit 2) — only the stripper's output is ever stored")
		   && strip_compiles == k0 + 1 && !strstr(f.s, "ZZPWPERSONAL"),
		   "omci-ng: no schema file -> every document is the refusal note, nothing compiled, nothing raw");
		st_put(sch, SCH);
		free(e.s); free(f.s);
	}
	{   /* a document over its cap; a stop in a tick */
		struct sb g = { 0 }, h = { 0 };
		struct sb big = { 0 }; sb_puts(&big, "{\"schema\":\"omci-ng/1\",\"tool\":\"monitor\",\"monitor\":{\"tick\":1,\"big\":[");
		for (int i = 0; i < 14000; i++) sb_printf(&big, "%s123456", i ? "," : "");
		sb_puts(&big, "]}}\n");
		snprintf(p, sizeof p, "%s/monitor.json", dir); write_file(p, big.s, big.n); free(big.s);
		omng_reset(); emit_omng(&g);
		st(g.s && strstr(g.s, "== omci-ng monitor.json NOT COLLECTED: the stripper printed more than 65536 bytes"),
		   "omci-ng: the stripper's output over the document's cap is a note (in process since: nothing is killed)");
		omng_reset(); stop_flag = 1; stop_phase = 0;
		emit_omng(&h);
		stop_flag = 0;
		st(h.s && strstr(h.s, "== omci-ng monitor.json NOT COLLECTED: the stripper not run: the logger is stopping"),
		   "omci-ng: a stop in a tick cuts the stripper where it cut a child");
		free(g.s); free(h.s);
		snprintf(p, sizeof p, "%s/monitor.json", dir); st_put(p, files[0][1]);
	}
	{   /* pon_watch's side for an output the library never gives: a stand-in stripper (test builds only) */
		struct sb y = { 0 };
		O.personal = 0; omng_reset(); strip_hook = st_hook_bad;
		emit_omng(&y);
		strip_hook = NULL;
		st(y.s && strstr(y.s, "== omci-ng sfp_i2c.json NOT COLLECTED: the stripper refused it (exit 2)") && !strstr(y.s, "ZZPWPERSONAL"),
		   "omci-ng consent OFF: a stripper that prints the raw file and refuses -> a one-line note, nothing of its output");
		st(y.s && strstr(y.s, "== omci-ng ngd.json NOT COLLECTED: the stripper printed something that is not one JSON object line"),
		   "omci-ng consent OFF: an output that is not one JSON object line -> a note");
		free(y.s);
	}
	{
		snprintf(p, sizeof p, "%s/mib.json", dir); st_put(p, "{\"schema\":\"omci-ng/1\",\"tool\":\"mib\",\"mib\":{\"n\":7,\"who\":\"ZZPWPERSONAL9\"}}\n");
		struct stat ms; stat(p, &ms);
		struct sb t = { 0 }; char why[200] = ""; long bl = 0;
		O.personal = 0;
		int rc = mib_doc_strip(p, ms.st_size, &t, why, sizeof why, &bl);
		st(!rc && t.s && strstr(t.s, "(tool mib; only the values classed diagnostic kept by omng_strip, no consent;")
		   && strstr(t.s, "\"mib\":{\"n\":7}}\n") && !strstr(t.s, "ZZPWPERSONAL9"),
		   "omci-ng: mib.json (tool mib) goes through the same stripper into mib.log's section, its header naming it");
		free(t.s); unlink(p);
	}
	omng_dir = "/nonexistent/omci-ng";
	emit_omng(&x);
	st(x.s && strstr(x.s, "== omci-ng /nonexistent/omci-ng: No such file or directory"), "omci-ng: an absent directory is one line (omci-utils-ng not running)");
	omng_dir = dir;
	/* wiring: a SLOW snapshot carries the section, a core-only one does not */
	{
		O.personal = 0; omng_reset();
		int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every; O.dmesg = O.logread = O.proc = 0; O.slow_every = 12;
		struct plan pl = { 0 }; char s0[600], s1[600];
		snprintf(s0, sizeof s0, "%s/0000.txt", td); snprintf(s1, sizeof s1, "%s/0001.txt", td);
		snapshot(&pl, 0, s0); snapshot(&pl, 1, s1);
		char *a = st_slurp(s0), *b = st_slurp(s1);
		st(strstr(a, "===== omci-ng monitor.json (tool monitor; personal fields stripped") && !strstr(a, "ZZPWPERSONAL") && !strstr(b, "omci-ng"),
		   "omci-ng: the section is in every SLOW snapshot (tick 0) and in no core-only one (tick 1)");
		free(a); free(b);
		O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se;
	}
	omng_dir = sod; strip_schema = ssch; O.personal = sper; O.slow_every = sse;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0; omng_reset();
	free(m.s); free(c.s); free(m2.s); free(x.s);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_g1b_fix(void)
{
	static const char env[] = "omci_loid=ZQ LOIDBETA72\nonu_loid=ZQLOIDQ88\nomci_lpwd=ZQ\"LPW12\nonu_loid_password=ZQ\\LPW34\n"
		"ploam_password=ZQPW123456\nonu_ploam=ZQLOIDHEX0123456\nnSerial=ZQTC1A2B3C4D\n";
	/* the hexes: the serial's TEXT (ZQTC1A2B3C4D), the PLOAM password's, the 16-byte LOID's — and an ordinary image hash */
	static const char HSER[] = "5a515443314132423343344400000000", HPW[] = "5a5150573132333435360000", HLOID[] = "5a514c4f494448455830313233343536",
		HOK[] = "00112233445566778899aabbccddeeff";
	char tmpl[] = "/tmp/pon_watch_g1b_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "identity: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char lib[700]; snprintf(lib, sizeof lib, "%s/library.json", td);
	st_put(lib, "{\"v\":1,\"devices\":[{\"name\":\"zq_model_a\",\"label\":\"ZQ Inst Label\","     /* (bare, as omcid writes it) */
	            "\"oem\":\"ZQOEMTXT\",\"installed\":true},{\"name\":\"zq_model_b\",\"label\":\"Shipped Label\",\"oem\":\"Shipped Maker\","
	            "\"installed\":false}]}\n");
	const char *sod = omng_dir; int sper = O.personal;
	omng_dir = td;
	struct sb uci = { 0 };
	sb_printf(&uci, "gpon.onu=onu\ngpon.onu.persona='u_zqf'\ngpon.u_zqf=profile\ngpon.u_zqf.label='Bob'\ngpon.u_zqf.base='zq_model_a'\n"
	          "gpon.u_zqf.cell='256.4=2' '7.0.5=ZQ\\x20LOIDBETA72' '7.1.5=\\x5aQLOIDQ88' '7.0.6=%s' '7.1.6=%s'\n"
	          "gpon.u_a=profile\ngpon.u_a.base='auto'\ngpon.u_id=profile\ngpon.u_id.base='zq_model_c'\n"
	          "gpon.onu.omcc_version='ZQREFUSED9'\ngpon.onu.ip_hosts='3'\ngpon.onu.uni_type='veip'\n", HSER, HOK);
	struct sb doc = { 0 };
	sb_printf(&doc, "{\"persona\":{\"cells\":[{\"id\":\"a\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"ZQ\\\\x20LOIDBETA72\"}},"
	          "{\"id\":\"b\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"ZQ\\\"LPW12\"}},"
	          "{\"id\":\"c\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"ZQ\\\\x5cLPW34\"}},"
	          "{\"id\":\"d\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"\\\\x5aQLOIDQ88\"}},"
	          "{\"id\":\"e\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\",\"hex\":\"%s\"}},"
	          "{\"id\":\"f\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\"}},"
	          "{\"id\":\"g\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\"}},"
	          "{\"id\":\"h\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\",\"hex\":\"%s\"}}]}}", HSER, HSER, HPW, HLOID, HOK, HOK);
	static const char txt[] = "omcid: gpon.u_zqf.cell 7.0.5=ZQ\\x20LOIDBETA72 refused; {\"v\":\"ZQ\\\"LPW12\"} ZQ\\x5cLPW34 "
		"\\x5aQLOIDQ88; onu_id=3 u_zqf u_a u_id\n";
	static const char *const secrets[] = { "LOIDBETA72", "LPW12", "LPW34", "QLOIDQ88", "ZQREFUSED9", "5a51544331", "5a51505731", "5a514c4f49" };
	for (int mode = 0; mode < 2; mode++) {
		struct sb k = { 0 }, j = { 0 }, x = { 0 };
		O.personal = mode; pd_reset();
		cred_learn_kv(env); cred_learn_kv(uci.s);
		cred_kv_filter(&k, uci.s); pd_mask(&k);
		json_blank_x(doc.s, doc.n, &j, NULL, HEXOK_VALUE | HEXOK_DIAG | (mode ? HEXOK_PERSONAL : 0)); pd_mask(&j);
		sb_puts(&x, txt); pd_mask(&x);
		int leak = 0;
		for (size_t q = 0; q < NELEM(secrets); q++) if (strcasestr(k.s, secrets[q]) || strcasestr(j.s, secrets[q]) || strcasestr(x.s, secrets[q])) leak++;
		char want[200];
		snprintf(want, sizeof want, "'256.4=2' '<blanked>' '<blanked>' '<blanked>' '7.1.6=%s'\n", HOK);
		int f1 = !leak && strstr(k.s, want) && strstr(j.s, "{\"id\":\"a\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\"}}")
		         && strstr(j.s, "{\"id\":\"b\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\"}}")
		         && strstr(j.s, "{\"id\":\"c\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\"}}")
		         && strstr(j.s, "{\"id\":\"d\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\"}}")
		         && strstr(x.s, "cell 7.0.5=<credential> refused; {\"v\":\"<credential>\"} <credential> <credential>;");
		st(f1, mode ? "spelled credentials, consent ON: a credential spelled in the identity grammar (\\x20, \\x5c, an escaped letter) or with a JSON "
		              "escape (a quote) is blanked in BUILD.txt's item, a document's value and any text — known by its bytes"
		            : "spelled credentials, consent OFF: the same");
		if (!mode) {    /* a long text dense with backslashes (an export of quotes): decoded in bounded windows, the spelled LOID found
		                   at every offset of the text, and at each one around the first window's end (SPELL_MAXW: it starts at the
		                   first backslash, offset 0) — with no backslash after it, only the overlap finds one cut there */
			int wok = 1;
			for (size_t it = 0, nc = 3 * SPELL_MAXW / 2 / 37; it < nc + 28 && wok; it++) {
				size_t reps = it < nc ? it * 37 : SPELL_MAXW / 2 - 24 + (it - nc);     /* the coarse sweep, then the band */
				struct sb d = { 0 };
				for (size_t q = 0; q < reps; q++) sb_puts(&d, "\\\"");
				sb_puts(&d, "ZQ\\u0020LOIDBETA72");                  /* (a spelling no configuration line holds: learned nowhere) */
				for (size_t q = 0; q < 1000; q++) sb_puts(&d, "zz");
				pd_mask(&d);
				wok = d.s && !strcasestr(d.s, "LOIDBETA72") && strstr(d.s, "<credential>");
				if (!wok) printf("    the spelled LOID after %zu quotes stayed\n", reps);
				free(d.s);
			}
			st(wok, "spelled credentials, a long text: a text dense with backslashes is decoded in windows of SPELL_MAXW overlapping by SPELL_WIN "
			        "(the views stay small) and a spelled credential at any offset around a window's end is masked");
		}
		snprintf(want, sizeof want, "{\"id\":\"h\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\",\"hex\":\"%s\"}}", HOK, HOK);
		int f2 = !leak && strstr(j.s, "{\"id\":\"e\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\",\"hex\":\"<blanked>\"}}")
		         && strstr(j.s, "{\"id\":\"f\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\"}}")
		         && strstr(j.s, "{\"id\":\"g\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"<blanked>\"}}") && strstr(j.s, want);
		st(f2, mode ? "credential hex, consent ON: a kept-class value holding the hex of the serial's text, of the PLOAM password or of a 16-byte "
		              "LOID is blanked (no exemption skips the credential check); an image hash of nobody's bytes is kept"
		            : "credential hex, consent OFF: the same");
		int f3 = strstr(k.s, "gpon.onu.omcc_version=<refused>\n") && strstr(k.s, "gpon.onu.ip_hosts='3'\n") && strstr(k.s, "gpon.onu.uni_type='veip'\n")
		         && strstr(k.s, mode ? "gpon.u_id.base='<refused>'\n" : "gpon.<profile.name>.base='<refused>'\n")
		         && strstr(k.s, mode ? "gpon.u_zqf.base='zq_model_a'\n" : "gpon.<profile.name>.base='zq_model_a'\n");
		st(f3, mode ? "refused values, consent ON: a value THE validator refuses is <refused> (omcc_version, a base the library omcid loaded has "
		              "not), never quoted; a valid one is kept"
		            : "refused values, consent OFF: the same");
		int nm = mode ? strstr(k.s, "gpon.u_zqf.label='Bob'\n") && strstr(k.s, "gpon.u_a=profile\n") && strstr(x.s, "onu_id=3 u_zqf u_a u_id\n")
		              : strstr(k.s, "gpon.onu.persona='<profile.name>'\n") && strstr(k.s, "gpon.<profile.name>.label='<profile.label>'\n")
		                && !strstr(k.s, "u_a") && !strstr(k.s, "Bob") && strstr(x.s, "onu_id=3 <profile.name> <profile.name> <profile.name>\n");
		st(nm, mode ? "profile names, consent ON: a 1-letter custom profile name and a 3-byte label as read"
		            : "profile names, consent OFF: a custom profile's name (u_a: 3 bytes) and label (Bob: 3) by position in BUILD.txt, the names "
		              "as whole tokens in any text — u_id leaves onu_id alone");
		if (!f1 || !f2 || !f3 || !nm) printf("    got: %s    %s\n    %s", k.s, j.s, x.s);
		free(k.s); free(j.s); free(x.s);
	}
	{
		for (int mode = 0; mode < 2; mode++) {
			struct sb k = { 0 };
			O.personal = mode; pd_reset(); cred_learn_kv(env);
			cred_kv_filter(&k, uci.s);
			char want[200];
			snprintf(want, sizeof want, "'256.4=2' '<blanked>' '<blanked>' '<blanked>' '7.1.6=%s'\n", HOK);
			int ok = k.s && strstr(k.s, want) && !strcasestr(k.s, "LOIDBETA72") && !strcasestr(k.s, "QLOIDQ88") &&
			         (mode ? strstr(k.s, "gpon.u_a=profile\n") && strstr(k.s, "gpon.u_zqf.label='Bob'\n")
			               : strstr(k.s, "gpon.<profile.name>.label='<profile.label>'\n") && !strstr(k.s, "u_a") && !strstr(k.s, "u_zqf")
			                 && !strstr(k.s, "Bob"));
			st(ok, mode ? "profile lines by position, consent ON: a custom profile's line blanks a spelled credential and the serial's hex per item "
			              "before any learning; names and label as read"
			            : "profile lines by position, consent OFF: the same, and the names (any length) and the label by their place alone");
			if (!ok) printf("    got: %s", k.s ? k.s : "(null)\n");
			free(k.s);
		}
	}
	{   /* the persona devices: no library.json — none known, a device name THE validator cannot take */
		struct sb k = { 0 };
		O.personal = 1; omng_dir = "/nonexistent/omci-ng";
		cred_kv_filter(&k, "gpon.onu.persona='zq_model_a'\n");
		st(k.s && strstr(k.s, "gpon.onu.persona=<unjudged>\n") && !strstr(k.s, "zq_model_a"), "no library.json -> no device "
		   "name known: a device name in gpon.onu.persona could not be checked — <unjudged>, never <refused>, never quoted");
		free(k.s); omng_dir = td;
		struct sb l = { 0 };
		cred_kv_filter(&l, "gpon.onu.persona='zq_model_a'\n");
		st(l.s && strstr(l.s, "gpon.onu.persona='zq_model_a'\n"), "refused values: with the library omcid loaded (library.json) its device name is taken");
		free(l.s);
		for (int mode = 0; mode < 2; mode++) {          /* an installed model's label, which omcid's start lines print */
			struct sb x = { 0 };
			O.personal = mode; pd_reset(); persona_devices_learn();
			sb_puts(&x, "[omcid] The device persona is ZQ Inst Label, chosen in the settings; Shipped Label answers\n"); pd_mask(&x);
			int ok = x.s && (mode ? strstr(x.s, "ZQ Inst Label") != NULL : !strstr(x.s, "ZQ Inst") && strstr(x.s, "persona is <model.label>,"))
			         && strstr(x.s, "Shipped Label answers");
			st(ok, mode ? "installed model, consent ON: its label in omcid's line as read"
			            : "installed model, consent OFF: an installed model's label (library.json: installed true) is masked in omcid's "
			              "line (<model.label>); a shipped model's label stays");
			if (!ok) printf("    got: %s", x.s ? x.s : "(null)\n");
			free(x.s);
		}
	}
	{   /* an INSTALLED model's own texts: the schema's class `authored`, read by THE stripper by the document's own member
	       (persona.base.local, a library entry's installed): personal without consent; the family's and the module's words under
	       an installed model, and a shipped model's texts, kept */
		char sch[700]; snprintf(sch, sizeof sch, "%s/schema_auth.json", td);
		st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"bare\": [\"library\"], \"tools\": {"
		            "\"persona\": {\"__installed__\": \"base.local\", \"oem\": \"str?|authored\", \"base\": {\"local\": \"bool|diagnostic\"},"
		            " \"cells\": [\"list\", {\"id\": \"str|diagnostic\", \"model\": {\"class\": \"str|diagnostic\", \"value\": \"str?|own\","
		            " \"source\": \"str|diagnostic\", \"words\": \"str?|authored\", \"inferred\": \"str?|authored\"}}, null]},"
		            " \"library\": {\"devices\": [\"list\", {\"__installed__\": \"installed\", \"name\": \"str|diagnostic\", \"oem\": \"str?|authored\","
		            " \"installed\": \"bool|diagnostic\", \"operators\": [\"list\", \"str|authored\", null]}, null]}}}\n");
		static const char pdl[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"persona\":{\"oem\":\"ZQ Maker jane@example.org\",\"base\":{\"local\":true},"
			"\"cells\":[{\"id\":\"x\",\"model\":{\"class\":\"diagnostic\",\"value\":\"1\",\"source\":\"model\",\"words\":\"ZQWORDS jane\",\"inferred\":\"ZQINF\"}},"
			"{\"id\":\"y\",\"model\":{\"class\":\"diagnostic\",\"value\":\"1\",\"source\":\"family\",\"words\":\"ZQFAMWORDS\"}},"
			"{\"id\":\"z\",\"model\":{\"class\":\"diagnostic\",\"value\":\"1\",\"source\":\"module\",\"words\":\"ZQMODWORDS\"}}]}}\n";
		static const char pds[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"persona\":{\"oem\":\"ZQ Maker jane@example.org\",\"base\":{\"local\":false},"
			"\"cells\":[{\"id\":\"x\",\"model\":{\"class\":\"diagnostic\",\"value\":\"1\",\"source\":\"model\",\"words\":\"ZQWORDS jane\",\"inferred\":\"ZQINF\"}}]}}\n";
		static const char ld[] = "{\"devices\":[{\"name\":\"x_a\",\"oem\":\"ZQOEMTXT\",\"installed\":true,\"operators\":[\"ZQOPERATOR\"]},"
			"{\"name\":\"fgw6\",\"oem\":\"Shipped Maker\",\"installed\":false,\"operators\":[\"MEO\"]}]}\n";
		const char *ssch = strip_schema; strip_schema = sch;
		for (int mode = 0; mode < 2; mode++) {
			struct sb a = { 0 }, b = { 0 }, c = { 0 }; char why[160];
			O.personal = mode; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
			int r = strip_doc("persona", pdl, strlen(pdl), &a, 65536, why, sizeof why) | strip_doc("persona", pds, strlen(pds), &b, 65536, why, sizeof why)
			        | strip_doc("library", ld, strlen(ld), &c, 65536, why, sizeof why);
			const char *as = a.s ? a.s : "", *bs = b.s ? b.s : "", *cs = c.s ? c.s : "";
			int ok = !r && (mode ? strstr(as, "ZQWORDS") && strstr(as, "ZQINF") && strstr(as, "jane@example.org") && strstr(cs, "ZQOEMTXT")
			                       && strstr(cs, "ZQOPERATOR")
			                     : !strstr(as, "ZQWORDS") && !strstr(as, "ZQINF") && !strstr(as, "jane@") && strstr(as, "ZQFAMWORDS")
			                       && strstr(as, "ZQMODWORDS") && strstr(bs, "ZQWORDS") && strstr(bs, "jane@example.org") && !strstr(cs, "ZQOEMTXT")
			                       && !strstr(cs, "ZQOPERATOR") && strstr(cs, "Shipped Maker") && strstr(cs, "\"MEO\""));
			st(ok, mode ? "installed model, consent ON: its own texts (oem, words, inferred, operators) kept"
			            : "installed model, consent OFF: an installed model document's own texts go (persona.json of a local base: oem, "
			              "a model half's words / inferred; library.json's installed entry: oem, operators) — the stripper by the schema's "
			              "class `authored`; the family's and the module's words under it, and a shipped model's texts, stay");
			if (!ok) printf("    got (rc %d): %s    %s    %s", r, as, bs, cs);
			free(a.s); free(b.s); free(c.s);
		}
		strip_schema = ssch; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	}
	omng_dir = sod; O.personal = sper; pd_reset();
	free(uci.s); free(doc.s);
	char rm[800]; snprintf(rm, sizeof rm, "rm -rf '%s'", td); if (system(rm)) { /* best effort */ }
}
static void st_reattack(void)
{
	char tmpl[] = "/tmp/pon_watch_reattack.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "re-attack: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char envf[600], cmd[700];
	snprintf(envf, sizeof envf, "%s/env.txt", td);
	st_put(envf, "nSerial=ZQTC1A2B3C4D\nomci_loid=ZQ LOIDBETA72\nomci_lpwd=1234567890\nploam_password=ZQPW123456\nonu_loid=Default\n");
	snprintf(cmd, sizeof cmd, "cat '%s'", envf);
	const char *scmd = cred_learn_cmd, *sod = omng_dir; int sper = O.personal;
	cred_learn_cmd = cmd; omng_dir = td;
	for (int mode = 0; mode < 2; mode++) {
		/* P1: nothing learned in this process — the first test reads the credentials itself (report_learn_need) */
		O.personal = mode; pd_reset(); report_learned = 0;
		struct sb x = { 0 }, j = { 0 };
		sb_puts(&x, "export: to ZQ\\x20LOIDBETA72 and ZQ LOIDBETA72 end\n");
		pd_mask(&x);
		int p1 = x.s && !strstr(x.s, "LOIDBETA72") && strstr(x.s, "to <credential> and <credential> end");
		st(p1, mode ? "re-attack P1 consent ON: a report written with nothing learned (as --pack-only) reads the credentials first: "
		              "the LOID, spelled and as it is, masked"
		            : "re-attack P1 consent OFF: the same");
		if (!p1) printf("    got: %s", x.s ? x.s : "(null)\n");
		/* P2: an ordinary-number credential in every JSON string (as a whole token, its exact bytes), a word of the module's kept */
		O.personal = mode; pd_reset(); report_learned = 0;
		static const char doc[] = "{\"changes\":[{\"field\":\"sw_product_0\",\"from\":\"\",\"to\":\"1234567890\"}],"
			"\"why\":\"pw 1234567890 loid\",\"n\":\"12345678901\",\"note\":\"ZQ\\u0020LOIDBETA72\",\"w\":\"the default route\","
			"\"v\":\"Default\"}";
		json_blank(doc, sizeof doc - 1, &j, NULL);
		int p2 = j.s && strstr(j.s, "\"to\":\"<blanked>\"") && strstr(j.s, "\"why\":\"<blanked>\"") && strstr(j.s, "\"note\":\"<blanked>\"")
		         && strstr(j.s, "\"n\":\"12345678901\"") && strstr(j.s, "\"w\":\"the default route\"") && strstr(j.s, "\"v\":\"<blanked>\"");
		st(p2, mode ? "re-attack P2 consent ON: a learned credential of ordinary text's shape (1234567890) in ANY string of a document "
		              "— an export's `to`, an agent's `why` — as a whole token of its exact bytes blanks it, in any spelling (a `note`'s "
		              "\\u0020); a longer number holding it, and a learned `Default`'s word \"default\" in a module's text, stay"
		            : "re-attack P2 consent OFF: the same");
		if (!p2) printf("    got: %s\n", j.s ? j.s : "(null)");
		free(x.s); free(j.s);
		/* P2: every value of the configuration, whatever its option */
		struct sb k = { 0 };
		O.personal = mode; pd_reset(); report_learned = 0;
		cred_kv_filter(&k, "gpon.onu.ont_version='1234567890'\ngpon.onu.mib_file='zq_1234567890.ini'\ngpon.onu.equipment_id='ZQ\\x20LOIDBETA72'\n"
		               "gpon.onu.uni_type='veip'\nbootcmd=run zq 5a 51 50 57 31 32 33 34 35 36\n");
		int p2b = k.s && strstr(k.s, "gpon.onu.ont_version=<blanked>\n") && strstr(k.s, "gpon.onu.mib_file=<blanked>\n")
		          && strstr(k.s, "gpon.onu.equipment_id=<blanked>\n") && strstr(k.s, "gpon.onu.uni_type='veip'\n") && strstr(k.s, "bootcmd=<blanked>\n");
		st(p2b, mode ? "re-attack P2 consent ON: a value the owner configured holding a learned credential in any spelling — an ordinary "
		               "number in gpon.onu.ont_version, inside a file name, \\x20-spelled in equipment_id, the PLOAM password in spaced hex "
		               "in an env variable — is <blanked> whatever its option; another value stays"
		             : "re-attack P2 consent OFF: the same");
		if (!p2b) printf("    got: %s", k.s ? k.s : "(null)\n");
		free(k.s);
		/* (c): the PLOAM password (configured as text) in its hex spellings, in a document member and in any text */
		O.personal = mode; pd_reset(); report_learned = 0;
		static const char hd[] = "{\"a\":\"pw 5a 51 50 57 31 32 33 34 35 36 end\",\"b\":\"pw 0x5a 0x51 0x50 0x57 0x31 0x32 0x33 0x34 0x35 0x36\","
			"\"c\":\"pw 5a:51:50:57:31:32:33:34:35:36\",\"d\":\"de ad be ef 00 11\",\"e\":\"pw\\n5a 51 50 57 31 32 33 34 35 36\"}";
		struct sb h = { 0 }, y = { 0 };
		json_blank(hd, sizeof hd - 1, &h, NULL);
		sb_puts(&y, "log: pw 5a-51-50-57-31-32-33-34-35-36 seen; 41 42 43 44 kept\n"); pd_mask(&y);
		int pc = h.s && strstr(h.s, "\"a\":\"<blanked>\"") && strstr(h.s, "\"b\":\"<blanked>\"") && strstr(h.s, "\"c\":\"<blanked>\"")
		         && strstr(h.s, "\"d\":\"de ad be ef 00 11\"") && strstr(h.s, "\"e\":\"<blanked>\"") && y.s && strstr(y.s, "log: pw <credential> seen; 41 42 43 44 kept\n");
		st(pc, mode ? "re-attack (c) consent ON: a credential in hex pairs apart by one blank, colon or dash, each maybe 0x-prefixed (the "
		              "boot loader's stored form), is blanked in a document member (after a JSON escape too) and masked in any text; other hex pairs stay"
		            : "re-attack (c) consent OFF: the same");
		if (!pc) printf("    got: %s / %s", h.s ? h.s : "(null)", y.s ? y.s : "(null)\n");
		free(h.s); free(y.s);
	}
	{   /* (a) a custom profile's name by position, learned or not (an old name in today's log), consent OFF; another u_ word kept */
		O.personal = 0; pd_reset(); report_learned = 1;
		struct sb x = { 0 };
		sb_puts(&x, "omcid: there is no custom profile u_oldzq: the identity chooses the model; gpon.onu.persona 'u_oldzq': none; "
		            "gpon.u_gone.base is bad; \"persona\":\"u_jsonzq\"; a draft names u_drzq already; menu_zq u_boot x_u_zq\n");
		pd_mask(&x);
		int pa = x.s && !strstr(x.s, "oldzq") && !strstr(x.s, "u_gone") && !strstr(x.s, "jsonzq") && !strstr(x.s, "drzq")
		         && strstr(x.s, "menu_zq u_boot x_u_zq\n") && strstr(x.s, "no custom profile <profile.name>:");
		st(pa, "re-attack (a) consent OFF: a custom profile's name where our programs print one (after `custom profile`, `persona`, "
		       "`names`, in `gpon.u_NAME.`) is <profile.name> whether or not the configuration still has it; another u_ word stays");
		if (!pa) printf("    got: %s", x.s ? x.s : "(null)\n");
		free(x.s);
	}
	cred_learn_cmd = scmd; omng_dir = sod; O.personal = sper; pd_reset(); report_learned = 1;
	char rm[700]; snprintf(rm, sizeof rm, "rm -rf '%s'", td); if (system(rm)) { /* best effort */ }
}
static void st_identity_docs(void)
{
	char tmpl[] = "/tmp/pon_watch_ident_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "identity documents: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char dir[600], sch[600], pp[700], po[700];
	snprintf(dir, sizeof dir, "%s/omci-ng", td); mkdir(dir, 0755);
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	snprintf(pp, sizeof pp, "%s/persona.json", dir); snprintf(po, sizeof po, "%s/owner.json", dir);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {"
	            "\"persona\": {\"cells\": [\"list\", {\"id\": \"str|diagnostic\", \"in_force\": {\"class\": \"str|diagnostic\","
	            " \"value\": \"str?|own\", \"hex\": \"str?|own\"}}, null], \"note\": \"str|diagnostic\", \"pad\": \"str|diagnostic\","
	            " \"probe\": {\"value\": \"str|diagnostic\"}},"
	            " \"owner\": {\"changes\": [\"list\", {\"uci\": \"str|diagnostic\", \"class\": \"str|diagnostic\", \"value\": \"str?|own\"},"
	            " null], \"changes_n\": \"int|diagnostic\"}}}\n");
	static const char H32[] = "00112233445566778899aabbccddeeff", H40[] = "53594e2d4f4e542d303132333435363738394142";
	struct sb pd = { 0 };
	sb_printf(&pd, "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"persona\":{\"cells\":["
	               "{\"id\":\"sw_hash_0\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\",\"hex\":\"%s\"}},"
	               "{\"id\":\"equipment_id\",\"in_force\":{\"class\":\"personal\",\"value\":\"ZQIDEQUIP7\",\"hex\":\"%s\"}}],"
	               "\"note\":\"%s\",\"probe\":{\"value\":\"%s\"}}}\n", H32, H32, H40, H32, H32);
	st_put(pp, pd.s);
	st_put(po, "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"owner\":{\"changes\":["
	           "{\"uci\":\"gpon.u_zqown.cell\",\"class\":\"diagnostic\",\"value\":\"7.0.6=00112233445566778899aabbccddeeff\"},"
	           "{\"uci\":\"gpon.onu.equipment_id\",\"class\":\"personal\",\"value\":\"ZQIDEQUIP7\"}],\"changes_n\":2}}\n");
	const char *sod = omng_dir, *ssch = strip_schema; int sper = O.personal;
	omng_dir = dir; strip_schema = sch;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	st(omng_tool("persona.json") && !strcmp(omng_tool("persona.json"), "persona") && omng_tool("owner.json") &&
	   !strcmp(omng_tool("owner.json"), "owner") && !omng_skip("owner.json") && omng_cap("persona.json") == PERSONA_MAX_BYTES &&
	   omng_cap("owner.json") == OWNER_MAX_BYTES && PERSONA_MAX_BYTES == 98304 && OWNER_MAX_BYTES == 65536,
	   "identity documents: persona.json and owner.json map to their schema tools, are collected, and each has its document's bound "
	   "(98,304 and 65,536 bytes)");
	for (int mode = 0; mode < 2; mode++) {
		struct sb m = { 0 };
		O.personal = mode; omng_reset(); emit_omng(&m);
		const char *s = m.s ? m.s : "";
		char want[200];
		snprintf(want, sizeof want, "{\"id\":\"sw_hash_0\",\"in_force\":{\"class\":\"diagnostic\",\"value\":\"%s\",\"hex\":\"%s\"}}", H32, H32);
		int ok = strstr(s, want) && strstr(s, "\"value\":\"7.0.6=00112233445566778899aabbccddeeff\"") &&
		         strstr(s, "\"note\":\"<blanked>\"") && strstr(s, "\"probe\":{\"value\":\"<blanked>\"}") &&
		         strstr(s, "===== omci-ng owner.json (tool owner;") &&
		         (mode ? strstr(s, H40) && strstr(s, "\"value\":\"ZQIDEQUIP7\"")
		               : !strstr(s, "ZQIDEQUIP7") && !strstr(s, H40) && strstr(s, "{\"uci\":\"gpon.onu.equipment_id\",\"class\":\"personal\"}"));
		st(ok, mode ? "identity documents consent ON: a cells[] value and an owner.json value kept with their hex (a 32-hex image hash, "
		              "a 40-hex personal one: the class beside each is one the mode keeps); a 32-hex text or value with no class is blanked"
		            : "identity documents consent OFF: a diagnostic cells[] value and owner.json value keep their 32 hex digits; a personal "
		              "one goes, value and hex, its row kept; a 32-hex text or value with no class beside it is blanked");
		if (!ok) printf("    got: %s", s);
		free(m.s);
	}
	for (int over = 0; over < 2; over++) {
		static const char head[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"persona\":{\"pad\":\"", tail[] = "\"}}\n";
		size_t n = PERSONA_MAX_BYTES - (sizeof head - 1) - (sizeof tail - 1) + (size_t)over;
		struct sb b = { 0 };
		sb_puts(&b, head);
		for (size_t i = 0; i < n; i++) sb_add(&b, "z", 1);
		sb_puts(&b, tail);
		write_file(pp, b.s, b.n);
		O.personal = 1; omng_reset();
		struct sb m = { 0 };
		emit_omng(&m);
		char hdr[160], note[200];
		snprintf(hdr, sizeof hdr, "===== omci-ng persona.json (tool persona; personal fields KEPT (user consent), secret fields removed by "
		         "omng_strip --keep-personal; %zu bytes;", b.n);
		snprintf(note, sizeof note, "== omci-ng persona.json NOT COLLECTED: the stripper printed more than %d bytes — ", PERSONA_MAX_BYTES);
		int ok = m.s && (over ? strstr(m.s, note) && !strstr(m.s, "zzzzzzzzzz") : strstr(m.s, hdr) && b.n == PERSONA_MAX_BYTES);
		st(ok, over ? "identity documents: a persona.json one byte over its bound (98,305 bytes) is one NOT COLLECTED line"
		            : "identity documents: a persona.json of exactly its bound (98,304 bytes) is collected whole");
		if (!ok) printf("    got: %.300s\n", m.s ? m.s : "(null)");
		free(m.s); free(b.s);
	}
	omng_dir = sod; strip_schema = ssch; O.personal = sper;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0; omng_reset();
	free(pd.s);
	snprintf(pp, sizeof pp, "rm -rf '%s'", td); if (system(pp)) { /* best effort */ }
}
static void st_stall(void)
{
	char tmpl[] = "/tmp/pon_watch_stall_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "omcid-stall: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char dir[600], f[700], p[700];
	const char *save = omng_dir;
	snprintf(dir, sizeof dir, "%s/omci-ng", td); mkdir(dir, 0755);
	snprintf(f, sizeof f, "%s/omcid_stall.txt", dir);
	omng_dir = dir; stall_dev = 0; stall_ino = 0; stall_mt = -1;
	struct sb a = { 0 }; emit_omcid_stall(&a);
	st(a.n == 0, "omcid-stall: no capture, no line");
	FILE *w = fopen(f, "w"); if (w) { fputs("# omcid stall capture: ZZSTALLMARK\n-- thread 1 (omcid)\n", w); fclose(w); }
	struct sb b = { 0 }; emit_omcid_stall(&b);
	st(b.s && strstr(b.s, "===== omcid-stall: ") && strstr(b.s, "ZZSTALLMARK") && strstr(b.s, "-- thread 1 (omcid)"),
	   "omcid-stall: a capture is copied whole under its marker");
	struct sb c = { 0 }; emit_omcid_stall(&c);
	st(c.n == 0, "omcid-stall: the same capture is not copied again at the next slow tick");
	struct timespec ts[2] = { { 0, UTIME_NOW }, { 1, 0 } };
	utimensat(AT_FDCWD, f, ts, 0);
	struct sb d = { 0 }; emit_omcid_stall(&d);
	st(d.s && strstr(d.s, "ZZSTALLMARK"), "omcid-stall: a NEW capture (another mtime) is copied again");
	w = fopen(f, "w"); if (w) { for (int i = 0; i < STALL_MAX_BYTES / 64 + 2; i++) fputs("0123456789012345678901234567890123456789012345678901234567890123", w); fclose(w); }
	struct sb e = { 0 }; emit_omcid_stall(&e);
	st(e.s && strstr(e.s, "== omcid-stall NOT COLLECTED: ") && !strstr(e.s, "===== omcid-stall:"), "omcid-stall: an oversized capture is one NOT COLLECTED line");
	free(a.s); free(b.s); free(c.s); free(d.s); free(e.s);
	omng_dir = save; stall_dev = 0; stall_ino = 0; stall_mt = -1;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_otrace(void)
{
	char tmpl[] = "/tmp/pon_watch_otrace_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "omci-trace: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char fake[600], argl[600], mode[600], body[4000], p[700];
	snprintf(fake, sizeof fake, "%s/omci_trace", td); snprintf(argl, sizeof argl, "%s/argv.log", td);
	snprintf(mode, sizeof mode, "%s/mode", td);
	snprintf(body, sizeof body, "#!/bin/sh\necho \"$*\" >> '%s'\nm=$(cat '%s' 2>/dev/null)\ncase \"$m\" in\n"
	         "noring) echo 'omci_trace: BROKEN PROBE: cannot open /var/run/omci-ng/omci.log (-2): no OMCI recording (is omcid running?)' >&2; exit 2 ;;\n"
	         "noheader) echo 'something else ZZOTPERSONAL3' ;;\n"
	         "new) echo '# omci_trace: 1 record(s) shown, 3 written since the ring was created (it holds the last 1023), 0 skipped (being written or overwritten); recording ON'\n"
	         "     echo '#3 t=5s down OLT>ONU tci=0x8001 MIB reset request class 2 (ONU data) inst 0x0000' ;;\n"
	         "*) echo '# omci_trace: 3 record(s) shown, 42 written since the ring was created (it holds the last 1023), 0 skipped (being written or overwritten); recording ON'\n"
	         "   echo '#40 t=210s down OLT>ONU tci=0x8006 Set request class 131 (OLT-G) inst 0x0000 mask 0xc000'\n"
	         "   echo '      attr 2 Equipment id = \"ZZOTPERSONAL1\"'\n"
	         "   echo '#41 t=211s up ONU>OLT tci=0x8006 Set response class 131 (OLT-G) inst 0x0000 result 0 (success) SYNT5A6B7C19'\n"
	         "   echo '      attr 9 note password=SECRETPW3'\n"
	         "   echo 'a line of no known shape ZZOTPERSONAL2'\n"
	         "   echo '#42 t=212s up ONU>OLT tci=0x8007 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x2000 [redacted]'\n"
	         "   echo '#43 t=213s down OLT>ONU tci=0x8008 Create request class 47 (MAC bridge port configuration data) inst 0x0101 mask 0x3000'\n"
	         "   echo '      attr 3 TP type = 11'\n"
	         "   echo '      attr 4 TP pointer = 0x0101'\n"
	         "   echo '#44 t=214s down OLT>ONU tci=0x8009 Set request class 65001 inst 0x0000 mask 0x8000'\n"
	         "   echo '      attr 1 Vendor thing = \"ZZOTPERSONAL4\"'\n"
	         "   echo '#45 t=215s up ONU>OLT tci=0x800a Get response class 7 (Software image) inst 0x0000 result 0 (success) mask 0x4000'\n"
	         "   echo '      attr 2 Is committed = 1' ;;\n"
	         "esac\n", argl, mode);
	st_put(fake, body); chmod(fake, 0755);
	const char *save_path = ot_path; int save_personal = O.personal;
	ot_path = fake; ot_have_since = 0; ot_since = 0;
	struct sb m1 = { 0 }, m2 = { 0 }, m3 = { 0 }, c1 = { 0 }, n1 = { 0 }, n2 = { 0 }, n3 = { 0 };
	O.personal = 0; st_put(mode, "normal\n");
	emit_omci_trace(&m1);
	st(m1.s && strstr(m1.s, "===== omci-trace: ") && strstr(m1.s, " --mask --last " PW_STR(OT_LAST) " (the service structure")
	   && strstr(m1.s, "\n#40 t=210s down OLT>ONU") && strstr(m1.s, "\n#42 t=212s up ONU>OLT") && strstr(m1.s, "# omci_trace: 3 record(s) shown"),
	   "omci-trace consent OFF: the first read is --mask --last " PW_STR(OT_LAST) "; the first line and every message header line are kept");
	st(m1.s && strstr(m1.s, "\n      attr 3 TP type = 11\n      attr 4 TP pointer = 0x0101\n"),
	   "omci-trace consent OFF: a structural attribute survives (ME 47 TP type / pointer — keep structure)");
	st(m1.s && !strstr(m1.s, "ZZOTPERSONAL") && !strstr(m1.s, "SECRETPW3") && strstr(m1.s, "\n      attr 2 Equipment id = [masked: personal, no consent]\n")
	   && strstr(m1.s, "\n      attr 1 Vendor thing = [masked: personal, no consent]\n")
	   && strstr(m1.s, "# omci-trace: 2 personal attribute value(s) masked (no consent)")
	   && strstr(m1.s, "# omci-trace: 1 credential attribute value(s) blanked by pon_watch, 1 line(s) of no known shape left out"),
	   "omci-trace consent OFF: an identity attribute (OLT-G) and an unknown class are masked, a credential blanked, an unknown line left out — counted");
	emit_omci_trace(&m2);
	char *a = st_slurp(argl);
	st(a && !strcmp(a, "--mask --last " PW_STR(OT_LAST) "\n--mask --since 42\n") && ot_since == 42, "omci-trace: the next read is --since <the head the previous one reported> (none twice)");
	free(a);
	st_put(mode, "new\n"); unlink(argl);
	emit_omci_trace(&m3);
	a = st_slurp(argl);
	st(a && !strcmp(a, "--mask --since 42\n--mask --last " PW_STR(OT_LAST) "\n") && m3.s && strstr(m3.s, "\n#3 t=5s") && strstr(m3.s, " --last " PW_STR(OT_LAST) " (") && ot_since == 3,
	   "omci-trace: a ring re-created (head 42 -> 3) is read again with --last, at once");
	free(a);
	O.personal = 1; st_put(mode, "normal\n");
	emit_omci_trace(&c1);
	st(c1.s && strstr(c1.s, "ZZOTPERSONAL1") && strstr(c1.s, "ZZOTPERSONAL2") && strstr(c1.s, "(the full text, with the user's consent)")
	   && !strstr(c1.s, "SECRETPW3") && strstr(c1.s, "\n      attr 9 = [blanked by pon_watch: credential]\n"),
	   "omci-trace consent ON: the full text, but an attribute line naming a password is blanked by pon_watch itself");
	O.personal = 0; st_put(mode, "noring\n");
	emit_omci_trace(&n1);
	st(n1.s && strstr(n1.s, "== omci-trace NOT COLLECTED: no OMCI recording (omci_trace exit 2") && !strstr(n1.s, "=====") && !ot_have_since,
	   "omci-trace: no ring (omci_trace exit 2) is one line, and the next read starts again with --last");
	st_put(mode, "noheader\n");
	emit_omci_trace(&n2);
	st(n2.s && strstr(n2.s, "== omci-trace NOT COLLECTED: omci_trace printed no header line") && !strstr(n2.s, "ZZOTPERSONAL3"),
	   "omci-trace: output without omci_trace's first line is one line, nothing of it stored");
	ot_path = "/nonexistent/omci_trace";
	emit_omci_trace(&n3);
	st(n3.s && strstr(n3.s, "== omci-trace NOT COLLECTED: cannot execute /nonexistent/omci_trace") && !strstr(n3.s, "====="),
	   "omci-trace: a reader that cannot be run is one line");
	{   /* wiring: a SLOW snapshot carries the section (pd_mask over it: the serial on a header line), a core-only one does not */
		ot_path = fake; ot_have_since = 0; st_put(mode, "normal\n"); pd_reset();
		const char *sod = omng_dir; omng_dir = "";
		int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every; O.dmesg = O.logread = O.proc = 0; O.slow_every = 12;
		struct plan pl = { 0 }; char s0[600], s1[600];
		snprintf(s0, sizeof s0, "%s/0000.txt", td); snprintf(s1, sizeof s1, "%s/0001.txt", td);
		char srd[512], lg[700]; snprintf(srd, sizeof srd, "%s", run_dir); snprintf(run_dir, sizeof run_dir, "%s", td);
		snprintf(lg, sizeof lg, "%s/%s", td, OT_LOG_NAME); unlink(lg); memset(dl_full_for, 0, sizeof dl_full_for);
		int scap = O.cap_kb; O.cap_kb = 4096;
		snapshot(&pl, 0, s0); snapshot(&pl, 1, s1);
		char *x0 = st_slurp(s0), *x1 = st_slurp(s1), *l0 = st_slurp(lg);
		st(strstr(x0, "===== omci-trace: ") && strstr(x0, "(success) SYNT********") && !strcasestr(x0, "5a6b7c19") && !strstr(x0, "ZZOTPERSONAL")
		   && !strstr(x1, "omci-trace"),
		   "omci-trace: in every SLOW snapshot (tick 0), masked like the rest (a serial -> SYNT********), in no core-only one (tick 1)");
		st(l0 && !strncmp(l0, "# pon_watch tick=0 uptime=", 26) && strstr(l0, "===== omci-trace: ") && strstr(l0, "\n#40 t=210s down OLT>ONU")
		   && strstr(l0, "(success) SYNT********") && !strcasestr(l0, "5a6b7c19") && !strstr(l0, "ZZOTPERSONAL") && !strstr(l0, "SECRETPW3"),
		   "omci-trace log: the slow tick's section also lands in <run>/omci_trace.log, masked exactly like its snapshot");
		st_put(mode, "noring\n"); snapshot(&pl, 12, s1);
		char *l1 = st_slurp(lg);
		st(l1 && l0 && !strcmp(l0, l1), "omci-trace log: a section without messages (no ring) adds nothing");
		st_put(mode, "normal\n"); ot_have_since = 0; O.cap_kb = 1;          /* delta_log_max() = 128 bytes: already over it */
		snapshot(&pl, 24, s1); snapshot(&pl, 36, s1);
		char *l2 = st_slurp(lg); const char *fl = l2 ? strstr(l2, "# omci_trace.log is full (128 bytes at most): from tick 24 on, this stream is in the snapshots only") : NULL;
		st(l2 && l0 && !strncmp(l2, l0, strlen(l0)) && fl && !strstr(fl + 30, "is full (") && !strstr(l2, "tick=24") && !strstr(l2, "tick=36"),
		   "omci-trace log: bounded — once full, ONE closing line (its tick), nothing after it, the start kept");
		{   /* rotation never evicts it: a cap below the tree evicts every snapshot of the run and keeps the log */
			const char *sdir = O.dir; O.dir = td; O.cap_kb = 1; rotate();
			st(!access(lg, F_OK) && access(s0, F_OK), "omci-trace log: rotation evicts the run's snapshots and keeps omci_trace.log");
			O.dir = sdir;
		}
		O.cap_kb = scap; snprintf(run_dir, sizeof run_dir, "%s", srd); memset(dl_full_for, 0, sizeof dl_full_for);
		free(x0); free(x1); free(l0); free(l1); free(l2);
		O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se; omng_dir = sod;
	}
	{
		char fk2[600], nf[600], b2[1400], lg[700], srd[512];
		snprintf(fk2, sizeof fk2, "%s/omci_trace_big", td); snprintf(nf, sizeof nf, "%s/n", td);
		snprintf(b2, sizeof b2, "#!/bin/sh\necho \"$*\" >> '%s'\nN=$(cat '%s')\nif [ \"$2\" = --since ]; then s=$3; else s=0; fi\n"
		         "if [ \"$(cat '%s')\" = gap ]; then\n"
		         "  echo \"# omci_trace: 2 record(s) shown, $((s+6)) written since the ring was created (it holds the last 1023), 0 skipped (being written or overwritten); recording ON\"\n"
		         "  echo \"#$((s+5)) t=5s down OLT>ONU tci=0x8001 Set request class 47 (MAC bridge port configuration data) inst 0x0101 mask 0x3000\"\n"
		         "  echo \"#$((s+6)) t=6s up ONU>OLT tci=0x8001 Set response class 47 (MAC bridge port configuration data) inst 0x0101 result 0 (success)\"\n"
		         "  exit 0\nfi\n"
		         "echo \"# omci_trace: $((N-s)) record(s) shown, $N written since the ring was created (it holds the last $N), 0 skipped (being written or overwritten); recording ON\"\n"
		         "awk -v s=\"$s\" -v n=\"$N\" 'BEGIN { for (i = s + 1; i <= n; i++) printf \"#%%d t=%%ds down OLT>ONU tci=0x8001 Create request class 47 (MAC bridge port configuration data) inst 0x0101 mask 0x3000\\n      attr 3 TP type = 11\\n      attr 4 TP pointer = 0x0101\\n\", i, i }'\n",
		         argl, nf, mode);
		st_put(fk2, b2); chmod(fk2, 0755);
		ot_path = fk2; O.personal = 0; int scap = O.cap_kb;
		/* the records of one or more sections: each #seq once, 1..n, none missing */
		#define ST_OT_EXACT(txt, n, ok) do { static char seen_[4001]; memset(seen_, 0, sizeof seen_); int dup_ = 0, cnt_ = 0; \
			for (const char *l_ = (txt); l_ && *l_; ) { if (l_[0] == '#' && isdigit((unsigned char)l_[1])) { long q_ = atol(l_ + 1); \
				if (q_ >= 1 && q_ <= 4000) { if (seen_[q_]++) dup_ = 1; cnt_++; } } const char *e_ = strchr(l_, '\n'); l_ = e_ ? e_ + 1 : NULL; } \
			(ok) = !dup_ && cnt_ == (n); for (int i_ = 1; i_ <= (n); i_++) if (!seen_[i_]) (ok) = 0; } while (0)
		/* (1) 2,000 records (~350 KB of text) in one tick at the default bound (512 KB): two reads, every record once, the cut said */
		st_put(nf, "2000\n"); st_put(mode, "big\n"); unlink(argl); ot_have_since = 0; ot_since = 0; O.cap_kb = 4096;
		struct sb g1 = { 0 }; emit_omci_trace(&g1);
		int ok1 = 0; ST_OT_EXACT(g1.s, 2000, ok1);
		char *a1 = st_slurp(argl); static const char a1w[] = "--mask --last " PW_STR(OT_LAST) "\n--mask --since ";
		st(ok1 && ot_since == 2000 && strstr(g1.s, "# omci-trace: that read went over 262144 bytes: kept to record #") && !strstr(g1.s, "NOT COLLECTED")
		   && !strncmp(a1, a1w, sizeof a1w - 1) && !strstr(g1.s, "follow at the next slow tick"),
		   "omci-trace: a round over 262,144 bytes is read in pieces in the same tick — every record once, none lost, the cut said (it was dropped whole)");
		free(a1);
		/* (2) 3,000 records at a 128 KB bound: each tick stops at the bound and says so; the next ticks go on; together every record once */
		st_put(nf, "3000\n"); ot_have_since = 0; ot_since = 0; O.cap_kb = 1024;
		struct sb all = { 0 }; int ticks = 0, said = 0, over = 0;
		while (ticks < 12 && !(ot_have_since && ot_since == 3000)) {
			struct sb g = { 0 }; emit_omci_trace(&g); ticks++;
			if (g.s && strstr(g.s, "follow at the next slow tick")) said++;
			if (g.n > (size_t)delta_log_max() + 4096) over = 1;
			if (g.s) sb_add(&all, g.s, g.n);
			free(g.s);
		}
		int ok2 = 0; ST_OT_EXACT(all.s, 3000, ok2);
		st(ok2 && ticks >= 4 && said == ticks - 1 && !over,
		   "omci-trace: a round larger than the tick's bound goes on at the next slow ticks (one line each saying so), every record once, no tick over the bound");
		free(all.s);
		/* (3) records the ring overwrote before they were read: one line naming them */
		st_put(mode, "gap\n"); ot_have_since = 1; ot_since = 100;
		struct sb g3 = { 0 }; emit_omci_trace(&g3);
		st(g3.s && strstr(g3.s, "# omci-trace: records #101 to #104 were overwritten in omcid's log before this read") && strstr(g3.s, "\n#105 t=5s") && ot_since == 106,
		   "omci-trace: records overwritten before they were read are named (#101 to #104), never a silent gap");
		free(g3.s);
		/* (4) omci_trace.log: a section that does not fit is written up to the last whole message that does, and the closing line names it */
		snprintf(srd, sizeof srd, "%s", run_dir); snprintf(run_dir, sizeof run_dir, "%s", td);
		snprintf(lg, sizeof lg, "%s/%s", td, OT_LOG_NAME); unlink(lg); memset(dl_full_for, 0, sizeof dl_full_for);
		{ char *fill = malloc(100001); memset(fill, 'x', 100000); fill[99999] = '\n'; fill[100000] = 0; st_put(lg, fill); free(fill); }
		st_put(mode, "big\n"); st_put(nf, "2000\n"); ot_have_since = 0; ot_since = 0; O.cap_kb = 2048;   /* (the bound: 256 KB) */
		struct sb g4 = { 0 }; emit_omci_trace(&g4);
		ot_log(7, g4.s, g4.n);
		char *l4 = st_slurp(lg); const char *full = strstr(l4, "# omci_trace.log is full (262144 bytes at most): cut here, after record #");
		long r = full ? atol(full + strlen("# omci_trace.log is full (262144 bytes at most): cut here, after record #")) : -1;
		char want[48], nxt[48]; snprintf(want, sizeof want, "\n#%ld t=", r); snprintf(nxt, sizeof nxt, "\n#%ld t=", r + 1);
		struct stat sl; int sz_ok = !stat(lg, &sl) && sl.st_size <= 262144;
		st(full && r > 100 && strstr(l4, "\n#1 t=1s") && strstr(l4, want) && !strstr(l4, nxt) && sz_ok && strstr(g4.s, nxt),
		   "omci-trace log: a section that does not fit is kept up to its last whole message that does, the closing line names that record (it was dropped whole)");
		free(g4.s); free(l4); free(g1.s);
		snprintf(run_dir, sizeof run_dir, "%s", srd); memset(dl_full_for, 0, sizeof dl_full_for); O.cap_kb = scap;
		#undef ST_OT_EXACT
	}
	ot_path = save_path; O.personal = save_personal; ot_have_since = 0; ot_since = 0; pd_reset();
	free(m1.s); free(m2.s); free(m3.s); free(c1.s); free(n1.s); free(n2.s); free(n3.s);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_kept_hdr(const char *dir, int i, uint32_t head, uint32_t state)
{
	uint32_t h[16] = { 0 };
	char p[700]; snprintf(p, sizeof p, "%s/%s", dir, KEPT_NAME[i]);
	h[0] = 0x4F4D4C47u; h[1] = 3u; h[2] = 131072u; h[3] = 64u; h[5] = head; h[6] = head * 64u; h[12] = (uint32_t)i + 1u; h[13] = state;
	int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) { if (write(fd, h, sizeof h) != (ssize_t)sizeof h) { /* the check below fails */ } close(fd); }
}

static const char ST_SCRUB_TRACE[] =
	"# omci_trace: 13 record(s) shown, 13 written since the ring was created (it holds the last 13), 0 skipped (being written or overwritten); recording ON; credentials MASKED\n"
	"#1 t=0s down OLT>ONU tci=0x0001 MIB reset request class 2 (ONU data) inst 0x0000\n"
	"      [hex: 00014f0a0002000000000000000000000000000000000000000000000000000000000000000000000000002800000000]\n"
	"#2 t=1s up ONU>OLT tci=0x0001 MIB reset response class 2 (ONU data) inst 0x0000 result 0 (success)\n"
	"      [hex: 00012f0a0002000000000000000000000000000000000000000000000000000000000000000000000000002800000000]\n"
	"#3 t=2s down OLT>ONU tci=0x0002 Get request class 256 (ONU-G) inst 0x0000 mask 0x2000\n"
	"      [hex: 0002490a01000000200000000000000000000000000000000000000000000000000000000000000000000028]\n"
	"#4 t=3s up ONU>OLT tci=0x0002 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x2000 [masked] [secret]\n"
	"      attr 3 Serial number = [masked] [secret]\n"
	"      [hex: 0002290a01000000002000000000000000000000000000000000000000000000000000000000000000000028] [secret]\n"
	"#5 t=4s up ONU>OLT tci=0x0003 Get response class 65530 (CTC LOID authentication (vendor-specific)) inst 0x0000 result 0 (success) mask 0xc000 [masked] [secret]\n"
	"      [hex: 0003290afffa000000c00000000000000000000000000000000000000000000000000000000000000000002800000000] [secret]\n"
	"#6 t=5s up ONU>OLT tci=0x0004 Get response class 134 (IP host config data) inst 0x0001 result 0 (success) mask 0x4000\n"
	"      [hex: 0004290a00860001004000025e11223344000000000000000000000000000000000000000000000000000028]\n"
	"#7 t=6s down OLT>ONU tci=0x0005 Set request class 65349 inst 0x0001 mask 0x8000 [masked] [secret]\n"
	"      [hex: 0005480aff45000180000000000000000000000000000000000000000000000000000000000000000000002800000000] [secret]\n"
	"#8 t=7s up ONU>OLT tci=0x0005 Set response class 65349 inst 0x0001 result 0 (success)\n"
	"      [hex: 0005280aff45000100000000000000000000000000000000000000000000000000000000000000000000002800000000]\n"
	"#9 t=8s up ONU>OLT tci=0x0007 MIB upload next response class 2 (ONU data) inst 0x0000 uploads ME 134 (IP host config data) inst 0x0001 mask 0x4000\n"
	"      [hex: 00072e0a00020000008600014000025e1122334400000000000000000000000000000000000000000000002800000000]\n"
	"#10 t=9s up ONU>OLT tci=0x0008 MIB upload next response class 2 (ONU data) inst 0x0000 uploads ME 134 (IP host config data) inst 0x0001 mask 0x1000\n"
	"      [hex: 00082e0a00020000008600011000c0a80a630000000000000000000000000000000000000000000000000028]\n"
	"#11 t=10s up ONU>OLT tci=0x0009 MIB upload next response class 2 (ONU data) inst 0x0000 uploads ME 256 (ONU-G) inst 0x0000 mask 0x2000 [masked] [secret]\n"
	"      attr 3 Serial number = [masked] [secret]\n"
	"      [hex: 00092e0a0002000001000000200000000000000000000000000000000000000000000000000000000000002800000000] [secret]\n"
	"#12 t=11s down OLT>ONU tci=0x000a Set request class 134 (IP host config data) inst 0x0001 mask 0x1000\n"
	"      [hex: 000a480a008600011000c0a80a64000000000000000000000000000000000000000000000000000000000028]\n"
	"#13 t=12s down OLT>ONU tci=0x0006 Create request class 268 (GEM port network CTP) inst 0x0101\n"
	"      attr 1 Port-ID = 257\n"
	"      attr 2 T-CONT pointer = 0x8000\n"
	"      attr 3 Direction = 1\n"
	"      attr 4 Traffic management pointer for upstream = 0x0000\n"
	"      attr 5 Traffic descriptor profile pointer = 0x0000\n"
	"      attr 7 Priority queue pointer for downstream = 0x0000\n"
	"      attr 9 Traffic descriptor profile pointer for downstream = 0x0000\n"
	"      attr 10 Encryption key ring = 0\n"
	"      [hex: 0006440a010c0101010180000100000000000000000000000000000000000000000000000000000000000028]\n";
static void st_scrub(void)
{
	char tmpl[] = "/tmp/pon_watch_scrub_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "scrub-omci: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char fake[600], argl[600], fix[600], body[2000], logp[600];
	snprintf(fake, sizeof fake, "%s/omci_trace", td); snprintf(argl, sizeof argl, "%s/argv.log", td);
	snprintf(fix, sizeof fix, "%s/trace.txt", td); snprintf(logp, sizeof logp, "%s/session.omci", td);
	st_put(fix, ST_SCRUB_TRACE);
	st_put(logp, "OMLG");
	snprintf(body, sizeof body, "#!/bin/sh\necho \"$*\" >> '%s'\ncat '%s'\n", argl, fix);
	st_put(fake, body); chmod(fake, 0755);
	const char *save_path = ot_path; int save_personal = O.personal;
	ot_path = fake;
	O.personal = 1;                                           /* the logger's own setting: WITH consent — the export ignores it */
	pd_reset();
	struct sb t = { 0 };
	int rc = scrub_omci_to(logp, &t);
	const char *o = t.s ? t.s : "";
	char *a = st_slurp(argl);
	st(rc == 0 && !strncmp(o, "# pon_watch --scrub-omci: ", 26) && strstr(o, "\n" OMNG_REPORT_PD_KEY "\"" OMNG_REPORT_PD_MASKED "\"\n") &&
	   a && strstr(a, "--mask --file ") && strstr(a, "session.omci --hex"),
	   "scrub-omci: omci_trace --mask --file FILE --hex, exported WITHOUT personal data whatever the logger's own setting (its "
	   "header carries INDEX.txt's personal-data line: masked)");
	st(!strcasestr(o, "025e11223344") && !strcasestr(o, "02:5e:11") && !strcasestr(o, "c0a80a63") && !strcasestr(o, "c0a80a64") &&
	   !strstr(o, "192.168.10") && !strcasestr(o, "ZQPL") && !strcasestr(o, "PLANT") && scrub_counts[4] >= 4,
	   "scrub-omci: the planted identity leaves blanked — the serial, the LOID / password and FiberHome's free text (omci_trace's "
	   "masks), the IP host's MAC and addresses (the message bytes of a personal class left out, counted)");
	st(strstr(o, "      attr 1 Port-ID = 257\n") && strstr(o, "Create request class 268 (GEM port network CTP) inst 0x0101") &&
	   strstr(o, "uploads ME 134 (IP host config data) inst 0x0001 mask 0x4000") && strstr(o, "# scrub-omci: ") ,
	   "scrub-omci: the service structure stays (the headers, a GEM port's Create and its attributes) and the counts are said");
	free(a); free(t.s);
	{   /* --pcap: the keep list omci_trace gets is the table's; a frame that still spells this unit's serial is left out */
		static const char hdr[] = "\\241\\262\\303\\324\\0\\2\\0\\4\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\377\\377\\0\\0\\0\\1";
		static const char fr[] = "\\0\\0\\0\\1\\0\\0\\0\\0\\0\\0\\0\\032\\0\\0\\0\\032dstdstsrcsrc\\210\\265";    /* (12 message bytes) */
		unlink(argl);
		snprintf(body, sizeof body, "#!/bin/sh\necho \"$*\" >> '%s'\nprintf '%s%skeepkeepkeep%sZQPL\\132\\153\\174\\035tail'\n", argl, hdr, fr, fr);
		st_put(fake, body); chmod(fake, 0755);
		pd_reset(); cred_add_serial("ZQPL5A6B7C1D");
		struct sb q = { 0 };
		rc = scrub_pcap_to(logp, &q); a = st_slurp(argl);
		st(rc == 0 && q.n == 24 + 16 + 26 && !memcmp(q.s + q.n - 12, "keepkeepkeep", 12) && a && strstr(a, ",47:ffbf,") && strstr(a, ",256:9f98,") &&
		   strstr(a, ",49:0000,") && !strstr(a, "134:") && strstr(a, " --pcap - --file "),
		   "scrub-omci --pcap: omci_trace gets the attributes that may stay from the same table (credentials never); a message still holding this unit's serial is left out");
		free(q.s);
		pd_reset();
	}
	ot_path = save_path; O.personal = save_personal;
	char rm[700]; snprintf(rm, sizeof rm, "rm -rf '%s'", td); if (system(rm)) { /* a leftover temp dir: harmless */ }
}

static void st_kept(void)
{
	char tmpl[] = "/tmp/pon_watch_kept_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "omci-kept: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char ng[600], rd1[600], rd2[600], fake[600], argl[600], mode[600], body[6000], p[800];
	snprintf(ng, sizeof ng, "%s/ng", td); snprintf(rd1, sizeof rd1, "%s/run1", td); snprintf(rd2, sizeof rd2, "%s/run2", td);
	mkdir(ng, 0755); mkdir(rd1, 0755); mkdir(rd2, 0755);
	snprintf(fake, sizeof fake, "%s/omci_trace", td); snprintf(argl, sizeof argl, "%s/argv.log", td); snprintf(mode, sizeof mode, "%s/mode", td);
	snprintf(body, sizeof body, "#!/bin/sh\necho \"$*\" >> '%s'\nm=$(cat '%s' 2>/dev/null)\n"
	         "[ \"$m\" = fail ] && { echo 'omci_trace: cannot open it' >&2; exit 2; }\n"
	         "case \"$*\" in\n"
	         "*omci_refused.log*)\n"
	         "  echo \"# omci_trace: 5 record(s) shown; every distinct OLT request omcid refused or did not answer since the boot, the first time it came, each followed by omcid's answer (numbered by this log; t= is the recording's clock); 0 request(s) not kept (it was full); credentials MASKED\"\n"
	         "  echo '#1 t=101s down OLT>ONU tci=0x0013 Test request class 263 (ANI-G) inst 0x8001'\n"
	         "  echo '      [hex: 0013520a01078001070000000000000000000000000000000000000000000000000000000000000000000028c1c2c3c4]'\n"
	         "  echo '#2 t=101s up ONU>OLT tci=0x0013 Test response class 263 (ANI-G) inst 0x8001 result 3 (parameter error)'\n"
	         "  echo '      [hex: 0013320a0107800103000000000000000000000000000000000000000000000000000000000000000000002800000000]'\n"
	         "  echo '#3 t=102s down OLT>ONU tci=0x0014 Set request class 134 (IP host config data) inst 0x0001 mask 0x2000'\n"
	         "  echo '      [hex: 0014480a0086000120005a5a4b48310000000000000000000000000000000000000000000000000028c1c2c3c4]'\n"
	         "  echo '#4 t=103s down OLT>ONU tci=0x0015 Set request class 148 (Authentication security method) inst 0x0001 mask 0x8000 [masked] [secret]'\n"
	         "  echo '      [hex: 0015480a0094000180000000000000000000000000000000000000000000000000000000000000000000002800000000] [secret]'\n"
	         "  echo '#5 t=104s down OLT>ONU tci=0x0016 Set request class 84 (VLAN tagging filter data) inst 0x0001 mask 0x8000'\n"
	         "  echo '      [hex: 0016480a0054000180000a0b0c00000000000000000000000000000000000000000000000000000028c1c2c3c4]'\n"
	         "  echo '#6 t=105s up ONU>OLT tci=0x0017 Get response class 256 (ONU-G) inst 0x0000 result 9 (attribute(s) failed or unknown) mask 0x4000'\n"
	         "  echo '      [hex: 0017290a010000000940005a5a4b56000000000000000000000000000000000000000000000000000000002800000000]'\n"
	         "  echo '#7 t=106s down OLT>ONU tci=0x0018 Set request class 65400 inst 0x0000 mask 0x8000 [masked] [secret]'\n"
	         "  echo '      [hex: 0018480aff78000080005a5a4b57000000000000000000000000000000000000000000000000000028c1c2c3c4] [secret]' ;;\n"
	         "*omci_first.log*|*omci_latest.log*)\n"
	         "  echo \"# omci_trace: 2 record(s) shown; the first provisioning since the boot, kept by omcid apart from the ring: from 60 s before the OLT's MIB reset at t=31s; ended: 60 s without an OLT message; 0 record(s) not kept (it was full); credentials MASKED\"\n"
	         "  echo '#3 t=31s down OLT>ONU tci=0x978e MIB reset request class 2 (ONU data) inst 0x0000 SYNT5A6B7C19'\n"
	         "  echo '#4 t=32s down OLT>ONU tci=0x978f Set request class 131 (OLT-G) inst 0x0000 mask 0xc000'\n"
	         "  echo '      attr 1 OLT vendor id = \"ZQKV\"'\n"
	         "  echo '      attr 2 Equipment id = \"ZZKPERS\"' ;;\n"
	         "*) echo 'omci_trace: no recording' >&2; exit 2 ;;\n"
	         "esac\n", argl, mode);
	st_put(fake, body); chmod(fake, 0755);
	const char *save_path = ot_path, *save_ng = omng_dir; int save_personal = O.personal; char srd[512];
	snprintf(srd, sizeof srd, "%s", run_dir);
	ot_path = fake; omng_dir = ng; memset(kept_last, 0, sizeof kept_last); kept_runs = 0; pd_reset();
	for (int i = 0; i < KEPT_N; i++) st_kept_hdr(ng, i, 10, i == 0 ? 1u : 0u);
	/* consent OFF */
	O.personal = 0; snprintf(run_dir, sizeof run_dir, "%s", rd1);
	struct sb s1 = { 0 }, s2 = { 0 }, s3 = { 0 }, s4 = { 0 }, s5 = { 0 };
	emit_kept(&s1, 7);
	snprintf(p, sizeof p, "%s/omci_first.log", rd1); char *f1 = st_slurp(p);
	snprintf(p, sizeof p, "%s/omci_refused.log", rd1); char *r1 = st_slurp(p);
	snprintf(p, sizeof p, "%s/omci_latest.log", rd1); char *l1 = st_slurp(p);
	st(f1 && l1 && r1 && !strncmp(f1, "# pon_watch tick=7 uptime=", 26) && strstr(f1, "===== omci-kept: ") && strstr(f1, "MIB reset request class 2")
	   && strstr(f1, "the first provisioning since the boot") && kept_runs == 3 && s1.s && strstr(s1.s, "== omci-kept: omci_first.log — 2 record(s), ended -> omci_first.log")
	   && strstr(s1.s, "== omci-kept: omci_latest.log — 2 record(s), still open"),
	   "omci-kept: each kept log omcid holds is copied into the run (temp + rename), one line in the snapshot each");
	st(f1 && !strstr(f1, "ZZKPERS") && strstr(f1, "      attr 2 Equipment id = [masked: personal, no consent]") && strstr(f1, "1 personal attribute value(s) masked")
	   && strstr(f1, "      attr 1 OLT vendor id = \"ZQKV\"")
	   && strstr(f1, "inst 0x0000 SYNT********") && !strcasestr(f1, "5a6b7c19"),
	   "omci-kept consent OFF: a pin's identity attribute (OLT-G equipment id) is masked like the trace's (ME_STRUCT), its vendor id (a maker code) kept, and pd_mask runs over it (a serial)");
	st(r1 && strstr(r1, "\n      [hex: 0013520a01078001070000") && strstr(r1, "\n      [hex: 0013320a0107800103") && strstr(r1, "\n      [hex: 0016480a0054000180000a0b0c")
	   && !strstr(r1, "5a5a4b4831") && !strstr(r1, "0015480a0094") && !strstr(r1, "5a5a4b56") && !strstr(r1, "5a5a4b57")
	   && strstr(r1, "# omci-kept: 4 message byte line(s) left out"),
	   "omci-kept consent OFF: the refused requests' bytes — an ANI-G Test's test select and an ME 84 Set kept (structure), an IP host Set's, an ONU-G answer's and a credential class's left out, counted");
	char *a = st_slurp(argl);
	st(a && strstr(a, "--mask --file ") && strstr(a, "omci_refused.log --hex\n") && !strstr(a, "omci_first.log --hex"),
	   "omci-kept: read with omci_trace --mask --file, the refused log with --hex");
	free(a);
	/* unchanged headers: no child; one changed: that one again */
	long runs = kept_runs;
	emit_kept(&s2, 8);
	st(kept_runs == runs && (!s2.s || !strstr(s2.s, "omci-kept")), "omci-kept: an unchanged header is not read again (no child, no line)");
	st_kept_hdr(ng, 2, 11, 0);
	emit_kept(&s3, 9);
	st(kept_runs == runs + 1 && s3.s && strstr(s3.s, "== omci-kept: omci_refused.log") && !strstr(s3.s, "omci_first.log"),
	   "omci-kept: a header that changed (one more refusal) is copied again, alone");
	/* consent ON, a new run: everything again; the personal bytes kept, the credential class's never */
	O.personal = 1; snprintf(run_dir, sizeof run_dir, "%s", rd2);
	emit_kept(&s4, 10);
	snprintf(p, sizeof p, "%s/omci_refused.log", rd2); char *r2 = st_slurp(p);
	snprintf(p, sizeof p, "%s/omci_first.log", rd2); char *f2 = st_slurp(p);
	st(kept_runs == runs + 4 && r2 && f2 && strstr(r2, "5a5a4b4831") && !strstr(r2, "0015480a0094") && !strstr(r2, "5a5a4b56")
	   && strstr(r2, "3 message byte line(s) left out") && strstr(f2, "ZZKPERS") && strstr(r2, "(the full text, with the user's consent)"),
	   "omci-kept consent ON (a new run: copied again): the personal bytes kept; the bytes of a class that holds credentials (ME 148 tagged, an untagged ONU-G answer) still left out");
	st(r2 && !strstr(r2, "5a5a4b57"),
	   "omci-kept consent ON: a message omci_trace tagged [secret] keeps no bytes line, whatever its class (a credential class pon_watch's list lacks)");
	/* bounded: delta_log_max() (cap/8 — 1.5 KiB at --cap-kb 12), cut at a whole line with one line saying so */
	{
		int scap = O.cap_kb; O.cap_kb = 12;
		struct sb s6 = { 0 };
		st_kept_hdr(ng, 2, 13, 0);
		emit_kept(&s6, 10);
		char q[700]; snprintf(q, sizeof q, "%s/omci_refused.log", rd2); char *r3 = st_slurp(q);
		const char *c = r3 ? strstr(r3, "# omci-kept: omci_refused.log cut at 1536 bytes, the rest is on the unit") : NULL;
		st(c && strlen(r3) < 1536 && c > r3 && c[-1] == '\n' && strstr(r3, "#1 t=101s") && !strstr(r3, "#6 t=105s"),
		   "omci-kept: a copy over delta_log_max() is cut at a whole line, with one line saying where the rest is");
		free(r3); free(s6.s); O.cap_kb = scap;
	}
	/* failures: a header that is not a kept log's; omci_trace failing — one line, the run's copy left as it was */
	st_kept_hdr(ng, 0, 12, 1);
	{ char q[700]; snprintf(q, sizeof q, "%s/%s", ng, KEPT_NAME[1]); int fd = open(q, O_WRONLY | O_TRUNC | O_CLOEXEC); if (fd >= 0) { if (write(fd, "junk", 4) != 4) { /* checked below */ } close(fd); } }
	st_put(mode, "fail\n");
	emit_kept(&s5, 11);
	char *f3 = st_slurp(p);
	st(s5.s && strstr(s5.s, "== omci-kept NOT COLLECTED: omci_first.log: ") && strstr(s5.s, "omci_latest.log is not a log omcid keeps (its header)")
	   && f2 && f3 && !strcmp(f2, f3),
	   "omci-kept: a bad header or a reader that fails is one NOT COLLECTED line, and the run's last copy stays");
	st(old_file_prio("omci_first.log") == 1 && old_file_prio("omci_refused.log") == 1 && kept_name("omci_latest.log") && !kept_name("omci_trace.log"),
	   "omci-kept: an earlier run's copies are evicted first (rank 1), and purged with it");
	st_put(mode, "ok\n");
	{   /* wiring: a SLOW snapshot copies them (snapshot() runs emit_kept), a core-only one does not */
		int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every; O.dmesg = O.logread = O.proc = 0; O.slow_every = 12;
		struct plan pl = { 0 }; char s0[700], s1[700];
		snprintf(s0, sizeof s0, "%s/0000.txt", rd1); snprintf(s1, sizeof s1, "%s/0001.txt", rd1);
		for (int i = 0; i < KEPT_N; i++) st_kept_hdr(ng, i, 20, 0);
		snprintf(run_dir, sizeof run_dir, "%s", rd1); memset(kept_last, 0, sizeof kept_last);
		snapshot(&pl, 1, s1); snapshot(&pl, 0, s0);
		char *x0 = st_slurp(s0), *x1 = st_slurp(s1);
		st(x0 && x1 && strstr(x0, "== omci-kept: omci_first.log") && strstr(x0, "== omci-kept: omci_refused.log") && !strstr(x1, "omci-kept"),
		   "omci-kept: every SLOW snapshot looks at the kept logs (snapshot() runs emit_kept), no core-only one");
		free(x0); free(x1);
		O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se;
	}
	ot_path = save_path; omng_dir = save_ng; O.personal = save_personal; snprintf(run_dir, sizeof run_dir, "%s", srd);
	memset(kept_last, 0, sizeof kept_last); pd_reset();
	free(f1); free(r1); free(l1); free(r2); free(f2); free(f3); free(s1.s); free(s2.s); free(s3.s); free(s4.s); free(s5.s);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static const char *st_cli_pon(enum kind k, const char *cmd)
{
	(void)k;
	if (!strcmp(cmd, "gtcpig")) return "errorcode=0 reach_extender_present=0 odn_class=1 olt_tx_power=4 pon_id=\"ZZPONID 1 2\"";
	return NULL;
}
/* the credentials the unit holds DURING the run — a value written after the start (cred_refresh, both triggers),
   the union with the old one, a padded hex PLOAM password, and a command's value logged before its write (sb_logline) */
static void st_cred_relearn(void)
{
	char tmpl[] = "/tmp/pon_watch_relearn_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "credentials: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char p[700], envf[600], cmd[700], mtd[600];
	const char *scmd = cred_learn_cmd; int spers = O.personal;
	snprintf(envf, sizeof envf, "%s/env.txt", td);
	snprintf(mtd, sizeof mtd, "%s/mtd1", td);
	snprintf(cmd, sizeof cmd, "cat '%s'", envf);
	cred_learn_cmd = cmd;
	static const char envA[] = "nSerial=ZQTC1A2B3C4D\nomci_loid=ZQLOIDAAAA11\nomci_lpwd=ZQLPWDA1\n";
	static const char envB[] = "nSerial=ZQTC5E6F7A8B\nomci_loid=ZQLOIDBBBB22\nomci_lpwd=ZQLPWDB2\n"
	                           "nPassword=0x5a 0x51 0x50 0x41 0x44 0x44 0x33 0x44 0x00 0x00\n";
	static const char txt[] = "a ZQLOIDAAAA11 b zqlpwda1 c ZQLOIDBBBB22 d ZQLPWDB2 e 5a5154435e6f7a8b f 5a5154431a2b3c4d g ZQPADD3D "
	                          "h 5a515041444433440000 i 5a51504144443344 k bootdelay=5\n";
	#define RL_GONE(t) ((t) && !strcasestr((t), "ZQLOID") && !strcasestr((t), "ZQLPWD") && !strcasestr((t), "5e6f7a8b") \
	                   && !strcasestr((t), "1a2b3c4d") && !strstr((t), "ZQPADD3D") && !strstr((t), "5a5150414444334") \
	                   && strstr((t), "k bootdelay=5"))
	/* 1. the union, by a second read (cred_learn) after the value changed: the old value and the new one both masked, both modes */
	for (int mode = 0; mode < 2; mode++) {
		O.personal = mode; pd_reset(); cred_watch_stop();
		write_file(envf, envA, sizeof envA - 1); cred_learn(0);
		write_file(envf, envB, sizeof envB - 1); cred_learn(0);
		struct sb t = { 0 }; sb_puts(&t, txt); pd_mask(&t);
		int ok = RL_GONE(t.s);
		st(ok, mode ? "credentials consent ON: a credential changed during the run — after a second read the OLD and the NEW "
		              "LOID, LOID password and serial digits are all gone (the union), and a 0x00-padded hex PLOAM password's text "
		              "and both its hex forms"
		            : "credentials consent OFF: the same — old and new values gone after a second read");
		if (!ok) printf("    got: %s", t.s ? t.s : "(null)\n");
		free(t.s);
	}
	/* 2. the padded PLOAM password alone: its decoded text (what comes before the 0x00 padding) is learned */
	{
		O.personal = 1; pd_reset();
		cred_learn_kv("nPassword=0x5a 0x51 0x50 0x41 0x44 0x44 0x33 0x44 0x00 0x00\n");
		struct sb t = { 0 }; sb_puts(&t, "x ZQPADD3D y 5a51504144443344 z\n"); pd_mask(&t);
		st(t.s && !strstr(t.s, "ZQPADD3D") && !strstr(t.s, "5a51504144443344") && strstr(t.s, "x <credential> y <credential> z"),
		   "credentials: a hex PLOAM password padded with 0x00 — its text (ZQPADD3D) and its unpadded hex are learned and masked");
		free(t.s);
		/* an old value that is a prefix of the new one: the longer is masked first, so no tail survives */
		pd_reset(); cred_learn_kv("omci_loid=ZQPRE1234\n"); cred_learn_kv("omci_loid=ZQPRE1234XY\n");
		struct sb u = { 0 }; sb_puts(&u, "[ZQPRE1234XY] [ZQPRE1234]\n"); pd_mask(&u);
		st(u.s && !strcmp(u.s, "[<credential>] [<credential>]\n"),
		   "credentials: an old value that is a prefix of the new one — both masked whole (longest first), no tail left");
		free(u.s);
	}
	/* 3. the TRIGGER: watched files (a fake root: etc/config, tmp/.uci, etc/fw_env.config naming a file as the env copy) — a write to
	      the env copy or to the gpon config makes the next pd_mask() read again; a write to another package does not */
	{
		char d[700];
		snprintf(d, sizeof d, "%s/etc", td); mkdir(d, 0755);
		snprintf(d, sizeof d, "%s/etc/config", td); mkdir(d, 0755);
		snprintf(p, sizeof p, "%s/etc/fw_env.config", td);
		char fw[700]; snprintf(fw, sizeof fw, "# a comment\n%s 0x0 0x10000 0x10000 1\n", mtd);
		write_file(p, fw, strlen(fw)); write_file(mtd, "x", 1);
		snprintf(d, sizeof d, "%s/tmp", td); mkdir(d, 0755);                    /* tmp/.uci absent: retried at a tick */
		O.personal = 0; pd_reset();
		cred_watch_start(td);
		int mode1 = cred_mode == 1;
		write_file(envf, envA, sizeof envA - 1); cred_learn(0);
		long l0 = cred_learns;
		snprintf(p, sizeof p, "%s/etc/config/network", td); write_file(p, "x", 1);
		struct sb t0 = { 0 }; sb_puts(&t0, "nothing\n"); pd_mask(&t0); free(t0.s);
		int quiet = cred_learns == l0;                                       /* another package written: no read */
		write_file(envf, envB, sizeof envB - 1);
		{ FILE *f = fopen(mtd, "a"); if (f) { fputs("y", f); fclose(f); } }   /* the env copy written (as fw_setenv does) */
		struct sb t = { 0 }; sb_puts(&t, txt); pd_mask(&t);
		int env_ok = RL_GONE(t.s) && cred_learns > l0; free(t.s);
		long l1 = cred_learns;
		snprintf(p, sizeof p, "%s/etc/config/gpon", td); write_file(p, "x", 1);
		struct sb t2 = { 0 }; sb_puts(&t2, "nothing\n"); pd_mask(&t2); free(t2.s);
		int cfg_ok = cred_learns > l1;
		long l2 = cred_learns;
		snprintf(d, sizeof d, "%s/tmp/.uci", td); mkdir(d, 0755);
		cred_refresh(1);                                                      /* the tick: the new tmp/.uci is watched */
		long l3 = cred_learns;
		snprintf(p, sizeof p, "%s/tmp/.uci/gpon", td); write_file(p, "x", 1);
		struct sb t3 = { 0 }; sb_puts(&t3, "nothing\n"); pd_mask(&t3); free(t3.s);
		int uci_ok = l3 > l2 && cred_learns > l3;
		st(mode1 && quiet && env_ok && cfg_ok && uci_ok,
		   "credentials: the watch — a write to the env copy fw_env.config names, to etc/config/gpon or to tmp/.uci/gpon (once "
		   "that directory exists) makes the next file read the credentials again; a write to another package does not");
		if (!(mode1 && quiet && env_ok && cfg_ok && uci_ok))
			printf("    mode1=%d quiet=%d env=%d cfg=%d uci=%d (learns %ld %ld %ld %ld %ld)\n", mode1, quiet, env_ok, cfg_ok, uci_ok, l0, l1, l2, l3, cred_learns);
		cred_watch_stop();
		/* 4. no watch possible (here: no fw_env.config) — every tick reads again, a file between ticks does not */
		snprintf(p, sizeof p, "%s/etc/fw_env.config", td); unlink(p);
		pd_reset(); cred_watch_start(td);
		int mode2 = cred_mode == 2;
		long m0 = cred_learns;
		struct sb t4 = { 0 }; sb_puts(&t4, "nothing\n"); pd_mask(&t4); free(t4.s);
		int nofile = cred_learns == m0;
		cred_refresh(1);
		st(mode2 && nofile && cred_learns == m0 + 1,
		   "credentials: nothing to watch (no fw_env.config) — the credentials are read again at every tick instead");
		cred_watch_stop();
	}
	/* 5. a command that WRITES a credential, logged before it runs: its value is masked by shape, with nothing learned */
	{
		O.personal = 1; pd_reset();
		static const char *const in[] = {
			"[config_onu cmd] executing: '" OMNG_BIN_SFP_I2C " -i9 -s \"ZQ LOIDNEW9\"'",
			"[config_onu cmd] executing: '" OMNG_BIN_SFP_I2C " -i10 -s \"ZQLPWDNEW\"'",
			"[config_onu fail] ret=1 cmd='" OMNG_BIN_SFP_I2C " -i11 -X \"5a5150574e4557\"'",
			"[config_onu cmd] executing: '/usr/sbin/fw_setenv omci_loid 'ZQ LOIDNEW9''",
			"[config_onu cmd] executing: '/usr/sbin/fw_setenv omci_lpwd 'ZQLPWDNEW''",
			"[config_onu cmd] executing: '/sbin/uci -q set gpon.onu.omci_loid=ZQ LOIDNEW9'",
			"[config_onu cmd] executing: '" OMNG_BIN_SFP_I2C " -i9 -s \"\"'",
			"[config_onu cmd] executing: '" OMNG_BIN_SFP_I2C " -i6 -s \"KEEPEQUIP1\"'",
			"[config_onu cmd] executing: '/usr/sbin/fw_setenv bootdelay '5''",
		};
		struct sb o = { 0 };
		for (size_t i = 0; i < NELEM(in); i++) { sb_logline(&o, in[i]); sb_puts(&o, "\n"); }
		int ok = o.s && !strstr(o.s, "LOIDNEW") && !strstr(o.s, "LPWDNEW") && !strstr(o.s, "5a5150574e4557")
		         && strstr(o.s, "sfp_i2c -i9 -s \"<credential>\"'\n") && strstr(o.s, "sfp_i2c -i11 -X \"<credential>\"'\n")
		         && strstr(o.s, "fw_setenv omci_loid '<credential>''\n") && strstr(o.s, "sfp_i2c -i9 -s \"\"'\n")
		         && strstr(o.s, "-i6 -s \"KEEPEQUIP1\"") && strstr(o.s, "fw_setenv bootdelay '5''\n");
		st(ok, "credentials: config_onu's debug lines that WRITE a credential (sfp_i2c -i9/-i10/-i11 -s/-X, fw_setenv and uci set "
		       "of a credential name) have the value masked by shape before anything learned it; a clear, -i6 and bootdelay kept");
		if (!ok) printf("    got: %s", o.s ? o.s : "(null)\n");
		free(o.s);
	}
	#undef RL_GONE
	cred_learn_cmd = scmd; O.personal = spers; pd_reset(); cred_watch_stop();
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
/* --selftest's stand-in strippers for the credential clauses (strip_hook): pon_watch's own blanking is proven on what a stripper
   that forgot a credential would hand on. st_hook_leaky: the document as it is (one line), its call logged in st_leak_log as the
   program's argv was (`[--keep-personal ]<tool> <file>`); a `<file>.fail` beside it = it prints `broken`. */
static struct sb st_leak_log;
static int st_hook_leaky(const char *tool, const char *path, int keep, struct sb *out)
{
	sb_printf(&st_leak_log, "%s%s %s\n", keep ? "--keep-personal " : "", tool, path);
	char f[700]; snprintf(f, sizeof f, "%s.fail", path);
	if (!access(f, F_OK)) { sb_puts(out, "broken\n"); return 0; }
	struct sb raw = { 0 }; sb_file(&raw, path);
	for (size_t i = 0; raw.s && i < raw.n; i++) if (raw.s[i] != '\n') sb_add(out, raw.s + i, 1);
	sb_puts(out, "\n");
	free(raw.s);
	return 0;
}
static void st_cred(void)
{
	char tmpl[] = "/tmp/pon_watch_cred_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "credentials: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char p[1600];
	{
		struct sb b = { 0 };
		sb_puts(&b, "auth: Bearer gho_16C7e42F292c6912E7710c838347Ae178B4a ok; ghp_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 x; "
			"gho_short; xgho_16C7e42F292c6912E7710c838347Ae178B4a; ghost_16C7e42F292c6912E7710c838347Ae178B4a");
		cred_mask(&b);
		st(b.s && strstr(b.s, "Bearer <credential> ok; <credential> x; gho_short; xgho_16C7") && !strstr(b.s, "gho_16C7e42F292c6912E7710c838347Ae178B4a ok")
		   && strstr(b.s, "ghost_16C7"),
		   "credentials: a GitHub token (gho_ / ghp_ / ghu_ / ghs_ / ghr_ + 30 or more) becomes <credential>; a short one, one inside a word, ghost_ stay");
		free(b.s);
	}
	/* 1. json_blank */
	{
		static const char *const doc = "{\"schema\":\"omci-ng/1\",\"omci_ngd\":{\"ploam\":[{\"name\":\"Password\",\"secret\":true,\"id\":2,"
			"\"value\":\"ZZCRED1\",\"ident\":\"ZZCRED2\"},{\"name\":\"Upstream_Overhead\",\"secret\":false,\"info\":\"keep me\"}],"
			"\"cfg\":{\"omci_loid\":\"ZZCRED3\",\"omci_lpwd\":\"ZZCRED4\",\"ploam_password\":[1,2],\"goi_config\":{\"a\":\"ZZCRED5\"},"
			"\"raw\":\"00112233445566778899aabbccddeeff01\",\"cache_key\":\"k1\",\"n\":-1.5e3,\"t\":true,\"z\":null}}}";
		struct sb o = { 0 }; long bl = 0;
		int rc = json_blank(doc, strlen(doc), &o, &bl);
		st(rc == 0 && o.s && !strstr(o.s, "ZZCRED") && !strstr(o.s, "00112233445566778899") && strstr(o.s, "\"name\":\"Password\",\"secret\":true,\"id\":2,\"value\":\"<blanked>\",\"ident\":\"<blanked>\"")
		   && strstr(o.s, "\"secret\":false,\"info\":\"keep me\"") && strstr(o.s, "\"cache_key\":\"k1\",\"n\":-1.5e3,\"t\":true,\"z\":null") && bl == 8,
		   "credentials: json_blank — a \"secret\":true object's values, credential-named keys (loid/lpwd/password/goi) and a 32-hex run are blanked; the rest kept byte for byte");
		free(o.s); o.s = NULL; o.n = o.cap = 0;
		static const char *const bad[] = { "{\"a\":1", "{\"a\":tru}", "[1,2,,3]", "{\"a\":\"x\"} trailing", "", "{\"a\":\"\x01\"}" };
		int all = 1; for (size_t i = 0; i < NELEM(bad); i++) { if (!json_blank(bad[i], strlen(bad[i]), &o, NULL)) all = 0; free(o.s); o.s = NULL; o.n = o.cap = 0; }
		st(all, "credentials: json_blank refuses 6 malformed documents (the caller then stores a note: fail closed)");
	}
	{
		struct sb o = { 0 }; long bl = 0;
		const char *ok = "{\"ploam\":[{\"mono_ms\":812577,\"last_ms\":812590,\"count\":3,\"dir\":\"us\",\"id\":2,"
			"\"name\":\"Password\",\"onu_id\":4,\"secret\":true,\"info\":\"ZZCREDP1\",\"ident\":\"ZZCREDP2\","
			"\"credential\":{\"secret\":true,\"kind\":\"password\",\"hex\":\"5a5a43524544\",\"text\":\"ZZCREDP3\"}},"
			"{\"mono_ms\":\"ZZCREDP4\",\"last_ms\":-1.5e3,\"count\":\"7\",\"dir\":\"ZZCREDP5\",\"onu_id\":[1],"
			"\"secret\":true,\"id\":5,\"name\":\"Encryption_Key\",\"info\":\"ZZCREDP7\",\"credential\":null}]}";
		int rc = json_blank(ok, strlen(ok), &o, &bl);
		st(rc == 0 && o.s && !strstr(o.s, "ZZCRED") && !strstr(o.s, "5a5a43524544")
		   && strstr(o.s, "{\"mono_ms\":812577,\"last_ms\":812590,\"count\":3,\"dir\":\"us\",\"id\":2,\"name\":\"Password\",\"onu_id\":4,"
		                  "\"secret\":true,\"info\":\"<blanked>\",\"ident\":\"<blanked>\","
		                  "\"credential\":{\"secret\":\"<blanked>\",\"kind\":\"<blanked>\",\"hex\":\"<blanked>\",\"text\":\"<blanked>\"}}")
		   && strstr(o.s, "{\"mono_ms\":\"<blanked>\",\"last_ms\":-1.5e3,\"count\":\"<blanked>\",\"dir\":\"<blanked>\",\"onu_id\":[\"<blanked>\"],"
		                  "\"secret\":true,\"id\":5,\"name\":\"Encryption_Key\",\"info\":\"<blanked>\",\"credential\":null}")
		   && bl == 11,
		   "credentials: a secret PLOAM row keeps mono_ms / last_ms / count / dir / onu_id and loses info, ident and "
		   "its credential; those members in any other shape (a string, a list, a dir not ds / us) are blanked");
		free(o.s); o.s = NULL; o.n = o.cap = 0;
	}
	/* 2. UCI / U-Boot env lines */
	{
		struct sb o = { 0 };
		cred_kv_filter(&o, "gpon.ploam.nPassword='0x5a 0x5a 0x43 0x52 0x45 0x44 0x36'\ngpon.onu.ploam_password='ZZCRED7'\ngpon.onu.omci_lpwd='ZZCRED8'\n"
		                   "gpon.onu.omci_loid='ZZCRED9'\ngpon.goi.goivalue='ZZCRED10'\ngoi_config=00112233445566778899aabbccddeeff0011\n"
		                   "a.b.vendor_id='SPGA'\nnot a name value line ZZCRED11\nbootdelay=3\n");
		st(o.s && !strstr(o.s, "ZZCRED") && !strstr(o.s, "0x5a 0x5a") && !strstr(o.s, "00112233445566778899") && strstr(o.s, "a.b.vendor_id='SPGA'\n")
		   && strstr(o.s, "gpon.ploam.nPassword=<blanked>\n") && strstr(o.s, "bootdelay=3\n")
		   && strstr(o.s, "# pon_watch: 6 credential/calibration value(s) blanked, 0 value(s) their option refuses not quoted, 0 value(s) that could not be checked (no device list) not quoted, 1 line(s)"),
		   "credentials: UCI/env — nPassword, ploam_password, omci_lpwd, omci_loid, goivalue, a hex-run value blanked; a line of no NAME=VALUE shape left out");
		free(o.s); o.s = NULL; o.n = o.cap = 0;
		/* the stored EEPROM images WITHOUT a hex run (a real image's zero runs encode as 'AAAA…' and matched by
		   accident), and look-alike names that are not them */
		cred_kv_filter(&o, "sfp_a2_info=begin-base64 644 sfp_a2_info @ZZCREDA2pw//////@====@\n"
		                   "sfp_a0_low_128=begin-base64 644 sfp_a0_low_128 @ZZCREDA0sn//////@====@\nsfp_a0_low_1280=keep1\nx_sfp_a2_info=keep2\n"
		                   "sfp_snapshot=U0ZQUwEDZZCREDSNAP\nsfp_snapshot2=keep3\n");
		st(o.s && !strstr(o.s, "ZZCREDA") && !strstr(o.s, "ZZCREDSNAP") && strstr(o.s, "sfp_a2_info=<blanked>\n")
		   && strstr(o.s, "sfp_a0_low_128=<blanked>\n") && strstr(o.s, "sfp_snapshot=<blanked>\n")
		   && strstr(o.s, "sfp_a0_low_1280=keep1\n") && strstr(o.s, "x_sfp_a2_info=keep2\n") && strstr(o.s, "sfp_snapshot2=keep3\n"),
		   "credentials: env — the stored EEPROM images sfp_a2_info / sfp_a0_low_128 / sfp_snapshot are blanked by NAME, "
		   "look-alike names kept");
		free(o.s);
	}
	char fake[700], body[4000];
	snprintf(fake, sizeof fake, "%s/omci_trace", td);
	snprintf(body, sizeof body, "#!/bin/sh\n"
		"echo '# omci_trace: 9 record(s) shown, 9 written since the ring was created (it holds the last 1023), 0 skipped; recording ON'\n"
		"echo '      attr 1 Vendor id = \"ZZCRED20\"'\n"                                     /* before any header: unknown context */
		"echo '#1 t=1s up ONU>OLT tci=0x8001 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0xe020'\n"
		"echo '      attr 1 Vendor id = \"HWTC\"'\n"
		"echo '      attr 3 Serial number = \"ZZCRED21\"'\n"
		"echo '      attr 11 Logical password = \"ZZCRED22\"'\n"
		"echo '      something of no known shape ZZCRED23'\n"
		"echo '#2 t=2s down OLT>ONU tci=0x8002 Set request class 148 (Authentication security method) inst 0x0001 mask 0x6000'\n"
		"echo '      attr 2 Username 1 = \"ZZCRED24\"'\n"
		"echo '#3 t=3s up ONU>OLT tci=0x8003 MIB upload next response class 2 (ONU data) inst 0x0000 uploads ME 65530 (CTC LOID authentication) inst 0x0000 mask 0xc000'\n"
		"echo '      attr 1 LOID = \"ZZCRED25\"'\n"
		"echo '#4 t=4s down OLT>ONU tci=0x8004 Set request class 131 (OLT-G) inst 0x0000 mask 0xc000'\n"
		"echo '      attr 1 OLT vendor id = \"ZTEG\"'\n"
		"echo '      attr 2 Equipment id = \"ZZCRED26\" [secret]'\n"
		"echo '#5 t=5s down OLT>ONU tci=0x8005 Set request class 65000 (vendor) inst 0x0000 mask 0x8000 [secret]'\n"
		"echo '      attr 1 Vendor thing = \"ZZCRED27\"'\n"
		"echo '#6 t=6s up ONU>OLT tci=0x8006 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x8000 [extended]'\n"
		"echo '      attr 1 Vendor id = \"ZZCRED28\"'\n"
		"echo '#7 t=7s up ONU>OLT tci=0x8007 Get response class 999 inst 0x0000 result 0 (success) mask 0x8000'\n"
		"echo '      attr 1 Pppoe password = \"ZZCRED29\"'\n"
		"echo '#8 t=8s up ONU>OLT tci=0x8008 Get response class 134 (IP host config data) inst 0x0000 result 0 (success) mask 0x2000'\n"
		"echo '      attr 3 ONT identifier = \"ZZPERS30\"'\n"
		"echo '#9 t=9s up ONU>OLT tci=0x8009 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0xa000 [secret]'\n"
		"echo '      attr 1 Vendor id = \"ZTEV\"'\n"
		"echo '      attr 3 Serial number = 5a5a435245443331 [secret]'\n"
		"echo '#10 t=10s up ONU>OLT tci=0x800a MIB upload next response class 2 (ONU data) inst 0x0000 uploads ME 6 (Circuit pack) inst 0x0180 mask 0x3000'\n"
		"echo '      attr 3 Serial number = 5a5a435245443332'\n"
		"echo '      attr 4 Version = \"CPVER\"'\n"
		"echo '#11 t=11s up ONU>OLT tci=0x800b Get response class 6 (Circuit pack) inst 0xff01 result 0 (success) mask 0x2800 [secret]'\n"
		"echo '      attr 3 Serial number = [masked] [secret]'\n"
		"echo '      attr 5 Vendor id = \"ZTEC\"'\n"
		/* FiberHome's PPPoE configuration (ME 65323), untagged and with no attribute names (a class omci_trace has no
		   table for): only the class list blanks its user name and password */
		"echo '#12 t=12s down OLT>ONU tci=0x800c Set request class 65323 inst 0x0001 mask 0x5000'\n"
		"echo '      attr 2 = \"ZZCRED33\"'\n"
		"echo '      attr 4 = \"ZZCRED34\"'\n"
		/* FiberHome's class 65349 (strings of unknown content), untagged, no attribute names: the class list alone */
		"echo '#13 t=13s down OLT>ONU tci=0x800d Set request class 65349 inst 0x0001 mask 0x8000'\n"
		"echo '      attr 1 = \"ZZCRED35\"'\n"
		"echo '#14 t=14s down OLT>ONU tci=0x800e Set table request class 171 (Extended VLAN tagging operation configuration data) inst 0x0001 mask 0x0400 [extended]'\n"
		"echo '      attr 6 Received frame VLAN tagging operation table = f8000000f8000000000f000000000328 = filter outer prio 15 vid 4096 tpid/dei 0, inner prio 15 vid 4096 tpid/dei 0, ethertype 0; treatment remove 0, outer prio 15 vid 0 tpid/dei 0, inner prio 0 vid 101 tpid/dei 0 (default rule for untagged frames)'\n"
		"echo '#15 t=15s down OLT>ONU tci=0x800f Create request class 280 (GEM traffic descriptor) inst 0x0001 [extended]'\n"
		"echo '      attr 1 CIR = 167772125'\n"
		"echo '#16 t=16s up ONU>OLT tci=0x8010 Get response class 257 (ONU2-G) inst 0x0000 result 0 (success) mask 0x8000 [extended]'\n"
		"echo '      attr 1 Equipment id = \"ZZPERS36\"'\n");
	st_put(fake, body); chmod(fake, 0755);
	const char *save_ot = ot_path; int save_personal = O.personal;
	ot_path = fake;
	struct sb on = { 0 }, off = { 0 };
	O.personal = 1; ot_have_since = 0; emit_omci_trace(&on);
	O.personal = 0; ot_have_since = 0; emit_omci_trace(&off);
	st(on.s && !strstr(on.s, "ZZCRED") && strstr(on.s, "\n      attr 1 Vendor id = \"HWTC\"\n") && strstr(on.s, "\n      attr 3 Serial number = [blanked by pon_watch: credential]\n")
	   && strstr(on.s, "\n      attr 11 Logical password = [blanked by pon_watch: credential]\n") && strstr(on.s, "\n      attr 1 OLT vendor id = \"ZTEG\"\n")
	   && strstr(on.s, "\n      attr 1 LOID = [blanked by pon_watch: credential]\n") && strstr(on.s, "\n      attr 1 Pppoe password = [blanked by pon_watch: credential]\n")
	   && strstr(on.s, "\n      attr 1 Vendor id = \"ZTEV\"\n") && !strcasestr(on.s, "5a5a43524544")
	   && strstr(on.s, "\n      attr 4 Version = \"CPVER\"\n") && strstr(on.s, "\n      attr 5 Vendor id = \"ZTEC\"\n")
	   && strstr(on.s, "\n      attr 3 ONT identifier = \"ZZPERS30\"\n")
	   && strstr(on.s, "\n      attr 2 = [blanked by pon_watch: credential]\n") && strstr(on.s, "\n      attr 4 = [blanked by pon_watch: credential]\n")
	   && strstr(on.s, "\n      attr 1 = [blanked by pon_watch: credential]\n"),
	   "credentials: omci-trace consent ON — UNBLANKED source values blanked by pon_watch: ONU-G 3/11, all of 148 / 65530 (uploaded), an extended ONU-G, a ` [secret]` line, a vendor ME under a tagged header, a password-named attribute, the circuit pack's serial (an upload the recorder did not tag), FiberHome's PPPoE user name and password (ME 65323, untagged, no attribute names) and its class 65349; vendor ids / the circuit pack's version kept (also in a tagged ONU-G / circuit pack message); the IP host's ONT identifier (ME 134, personal) kept");
	st(on.s && strstr(on.s, "# omci-trace: 14 credential attribute value(s) blanked by pon_watch, 2 line(s) of no known shape left out"),
	   "credentials: omci-trace consent ON — the blanked and the left-out lines are counted (a line before any header, an unknown line under ONU-G)");
	st(off.s && !strstr(off.s, "ZZCRED") && !strstr(off.s, "ZZPERS30") && strstr(off.s, "\n#4 t=4s down OLT>ONU"),
	   "credentials: omci-trace consent OFF — header lines only, no planted credential, no personal value (the IP host's ONT identifier)");
	st(off.s && strstr(off.s, "\n      attr 6 Received frame VLAN tagging operation table = f8000000f8000000000f000000000328 = filter")
	   && strstr(off.s, "\n      attr 1 CIR = 167772125\n") && !strstr(off.s, "ZZPERS36") && !strstr(off.s, "ZZCRED28")
	   && strstr(off.s, "\n      attr 1 Equipment id = [masked: personal, no consent]\n"),
	   "credentials: omci-trace consent OFF — an EXTENDED record keeps what a baseline one of its class keeps (the ME 171 "
	   "row of an extended Set table, ME 280's CIR); an extended ONU2-G's equipment id masked by the table, an extended ONU-G blanked");
	free(on.s); free(off.s);
	/* 4. omci-ng documents with an UNBLANKED credential: consent ON (raw) and OFF (a stripper that lets it through) */
	{
		char dir[700];
		snprintf(dir, sizeof dir, "%s/omci-ng", td); mkdir(dir, 0755);
		snprintf(p, sizeof p, "%s/ngd.json", dir);
		st_put(p, "{\"schema\":\"omci-ng/1\",\"tool\":\"omci_ngd\",\"omci_ngd\":{\"ploam\":[{\"name\":\"Password\",\"secret\":true,\"ident\":\"ZZCRED40\"}],\"olt\":{\"known\":true}}}\n");
		snprintf(p, sizeof p, "%s/events.json", dir); st_put(p, "{\"broken\": ZZCRED41\n");
		snprintf(p, sizeof p, "%s/notes.json", dir);            /* unknown to the schema: raw with consent, credentials blanked */
		st_put(p, "{\"version\":1,\"services\":[{\"port\":\"0x0101\"}],\"auth\":{\"secret\":true,\"text\":\"ZZCRED43\"},\"omci_loid\":\"ZZCRED44\"}\n");
		const char *sod = omng_dir;
		omng_dir = dir; strip_hook = st_hook_leaky; st_leak_log.n = 0;   /* a stripper that lets everything through */
		struct sb a = { 0 }, c = { 0 };
		O.personal = 1; omng_reset(); emit_omng(&a);
		O.personal = 0; omng_reset(); emit_omng(&c);
		st(a.s && !strstr(a.s, "ZZCRED") && strstr(a.s, "\"ident\":\"<blanked>\"") && strstr(a.s, "1 credential value(s) blanked")
		   && strstr(a.s, "--keep-personal;") && strstr(a.s, "== omci-ng events.json NOT COLLECTED: the stripper printed something that is not one JSON object line")
		   && strstr(a.s, "===== omci-ng notes.json (tool unknown; raw, unknown to the schema, consent;") && strstr(a.s, "\"services\":[{\"port\":\"0x0101\"}]")
		   && strstr(c.s, "== omci-ng notes.json NOT COLLECTED: left out: unknown to the schema, no consent"),
		   "credentials: omci-ng consent ON — the --keep-personal stripper's output is blanked again (a \"secret\":true entry it let through); a document that does not parse is a note");
		st(c.s && !strstr(c.s, "ZZCRED") && strstr(c.s, "\"ident\":\"<blanked>\""),
		   "credentials: omci-ng consent OFF — a stripper that lets a credential through is blanked too (json_blank on its output)");
		free(a.s); free(c.s);
		omng_dir = sod; strip_hook = NULL; omng_reset();
	}
	{
		char cli[700], clil[700], clirc[700], src[700], dir[700], oj[800], b3[9000];
		snprintf(cli, sizeof cli, "%s/omci_mib", td); snprintf(clil, sizeof clil, "%s/mibcli.argv", td); snprintf(clirc, sizeof clirc, "%s/mibcli.rc", td);
		snprintf(src, sizeof src, "%s/mib_src.json", td); snprintf(dir, sizeof dir, "%s/omci-ng-mib", td); mkdir(dir, 0755);
		snprintf(oj, sizeof oj, "%s/omcid.json", dir);
		snprintf(b3, sizeof b3, "#!/bin/sh\necho \"$*\" >> '%s'\necho \"$OMNG_MEM_BACKGROUND\" > '%s/mibcli.bg'\n"
			"rc=$(cat '%s' 2>/dev/null); [ -n \"$rc\" ] && [ \"$rc\" != 0 ] && exit $rc\n"
			"cp '%s' '%s/mib.json.tmp' && mv '%s/mib.json.tmp' '%s/mib.json'\n", clil, td, clirc, src, dir, dir, dir);
		st_put(cli, b3); chmod(cli, 0755);
		/* the fake omcid: two children whose cmdline is "omcid" (the document names one of them as its pid) */
		pid_t kid[2];
		for (int i = 0; i < 2; i++) {
			kid[i] = fork();
			if (kid[i] == 0) { execl("/bin/sleep", "omcid", "60", (char *)NULL); _exit(127); }
		}
		for (int w = 0; w < 200; w++) {                    /* until both children exec'd (their cmdline is "omcid") */
			int ok = 0;
			for (int i = 0; i < 2; i++) {
				char cp[64], cl[16] = { 0 }; snprintf(cp, sizeof cp, "/proc/%d/cmdline", (int)kid[i]);
				FILE *f = fopen(cp, "r"); if (f) { if (fread(cl, 1, sizeof cl - 1, f)) {} fclose(f); }
				ok += !strcmp(cl, "omcid");
			}
			if (ok == 2) break;
			usleep(10000);
		}
		#define ST_OMCID_DOC(pid, sync, olt) do { char d_[700]; snprintf(d_, sizeof d_, "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"v\",\"pid\":%d," \
			"\"omcid\":{\"version\":1,\"session\":{\"ploam_state\":5,\"ploam_prev\":4,\"since_mono_ms\":1},\"mib_state\":{\"gen\":2,\"data_sync\":%d," \
			"\"me_count\":143,\"resets\":{\"olt\":%d,\"cli\":1,\"api\":0,\"simulate\":0,\"reregister\":0},\"last_reset\":{\"mono_ms\":9," \
			"\"by\":\"olt\"}}},\"uptime_s\":1,\"updated_s\":1}\n", (int)(pid), (sync), (olt)); st_put(oj, d_); } while (0)
		const char *H32A = "0123456789abcdef0123456789abcde1", *H32B = "5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5b", *H56 = "00000000000000000000000000000000000000000000000000000001";
		/* a 20-byte PERSONAL value (an equipment id's size: 40 hex digits) and two 20-byte secrets — one `"secret": true` on a
		   personal value, one whose class IS "secret" — that a stripper which forgot them would hand on */
		const char *H40P = "4857544341424344454647484950515253545556", *H40S = "7365637265747365637265747365637265747365",
		           *H40C = "6b65796b65796b65796b65796b65796b65796b65";
		snprintf(b3, sizeof b3, "{\"schema\":\"omci-ng/1\",\"tool\":\"mib\",\"version\":\"v\",\"pid\":1,\"mib\":{\"mes\":["
			"{\"class\":171,\"inst\":1,\"alarms\":\"%s\",\"attrs\":{\"1\":{\"class\":\"diagnostic\",\"raw\":\"%s\"},\"6\":{\"class\":\"diagnostic\",\"rows\":[\"%s\",\"%s\"]}}},"
			"{\"class\":256,\"inst\":0,\"attrs\":{\"2\":{\"class\":\"personal\",\"raw\":\"%s\",\"v\":\"ZZPERS\"},\"3\":{\"class\":\"diagnostic\",\"secret\":true,\"raw\":\"5a5a43524544\",\"v\":\"ZZCRED60\"}},"
			"\"history\":[{\"seq\":3,\"attrs\":[{\"n\":11,\"class\":\"diagnostic\",\"text\":\"Logical password = ZZCRED61\",\"secret\":true}]}]},"
			"{\"class\":257,\"inst\":0,\"attrs\":{\"1\":{\"class\":\"personal\",\"raw\":\"%s\"},\"2\":{\"class\":\"personal\",\"secret\":true,\"raw\":\"%s\"},"
			"\"3\":{\"class\":\"secret\",\"rows\":[\"%s\"]}}}],"
			"\"key\":{\"md\":\"%s\"},\"omci_lpwd\":\"ZZCRED62\"},\"uptime_s\":1,\"updated_s\":1}\n", H56, H32A, H32A, H32A, H32B, H40P, H40S, H40C, H32A);
		st_put(src, b3);
		const char *smc = mib_cli, *sod = omng_dir; char srd[512]; snprintf(srd, sizeof srd, "%s", run_dir);
		mib_cli = cli; omng_dir = dir; strip_hook = st_hook_leaky; st_leak_log.n = 0;
		snprintf(run_dir, sizeof run_dir, "%s", td); memset(dl_full_for, 0, sizeof dl_full_for);
		mib_have_prev = 0; mib_prev_key[0] = mib_done_key[0] = 0; mib_dumps = 0; mibdoc_mt = -1; mib_builds = 0;
		char lg[800]; snprintf(lg, sizeof lg, "%s/%s", td, MIB_LOG_NAME); unlink(lg);
		struct sb t1 = { 0 }, t2 = { 0 }, t3 = { 0 }, t4 = { 0 }, t5 = { 0 }, t6 = { 0 }, t7 = { 0 };
		O.personal = 1; ST_OMCID_DOC(kid[0], 5, 0); st_put(clirc, "0\n");
		int s1 = emit_mib(&t1, 12), s2 = emit_mib(&t2, 24), s3 = emit_mib(&t3, 36);
		char *L = st_slurp(lg), *C = st_slurp(clil), *S = strdup(st_leak_log.s ? st_leak_log.s : "");
		st(!s1 && s2 && !s3 && t1.s && strstr(t1.s, "key sync=0x05 resets=0 (changed since the last slow tick: waiting for it to settle)")
		   && t2.s && strstr(t2.s, "== omci-mib: mib.json collection 1 (sync=0x05 resets=0): ") && strstr(t2.s, " -> mib.log\n")
		   && t3.s && strstr(t3.s, "(unchanged since the last collection)") && !strstr(t3.s, "collection 2") && mib_builds == 1 && !strcmp(C, "--build\n"),
		   "omci-mib: the key waits to settle (tick 12 waits; 24 runs `omci_mib --build` ONCE and collects mib.json; 36 is unchanged: no build, no collection)");
		st(S && strstr(S, "--keep-personal") && strstr(S, "mib ") && strstr(S, "/mib.json\n") && L && strstr(L, "===== omci-ng mib.json (tool mib; personal values KEPT (user consent), secret values removed by omng_strip --keep-personal;")
		   && strstr(L, "# omci-mib: collection 1 at tick 24 (the MIB key settled: key sync=0x05 resets=0)\n"),
		   "omci-mib consent ON: mib.json through the stripper as tool `mib` with --keep-personal, into mib.log under its header");
		st(L && strstr(L, H56) && strstr(L, "\"raw\":\"0123456789abcdef0123456789abcde1\"") && strstr(L, "\"rows\":[\"0123456789abcdef0123456789abcde1\",\"0123456789abcdef0123456789abcde1\"]")
		   && !strstr(L, "ZZCRED") && !strstr(L, "5a5a43524544") && strstr(L, "\"md\":\"<blanked>\"") && strstr(L, "\"v\":\"ZZPERS\""),
		   "omci-mib: a DIAGNOSTIC value's 32-hex raw / rows and an ME's alarm bitmap are kept (hexok); any other 32-hex string, a \"secret\":true value and a credential-named key are blanked");
		/* with consent the exemption covers every value the stripper KEPT (--keep-personal: personal too), never a secret */
		st(L && strstr(L, "\"2\":{\"class\":\"personal\",\"raw\":\"5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5b\"")
		   && strstr(L, "\"1\":{\"class\":\"personal\",\"raw\":\"4857544341424344454647484950515253545556\"}")
		   && !strstr(L, H40S) && !strstr(L, H40C) && strstr(L, "\"3\":{\"class\":\"secret\",\"rows\":[\"<blanked>\"]}"),
		   "omci-mib consent ON: a consented PERSONAL value's 32- / 40-hex raw is kept (hexok follows the stripper's verdict); a 40-hex secret (\"secret\":true or class \"secret\") never appears");
		free(L); free(C); free(S);
		{ char cmd[3200]; snprintf(cmd, sizeof cmd, "cp '%s' '%s/x.tmp' && mv '%s/x.tmp' '%s/mib.json'", src, dir, dir, dir); if (system(cmd)) {} }
		emit_mib(&t4, 48);
		st(t4.s && strstr(t4.s, "== omci-mib: mib.json collection 2 (changed): ") && mib_builds == 1, "omci-mib: a mib.json rebuilt by someone else (the LuCI page) is collected at the next slow tick, without a build");
		/* consent OFF: the stripper without --keep-personal; the build is retried when another build holds the lock (exit 4) */
		O.personal = 0; ST_OMCID_DOC(kid[0], 7, 0); st_put(clirc, "4\n"); st_leak_log.n = 0;
		emit_mib(&t5, 60); emit_mib(&t6, 72);
		st(t6.s && strstr(t6.s, "another build holds its lock — retried at the next slow tick") && mib_builds == 2, "omci-mib: omci_mib exit 4 (its lock held) leaves the key unsettled-done");
		st_put(clirc, "0\n"); emit_mib(&t7, 84);
		S = strdup(st_leak_log.s ? st_leak_log.s : ""); L = st_slurp(lg);
		st(t7.s && strstr(t7.s, "== omci-mib: mib.json collection 3 (sync=0x07 resets=0)") && mib_builds == 3 && S && !strstr(S, "--keep-personal") && strstr(S, "mib ")
		   && L && strstr(L, "(tool mib; only the values classed diagnostic kept by omng_strip, no consent;"),
		   "omci-mib consent OFF: the retry at the next slow tick builds and collects, through the stripper WITHOUT --keep-personal");
		{   /* without consent the exemption is diagnostic-only — a personal value a stripper let through keeps no hex */
			const char *c3 = L ? strstr(L, "# omci-mib: collection 3 at") : NULL;
			st(c3 && !strstr(c3, H32B) && !strstr(c3, H40P) && !strstr(c3, H40S) && !strstr(c3, H40C) && strstr(c3, "\"raw\":\"0123456789abcdef0123456789abcde1\"")
			   && strstr(c3, "\"1\":{\"class\":\"personal\",\"raw\":\"<blanked>\"}"),
			   "omci-mib consent OFF: a personal 32- / 40-hex raw is blanked (no consent: the exemption covers diagnostic values only); diagnostic hex kept");
		}
		free(S); free(L);
		{
			int scap = O.cap_kb; O.cap_kb = 8;                       /* delta_log_max() = 1024 bytes */
			unlink(lg); mib_drop_run[0] = 0;
			char body[600]; int okp = 1;
			for (int c = 1; c <= 4; c++) {
				int bn = snprintf(body, sizeof body, "# omci-mib: collection %d at tick %d (x)\n{\"c\":\"COLL%d", c, c * 10, c);
				memset(body + bn, 'g' + c, 300); body[bn + 300] = 0; strcat(body, "\"}\n");
				okp &= mib_log_put(c * 10, body, strlen(body));
				if (c == 3) {                                            /* only the OLDEST goes: 2 and 3 fit after one line */
					char *M3 = st_slurp(lg);
					okp &= M3 && !strstr(M3, "COLL1") && strstr(M3, "COLL2") && strstr(M3, "COLL3") && strstr(M3, "# mib.log: 1 older") == M3;
					free(M3);
				}
			}
			char *M = st_slurp(lg); struct stat ms; long msz = stat(lg, &ms) ? -1 : (long)ms.st_size;
			const char *c4 = M ? strstr(M, "COLL4") : NULL;
			st(okp && M && c4 && !strstr(M, "COLL1") && !strstr(M, "COLL2") && strstr(M, "COLL3")
			   && strstr(M, "# mib.log: 2 older collection(s) dropped to keep the newest within 1024 bytes") == M
			   && msz > 0 && msz <= 1024 && strstr(M, "# pon_watch tick=30 uptime=") && M[msz - 1] == '\n'
			   && !strstr(c4 + 5, "COLL"),
			   "omci-mib: mib.log keeps the NEWEST collection — 4 collections of ~375 B in a 1024 B mib.log: at the 3rd only the oldest "
			   "goes, at the 4th the 2nd too (whole, one line says how many), the file ends with 4 and stays within the bound");
			char big[1400]; memset(big, 'z', sizeof big - 1); big[sizeof big - 1] = 0; memcpy(big, "# omci-mib: collection 5 at tick 50 (x)\n", 40);
			int rb = mib_log_put(50, big, strlen(big));
			char *M2 = st_slurp(lg);
			st(!rb && M && M2 && !strcmp(M, M2), "omci-mib: a collection larger than mib.log's bound by itself is refused (it stays in its snapshot) and mib.log is unchanged");
			free(M); free(M2);
			O.cap_kb = scap; unlink(lg); mib_drop_run[0] = 0;
		}
		{   /* omci_mib --build deferred (exit 5: mib.state says omcid's MIB was reset < 15 s ago) is retried next slow tick */
			char dk[96]; snprintf(dk, sizeof dk, "%s", mib_done_key);
			long nb = mib_builds;
			struct sb td5 = { 0 };
			st_put(clirc, "5\n"); mib_done_key[0] = 0;
			int s5 = emit_mib(&td5, 91);
			st(s5 && td5.s && strstr(td5.s, "omci_mib --build: omcid's MIB was reset moments ago — retried at the next slow tick")
			   && !mib_done_key[0] && mib_builds == nb + 1,
			   "omci-mib: omci_mib --build exit 5 (deferred: the MIB settling) leaves the key not done: the next slow tick builds again");
			st_put(clirc, "0\n"); snprintf(mib_done_key, sizeof mib_done_key, "%s", dk);
			free(td5.s);
		}
		{   /* the build runs as a BACKGROUND run (OMNG_MEM_BACKGROUND=1 in its environment); exit 6 (not run: the
			   unit short of memory) is one line and the key stays not done: the next slow tick tries again */
			char dk[96]; snprintf(dk, sizeof dk, "%s", mib_done_key);
			long nb = mib_builds;
			struct sb td6 = { 0 };
			char bgf[760]; snprintf(bgf, sizeof bgf, "%s/mibcli.bg", td); unlink(bgf);
			st_put(clirc, "6\n"); mib_done_key[0] = 0;
			int s6 = emit_mib(&td6, 93);
			char *bgv = st_slurp(bgf);
			st(s6 && td6.s && strstr(td6.s, "omci_mib --build: not run, the unit is short of memory (MemAvailable ")
			   && strstr(td6.s, " kB) — retried at the next slow tick\n") && !strstr(td6.s, "the build failed")
			   && !mib_done_key[0] && mib_builds == nb + 1 && bgv && !strcmp(bgv, "1\n"),
			   "omci-mib: omci_mib runs as a background run (OMNG_MEM_BACKGROUND=1); its exit 6 (the unit short of memory) is one line, "
			   "nothing collected, the key not done: the next slow tick tries again");
			free(bgv);
			st_put(clirc, "0\n"); snprintf(mib_done_key, sizeof mib_done_key, "%s", dk);
			free(td6.s);
		}
		{
			long d0 = mib_doc_keys;
			mib_have_prev = 0;
			struct sb k1 = { 0 }, k2 = { 0 }, k3 = { 0 }, k4 = { 0 };
			ST_OMCID_DOC(kid[0], 14, 3);
			emit_mib(&k1, 100);
			st(k1.s && strstr(k1.s, "== omci-mib: key sync=0x0e resets=3 (changed since the last slow tick") && mib_doc_keys == d0 + 1,
			   "omci-mib: the key from the running omcid's omcid.json mib_state (sync=0x0e resets=3)");
			char doc[700];
			snprintf(doc, sizeof doc, "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"v\",\"pid\":%d,\"omcid\":{\"version\":1,"
			         "\"interface\":{\"reload\":1}},\"uptime_s\":1,\"updated_s\":1}\n", (int)kid[1]);
			st_put(oj, doc);
			emit_mib(&k2, 101);
			st(k2.s && strstr(k2.s, "== omci-mib: no MIB key (omcid not running)\n") && mib_doc_keys == d0 + 1 && !mib_have_prev,
			   "omci-mib: an omcid.json without mib_state -> no MIB key (one line)");
			ST_OMCID_DOC(kid[0], 14, 3);
			kill(kid[0], SIGKILL); waitpid(kid[0], NULL, 0);
			emit_mib(&k3, 102);
			st(k3.s && strstr(k3.s, "== omci-mib: no MIB key (omcid not running)\n") && mib_doc_keys == d0 + 1,
			   "omci-mib: a document whose omcid is gone (a dead pid) -> no MIB key");
			unlink(oj);
			emit_mib(&k4, 103);
			st(k4.s && strstr(k4.s, "== omci-mib: no MIB key (omcid not running)\n"), "omci-mib: no omcid.json at all -> no MIB key");
			free(k1.s); free(k2.s); free(k3.s); free(k4.s);
		}
		{ char f[800]; snprintf(f, sizeof f, "%s/mib.json.fail", dir); st_put(f, "x\n");
		  char cmd[3200]; snprintf(cmd, sizeof cmd, "cp '%s' '%s/x.tmp' && mv '%s/x.tmp' '%s/mib.json'", src, dir, dir, dir); if (system(cmd)) {}
		  struct sb t8 = { 0 }, t9 = { 0 }; emit_mib(&t8, 96); omng_reset(); emit_omng(&t9);
		  st(t8.s && strstr(t8.s, "NOT COLLECTED: the stripper printed something that is not one JSON object line — only the stripper's output is ever stored")
		     && !strstr(t8.s, "ZZPERS") && t9.s && !strstr(t9.s, "mib.json") && !strstr(t9.s, "ZZ"),
		     "omci-mib: a stripper failure is one NOT COLLECTED line; emit_omng leaves mib.json to emit_mib (OMNG_SKIP)");
		  free(t8.s); free(t9.s); unlink(f); }
		{   /* wiring: a settled MIB runs the change tier on the same slow tick; the collection lands in mib.log, not the snapshot */
			struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
			plan_parse(&pl, "change onu gtcwg\nslow onu gtcsng\n", "selftest-change", null ? null : stderr); if (null) fclose(null);
			const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_cli;
			int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every; O.dmesg = O.logread = O.proc = 0; O.slow_every = 12;
			const char *sot = ot_path; ot_path = "";
			ST_OMCID_DOC(kid[1], 5, 0);
			mib_have_prev = 0; mib_done_key[0] = 0; change_passes = 0; O.personal = 1; mibdoc_mt = -1;
			char s0[800]; snprintf(s0, sizeof s0, "%s/snapc.txt", td);
			char cl[800]; snprintf(cl, sizeof cl, "%s/%s", td, CHANGE_LOG_NAME); unlink(cl);
			char pr[800], pg[900]; snprintf(pr, sizeof pr, "%s/procchg", td); mkdir(pr, 0755);   /* one active GEM, so the tick has a traffic section */
			snprintf(pg, sizeof pg, "%s/onu", pr); mkdir(pg, 0755); snprintf(pg, sizeof pg, "%s/onu/gpe_gem_port", pr);
			st_put(pg, "GEM PORT ID  GEM PORT IDX  OMCI  MC  ENCRYPT  DIR\n        260            12     0   0        0    2\n");
			const char *spr = proc_root; proc_root = pr;
			snapshot(&pl, 0, s0); char *x0 = st_slurp(s0);
			snapshot(&pl, 12, s0); char *x1 = st_slurp(s0), *xc = st_slurp(cl);
			st(x0 && x1 && !strstr(x0, "# --- change tier") && strstr(x1, "# --- change tier, pass 1: the MIB settled on a new key\n")
			   && strstr(x1, "\n== change tier, pass 1: ") && strstr(x1, " bytes -> change.log\n") && !strstr(x1, "MISSING gtcwg")
			   && strstr(xc, "# --- change tier, pass 1: the MIB settled on a new key\n") && strstr(xc, "MISSING gtcwg")
			   && strstr(x1, "-> mib.log") && !strstr(x1, "\"class\":171"),
			   "change tier: runs on the slow tick where the MIB settles (not before) into change.log, and the MIB collection goes to mib.log, not the snapshot");
			{   /* the tick's traffic section (and whatever follows it up to the probe) is in the pass too, after its marker */
				const char *mark = xc ? strstr(xc, "# the provisioned view at this pass") : NULL;
				st(x1 && strstr(x1, "===== per-GEM traffic (gpegtcg <i>) =====") && mark && strstr(mark, "===== per-GEM traffic (gpegtcg <i>) =====\n"),
				   "change tier: change.log carries the tick's traffic / vlan_hw / mgmt_probe sections after the pass, and the snapshot keeps its own");
			}
			free(xc); unlink(cl);
			st(!change_due(0, 0, 1) && change_due(5, 1, 1) && !change_due(1, 0, 1) && change_due(1, 0, 0) && change_due(11, 0, 0) && !change_due(2, 0, 0),
			   "change tier: due on a settled MIB; with no MIB key at the 2nd slow tick and every 10th after; never otherwise (a pass has run)");
			change_passes = 0;
			st(change_due(10, 0, 1) != NULL, "change tier: forced at the 10th slow tick when the MIB never settled");
			free(x0); free(x1); free(pl.e);
			cli_hook = sh; O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se; ot_path = sot; change_passes = 0; proc_root = spr;
		}
		#undef ST_OMCID_DOC
		kill(kid[1], SIGKILL); waitpid(kid[1], NULL, 0);
		free(t1.s); free(t2.s); free(t3.s); free(t4.s); free(t5.s); free(t6.s); free(t7.s);
		mib_cli = smc; omng_dir = sod; strip_hook = NULL; omng_reset();
		snprintf(run_dir, sizeof run_dir, "%s", srd); memset(dl_full_for, 0, sizeof dl_full_for);
		mib_have_prev = 0; mib_prev_key[0] = mib_done_key[0] = 0; mib_dumps = 0; mibdoc_mt = -1;
	}
	{   /* the unit's node name in a JSON document (ubus system board) is masked without consent; "OpenWrt" is nobody's */
		O.personal = 0; pd_reset(); snprintf(pd_host, sizeof pd_host, "synth-node7");
		struct sb t = { 0 }; sb_puts(&t, "{\"hostname\":\"synth-node7\",\"release\":{\"distribution\":\"OpenWrt\"}}\n"); pd_mask(&t);
		snprintf(pd_host, sizeof pd_host, "OpenWrt");
		struct sb u = { 0 }; sb_puts(&u, "{\"hostname\":\"OpenWrt\"}\n"); pd_mask(&u);
		st(t.s && !strstr(t.s, "synth-node7") && strstr(t.s, "\"hostname\":\"<hostname>\"") && strstr(t.s, "OpenWrt") && u.s && strstr(u.s, "\"OpenWrt\""),
		   "personal OFF: the unit's own node name is masked anywhere (a ubus JSON document); the default OpenWrt is kept");
		snprintf(pd_host, sizeof pd_host, "Nokia");
		struct sb w = { 0 }; sb_puts(&w, "Linux Nokia 6.18.55 #0\nBoard: CIG (Nokia G-010S-A)\n"); pd_mask(&w);
		st(w.s && strstr(w.s, "Nokia G-010S-A") && !strstr(w.s, "<hostname>"),
		   "personal OFF: a node name that is a maker's word is nobody's — the report keeps the word");
		free(t.s); free(u.s); free(w.s); pd_reset();
	}
	/* 6. personal fields in CLI replies, consent-only proc tables, the refused proc file, the system files */
	{
		const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_cli_pon;
		struct sb a = { 0 }, c = { 0 };
		O.personal = 0; emit_verb(&a, K_ONU, "gtcpig");
		O.personal = 1; emit_verb(&c, K_ONU, "gtcpig");
		st(a.s && strstr(a.s, "RAW gtcpig errorcode=0 reach_extender_present=0 odn_class=1 olt_tx_power=4 pon_id=<withheld>\n") && !strstr(a.s, "ZZPONID")
		   && c.s && strstr(c.s, "pon_id=\"ZZPONID 1 2\""), "personal field: gtcpig pon_id is <withheld> without consent (quoted array included), recorded with it");
		free(a.s); free(c.s); cli_hook = sh;
		char pr[700]; snprintf(pr, sizeof pr, "%s/procdrv", td); mkdir(pr, 0755); snprintf(p, sizeof p, "%s/onu", pr); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/onu/gpe_shortfwdmac", pr); st_put(p, "no;mac_address\n0;021a2b3c4d77 ZZMACTABLE\n");
		snprintf(p, sizeof p, "%s/onu/tmu_eqt", pr); st_put(p, "queue table ok\n");
		const char *spr = proc_root; proc_root = pr;
		struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
		plan_parse(&pl, "change proc-onu gpe_shortfwdmac\nchange proc-onu tmu_eqt\n", "selftest-proc", null ? null : stderr); if (null) fclose(null);
		struct sb m = { 0 }, k = { 0 };
		O.personal = 0; emit_tier(&m, &pl, T_CHANGE, K_PROC_ONU);
		O.personal = 1; emit_tier(&k, &pl, T_CHANGE, K_PROC_ONU);
		st(m.s && !strstr(m.s, "ZZMACTABLE") && strstr(m.s, "/onu/gpe_shortfwdmac NOT COLLECTED: it holds learned/forwarded addresses") && strstr(m.s, "queue table ok\n# cost ")
		   && k.s && strstr(k.s, "ZZMACTABLE"), "proc: an address table is read only with consent; a change-tier dump carries its `# cost` line (ms, bytes)");
		{
			snprintf(p, sizeof p, "%s/onu/gpe_shortfwdipv4mc", pr);
			st_put(p, "\nName:        ONU_GPE_SHORT_FWD_TABLE_IPV4_MC\nID:          9\n"
			          "no;bridge_index;ip_address;fid;key_code;port_map;include_enable;msf_enable;igmp;source_filter_pointer;activity\n"
			          "3;1;0xef020304;0;2;1;0;0;1;0;1\n");
			struct plan pm = { 0 }; FILE *nl = fopen("/dev/null", "w");
			plan_parse(&pm, "slow proc-onu gpe_shortfwdipv4mc\n", "selftest-mc", nl ? nl : stderr); if (nl) fclose(nl);
			struct sb x = { 0 }, y = { 0 };
			O.personal = 0; emit_tier(&x, &pm, T_SLOW, K_PROC_ONU);
			O.personal = 1; emit_tier(&y, &pm, T_SLOW, K_PROC_ONU);
			st(x.s && !strstr(x.s, "0xef020304") && strstr(x.s, "/onu/gpe_shortfwdipv4mc =====\n# column ip_address withheld")
			   && strstr(x.s, "\n3;1;<withheld>;0;2;1;0;0;1;0;1\n") && strstr(x.s, "no;bridge_index;ip_address;fid;")
			   && y.s && strstr(y.s, "3;1;0xef020304;0;2;1;") && !strstr(y.s, "withheld"),
			   "proc: gpe_shortfwdipv4mc without consent keeps the row (bridge, FID, port map) with its group address <withheld>; raw with consent");
			free(x.s); free(y.s); free(pm.e);
		}
		st(plan_errors("change proc-onu gpe_omci_dl_data\n") > 0 && plan_errors("core proc-onu tmu_eqt\n") > 0 && plan_errors("change proc-onu tmu_eqt\n") == 0
		   && plan_errors("slow onu gpebpcg 0 1 0\n") > 0,
		   "plan: gpe_omci_dl_data refused; proc dumps in slow/change only; gpebpcg's reset_mask must be 0");
		{ struct sb q = { 0 }; change_pass_bytes = CHANGE_PASS_MAX; emit_tier(&q, &pl, T_CHANGE, K_PROC_ONU); change_pass_bytes = 0;
		  st(q.s && strstr(q.s, "# NOT READ: this change pass is over its") && !strstr(q.s, "queue table ok"),
		     "proc: a change pass stops reading /proc dumps at its byte budget (the tree cap is RAM)"); free(q.s); }
		free(m.s); free(k.s); free(pl.e); proc_root = spr;
		char sr[700]; snprintf(sr, sizeof sr, "%s/sysroot", td);
		snprintf(p, sizeof p, "%s/proc", sr); mkdir(sr, 0755); mkdir(p, 0755); snprintf(p, sizeof p, "%s/proc/net", sr); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/proc/meminfo", sr); st_put(p, "MemTotal: 60000 kB\n");
		snprintf(p, sizeof p, "%s/proc/net/route", sr); st_put(p, "Iface Destination Gateway\nlct0 0002000A ZZROUTE\n");
		snprintf(p, sizeof p, "%s/sys", sr); mkdir(p, 0755); snprintf(p, sizeof p, "%s/sys/class", sr); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/sys/class/net", sr); mkdir(p, 0755); snprintf(p, sizeof p, "%s/sys/class/net/lct0", sr); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/sys/class/net/lct0/statistics", sr); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/sys/class/net/lct0/statistics/rx_bytes", sr); st_put(p, "1234\n");
		snprintf(p, sizeof p, "%s/sys/class/net/lct0/mtu", sr); st_put(p, "1500\n");
		const char *ssr = sys_root; sys_root = sr;
		struct sb y = { 0 }, z = { 0 }, n1 = { 0 };
		O.personal = 0; emit_sysfiles(&y, 0); emit_netstat(&y); emit_sysfiles(&n1, 3);
		O.personal = 1; emit_sysfiles(&z, 10);
		st(y.s && strstr(y.s, "===== /proc/meminfo =====\nMemTotal: 60000 kB\n") && strstr(y.s, "== /proc/net/route NOT COLLECTED") && !strstr(y.s, "ZZROUTE")
		   && strstr(y.s, "netstat lct0 mtu=1500 rx_bytes=1234\n") && z.s && strstr(z.s, "ZZROUTE") && n1.s && !strstr(n1.s, "route"),
		   "system files: read every slow tick or every 10th; the hex-address route table only with consent; netstat = every statistics file");
		free(y.s); free(z.s); free(n1.s);
		{   /* INDEX.txt previous_boot=: the kept console's ends — a reboot of ours, procd's word for an upgrade or an SSH reboot
		       (alone, or after ours: both), one of ours that did not happen before procd's, and nobody's */
			static const char OURS[] = "[ 900.1] omci-ng: reboot requested by omcid: the OLT sent a reboot\n";
			static const char SYSU[] = "[ 950.1] procd: - sysupgrade requested by ubus system sysupgrade (user root) -\n";
			static const char SIG[] = "[ 950.2] procd: - reboot requested by signal 15 from reboot[812] <- ash[790] -\n";
			static const struct { const char *a, *b, *want; } B[] = {
				{ OURS, "", "previous_boot=requested console=kept dmesg_records=0 rebootcause=none oom_kills=0 requested=\"omci-ng: reboot "
				  "requested by omcid: the OLT sent a reboot\" last_line=" },
				{ SYSU, "", " requested=\"procd: - sysupgrade requested by ubus system sysupgrade (user root) -\" last_line=" },
				{ "", SIG, "previous_boot=requested console=kept dmesg_records=0 rebootcause=none oom_kills=0 requested=\"procd: - reboot "
				  "requested by signal 15 from reboot[812] <- ash[790] -\" last_line=" },
				{ OURS, SIG, " requested=\"omci-ng: reboot requested by omcid: the OLT sent a reboot | procd: - reboot requested by signal 15" },
				{ SYSU, OURS, " requested=\"omci-ng: reboot requested by omcid: the OLT sent a reboot\" last_line=" },
				{ "[ 1.0] procd: - early -\n", "", "previous_boot=unrequested console=kept dmesg_records=0 rebootcause=none oom_kills=0 last_line=" },
			};
			int good = 1;
			snprintf(p, sizeof p, "%s/sys/fs", sr); mkdir(p, 0755); snprintf(p, sizeof p, "%s/sys/fs/pstore", sr); mkdir(p, 0755);
			snprintf(p, sizeof p, "%s/sys/fs/pstore/console-ramoops-0", sr);
			for (size_t i = 0; i < sizeof B / sizeof B[0]; i++) {
				char con[600]; struct sb ix = { 0 };
				snprintf(con, sizeof con, "[ 0.0] Linux version\n%s%s[ 960.0] reboot: Restarting system\n", B[i].a, B[i].b);
				st_put(p, con); index_previous_boot(&ix);
				if (!ix.s || !strstr(ix.s, B[i].want)) { good = 0; fprintf(stderr, "previous_boot case %zu: %s", i, ix.s ? ix.s : "(none)\n"); }
				free(ix.s);
			}
			st(good, "index: previous_boot=requested for a reboot of ours and for procd's (an upgrade, SSH), the later one said; unrequested for neither");
			unlink(p);
		}
		sys_root = ssr;
	}
	{   /* ubus documents (in process, ub_call; the fake libubus's canned replies, pw_host/libubus.h): each call one JSON document,
	       credentials blanked in both modes; a non-JSON reply, a missing object or an unanswered call is one line */
		char ub[700], up[800]; snprintf(ub, sizeof ub, "%s/ubus", td); mkdir(ub, 0755);
		snprintf(up, sizeof up, "%s/network.interface", ub); mkdir(up, 0755);
		snprintf(up, sizeof up, "%s/network.interface/dump", ub); st_put(up, "{\"interface\":[{\"proto\":\"pppoe\",\"password\":\"ZZCRED60\",\"up\":true}]}\n");
		snprintf(up, sizeof up, "%s/system", ub); mkdir(up, 0755);
		snprintf(up, sizeof up, "%s/system/board", ub); st_put(up, "not json ZZCRED61\n");
		snprintf(up, sizeof up, "%s/system/info", ub); st_put(up, "!status 7\n");   /* (no network.device: its lookup fails) */
		const char *su = ubus_path; ubus_path = ub;
		struct sb a = { 0 }; O.personal = 1; emit_ubus(&a);
		st(a.s && !strstr(a.s, "ZZCRED") && strstr(a.s, "===== ubus call network.interface dump (1 credential value(s) blanked) =====\n{\"interface\":[{\"proto\":\"pppoe\",\"password\":\"<blanked>\",\"up\":true}]}\n")
		   && strstr(a.s, "== ubus call system board NOT COLLECTED: not one JSON document") && strstr(a.s, "== ubus call network.device status NOT COLLECTED: ubus refused it (exit 4)")
		   && strstr(a.s, "== ubus call system info NOT COLLECTED: ubus did not answer within 5000 ms\n"),
		   "ubus: a document's credential is blanked with consent too; a reply that is not JSON, a failing or unanswered call, is one line");
		free(a.s); ubus_path = su;
	}
	ot_path = save_ot; O.personal = save_personal; ot_have_since = 0; ot_since = 0;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
struct st_member { char name[101]; size_t off, n; };
static int st_untar(const char *path, struct sb *z, struct st_member *m, int max)    /* -> member count, -1 = unreadable */
{
	gzFile g = gzopen(path, "rb"); char buf[4096]; int r, n = 0;
	if (!g) return -1;
	while ((r = gzread(g, buf, sizeof buf)) > 0) sb_add(z, buf, (size_t)r);
	gzclose(g);
	for (size_t o = 0; z->s && o + 512 <= z->n && z->s[o] && n < max; n++) {
		snprintf(m[n].name, sizeof m[n].name, "%.100s", z->s + o);
		char sz[13]; memcpy(sz, z->s + o + 124, 12); sz[12] = 0;
		m[n].n = (size_t)strtoull(sz, NULL, 8); m[n].off = o + 512;
		o += 512 + (m[n].n + 511) / 512 * 512;
	}
	return n;
}
static const char *st_member_text(const struct sb *z, const struct st_member *m, int n, const char *name, size_t *len)
{
	for (int i = 0; i < n; i++) if (!strcmp(m[i].name, name)) { *len = m[i].n; return z->s + m[i].off; }
	*len = 0; return NULL;
}
static void st_build_stub(const char *path) { st_put(path, "BUILD-STUB\n"); }
static void st_report(void)
{
	char tmpl[] = "/tmp/pon_watch_report_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], status[600];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "report: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status; int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); snprintf(status, sizeof status, "%s/st.json", td);
	static const char *const A = "20261004T100000Z-0000aaaa", *const B = "20261004T090000Z-0000bbbb";
	snprintf(p, sizeof p, "%s/%s", tree, A); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/%s", tree, B); mkdir(p, 0755);
	static const long ticks[] = { 0, 1, 5 };
	for (size_t i = 0; i < NELEM(ticks); i++) {
		snprintf(p, sizeof p, "%s/%s/%04ld.txt", tree, A, ticks[i]);
		char h[96]; snprintf(h, sizeof h, "HEALTH PLOAM=%d tick=%ld\n# body\n", i ? 5 : 1, ticks[i]); st_put(p, h);
	}
	snprintf(p, sizeof p, "%s/%s/CONSENT", tree, A); st_put(p, PD_MASKED "\n");
	snprintf(p, sizeof p, "%s/%s/kernel.log", tree, A); st_put(p, "12345\n");
	snprintf(p, sizeof p, "%s/%s/0000.txt", tree, B); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(p, sizeof p, "%s/%s/CONSENT", tree, B); st_put(p, PD_INCLUDED "\n");
	st_put(guide, "GUIDE-FIXTURE: the reader's guide\n");
	char js[1400]; snprintf(js, sizeof js, "{\"version\":1,\"running\":0,\"pid\":1,\"run_dir\":\"%s/%s\",\"state\":\"ready\",\"ready\":1,\"o5_first_up\":52.0,\"o5_losses\":1}\n", tree, A);
	st_put(status, js);
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = status; O.personal = 0; pw_daemon = 0; run_dir[0] = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n = -1; size_t gl = 0, il = 0;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	const char *gt = n > 0 ? st_member_text(&z, m, n, GUIDE_NAME, &gl) : NULL, *it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	st(n >= 2 && !strcmp(m[0].name, GUIDE_NAME) && !strcmp(m[1].name, INDEX_NAME) && gt && gl == 34 && !memcmp(gt, "GUIDE-FIXTURE: the reader's guide\n", 34),
	   "report: README.md (the --guide file, byte for byte) and INDEX.txt are the archive's first two members, at its root");
	char *ix = it ? strndup(it, il) : strdup("");
	char want[1400]; snprintf(want, sizeof want, "run pon_watch/%s consent=\"%s\"", A, PD_MASKED);
	st(strstr(ix, want) && strstr(ix, "snapshots=3 ") && strstr(ix, "present=0000-0001,0005 rotated_out=0002-0004") &&
	   strstr(ix, "first 0000: HEALTH PLOAM=1 tick=0") && strstr(ix, "last 0005: HEALTH PLOAM=5 tick=5") && strstr(ix, "  file kernel.log 6\n") &&
	   strstr(ix, "archive_personal_data=\"" PD_MASKED "\""),
	   "report: INDEX.txt lists the run (consent, ticks present and rotated out, first/last HEALTH line, every other file with its size)");
	st(strstr(ix, "left_out_runs=1 ") && !(z.s && memmem(z.s, z.n, "0000bbbb", 8)),
	   "report: INDEX.txt counts a run left out for consent and names it nowhere in the archive");
	snprintf(want, sizeof want, "source=%s run=%s", status, A);
	st(strstr(ix, want) && strstr(ix, " state=ready ") && strstr(ix, " o5_first_up=52.0 ") && strstr(ix, " o5_losses=1 ") && strstr(ix, " tick=? "),
	   "report: INDEX.txt carries the fibre timeline of the logger's status document (--pack-only: the file the daemon left)");
	st(strstr(ix, sn_vendor[0] ? "\nserial_vendor=" : "\nserial_vendor=-\n") != NULL,
	   "report: INDEX.txt names the serial's 4-letter maker code (serial_vendor=, diagnostic), or - before any serial was learned");
	free(ix); free(z.s); memset(&z, 0, sizeof z);
	O.guide = "/nonexistent-selftest/README.md"; n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	gt = n > 0 ? st_member_text(&z, m, n, GUIDE_NAME, &gl) : NULL;
	st(n >= 2 && gt && gl > 0 && memchr(gt, '\n', gl) == gt + gl - 1 && memmem(gt, gl, "is not installed", 16),
	   "report: a missing guide is a one-line README.md saying so, and the pack still succeeds");
	free(z.s); memset(&z, 0, sizeof z);
	st(DEFER_START_S >= 30 && O.defer_s == DEFER_START_S && !pack_due(1, 0, 0.4, 0) && !pack_due(1, 0, 59.9, 0) && pack_due(0, 0, 60.0, 0),
	   "deferred start: tick 0 (a slow tick) does not pack; the first pack comes once the deferral has passed");
	st(pack_due(0, 0, 3.0, 1) && pack_due(1, 1, 300, 0) && !pack_due(0, 1, 300, 0),
	   "deferred start: SIGUSR1 packs at once; after the first pack the regular schedule decides");
	{ int sv = O.defer_s; O.defer_s = 0; int old = pack_due(1, 0, 0.4, 0); O.defer_s = sv;
	  st(old, "deferred start: --defer-start 0 packs at tick 0 (the old behaviour)"); }
	{ int sb = build_done; build_done = 0;
	  int b1 = build_due(59.9), b2 = build_due(60.0); build_done = 1; int b3 = build_due(600); build_done = sb;
	  st(!b1 && b2 && !b3, "deferred start: BUILD.txt is owed once the deferral has passed whether or not a pack is made then (a pack put off for memory does not hold it back), and only once"); }
	{ int sb = build_done, sd = R.mem_dip, sy = O.mem_yield_kb; build_done = 0; R.mem_dip = 1; O.mem_yield_kb = MEM_YIELD_KB;
	  int w1 = build_due(60.0), w2 = build_due(60.0 * BUILD_WAIT_X - 0.1), w3 = build_due(60.0 * BUILD_WAIT_X);
	  R.mem_dip = 0; int w4 = build_due(60.0); R.mem_dip = 1; O.mem_yield_kb = 0; int w5 = build_due(60.0);
	  build_done = sb; R.mem_dip = sd; O.mem_yield_kb = sy;
	  st(!w1 && !w2 && w3 && w4 && w5, "deferred start: BUILD.txt's commands wait while memory is short — at most "
	     "BUILD_WAIT_X times the deferral, then they run; with memory back they run at once; --mem-yield-kb 0 does not wait"); }
	snprintf(run_dir, sizeof run_dir, "%s/%s", tree, A); build_fn = st_build_stub; build_done = 0; O.guide = guide; n = -1;
	if (!pack_report()) n = st_untar(pk, &z, m, 32);
	snprintf(want, sizeof want, "pon_watch/%s/BUILD.txt", A);
	gt = n > 0 ? st_member_text(&z, m, n, want, &gl) : NULL;
	st(gt && gl == 11 && !memcmp(gt, "BUILD-STUB\n", 11) && build_done,
	   "deferred start: a pack before the deferral (SIGUSR1, a stop) writes the owed BUILD.txt first and carries it");
	free(z.s);
	build_fn = build_info; build_done = 1; run_dir[0] = 0; pw_daemon = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
/* ---- per-GEM traffic (emit_gem_traffic): a fake gpe_gem_port table names two active GEMs (id 1 idx 5, id 260 idx 12); the
   fake driver answers `gpegtcg 5` / `gpegtcg 12` with the counter reply shape the real wrapper prints. The section is in a
   SLOW snapshot, one line per active GEM keyed on the table's GEM PORT IDX, and in no core-only one. */
static const char *st_gem_cli(enum kind k, const char *cmd)
{
	(void)k;
	if (!strcmp(cmd, "gpegtcg 5")) return "errorcode=0 val=5 rx_frames=10 rx_bytes=1500 tx_frames=20 tx_bytes=2500";
	if (!strcmp(cmd, "gpegtcg 12")) return "errorcode=0 val=12 rx_frames=11 rx_bytes=1600 tx_frames=21 tx_bytes=2600";
	return NULL;
}
static void st_gem(void)
{
	char tmpl[] = "/tmp/pon_watch_gem_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "per-GEM traffic: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char procroot[600], p[700];
	snprintf(procroot, sizeof procroot, "%s/procdrv", td); mkdir(procroot, 0755);
	snprintf(p, sizeof p, "%s/onu", procroot); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/onu/gpe_gem_port", procroot);
	st_put(p, "GEM PORT ID  GEM PORT IDX  OMCI  MC  ENCRYPT  DIR\n"
	          "          1             5     0   0        0    1\n"
	          "        260            12     0   0        0    2\n");
	const char *save_proc = proc_root; const char *(*save_hook)(enum kind, const char *) = cli_hook;
	int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every, spers = O.personal;
	proc_root = procroot; cli_hook = st_gem_cli;
	O.dmesg = O.logread = O.proc = 0; O.slow_every = 12; O.personal = 0;
	struct plan pl = { 0 }; char s0[700], s1[700];
	snprintf(s0, sizeof s0, "%s/0000.txt", td); snprintf(s1, sizeof s1, "%s/0001.txt", td);
	snapshot(&pl, 0, s0); snapshot(&pl, 1, s1);
	char *a = st_slurp(s0), *b = st_slurp(s1);
	st(strstr(a, "===== per-GEM traffic (gpegtcg <i>) =====")
	   && strstr(a, "gem idx=5 port_id=1 rx_bytes=1500 tx_bytes=2500 rx_frames=10 tx_frames=20 errorcode=0")
	   && strstr(a, "gem idx=12 port_id=260 rx_bytes=1600 tx_bytes=2600 rx_frames=11 tx_frames=21 errorcode=0")
	   && !strstr(b, "per-GEM traffic"),
	   "per-GEM traffic: a SLOW snapshot carries one gpegtcg line per active GEM (index from the gpe_gem_port table), a core-only one does not");
	free(a); free(b); free(pl.e);
	proc_root = save_proc; cli_hook = save_hook;
	O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static const char *st_bp_cli(enum kind k, const char *cmd)
{
	(void)k;
	if (!strcmp(cmd, "gpebptcg 0"))
		return "errorcode=0 index=0 learning_discard=0 ibp_good=11396 ibp_discard=14 ebp_good=14574 ebp_discard=0";
	if (!strcmp(cmd, "gpebptcg 3"))
		return "errorcode=0 index=3 learning_discard=0 ibp_good=584 ibp_discard=0 ebp_good=7 ebp_discard=2";
	return NULL;
}
static void st_bp(void)
{
	char tmpl[] = "/tmp/pon_watch_bp_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "per-bridge-port traffic: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char procroot[600], p[700];
	snprintf(procroot, sizeof procroot, "%s/procdrv", td); mkdir(procroot, 0755);
	snprintf(p, sizeof p, "%s/onu", procroot); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/onu/gpe_bridgeport", procroot);
	st_put(p, "no;bridge_index;umc_flood_disable;umc_flood_disable_ipv6;uuc_flood_disable;local_switching_enable;port_lock_enable;"
	          "learning_enable;tp_type;tp_pointer;dscp_table_pointer;egress_filter_mask;da_filter_pointer;\n"
	          "0; ; ; ; ;1; ;1;3; ; ; ; ;\n"
	          "3; ; ; ; ;1; ;1; ;4; ;959; ;\n"
	          "5; ; ; ; ;1; ;1; ; ; ; ; ;\n");
	const char *save_proc = proc_root; const char *(*save_hook)(enum kind, const char *) = cli_hook;
	int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every, spers = O.personal;
	proc_root = procroot; cli_hook = st_bp_cli;
	O.dmesg = O.logread = O.proc = 0; O.slow_every = 12; O.personal = 0;
	struct plan pl = { 0 }; char s0[700], s1[700];
	snprintf(s0, sizeof s0, "%s/0000.txt", td); snprintf(s1, sizeof s1, "%s/0001.txt", td);
	snapshot(&pl, 0, s0); snapshot(&pl, 1, s1);
	char *a = st_slurp(s0), *b = st_slurp(s1);
	st(a && strstr(a, "===== per-bridge-port traffic (gpebptcg <i>) =====")
	   && strstr(a, "bp idx=0 role=gem tp_type=3 tp=0 egress_filter_mask=0x000 ibp_good=11396 ibp_discard=14 ebp_good=14574 "
	                "ebp_discard=0 learning_discard=0 errorcode=0\n")
	   && strstr(a, "bp idx=3 role=ip-host tp_type=0 tp=4 egress_filter_mask=0x3bf ibp_good=584 ibp_discard=0 ebp_good=7 "
	                "ebp_discard=2 learning_discard=0 errorcode=0\n")
	   && strstr(a, "bp idx=5 role=lan tp_type=0 tp=0 status=missing\n")
	   && b && !strstr(b, "per-bridge-port traffic"),
	   "per-bridge-port traffic: a SLOW snapshot carries one gpebptcg line per port gpe_bridgeport lists (role from tp_type / "
	   "tp_pointer — the IP host is 0/4 —, the egress filter mask, the five counters), a core-only one none");
	free(a); free(b); free(pl.e);
	proc_root = save_proc; cli_hook = save_hook;
	O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_proc_tier(void)
{
	char tmpl[] = "/tmp/pon_watch_proctier_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "proc tier: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char p[700]; snprintf(p, sizeof p, "%s/onu", td); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/onu/here_table", td); st_put(p, "row 1\n");
	struct plan pl = { 0 };
	plan_add(&pl, T_SLOW, K_PROC_ONU, "here_table"); plan_add(&pl, T_SLOW, K_PROC_ONU, "gone_table");
	const char *spr = proc_root; proc_root = td;
	int sp = O.proc, sd = O.dmesg, sl = O.logread, se = O.slow_every, sla = O.latch;
	O.proc = 1; O.latch = 0;
	struct sb t = { 0 }; emit_tier(&t, &pl, T_SLOW, K_PROC_ONU);
	char w1[800], w2[800]; snprintf(w1, sizeof w1, "===== %s/onu/here_table =====\nrow 1\n", td);
	snprintf(w2, sizeof w2, "== %s/onu/gone_table not present: the driver on this image has no such table\n", td);
	st(t.s && strstr(t.s, w1) && strstr(t.s, w2), "proc tier: a planned /proc entry the driver lacks is a `not present` line (it was skipped in silence)");
	free(t.s);
	char *h1 = NULL, *h0 = NULL, *d0 = NULL; size_t n1 = 0, n0 = 0, nd = 0; FILE *f;
	f = open_memstream(&h1, &n1); print_plan(f, &pl); dump_plan(f, &pl, 1); fclose(f);
	O.proc = 0; O.dmesg = 0;
	f = open_memstream(&h0, &n0); print_plan(f, &pl); dump_plan(f, &pl, 1); fclose(f);
	f = open_memstream(&d0, &nd); dump_plan(f, &pl, 0); fclose(f);
	st(h1 && strstr(h1, " proc=2 ") && !strstr(h1, "# off:") && !strstr(h1, "  OFF   the /proc tier") && strstr(h1, "\nslow proc-onu gone_table\n")
	   && h0 && strstr(h0, " proc=0 (2 in the plan, off) ") && strstr(h0, "\n  OFF   the /proc tier is off in this run (--no-proc; the logger's setting proc_dumps '0')")
	   && strstr(h0, "\n  OFF   the kernel-log delta (--no-dmesg") && !strstr(h0, "the dmesg delta") && strstr(h0, "\n# off: slow proc-onu here_table\n# off: slow proc-onu gone_table\n")
	   && d0 && !strcmp(d0, "slow proc-onu here_table\nslow proc-onu gone_table\n"),
	   "proc tier: PLAN.txt counts only what runs — with the tier off proc=0, its entries `# off:`, one OFF line saying why (it counted proc=31 off); --plan-dump unchanged");
	free(h1); free(h0); free(d0);
	/* the slow snapshot with the tier off says so where the dumps would be */
	{
		const char *sod = omng_dir, *sot = ot_path; omng_dir = ""; ot_path = "";
		O.dmesg = O.logread = 0; O.slow_every = 12;
		char s0[700]; snprintf(s0, sizeof s0, "%s/0000.txt", td);
		snapshot(&pl, 0, s0);
		char *x = st_slurp(s0);
		st(strstr(x, "== proc-tier NOT COLLECTED: the /proc tier is off in this run") && !strstr(x, "here_table"),
		   "proc tier: a slow snapshot with the tier off says so, where the dumps would be (none said why)");
		free(x);
		omng_dir = sod; ot_path = sot;
	}
	proc_root = spr; O.proc = sp; O.dmesg = sd; O.logread = sl; O.slow_every = se; O.latch = sla;
	free(pl.e);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
/* SMP: the per-CPU busy figures, the CPU-list formatter, the table's LAST / ALLOWED columns, the `pinned` lines,
   and the two files of ours (/proc/gpon_island, /proc/driver/sfp_i2c/stats) with their `not present` line */
static void st_cpu(void)
{
	/* (1) parse + busy on synthetic /proc/stat text: over the interval cpu0 ran 100 user jiffies, cpu1 idled 100 */
	static const char *const T0 = "cpu  1000 0 500 8000 100 0 0 0 0 0\ncpu0 500 0 250 4000 50 0 0 0 0 0\ncpu1 500 0 250 4000 50 0 0 0 0 0\n"
	                               "intr 12345 0 0 7\nctxt 999\n";
	static const char *const T1 = "cpu  1100 0 500 8100 100 0 0 0 0 0\ncpu0 600 0 250 4000 50 0 0 0 0 0\ncpu1 500 0 250 4100 50 0 0 0 0 0\n"
	                               "intr 12399 0 0 9\nctxt 1999\n";
	struct cpus a, z; unsigned long long bu = 0, id = 0, dt = 0, b0 = 0, i0 = 0, b1 = 0, i1 = 0;
	parse_cpus(T0, &a); parse_cpus(T1, &z);
	int ok = a.n == 2 && z.n == 2 && z.id[0] == 0 && z.id[1] == 1 && cpu_busy(z.all, a.all, &bu, &id, &dt)
	         && cpu_busy(z.per[0], a.per[0], &b0, &i0, NULL) && cpu_busy(z.per[1], a.per[1], &b1, &i1, NULL);
	st(ok && dt == 200 && bu == 50 && id == 50 && b0 == 100 && i0 == 0 && b1 == 0 && i1 == 100,
	   "cpu: on 2 CPUs one saturated CPU reads 50% in the aggregate, 100% on its own percpu line, 0% on the idle one");
	/* iowait stepping backwards must not wrap the idle figure; an unchanged total is no interval */
	struct cpus w0, w1; unsigned long long wb = 0, wi = 0;
	parse_cpus("cpu  100 0 0 1000 50 0 0 0\n", &w0); parse_cpus("cpu  200 0 0 1000 40 0 0 0\n", &w1);
	st(cpu_busy(w1.all, w0.all, &wb, &wi, NULL) && wb == 100 && wi == 0 && !cpu_busy(w0.all, w0.all, &wb, &wi, NULL),
	   "cpu: an iowait that steps backwards clamps idle at 0 (no wrap); an unchanged total is no interval");
	/* (2) the kernel's CPU-list format */
	cpu_set_t s; char o[4][32], e[32];
	CPU_ZERO(&s); CPU_SET(0, &s); cpu_list(&s, o[0], sizeof o[0]);
	CPU_ZERO(&s); CPU_SET(1, &s); cpu_list(&s, o[1], sizeof o[1]);
	CPU_ZERO(&s); CPU_SET(0, &s); CPU_SET(1, &s); cpu_list(&s, o[2], sizeof o[2]);
	CPU_ZERO(&s); CPU_SET(0, &s); CPU_SET(2, &s); CPU_SET(3, &s); CPU_SET(5, &s); cpu_list(&s, o[3], sizeof o[3]);
	CPU_ZERO(&s); cpu_list(&s, e, sizeof e);
	st(!strcmp(o[0], "0") && !strcmp(o[1], "1") && !strcmp(o[2], "0-1") && !strcmp(o[3], "0,2-3,5") && !strcmp(e, "-"),
	   "cpu: allowed CPUs print as the kernel's list (0 · 1 · 0-1 · 0,2-3,5; none = -)");
	/* (3) the table end to end, /proc/stat from a fixture whose two CPUs are the first two this process may use; the process
	   pinned to the first of them must print a `pinned` line for itself */
	char tmpl[] = "/tmp/pon_watch_cpu_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "cpu: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	cpu_set_t mine; CPU_ZERO(&mine);
	int c0 = -1, c1 = -1;
	if (!sched_getaffinity(0, sizeof mine, &mine))
		for (int i = 0; i < CPU_SETSIZE && c1 < 0; i++) if (CPU_ISSET(i, &mine)) { if (c0 < 0) c0 = i; else c1 = i; }
	char p0[700], p1[700], f0[400], f1[400];
	snprintf(p0, sizeof p0, "%s/stat0", td); snprintf(p1, sizeof p1, "%s/stat1", td);
	snprintf(f0, sizeof f0, "cpu  1000 0 500 8000 100 0 0 0 0 0\ncpu%d 500 0 250 4000 50 0 0 0 0 0\ncpu%d 500 0 250 4000 50 0 0 0 0 0\n", c0, c1);
	snprintf(f1, sizeof f1, "cpu  1100 0 500 8100 100 0 0 0 0 0\ncpu%d 600 0 250 4000 50 0 0 0 0 0\ncpu%d 500 0 250 4100 50 0 0 0 0 0\n", c0, c1);
	st_put(p0, f0); st_put(p1, f1);
	if (c1 < 0) st(0, "cpu: this host lets the selftest use fewer than 2 CPUs (BROKEN PROBE: the table clause cannot run)");
	else {
		cpu_set_t one; CPU_ZERO(&one); CPU_SET(c0, &one);
		int pinned_ok = !sched_setaffinity(0, sizeof one, &one);
		const char *sps = proc_stat_path; int shp = have_prev_cpu;
		struct sb t0 = { 0 }, t1 = { 0 };
		have_prev_cpu = 0;
		proc_stat_path = p0; emit_proc_table(&t0);
		/* a child that burns ~0.1 s of CPU and is reaped between the two tables: this process's CHILD% must show it */
		pid_t kid = fork();
		if (kid == 0) { clock_t k0 = clock(); while (clock() - k0 < CLOCKS_PER_SEC / 10) ; _exit(0); }
		if (kid > 0) while (waitpid(kid, NULL, 0) < 0 && errno == EINTR) ;
		proc_stat_path = p1; emit_proc_table(&t1);
		proc_stat_path = sps; have_prev_cpu = shp;
		sched_setaffinity(0, sizeof mine, &mine);
		char want[3][120]; snprintf(want[0], sizeof want[0], "percpu cpu=%d busy=100%% idle=0%%\n", c0);
		snprintf(want[1], sizeof want[1], "percpu cpu=%d busy=0%% idle=100%%\n", c1);
		snprintf(want[2], sizeof want[2], "\npinned %d allowed=%d last=", (int)getpid(), c0);
		char me[32]; snprintf(me, sizeof me, "\n%5d ", (int)getpid());
		const char *row = t1.s ? strstr(t1.s, me) : NULL;
		double own = -1, child = -1;
		int child_ok = kid > 0 && row && sscanf(row + 1, "%*d %lf %lf", &own, &child) == 2 && child > 0;
		st(pinned_ok && t0.s && strstr(t0.s, "first slow tick") && strstr(t0.s, "cpus=2\n") && !strstr(t0.s, "percpu ")
		   && t1.s && strstr(t1.s, "\ncpu busy=50% idle=50% processes=") && strstr(t1.s, " cpus=2\n") && strstr(t1.s, want[0])
		   && strstr(t1.s, want[1]) && strstr(t1.s, "# CPU% = a share of all 2 CPU(s) together")
		   && strstr(t1.s, "  PID  CPU% CHILD%  RSS_KB S LAST ALLOWED COMM\n") && strstr(t1.s, want[2]),
		   "cpu: the table prints cpus=2, a percpu line per CPU from the second tick, LAST/ALLOWED columns and a pinned line for a bound process");
		st(child_ok, "cpu: CHILD% shows the CPU of a child reaped between two tables (this process's row)");
		free(t0.s); free(t1.s);
	}
	/* (4) /proc/gpon_island and /proc/driver/sfp_i2c/stats: raw when present, `not present` when absent */
	char sr[700], p[800];
	snprintf(sr, sizeof sr, "%s/root", td); mkdir(sr, 0755);
	snprintf(p, sizeof p, "%s/proc", sr); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/proc/gpon_island", sr);
	st_put(p, "cpu: 0\npinned_tasks: 7\nremote_calls: 3\nrefused: 0\nviolations: 0\nlast_pinned: onu[123] onu_ioctl\n");
	const char *ssr = sys_root; sys_root = sr;
	struct sb y = { 0 }; emit_ourfiles(&y);
	snprintf(p, sizeof p, "%s/proc/gpon_island", sr); unlink(p);
	snprintf(p, sizeof p, "%s/proc/driver", sr); mkdir(p, 0755); snprintf(p, sizeof p, "%s/proc/driver/sfp_i2c", sr); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/proc/driver/sfp_i2c/stats", sr); st_put(p, "engine: tc (TC2 on VPE0)\nstate: present\nwakes: 41");
	struct sb n = { 0 }; emit_ourfiles(&n);
	sys_root = ssr;
	st(y.s && strstr(y.s, "===== /proc/gpon_island =====\ncpu: 0\npinned_tasks: 7\n") && strstr(y.s, "violations: 0\nlast_pinned: onu[123] onu_ioctl\n")
	   && strstr(y.s, "== /proc/driver/sfp_i2c/stats not present: ")
	   && n.s && strstr(n.s, "== /proc/gpon_island not present: no GPON island in this kernel")
	   && strstr(n.s, "===== /proc/driver/sfp_i2c/stats =====\nengine: tc (TC2 on VPE0)\nstate: present\nwakes: 41\n"),
	   "cpu: /proc/gpon_island and /proc/driver/sfp_i2c/stats are copied whole, or say `not present` (a UP kernel, no mod_sfp_i2c)");
	free(y.s); free(n.s);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}

static void st_rxev(void)
{
	char tmpl[] = "/tmp/pon_watch_rxev_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "rx_events: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char d[700], f[800], hdr[900], same[900];
	snprintf(d, sizeof d, "%s/optic", td); mkdir(d, 0755);
	snprintf(f, sizeof f, "%s/rx_events", d);
	const char *spr = proc_root; proc_root = td;
	rxev_key_tick = -1; rxev_key[0] = 0; rxev_absent_said = 0;
	struct sb a = { 0 }, a2 = { 0 }, a3 = { 0 };
	emit_rx_events(&a, 0, 0); emit_rx_events(&a2, 1, 0); emit_rx_events(&a3, 2, 1);
	st(a.s && strstr(a.s, "/optic/rx_events not present: ") && !a2.s && a3.s && strstr(a3.s, " not present: "),
	   "rx_events: absent — one `not present` line on the first tick and on a slow tick, nothing in between");
	static const char *const V0 = "clock=monotonic now_ms=1000\n"
		"kind=dsm_reset count=0 last_ms=0 dsm=0 low=0 high=0 checks=10 dsm_min=-5 dsm_max=5 recent=none\n"
		"kind=intrx_lol count=0 last_ms=0 irncr=0x00000000 latched=0 recent=none\n";
	static const char *const V1 = "clock=monotonic now_ms=6000\n"                     /* checks / min / max moved, counts did not */
		"kind=dsm_reset count=0 last_ms=0 dsm=0 low=0 high=0 checks=110 dsm_min=-9 dsm_max=7 recent=none\n"
		"kind=intrx_lol count=0 last_ms=0 irncr=0x00000000 latched=0 recent=none\n";
	static const char *const V2 = "clock=monotonic now_ms=11000\n"
		"kind=dsm_reset count=1 last_ms=10990 dsm=-2000000 low=-1000 high=1000 checks=210 dsm_min=-2000000 dsm_max=7 recent=10990:-2000000\n"
		"kind=intrx_lol count=0 last_ms=0 irncr=0x00000000 latched=0 recent=none\n";
	struct sb b0 = { 0 }, b1 = { 0 }, b2 = { 0 }, b3 = { 0 }, b4 = { 0 };
	st_put(f, V0); emit_rx_events(&b0, 3, 0);
	st_put(f, V1); emit_rx_events(&b1, 4, 0);
	st_put(f, V2); emit_rx_events(&b2, 5, 0);
	emit_rx_events(&b3, 6, 0); emit_rx_events(&b4, 7, 1);
	snprintf(hdr, sizeof hdr, "===== %s =====\n", f);
	snprintf(same, sizeof same, "== %s: counts unchanged since tick 3\n", f);
	char h0[1200]; snprintf(h0, sizeof h0, "%s%s", hdr, V0);
	char h2[1200]; snprintf(h2, sizeof h2, "%s%s", hdr, V2);
	char s5[900]; snprintf(s5, sizeof s5, "== %s: counts unchanged since tick 5\n", f);
	st(b0.s && !strcmp(b0.s, h0) && b1.s && !strcmp(b1.s, same) && b2.s && !strcmp(b2.s, h2) && b3.s && !strcmp(b3.s, s5)
	   && b4.s && !strcmp(b4.s, h2),
	   "rx_events: whole on the first tick, `counts unchanged since tick N` while only checks/min/max move, whole when a count "
	   "moves and on every slow tick");
	/* the step trace carries the file at the dump, each line as a comment — and mod_onu's lof_events after it */
	char od[700], of[800]; snprintf(od, sizeof od, "%s/onu", td); mkdir(od, 0755); snprintf(of, sizeof of, "%s/lof_events", od);
	st_put(of, "clock=monotonic now=3866.443211 drv_ms=3566443 count_hz=200000000 lof=1 lof_open=0 ploam=2 fsm=1\n"
	           "3861.118204 ploam id=5(Deactivate_ONU-ID) onu=7 rep=0\n"
	           "3861.139870 lof dsistat=0x00006158 dsstat=0x00000781 state=O5 seen=2 clear=3861.190011\n"
	           "3861.140012 fsm O5>O6 drv_ms=3561140 pid=1346 thread_start=3861.139990 dsistat=0x00006158 dsstat=0x00000781\n");
	char srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir); snprintf(run_dir, sizeof run_dir, "%s", td);
	st_dump(9, "selftest");
	char tf[800]; snprintf(tf, sizeof tf, "%s/steptrace_0009.txt", td);
	char *x = st_slurp(tf);
	st(x && strstr(x, "# rx_events at the dump (") && strstr(x, "\n# kind=dsm_reset count=1 last_ms=10990 ")
	   && strstr(x, "\n# kind=intrx_lol count=0 "),
	   "rx_events: a step trace ends with the counters at the dump, each line as a `# ` comment");
	const char *xr = x ? strstr(x, "# rx_events at the dump (") : NULL, *xl = x ? strstr(x, "# lof_events at the dump (") : NULL;
	st(xr && xl && xl > xr && strstr(xl, "\n# clock=monotonic now=3866.443211 ") && strstr(xl, "\n# 3861.118204 ploam id=5(Deactivate_ONU-ID) ")
	   && strstr(xl, "\n# 3861.140012 fsm O5>O6 "),
	   "lof_events: a step trace carries mod_onu's loss-of-frame events after rx_events, each line as a `# ` comment");
	free(x);
	snprintf(run_dir, sizeof run_dir, "%s", srd);
	proc_root = spr; rxev_key_tick = -1; rxev_key[0] = 0; rxev_absent_said = 0;
	free(a.s); free(a2.s); free(a3.s); free(b0.s); free(b1.s); free(b2.s); free(b3.s); free(b4.s);
	char c[800]; snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static long st_rawnul(const char *path)              /* raw NUL bytes in a file (st_slurp would escape them), -1 = unreadable */
{
	int fd = open(path, O_RDONLY); if (fd < 0) return -1;
	char buf[4096]; ssize_t r; long n = 0;
	while ((r = read(fd, buf, sizeof buf)) > 0) for (ssize_t i = 0; i < r; i++) if (!buf[i]) n++;
	close(fd); return n;
}
static void st_change(void)
{
	char tmpl[] = "/tmp/pon_watch_change_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "change.log: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char pr[600], p[800], s0[800], s12[800], cl[800], once[800];
	snprintf(pr, sizeof pr, "%s/procdrv", td); mkdir(pr, 0755); snprintf(p, sizeof p, "%s/onu", pr); mkdir(p, 0755);
	static const char cop[] = "cop table\nTOOL:Version 4.54\0\0\0SYNTAFTERNUL lan 02:1a:2b:3c:4d:55 end\n";
	snprintf(p, sizeof p, "%s/onu/gpe_aclfltlane0", pr); write_file(p, cop, sizeof cop - 1);
	snprintf(p, sizeof p, "%s/onu/gpe_vlan", pr); st_put(p, "vlan table ok\n");
	struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
	int perr = plan_parse(&pl, "core onu gtcsng\nchange proc-onu gpe_aclfltlane0\nchange proc-onu gpe_vlan\nchange onu gtcwg\n", "selftest-chg", null ? null : stderr)
	           + plan_validate(&pl, null ? null : stderr);
	if (null) fclose(null);
	if (perr) { st(0, "change.log: the fixture plan does not parse (BROKEN PROBE)"); free(pl.e); return; }
	const char *spr = proc_root, *sdir = O.dir; const char *(*sh)(enum kind, const char *) = cli_hook;
	int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every, spers = O.personal, scap = O.cap_kb;
	char srd[512]; snprintf(srd, sizeof srd, "%s", run_dir);
	proc_root = pr; cli_hook = st_cli; O.dmesg = O.logread = 0; O.proc = 1; O.slow_every = 12;
	char *x[2] = { NULL, NULL }, *c[2] = { NULL, NULL }; long nul[2] = { -2, -2 };
	for (int mode = 0; mode < 2; mode++) {
		O.personal = mode; pd_reset(); change_passes = 0; mib_have_prev = 0; memset(dl_full_for, 0, sizeof dl_full_for);
		snprintf(run_dir, sizeof run_dir, "%s/RUN%d", td, mode); mkdir(run_dir, 0755);
		snprintf(s0, sizeof s0, "%s/0000.txt", run_dir); snprintf(s12, sizeof s12, "%s/0012.txt", run_dir);
		snprintf(cl, sizeof cl, "%s/%s", run_dir, CHANGE_LOG_NAME);
		snapshot(&pl, 0, s0); snapshot(&pl, 12, s12);
		x[mode] = st_slurp(s12); c[mode] = st_slurp(cl); nul[mode] = st_rawnul(cl);
	}
	st(x[0] && strstr(x[0], "# --- change tier, pass 1: no MIB key: periodic\n== change tier, pass 1: ") && strstr(x[0], " bytes -> change.log\n")
	   && !strstr(x[0], "vlan table ok") && !strstr(x[0], "MISSING gtcwg") && strstr(x[0], "===== /proc/interrupts =====\n") && strstr(x[0], "\n# captured="),
	   "change.log: a change pass goes to change.log; the snapshot keeps its header and one `-> change.log` line, and every later section");
	st(c[0] && !strncmp(c[0], "# pon_watch tick=12 uptime=", 27) && strstr(c[0], "# --- change tier, pass 1: no MIB key: periodic\n")
	   && strstr(c[0], "vlan table ok\n# cost ") && strstr(c[0], "MISSING gtcwg"),
	   "change.log: the pass in full — its header, every table with its `# cost` line, the getters (a MISSING one too)");
	st(c[0] && nul[0] == 0 && strstr(c[0], "TOOL:Version 4.54\\0\\0\\0SYNTAFTERNUL lan 02:1a:2b:xx:xx:xx end\n") && !strstr(c[0], "3c:4d:55")
	   && c[1] && nul[1] == 0 && strstr(c[1], "TOOL:Version 4.54\\0\\0\\0SYNTAFTERNUL lan 02:1a:2b:3c:4d:55 end\n"),
	   "NUL: a /proc table's NUL bytes are written as \\0 and the text after them is kept — masked without consent (the MAC), as read with it");
	snprintf(run_dir, sizeof run_dir, "%s/RUN0", td); O.personal = 0; pd_reset();
	snprintf(s0, sizeof s0, "%s/0132.txt", run_dir); snapshot(&pl, 132, s0);
	snprintf(cl, sizeof cl, "%s/%s", run_dir, CHANGE_LOG_NAME);
	char *c2 = st_slurp(cl);
	O.dir = td; O.cap_kb = 1; runst_reset(0); R.tick = 132; rotate();
	snprintf(s12, sizeof s12, "%s/0012.txt", run_dir);
	st(c2 && strstr(c2, "# --- change tier, pass 1: ") && strstr(c2, "# --- change tier, pass 2: no MIB key: periodic\n") && access(s12, F_OK) && !access(cl, F_OK),
	   "change.log: a second pass is appended; rotation evicts the snapshots and never change.log");
	snprintf(s0, sizeof s0, "%s/0252.txt", run_dir); snapshot(&pl, 252, s0);
	char *x3 = st_slurp(s0), *c3 = st_slurp(cl);
	st(x3 && strstr(x3, "\n== change tier, pass 3: change.log is full or not writable — the pass is in this snapshot (kept from rotation)\n")
	   && strstr(x3, "vlan table ok\n") && c3 && strstr(c3, "# change.log is full (256 bytes at most): from tick 252 on") && is_pin(252),
	   "change.log: when it is full (min(1 MiB, cap/4)), the pass stays in its snapshot, that snapshot is pinned "
	   "(else a second set-up's pass could be rotated out), and the log says so once");
	run_dir[0] = 0; once_mode = 1; O.cap_kb = scap;
	snprintf(once, sizeof once, "%s/once.txt", td); snapshot(&pl, 0, once); once_mode = 0;
	char *xo = st_slurp(once);
	st(xo && strstr(xo, "# --- change tier, pass 4: a one-shot snapshot\n") && strstr(xo, "vlan table ok\n") && !strstr(xo, "== change tier"),
	   "change.log: --once has no run directory — the pass is in once.txt, as before");
	free(x[0]); free(x[1]); free(c[0]); free(c[1]); free(c2); free(x3); free(c3); free(xo); free(pl.e);
	proc_root = spr; cli_hook = sh; O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se; O.personal = spers; O.cap_kb = scap; O.dir = sdir;
	snprintf(run_dir, sizeof run_dir, "%s", srd); runst_reset(0); change_passes = 0; mib_have_prev = 0; memset(dl_full_for, 0, sizeof dl_full_for); pd_reset();
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}

static int st_pid_dead(long pid)                     /* gone, or a zombie waiting for its reaper */
{
	char p[64], st_[512] = ""; snprintf(p, sizeof p, "/proc/%ld/stat", pid);
	read_str(p, st_, sizeof st_);
	const char *rp = strrchr(st_, ')');
	return !st_[0] || (rp && rp[1] == ' ' && rp[2] == 'Z');
}
static void st_md5(void)
{
	char tmpl[] = "/tmp/pon_watch_md5_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "BUILD.txt md5s: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *cmd = NULL;
	for (size_t i = 0; i < NELEM(BUILD_CMDS); i++) if (!strcmp(BUILD_CMDS[i][0], "userland md5s")) cmd = BUILD_CMDS[i][1];
	char p[700], q[700]; struct sb c = { 0 }, o = { 0 };
	static const char *const dirs[] = { "lists", "usr", "usr/sbin", "usr/libexec", "usr/libexec/omci-ng", "etc" };
	for (size_t i = 0; i < NELEM(dirs); i++) { snprintf(p, sizeof p, "%s/%s", td, dirs[i]); mkdir(p, 0755); }
	snprintf(p, sizeof p, "%s/usr/sbin/aprog", td); st_put(p, "the multi-call program\n");
	snprintf(p, sizeof p, "%s/usr/libexec/omci-ng/script.sh", td); st_put(p, "#!/bin/sh\n");
	snprintf(p, sizeof p, "%s/usr/sbin/other", td); st_put(p, "another package's program\n");
	snprintf(p, sizeof p, "%s/etc/cfg", td); st_put(p, "config x\n");
	for (int i = 0; i < 3; i++) { snprintf(q, sizeof q, "%s/usr/sbin/link%d", td, i); if (symlink("aprog", q)) { /* the clause reports it */ } }
	snprintf(p, sizeof p, "%s/lists/omci-utils-ng.list", td);
	snprintf(q, sizeof q, "%s/usr/sbin/aprog\n%s/usr/sbin/link0\n%s/usr/sbin/link1\n%s/etc/cfg\n", td, td, td, td); st_put(p, q);
	snprintf(p, sizeof p, "%s/lists/gpon-stack-bin.list", td);
	snprintf(q, sizeof q, "%s/usr/libexec/omci-ng/script.sh\n%s/usr/sbin/link2\n%s/usr/sbin/link0\n", td, td, td); st_put(p, q);
	snprintf(p, sizeof p, "%s/lists/busybox.list", td);
	snprintf(q, sizeof q, "%s/usr/sbin/other\n", td); st_put(p, q);
	for (const char *s = cmd; s && *s;) {                   /* the command with OMNG_APK_LISTS -> <td>/lists */
		const char *h = strstr(s, OMNG_APK_LISTS);
		if (!h) { sb_puts(&c, s); break; }
		sb_add(&c, s, (size_t)(h - s)); sb_printf(&c, "%s/lists", td); s = h + strlen(OMNG_APK_LISTS);
	}
	if (c.s) sb_cmd(&o, c.s);
	int sums = 0, links = 0, other = 0;
	for (char *l = o.s; l && *l; ) {
		char *e = strchr(l, '\n'); if (e) *e = 0;
		if (strlen(l) > 34 && l[32] == ' ') sums++;
		if (strstr(l, " -> aprog")) links++;
		if (strstr(l, "/other") || strstr(l, "/cfg")) other++;
		l = e ? e + 1 : NULL;
	}
	st(cmd && sums == 2 && links == 3 && !other, "BUILD.txt: userland md5s hashes each distinct program of the GPON packages' lists once "
	   "(2 of 5 entries), lists the 3 links with what they name, and leaves out a configuration file and another package's program");
	free(c.s); free(o.s);
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
/* ---- the step trace (st_check / st_dump): no file while the PLOAM state's entry time stays; a moved one writes
   steptrace_NNNN.txt with the ring's recent steps; SIGUSR2's flag writes one too */
static const char *st_el;
static const char *st_trace_cli(enum kind k, const char *cmd)
{
	static char r[128];
	(void)k;
	if (strcmp(cmd, "ploamsg")) return NULL;
	snprintf(r, sizeof r, "errorcode=0 curr_state=5 previous_state=4 elapsed_msec=%s", st_el);
	return r;
}
static void st_steptrace(void)
{
	char tmpl[] = "/tmp/pon_watch_steptrace_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "step trace: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir); snprintf(run_dir, sizeof run_dir, "%s", td);
	const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_trace_cli;
	struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
	plan_parse(&pl, "core onu ploamsg\n", "selftest-trace", null ? null : stderr); if (null) fclose(null);
	int sd = O.dmesg, sl = O.logread, se = O.slow_every; O.dmesg = O.logread = 0; O.slow_every = 0;
	st_prev[0] = 0; st_dump_now = 0;
	char s0[700], f[4][700], c[800];
	snprintf(s0, sizeof s0, "%s/snap.txt", td);
	for (int i = 0; i < 4; i++) snprintf(f[i], sizeof f[i], "%s/steptrace_%04d.txt", td, i);
	st_el = "100"; snapshot(&pl, 0, s0); st_check(0);
	st_el = "100"; snapshot(&pl, 1, s0); st_check(1);
	int quiet = access(f[0], F_OK) && access(f[1], F_OK);
	st_el = "250"; snapshot(&pl, 2, s0); st_check(2);
	char *x = st_slurp(f[2]);
	st(quiet && x && strstr(x, "# pon_watch step trace: the PLOAM state's entry time moved 100 -> 250 ms (now O5, before O4)")
	   && strstr(x, " S snapshot: core tier\n") && strstr(x, " S snapshot: health, mask, write\n"),
	   "step trace: no file while the PLOAM state's entry time stays; a moved one writes steptrace_NNNN.txt with the logger's steps");
	free(x);
	st_dump_now = 1; snapshot(&pl, 3, s0); st_check(3);
	char *y = st_slurp(f[3]);
	st(y && strstr(y, "# pon_watch step trace: SIGUSR2") && !st_dump_now, "step trace: SIGUSR2 writes one, once");
	free(y);
	free(pl.e); cli_hook = sh; O.dmesg = sd; O.logread = sl; O.slow_every = se; st_prev[0] = 0;
	snprintf(run_dir, sizeof run_dir, "%s", srd);
	snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static int st_tgz(const char *pk, struct sb *z)
{
	gzFile g = gzopen(pk, "rb"); char buf[4096]; int r;
	if (!g) return -1;
	while ((r = gzread(g, buf, sizeof buf)) > 0) sb_add(z, buf, (size_t)r);
	gzclose(g);
	return 0;
}
#define ST_IN(sb, w) ((sb).s && memmem((sb).s, (sb).n, (w), strlen(w)) != NULL)      /* ustar is binary: memmem */
static void st_steptrace_mask(void)
{
	char tmpl[] = "/tmp/pon_watch_stmask_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "step trace masking: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir);
	const char *sdir = O.dir, *spk = O.pack, *sgd = O.guide, *sst = O.status; int spers = O.personal, sdm = pw_daemon;
	unsigned long sdn = st_dumped_n; long sdt = st_dumped_tick;
	char tree[700], pk[700], c[900];
	snprintf(tree, sizeof tree, "%s/tree", td); mkdir(tree, 0755); snprintf(pk, sizeof pk, "%s/r.tgz", td);
	static const char env[] = "nSerial=ZQTC5A6B7C8D\nomci_loid=ZQLOIDST71\nomci_lpwd=ZQLPWDST81\n";
	static const char *const cred[] = { "LOIDST71", "LPWDST81", "5A6B7C8D" }, *const pers[] = { "5e:6f:70", "198.51.100.77" };
	struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
	plan_parse(&pl, "core onu lanpcg 1 ZQLOIDST71 02:00:00:5e:6f:70 198.51.100.77\n", "selftest-mask", null ? null : stderr);
	if (null) fclose(null);
	for (int mode = 0; mode < 2; mode++) {
		snprintf(run_dir, sizeof run_dir, "%s/2026112%dT000000Z-0000abc%d", tree, mode, mode); mkdir(run_dir, 0755);
		O.dir = tree; O.pack = pk; O.guide = ""; O.status = ""; pw_daemon = 0;
		O.personal = mode; pd_reset(); cred_learn_kv(env); consent_mark(run_dir);
		st_add('I', "lanpcg 1 ZQLOIDST71 02:00:00:5e:6f:70", NULL);
		st_add('F', "fw_setenv omci_lpwd ZQLPWDST81", NULL);
		st_add('S', "sn ZQTC5A6B7C8D at 198.51.100.77", NULL);
		char p[800], lk[800], pp[800];
		snprintf(p, sizeof p, "%s/steptrace_0007.txt", run_dir); snprintf(lk, sizeof lk, "%s/old_%d", td, mode);
		snprintf(pp, sizeof pp, "%s/PLAN.txt", run_dir);
		st_put(p, "OLDTRACE\n"); unlink(lk); int linked = !link(p, lk);
		st_dumped_tick = -1;
		st_dump(7, "selftest");
		plan_write(run_dir, &pl);
		struct sb x = { 0 }, y = { 0 }, z = { 0 };
		sb_file(&x, p); sb_file(&y, pp);
		char *o = st_slurp(lk);
		int packed = !pack() && !st_tgz(pk, &z);
		int seen = ST_IN(x, "# pon_watch step trace: selftest") && ST_IN(x, " I lanpcg 1 ") && ST_IN(x, " F fw_setenv omci_lpwd ")
		           && ST_IN(y, "core onu lanpcg 1 ") && ST_IN(z, "steptrace_0007.txt") && ST_IN(z, "PLAN.txt");
		int nocred = 1, pers_ok = 1;
		for (size_t i = 0; i < NELEM(cred); i++) nocred = nocred && !ST_IN(x, cred[i]) && !ST_IN(y, cred[i]) && !ST_IN(z, cred[i]);
		for (size_t i = 0; i < NELEM(pers); i++)
			pers_ok = pers_ok && (mode ? ST_IN(x, pers[i]) && ST_IN(y, pers[i]) && ST_IN(z, pers[i])
			                           : !ST_IN(x, pers[i]) && !ST_IN(y, pers[i]) && !ST_IN(z, pers[i]));
		st(packed && seen && nocred, mode ? "step trace and PLAN.txt, consent ON: a credential in a step's text or a plan line is masked in the run file and in the packed report"
		                                  : "step trace and PLAN.txt, consent OFF: a credential in a step's text or a plan line is masked in the run file and in the packed report");
		st(packed && seen && pers_ok, mode ? "step trace and PLAN.txt, consent ON: a MAC and an address in a step's text are kept (the control: the probe sees them)"
		                                   : "step trace and PLAN.txt, consent OFF: a MAC and an address in a step's text are masked in the run file and in the packed report");
		if (!(packed && seen && nocred && pers_ok)) printf("    trace: %s    plan: %s", x.s ? x.s : "(none)\n", y.s ? y.s : "(none)\n");
		if (!mode) st(linked && o && !strcmp(o, "OLDTRACE\n") && ST_IN(x, "# pon_watch step trace: selftest"),
		              "step trace: written by the logger's own writer (a temporary renamed into place — a hard link to the old trace keeps the old text)");
		free(x.s); free(y.s); free(z.s); free(o);
	}
	free(pl.e);
	O.dir = sdir; O.pack = spk; O.guide = sgd; O.status = sst; O.personal = spers; pw_daemon = sdm; pd_reset();
	st_dumped_n = sdn; st_dumped_tick = sdt;
	snprintf(run_dir, sizeof run_dir, "%s", srd);
	snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static const char *const ST_CHIP_FILES[] = { "/proc/driver/sfp_i2c/chip_a0", "/etc/omci-ng/chip_a0.journal", "/etc/omci-ng/chip_a0.original" };
static int st_chip_named(const char *s)            /* 1 = s could read one of ST_CHIP_FILES */
{
	if (!s) return 0;
	if (strstr(s, "chip_a0")) return 1;
	for (const char *h = s; (h = strstr(h, "/etc/omci-ng")); h += 12) {
		const char *n = h + 12;
		if (*n != '/' || !(pw_isalnum((unsigned char)n[1]) || n[1] == '_') || !strncmp(n + 1, "chip", 4)) return 1;
	}
	for (const char *h = s; (h = strstr(h, "/proc/driver/sfp_i2c")); h += 20)
		if (strncmp(h + 20, "/stats", 6) || pw_isalnum((unsigned char)h[26]) || h[26] == '_' || h[26] == '*') return 1;
	return 0;
}
static char *st_reroot(const char *s, const char *root)  /* s with each of the three fixture-rooted prefixes moved under root */
{
	static const char *const pre[] = { "/etc/omci-ng", "/sys/kernel/debug", "/proc/driver/sfp_i2c" };
	struct sb o = { 0 };
	while (*s) {
		size_t k = 0, best = (size_t)-1; const char *at = NULL;
		for (k = 0; k < NELEM(pre); k++) { const char *h = strstr(s, pre[k]); if (h && (!at || h < at)) { at = h; best = k; } }
		if (!at) { sb_puts(&o, s); break; }
		sb_add(&o, s, (size_t)(at - s)); sb_printf(&o, "%s%s", root, pre[best]); s = at + strlen(pre[best]);
	}
	return o.s ? o.s : xstrdup("");
}
static void st_chip_files(void)
{
	/* (1) the readers */
	int named = 0; char first[200] = "";
	for (size_t i = 0; i < NELEM(BUILD_CMDS); i++)
		if (st_chip_named(BUILD_CMDS[i][1])) { named++; if (!first[0]) snprintf(first, sizeof first, "BUILD.txt: %s", BUILD_CMDS[i][0]); }
	for (size_t i = 0; i < NELEM(OURFILES); i++)
		if (st_chip_named(OURFILES[i].path)) { named++; if (!first[0]) snprintf(first, sizeof first, "%s", OURFILES[i].path); }
	for (size_t i = 0; i < NELEM(SYSFILES); i++)
		if (st_chip_named(SYSFILES[i].path)) { named++; if (!first[0]) snprintf(first, sizeof first, "%s", SYSFILES[i].path); }
	int probe_ok = 1;                                      /* the scan itself, on the shapes it must catch and must pass */
	for (size_t i = 0; i < NELEM(ST_CHIP_FILES); i++) probe_ok = probe_ok && st_chip_named(ST_CHIP_FILES[i]);
	probe_ok = probe_ok && st_chip_named("cat /etc/omci-ng/*") && st_chip_named("tar c /etc/omci-ng") && st_chip_named("ls /proc/driver/sfp_i2c/")
	           && !st_chip_named("cat /etc/omci-ng/olt_type") && !st_chip_named("cat /proc/driver/sfp_i2c/stats");
	struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
	int perr = plan_parse(&pl, "slow proc-onu ../sfp_i2c/chip_a0\nslow proc-optic ../../../etc/omci-ng/chip_a0.original\n", "selftest-chip", null ? null : stderr);
	int pbad = perr ? 2 : plan_validate(&pl, null ? null : stderr);
	if (null) fclose(null);
	free(pl.e);
	st(probe_ok && !named && pbad == 2, "chip files: no command of BUILD.txt, no file of the slow tier and no plan can read the board chip's copy, "
	   "its journal or its first content (/proc/driver/sfp_i2c/chip_a0, /etc/omci-ng/chip_a0.journal, chip_a0.original)");
	if (!probe_ok || named || pbad != 2) printf("    probe %d, named %d (%s), plan refusals %d of 2\n", probe_ok, named, first, pbad);

	/* (2) the report's own bytes */
	const char *tb = getenv("TMPDIR"); char tmpl[600]; snprintf(tmpl, sizeof tmpl, "%s/pon_watch_chip_selftest.XXXXXX", tb && *tb ? tb : "/tmp");
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "chip files: cannot create a selftest directory (BROKEN PROBE)"); return; }
	char p[800], c[900], srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir);
	static const char *const dirs[] = { "proc", "proc/driver", "proc/driver/sfp_i2c", "etc", "etc/omci-ng", "sys", "sys/kernel",
	                                    "sys/kernel/debug", "sys/kernel/debug/pinctrl", "sys/kernel/debug/pinctrl/1d810000.pinctrl", "ng" };
	for (size_t i = 0; i < NELEM(dirs); i++) { snprintf(p, sizeof p, "%s/%s", td, dirs[i]); mkdir(p, 0755); }
	static const char *const mark[3] = { "ZQPROCCHIPONLY", "ZQJOURNALONLY", "ZQORIGINALONLY" };
	for (int f = 0; f < 3; f++) {                          /* A0h images: identifier, vendor, the serial, a marker per file */
		unsigned char img[8 + 2 * 256 + 4] = { 0 };          /* the journal's shape: magic, the chip before, the target, a CRC */
		int imgs = f == 1 ? 2 : 1; size_t off = f == 1 ? 8 : 0, n = f == 1 ? sizeof img : 256;
		for (int k = 0; k < imgs; k++) {
			unsigned char *a = img + off + (size_t)k * 256;
			a[0] = 0x03; a[1] = 0x04;
			memcpy(a + 20, "ZQCHIPVENDOR    ", 16); memcpy(a + 68, "ZQCHIPSN4242    ", 16); memcpy(a + 100, mark[f], strlen(mark[f]));
		}
		if (f == 1) memcpy(img, "ZQJRNMAG", 8);
		snprintf(p, sizeof p, "%s%s", td, ST_CHIP_FILES[f]); write_file(p, (const char *)img, n);
	}
	snprintf(p, sizeof p, "%s/proc/driver/sfp_i2c/stats", td);
	st_put(p, "engine: tc (TC2 on VPE0)\nhost_census: ran\nhost_a0: occupied acks 4 naks 0\nhost_a0_read: yes\n"
	          "chip_wp: on\nchip_write: ok - pages 10 polls 31 retries 0 lost 0 away 0 at_us 123456789\n");
	snprintf(p, sizeof p, "%s/etc/omci-ng/olt_type", td); st_put(p, "1\n");
	snprintf(p, sizeof p, "%s/etc/omci-ng/ploam_emergency_stop_state", td); st_put(p, "0\n");
	snprintf(p, sizeof p, "%s/sys/kernel/debug/pinctrl/1d810000.pinctrl/pinconf-pins", td);
	st_put(p, "Pin config settings per pin\nFormat: pin (name): configs\npin 5 (io5): mux 1\npin 34 (io34): mux 1\n");
	snprintf(p, sizeof p, "%s/sys/kernel/debug/pinctrl/1d810000.pinctrl/pinmux-pins", td);
	st_put(p, "Pinmux settings per pin\npin 34 (io34): device gpio1 function gpio group io34\n");
	snprintf(p, sizeof p, "%s/sys/kernel/debug/pinctrl/1d810000.pinctrl/gpio-ranges", td);
	st_put(p, "GPIO ranges handled:\n1: gpio1 GPIOS [32 - 45] PINS [32 - 45]\n");
	snprintf(p, sizeof p, "%s/sys/kernel/debug/gpio", td);
	st_put(p, "gpiochip1: GPIOs 32-45, gpio1:\n gpio-34  (                    |sfp_i2c wp          ) out hi\n");
	char sch[700], ngd[700]; snprintf(sch, sizeof sch, "%s/schema.json", td); snprintf(ngd, sizeof ngd, "%s/ng", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {\"sfp_i2c\": {"
	            "\"chip_write\": {\"supported\": \"bool|diagnostic\", \"why_not\": \"str?|diagnostic\", \"armed\": \"bool|diagnostic\","
	            " \"state\": \"str?|diagnostic\", \"reason\": \"str?|diagnostic\", \"pages\": \"int?|diagnostic\", \"journal\": \"str|diagnostic\"},"
	            " \"identity\": {\"vendor_sn\": \"str|personal\"}}}}\n");
	snprintf(p, sizeof p, "%s/sfp_i2c.json", ngd);
	st_put(p, "{\"schema\":\"omci-ng/1\",\"tool\":\"sfp_i2c\",\"sfp_i2c\":{\"chip_write\":{\"supported\":true,\"why_not\":null,\"armed\":true,"
	          "\"state\":\"ok\",\"reason\":null,\"pages\":10,\"journal\":\"none\"},\"identity\":{\"vendor_sn\":\"ZQIDSN7777\"}}}\n");
	const char *rows[NELEM(BUILD_CMDS)][3]; char *own[NELEM(BUILD_CMDS)]; size_t nr = 0;
	for (size_t i = 0; i < NELEM(BUILD_CMDS); i++) {
		const char *k = BUILD_CMDS[i][1];
		if (!strstr(k, "/etc/omci-ng") && !strstr(k, "/sys/kernel/debug") && !strstr(k, "/proc/driver/sfp_i2c")) continue;
		own[nr] = st_reroot(k, td); rows[nr][0] = BUILD_CMDS[i][0]; rows[nr][1] = own[nr]; rows[nr][2] = BUILD_CMDS[i][2]; nr++;
	}
	const char *ssr = sys_root, *sod = omng_dir, *ssch = strip_schema, *sdir = O.dir, *spk = O.pack, *sgd = O.guide, *sst = O.status;
	int spers = O.personal, sdm = pw_daemon, sse = O.slow_every;
	sys_root = td; omng_dir = ngd; strip_schema = sch; O.slow_every = 12;
	for (int mode = 0; mode < 2; mode++) {
		char tree[700], pk[700], bf[900], sf[900];
		snprintf(tree, sizeof tree, "%s/tree%d", td, mode); mkdir(tree, 0755); snprintf(pk, sizeof pk, "%s/r%d.tgz", td, mode);
		snprintf(run_dir, sizeof run_dir, "%s/2026120%dT000000Z-0000cc0%d", tree, mode + 1, mode); mkdir(run_dir, 0755);
		O.dir = tree; O.pack = pk; O.guide = ""; O.status = ""; pw_daemon = 0; O.personal = mode; pd_reset(); consent_mark(run_dir);
		omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0; omng_reset();
		struct sb b = { 0 }, z = { 0 };
		sb_puts(&b, "HEALTH PLOAM=1\n# --- slow tier\n"); emit_sysfiles(&b, 0); emit_omng(&b); pd_mask(&b);
		snprintf(sf, sizeof sf, "%s/0001.txt", run_dir); write_file(sf, b.s, b.n); free(b.s);
		snprintf(bf, sizeof bf, "%s/BUILD.txt", run_dir); build_info_cmds(bf, rows, nr);
		int packed = !pack() && !st_tgz(pk, &z);
		int seen = ST_IN(z, "chip_write: ok - pages 10") && ST_IN(z, "chip_wp: on") && ST_IN(z, "host_a0_read: yes")
		           && ST_IN(z, "\"chip_write\":{") && ST_IN(z, "/etc/omci-ng/olt_type: 1") && ST_IN(z, "pin 34 (io34): mux 1")
		           && ST_IN(z, "device gpio1 function gpio group io34") && ST_IN(z, "gpio-34") && ST_IN(z, "GPIOS [32 - 45]");
		int none = !ST_IN(z, "ZQCHIPSN4242") && !ST_IN(z, "ZQCHIPVENDOR");
		for (int f = 0; f < 3; f++) none = none && !ST_IN(z, mark[f]);
		int idsn = mode ? ST_IN(z, "ZQIDSN7777") : !ST_IN(z, "ZQIDSN7777");
		st(packed && seen && none && nr >= 2, mode ? "chip files, consent ON: the report holds the chip lines of the stats view, the monitor's chip_write and the pads, "
		                                            "and not one byte of the chip's copy, journal or first content (its serial, vendor, each file's marker)"
		                                          : "chip files, consent OFF: the report holds the chip lines of the stats view, the monitor's chip_write and the pads, "
		                                            "and not one byte of the chip's copy, journal or first content (its serial, vendor, each file's marker)");
		st(packed && seen && idsn, mode ? "chip files, consent ON: the monitor's SFP vendor serial is kept (personal, with consent: the probe reads the report)"
		                                : "chip files, consent OFF: the monitor's SFP vendor serial is gone (personal, without consent)");
		if (!(packed && seen && none && idsn)) { char *t = st_slurp(bf); printf("    packed %d seen %d none %d idsn %d rows %zu\n    BUILD.txt: %.900s\n", packed, seen, none, idsn, nr, t); free(t); }
		free(z.s);
	}
	for (size_t i = 0; i < nr; i++) free(own[i]);
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0; omng_reset();
	sys_root = ssr; omng_dir = sod; strip_schema = ssch; O.dir = sdir; O.pack = spk; O.guide = sgd; O.status = sst;
	O.personal = spers; pw_daemon = sdm; O.slow_every = sse; pd_reset();
	snprintf(run_dir, sizeof run_dir, "%s", srd);
	snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static struct sb st_oom_b;
static void st_oom_netifs(void) { emit_netifs(&st_oom_b); emit_netstat(&st_oom_b); }
static void st_oom_ps(void) { emit_proc_table(&st_oom_b); }
static const char *st_oom_cli(enum kind k, const char *cmd) { (void)k; return strncmp(cmd, "gtcpig", 6) ? "errorcode=0 a=1 b=2 c=3" : "errorcode=0 pon_id=7 x=1"; }
static void st_oom_verb(void) { emit_verb(&st_oom_b, K_ONU, "lanpcg 0"); emit_verb(&st_oom_b, K_ONU, "gtcpig"); }
static int st_oom_strip(const char *tool, const char *path, int keep, struct sb *out) { (void)tool; (void)path; (void)keep; (void)out; return -1; }
static void st_oom_omng(void) { emit_omng(&st_oom_b); }
static void st_oom_index(void)
{
	struct flist files = { 0 }, dirs = { 0 }, excl = { 0 };
	walk(O.dir, &files, &dirs);
	index_build(&st_oom_b, &files, &dirs, &excl, 0);
}
static void st_oom_rotate(void) { rotate(); }
static void st_oom_trace(void) { st_add('S', "oom", NULL); st_dumped_tick = -1; st_dump(3, "oom"); }
static int st_oom_one(void (*fn)(void), unsigned long *k_out, int *sig)
{
	for (unsigned long k = 1; k < 20000; k++) {
		fflush(stdout); fflush(stderr);
		pid_t pid = fork();
		if (pid < 0) return -1;
		if (!pid) {
			int dn = open("/dev/null", O_WRONLY | O_CLOEXEC); if (dn >= 0) { dup2(dn, 1); dup2(dn, 2); }
			st_alloc_n = 0; st_alloc_fail = k;
			fn();
			_exit(st_alloc_n < k ? 3 : 0);               /* 3: fewer than k allocations — every one has failed once */
		}
		int ws = 0;
		while (waitpid(pid, &ws, 0) < 0 && errno == EINTR) ;
		*k_out = k;
		if (WIFSIGNALED(ws)) { *sig = WTERMSIG(ws); return 0; }
		if (!WIFEXITED(ws) || (WEXITSTATUS(ws) != 0 && WEXITSTATUS(ws) != 2 && WEXITSTATUS(ws) != 3)) { *sig = -1; return 0; }
		if (WEXITSTATUS(ws) == 3) return k > 1 ? 1 : -1;  /* -1: the path made no allocation at all (BROKEN PROBE) */
	}
	return -1;
}
static void st_oom_paths(void)
{
	char tmpl[] = "/tmp/pon_watch_oom_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "out of memory: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char p[800], c[900], srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir);
	const char *ssr = sys_root, *sdir = O.dir, *sng = omng_dir; int scap = O.cap_kb, spers = O.personal;
	const char *(*sh)(enum kind, const char *) = cli_hook;
	int (*sstrip)(const char *, const char *, int, struct sb *) = strip_hook;
	static const char *const nd[] = { "eth2", "eth0", "eth1" }, *const at[] = { "carrier", "operstate", "mtu", "statistics/rx_packets", "statistics/tx_packets" };
	for (size_t i = 0; i < NELEM(nd); i++) {
		snprintf(p, sizeof p, "%s/sys/class/net/%s/statistics", td, nd[i]);
		snprintf(c, sizeof c, "mkdir -p '%s'", p); if (system(c)) { /* checked below */ }
		for (size_t a = 0; a < NELEM(at); a++) { snprintf(p, sizeof p, "%s/sys/class/net/%s/%s", td, nd[i], at[a]); st_put(p, "1\n"); }
	}
	snprintf(p, sizeof p, "%s/ng", td); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/ng/monitor.json", td); st_put(p, "{}\n"); snprintf(p, sizeof p, "%s/ng/sfp_i2c.json", td); st_put(p, "{}\n");
	static const char *const rf[] = { "0000.txt", "0001.txt", "0002.txt", "steptrace_0001.txt", "kernel.log", "CONSENT", "BUILD.txt" };
	for (int r = 0; r < 2; r++) {
		snprintf(p, sizeof p, "%s/tree/2026112%dT000000Z-0000dd0%d", td, r, r);
		snprintf(c, sizeof c, "mkdir -p '%s'", p); if (system(c)) { /* checked below */ }
		for (size_t i = 0; i < NELEM(rf); i++) {
			char f[900]; snprintf(f, sizeof f, "%s/%s", p, rf[i]);
			struct sb t = { 0 }; for (int k = 0; k < 400; k++) sb_puts(&t, "HEALTH line of a snapshot, padded to a few KiB\n");
			write_file(f, t.s, t.n); free(t.s);
		}
	}
	snprintf(run_dir, sizeof run_dir, "%s/tree/20261121T000000Z-0000dd01", td);
	sys_root = td; cli_hook = st_oom_cli; strip_hook = st_oom_strip; O.personal = 0;
	char ngd[800]; snprintf(ngd, sizeof ngd, "%s/ng", td); omng_dir = ngd;
	char tr[800]; snprintf(tr, sizeof tr, "%s/tree", td); O.dir = tr; O.cap_kb = 40;
	static const struct { const char *name; void (*fn)(void); } P[] = {
		{ "the interfaces (emit_netifs, emit_netstat)", st_oom_netifs }, { "the process table", st_oom_ps },
		{ "a driver verb's rows (emit_verb, emit_rows, withhold_fields)", st_oom_verb }, { "the omci-ng documents (emit_omng)", st_oom_omng },
		{ "the tree and INDEX.txt (walk, index_build)", st_oom_index }, { "the rotation (rotate)", st_oom_rotate },
		{ "the step trace (st_dump)", st_oom_trace },
	};
	for (size_t i = 0; i < NELEM(P); i++) {
		unsigned long k = 0; int sig = 0;
		int r = st_oom_one(P[i].fn, &k, &sig);
		char m[400];
		if (r > 0) snprintf(m, sizeof m, "out of memory: %s — each of its %lu allocations failing in turn ends with rc 2 or goes on, never a signal", P[i].name, k - 1);
		else if (r == 0 && sig > 0) snprintf(m, sizeof m, "out of memory: %s — allocation %lu failing ends in signal %d (a NULL used)", P[i].name, k, sig);
		else if (r == 0) snprintf(m, sizeof m, "out of memory: %s — allocation %lu failing ends with an exit code that is not the out-of-memory one", P[i].name, k);
		else snprintf(m, sizeof m, "out of memory: %s — no allocation counted, or no end within 20000 (BROKEN PROBE)", P[i].name);
		st(r > 0, m);
	}
	sys_root = ssr; cli_hook = sh; strip_hook = sstrip; omng_dir = sng; O.dir = sdir; O.cap_kb = scap; O.personal = spers;
	snprintf(run_dir, sizeof run_dir, "%s", srd); free(st_oom_b.s); memset(&st_oom_b, 0, sizeof st_oom_b);
	snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static const char *st_bl_ploam = "1", *st_bl_ds = "0";
static const char *st_bl_cli(enum kind k, const char *cmd)
{
	static char r[128];
	(void)k;
	if (!strcmp(cmd, "ploamsg")) { snprintf(r, sizeof r, "errorcode=0 curr_state=%s previous_state=1", st_bl_ploam); return r; }
	if (!strcmp(cmd, "gtcsg")) { snprintf(r, sizeof r, "errorcode=0 onu_id=255 ds_state=%s", st_bl_ds); return r; }
	return NULL;
}
static void st_dark_baseline(void)
{
	int se = O.slow_every; O.slow_every = 0;
	struct verdict v; double t = 1000; long n = 0; int slow_n = 0, slow_lit = 0; long slow_at = -1;
	char srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir); snprintf(run_dir, sizeof run_dir, "/nonexistent-selftest");
#define ST_BL_TICK(P, D) do { int sl_ = slow_due_at(n, t, (P), (D)); if (sl_) { slow_n++; slow_at = n; if (line_state((P), (D)) != 0) slow_lit++; } \
		track(t, n, sl_, (P), (D)); n++; t += 5; } while (0)
	runst_reset(t);
	for (int k = 0; k < 60; k++) ST_BL_TICK("1", "0");                     /* 0..295 s of dark */
	readiness(&R, t - 5, &v);
	int before = slow_n == 0 && v.state == R_BASELINE && !v.dark_ok && v.baseline_at == 1000 + BASELINE_S;
	ST_BL_TICK("1", "0");                                                  /* 300 s */
	readiness(&R, t - 5, &v);
	st(before && slow_n == 1 && slow_at == 60 && v.state == R_WAIT_FIBRE && v.dark_ok && base_tick() == 60,
	   "dark baseline, slow tier off: no slow snapshot in the first 295 s of dark; ONE at dark + 300 s, and the baseline completes then ('wait_fibre', its tick)");
	for (int k = 0; k < 100; k++) ST_BL_TICK("1", "0");                    /* 500 s more of dark */
	st(slow_n == 1, "dark baseline, slow tier off: exactly one slow snapshot per dark stretch (none in the next 500 s of dark)");
	long light = n;
	ST_BL_TICK("2", "1");
	for (int k = 0; k < 3; k++) ST_BL_TICK(k < 2 ? "4" : "5", "3");
	for (int round = 0; round < 20; round++) {
		for (int k = 0; k < 4; k++) ST_BL_TICK("1", "0");
		for (int k = 0; k < 60; k++) ST_BL_TICK("5", "3");
	}
	for (int k = 0; k < 50; k++) ST_BL_TICK(k % 2 ? "3" : "", k % 2 ? "2" : "");   /* lit and unknown ticks */
	readiness(&R, t - 5, &v);
	st(slow_n == 1 && slow_lit == 0 && R.attempts == 1 && R.att_base_tick == 60 && is_pin(60) && v.dark_ok && R.light_tick == light,
	   "dark baseline, slow tier off: NO slow snapshot while lit, nor in dark spells under 300 s; the attempt pins the dark baseline tick");
	long redark = n;
	for (int k = 0; k < 70; k++) ST_BL_TICK("1", "0");                     /* 350 s unplugged */
	st(slow_n == 2 && slow_at == redark + 60, "dark baseline, slow tier off: a re-dark after light takes its own one at dark + 300 s");
	ST_BL_TICK("3", "2");
	st(R.attempts == 2 && R.att_base_tick == redark + 60 && is_pin(redark + 60) && slow_lit == 0,
	   "dark baseline, slow tier off: the re-plug's attempt pins the re-dark's baseline");
	runst_reset(0); n = 0; t = 0; slow_n = slow_lit = 0;                  /* the plug lands on the tick that reaches dark + 300 s */
	for (int k = 0; k < 60; k++) ST_BL_TICK("1", "0");
	ST_BL_TICK("2", "1");
	for (int k = 0; k < 100; k++) ST_BL_TICK("5", "3");
	st(slow_n == 0 && slow_lit == 0 && R.attempts == 1 && R.att_base_tick == -1,
	   "dark baseline, slow tier off: a plug on the tick that reaches dark + 300 s takes none (that tick reads lit) — the attempt has no baseline snapshot");
	runst_reset(0); n = 0; t = 0; slow_n = slow_lit = 0;
	for (int k = 0; k < 400; k++) ST_BL_TICK("5", "3");
	readiness(&R, t - 5, &v);
	st(slow_n == 0 && v.ready && !v.dark_ok, "dark baseline, slow tier off: a run that is lit throughout takes no slow snapshot at all");
	O.slow_every = 12; runst_reset(0); n = 0; t = 0; slow_n = slow_lit = 0;
	for (int k = 0; k < 120; k++) ST_BL_TICK(k < 60 ? "1" : "5", k < 60 ? "0" : "3");
	st(slow_n == 10 && slow_lit == 5, "slow tier on (12): every 12th tick, lit or dark (no extra dark one)");
#undef ST_BL_TICK
	O.slow_every = 0;
	/* (2) snapshot() wiring */
	char tmpl[] = "/tmp/pon_watch_dark_baseline_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "dark baseline: cannot create a selftest directory under /tmp (BROKEN PROBE)"); O.slow_every = se; snprintf(run_dir, sizeof run_dir, "%s", srd); return; }
	const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_bl_cli;
	struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
	plan_parse(&pl, "core onu ploamsg\ncore onu gtcsg\n", "selftest-plan", null ? null : stderr); if (null) fclose(null);
	int sd = O.dmesg, sl = O.logread, sp = O.proc; O.dmesg = O.logread = O.proc = 0;
	char s0[700], c[800]; snprintf(s0, sizeof s0, "%s/snap.txt", td);
	runst_reset(0); track(0, 0, 0, "1", "0");                              /* dark since uptime 0 */
	st_bl_ploam = "1"; st_bl_ds = "0"; tick_up = 295; snapshot(&pl, 59, s0); tick_up = -1;
	char *a = st_slurp(s0); int a_slow = snap_slow;
	st_bl_ploam = "5"; st_bl_ds = "3"; tick_up = 300; snapshot(&pl, 60, s0); tick_up = -1;
	char *b = st_slurp(s0); int b_slow = snap_slow;
	st_bl_ploam = "1"; st_bl_ds = "2"; tick_up = 300; snapshot(&pl, 60, s0); tick_up = -1;
	char *b2 = st_slurp(s0); int b2_slow = snap_slow;
	st_bl_ploam = "1"; st_bl_ds = "0"; tick_up = 300; snapshot(&pl, 60, s0); tick_up = -1;
	char *d = st_slurp(s0); int d_slow = snap_slow;
	st(a && b && b2 && d && !a_slow && !strstr(a, "# --- slow tier") && !b_slow && !strstr(b, "# --- slow tier") && !b2_slow && !strstr(b2, "# --- slow tier")
	   && d_slow && strstr(d, "# --- slow tier (the dark baseline: the slow tier is off, one per dark stretch, never while lit)\n"),
	   "dark baseline, snapshot(): the slow tier runs on a dark tick at dark + 300 s, never on one whose own reading is lit (O5, or O1 with downstream sync)");
	free(a); free(b); free(b2); free(d);
	free(pl.e); cli_hook = sh; O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se;
	runst_reset(0); snprintf(run_dir, sizeof run_dir, "%s", srd);
	snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static const char *st_o5_seq; static long st_o5_n;
static const char *st_o5_cli(enum kind k, const char *cmd)
{
	static char r[160];
	(void)k;
	char c = st_o5_seq[st_o5_n % (long)strlen(st_o5_seq)];
	if (!strcmp(cmd, "ploamsg")) {
		snprintf(r, sizeof r, "errorcode=0 curr_state=%c previous_state=%c elapsed_msec=%ld", c, c == '5' ? '4' : '2', 1000 + 5000 * st_o5_n);
		return r;
	}
	if (!strcmp(cmd, "gtcsg")) { snprintf(r, sizeof r, "errorcode=0 onu_id=%s ds_state=3", c == '5' ? "3" : "255"); return r; }
	if (!strcmp(cmd, "gtctcg")) return "errorcode=0 tx_gem_frames=0 tx_gem_idle_frames=0 bwmstat_plogap=17";
	return NULL;
}
static const char ST_O5_FLAPPING[] = "355335555535" "3332555555555525" "333255555555552555335255555533355";
static const char ST_O5_BURSTS[] = "333333335533";
static void st_o5_unsettled(void)
{
	int se = O.slow_every; O.slow_every = 12;
	char srd[sizeof run_dir]; snprintf(srd, sizeof srd, "%s", run_dir); snprintf(run_dir, sizeof run_dir, "/nonexistent-selftest");
	long n = 0; double t = 0; int slow_n = 0, slow_o5 = 0, pulls = 0, close_pair = 0, idx_bad = 0; long last = -1, last_ix = -1;
#define ST_O5_TICK(C) do { char p_[2] = { (C), 0 }; int sl_ = slow_due_at(n, t, p_, "3"); \
		if (sl_) { slow_n++; if ((C) == '5') slow_o5++; if (sl_ == 2) pulls++; if (last >= 0 && n - last < 3) close_pair++; last = n; \
		           long ix_ = slow_index(n, sl_); if (ix_ <= last_ix) idx_bad++; last_ix = ix_; } \
		track(t, n, sl_, p_, "3"); n++; t += 5; } while (0)
	runst_reset(0);
	for (int k = 0; k < 240; k++) ST_O5_TICK(ST_O5_BURSTS[k % 12]);
	int pinned = R.o5_slow == O5_SLOW_PINS; for (int i = 0; i < R.o5_slow; i++) pinned &= is_pin(R.o5_slow_t[i]);
	st(slow_o5 >= 3 && pulls >= 1 && pinned && R.o5_slow_t[0] == 8 && close_pair == 0 && slow_n <= 240 / 12 + pulls + 1,
	   "O5 slow: a line in O5 only between the minute's slow ticks gets slow snapshots IN O5 — the first O5 reading is pulled "
	   "forward, the schedule restarts there, the attempt's first three are pinned; never two slow ticks under 3 ticks apart, at most one more per pull");
	st(idx_bad == 0 && last_ix == slow_n - 1, "O5 slow: the slow index counts every slow tick once, a pulled-forward one too (never a repeat)");
	/* (A2) a line that holds O5 from tick 5: one pull at most, then every scheduled tick is in O5 and nothing is owed */
	runst_reset(0); n = 0; t = 0; slow_n = slow_o5 = pulls = close_pair = 0; last = -1;
	for (int k = 0; k < 600; k++) ST_O5_TICK(k < 5 ? '3' : '5');
	st(pulls == 1 && slow_n == 600 / 12 + 1 && R.o5_slow == O5_SLOW_PINS && R.o5_slow_t[0] == 5 && R.o5_slow_t[1] == 17,
	   "O5 slow: on a line that holds O5 only the first O5 reading is pulled forward (the schedule then reads O5 every minute)");
	/* (A3) owed again: no O5 on a slow tick for O5_SLOW_REFRESH intervals — one pull, not pinned */
	{
		int p0 = pulls, o0 = R.o5_slow; long pins0 = npins;
		for (int k = 0; k < 12 * O5_SLOW_REFRESH + 12; k++) ST_O5_TICK((n - R.slow_phase) % 12 == 0 ? '3' : '5');
		st(pulls == p0 + 1 && R.o5_slow == o0 && npins == pins0,
		   "O5 slow: after O5_SLOW_REFRESH slow intervals without one in O5, one is owed again (pulled, not pinned)");
	}
	/* (A5) an O5 reading right after a slow tick is not pulled: ticks 1-2 of each minute are O5, so is tick 7 */
	runst_reset(0); n = 0; t = 0; slow_n = slow_o5 = pulls = close_pair = 0; last = -1; last_ix = -1;
	for (int k = 0; k < 120; k++) ST_O5_TICK("355333353333"[k % 12]);
	st(R.o5_slow_t[0] == 7 && pulls == 1 && close_pair == 0 && slow_o5 >= 3,
	   "O5 slow: a pulled-forward tick comes at least 3 ticks after the last slow one (O5 at ticks 1-2 waits for tick 7)");
	/* (A4) the slow tier off: never while lit, whatever O5 does */
	O.slow_every = 0; runst_reset(0); n = 0; t = 0; slow_n = 0;
	for (int k = 0; k < 240; k++) ST_O5_TICK(ST_O5_BURSTS[k % 12]);
	st(slow_n == 0 && R.o5_slow == 0, "O5 slow: with the slow tier off (0) nothing is pulled forward — never a slow tick while lit");
	O.slow_every = 12;
#undef ST_O5_TICK
	/* (B) rotation: a step trace ages with its tick */
	char tmpl[] = "/tmp/pon_watch_o5_unsettled_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "O5 slow: cannot create a selftest directory under /tmp (BROKEN PROBE)"); O.slow_every = se; snprintf(run_dir, sizeof run_dir, "%s", srd); return; }
	const char *save_dir = O.dir; int save_cap = O.cap_kb;
	{
		static char blk[8192]; char path[800];
		static const char *const fx[] = { "0010.txt", "steptrace_0011.txt", "0011.txt", "steptrace_0012.txt", "0012.txt",
		                                  "steptrace_0013.txt", "0013.txt", "BUILD.txt", "steptrace_0014.txt", "0014.txt" };
		snprintf(run_dir, sizeof run_dir, "%s/B", td); mkdir(run_dir, 0755);
		for (size_t k = 0; k < NELEM(fx); k++) { snprintf(path, sizeof path, "%s/%s", run_dir, fx[k]); write_file(path, blk, sizeof blk); }
		O.dir = run_dir; runst_reset(0); R.tick = 14;
		long kb0 = walk(run_dir, NULL, NULL); O.cap_kb = (int)(kb0 * 4 / 10);   /* 10 equal files: keep 4 */
		struct sb tr = { 0 }; rot_trace = &tr; rotate(); rot_trace = NULL;
		char want[1600]; int w = 0;
		for (int k = 0; k < 6; k++) w += snprintf(want + w, sizeof want - (size_t)w, "%s/%s\n", run_dir, fx[k]);
		st(tr.s && !strcmp(tr.s, want) && R.evicted == 3,
		   "O5 slow: rotation's age order puts a step trace with its tick — 0010, the trace of 11, 0011, …, oldest tick first — not after every snapshot");
		free(tr.s);
		/* for memory (the yield level): a trace goes in the same order — it is not spared like BUILD/PLAN; the newest snapshot stays */
		O.cap_kb = 1000000; tr.s = NULL; tr.n = tr.cap = 0;
		rot_trace = &tr; rotate_mem(16, 14, 0); rot_trace = NULL;
		snprintf(want, sizeof want, "%s/0013.txt\n%s/steptrace_0014.txt\n", run_dir, run_dir);
		snprintf(path, sizeof path, "%s/BUILD.txt", run_dir); int bk = !access(path, F_OK);
		snprintf(path, sizeof path, "%s/0014.txt", run_dir); int nk = !access(path, F_OK);
		st(tr.s && !strcmp(tr.s, want) && bk && nk,
		   "O5 slow: for memory a step trace is deleted in the same tick order (never spared like BUILD.txt); the newest snapshot stays");
		free(tr.s);
		const char *v[] = { "/t/A/steptrace_0002.txt", "/t/A/0003.txt", "/t/A/BUILD.txt", "/t/A/0002.txt", "/t/A/steptrace_10000.txt", "/t/A/9999.txt" };
		const char *wv[] = { "/t/A/steptrace_0002.txt", "/t/A/0002.txt", "/t/A/0003.txt", "/t/A/9999.txt", "/t/A/steptrace_10000.txt", "/t/A/BUILD.txt" };
		char *ww[6]; for (int i = 0; i < 6; i++) ww[i] = (char *)v[i];
		qsort(ww, 6, sizeof ww[0], cmp_age);
		int okk = 1; for (int i = 0; i < 6; i++) if (strcmp(ww[i], wv[i])) okk = 0;
		st(okk, "O5 slow: cmp_age (the reference order) agrees: a tick's trace before its snapshot, numeric, BUILD.txt last");
	}
	/* (C) the step trace: the steps after the previous trace's; one file for a moved state + SIGUSR2 */
	{
		snprintf(run_dir, sizeof run_dir, "%s/C", td); mkdir(run_dir, 0755);
		unsigned long sdn = st_dumped_n; long sdt = st_dumped_tick;
		st_add('S', "ST-MARK-ONE", NULL); st_dump(1, "first");
		st_add('S', "ST-MARK-TWO", NULL); st_dump(2, "second");
		char f1[800], f2[800]; snprintf(f1, sizeof f1, "%s/steptrace_0001.txt", run_dir); snprintf(f2, sizeof f2, "%s/steptrace_0002.txt", run_dir);
		char *a = st_slurp(f1), *b = st_slurp(f2);
		st(strstr(a, " S ST-MARK-ONE\n") && strstr(b, " S ST-MARK-TWO\n") && !strstr(b, "ST-MARK-ONE")
		   && strstr(b, "the steps after those of steptrace_0001.txt (the previous trace), at most the last 150 s"),
		   "O5 slow: a step trace holds the steps after the previous trace's (named in its header), never a copy of them");
		free(a); free(b);
		const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_trace_cli;
		struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
		plan_parse(&pl, "core onu ploamsg\n", "selftest-o5-unsettled-c", null ? null : stderr); if (null) fclose(null);
		int sd = O.dmesg, sl = O.logread; O.dmesg = O.logread = 0;
		char s0[800]; snprintf(s0, sizeof s0, "%s/snap.txt", run_dir);
		st_prev[0] = 0; st_el = "100"; snapshot(&pl, 3, s0); st_check(3);
		st_el = "200"; st_dump_now = 1; snapshot(&pl, 4, s0); st_check(4);
		char f4[800]; snprintf(f4, sizeof f4, "%s/steptrace_0004.txt", run_dir);
		char *c = st_slurp(f4);
		st(strstr(c, "moved 100 -> 200 ms (now O5, before O4) + SIGUSR2 ·") && strstr(c, " S snapshot: core tier\n") && !st_dump_now,
		   "O5 slow: a moved PLOAM state and SIGUSR2 on one tick write ONE trace with both reasons (a second would replace its steps)");
		free(c); free(pl.e); cli_hook = sh; O.dmesg = sd; O.logread = sl; st_prev[0] = 0;
		st_dumped_n = sdn; st_dumped_tick = sdt;
	}
	/* (D) the replay */
	for (int shape = 0; shape < 2; shape++) {
		const char *seq = shape ? ST_O5_BURSTS : ST_O5_FLAPPING;
		char rd[800]; snprintf(rd, sizeof rd, "%s/D%d", td, shape); mkdir(rd, 0755);
		snprintf(run_dir, sizeof run_dir, "%s", rd); O.dir = rd; O.cap_kb = 2048;
		const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_o5_cli; st_o5_seq = seq;
		struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
		plan_parse(&pl, "core onu ploamsg\ncore onu gtcsg\nslow onu gtctcg\n", "selftest-o5-unsettled-d", null ? null : stderr); if (null) fclose(null);
		int sd = O.dmesg, sl = O.logread, sp = O.proc; O.dmesg = O.logread = O.proc = 0;
		unsigned long sdn = st_dumped_n; long sdt = st_dumped_tick; st_dumped_tick = -1; st_dumped_n = st_n; st_prev[0] = 0;
		runst_reset(0); t = 0;
		int slow_in_o5 = 0, traces_written = 0;
		static char pad[60000];
		if (!pad[0]) memset(pad, 'x', sizeof pad - 1);
		for (n = 0; n < 200; n++, t += 5) {
			char b[900]; snprintf(b, sizeof b, "%s/%04ld.txt", rd, n);
			st_o5_n = n;
			tick_up = t; snapshot(&pl, n, b); tick_up = -1;
			int sl_ = snap_slow;
			if (sl_ && seq[n % (long)strlen(seq)] == '5') slow_in_o5++;
			track(t, n, sl_, kv_get("ploamsg", "curr_state"), kv_get("gtcsg", "ds_state"));
			unsigned long before = st_dumped_n;
			st_check(n);
			if (st_dumped_n != before) {
				traces_written++;
				char tp[900]; snprintf(tp, sizeof tp, "%s/steptrace_%04ld.txt", rd, n);
				FILE *f = fopen(tp, "a"); if (f) { fputs(pad, f); fclose(f); }
			}
			rotate();
		}
		int ok = R.o5_slow == O5_SLOW_PINS;
		for (int i = 0; i < R.o5_slow; i++) {
			char p[900]; snprintf(p, sizeof p, "%s/%04ld.txt", rd, R.o5_slow_t[i]);
			char *x = st_slurp(p);
			ok &= !strncmp(x, "HEALTH PLOAM=5 ", 15) && strstr(x, "\n# --- slow tier") && strstr(x, "RAW gtctcg errorcode=0 tx_gem_frames=0");
			free(x);
		}
		struct sb j = { 0 }; status_json(&j, 1);
		char want[96]; snprintf(want, sizeof want, "\"o5_slow_ticks\":\"%ld/%ld/%ld\"", R.o5_slow_t[0], R.o5_slow_t[1], R.o5_slow_t[2]);
		char nb[900]; snprintf(nb, sizeof nb, "%s/%04ld.txt", rd, n - 1);
		ok &= j.s && strstr(j.s, want) && traces_written >= 150 && R.evicted > 0 && R.tree_kb <= O.cap_kb && !access(nb, F_OK);
		free(j.s);
		char m[300]; snprintf(m, sizeof m, "O5 slow: the %s replay — 200 ticks, a step trace on each moved state, under the cap — keeps "
		                     "the attempt's first three slow snapshots IN O5 (HEALTH PLOAM=5, the slow tier, its counters) and says so in the status",
		                     shape ? "phase-locked" : "recorded");
		st(ok && slow_in_o5 >= 3, m);
		free(pl.e); cli_hook = sh; O.dmesg = sd; O.logread = sl; O.proc = sp; st_prev[0] = 0;
		st_dumped_n = sdn; st_dumped_tick = sdt;
	}
	O.dir = save_dir; O.cap_kb = save_cap; O.slow_every = se;
	runst_reset(0); snprintf(run_dir, sizeof run_dir, "%s", srd);
	char c[800]; snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static long st_fd_audits, st_fd_open_bad; static char st_fd_bad_what[200];
static unsigned char st_fd_inherited[1024];                 /* open without close-on-exec when the selftest started: not the logger's */
static void st_fd_scan(int record, char *const argv[])
{
	DIR *d = opendir("/proc/self/fd"); if (!d) return;
	struct dirent *e; int me = dirfd(d);
	while ((e = readdir(d))) {
		if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
		int fd = atoi(e->d_name), fl;
		if (fd <= 2 || fd == me || (fl = fcntl(fd, F_GETFD)) < 0 || (fl & FD_CLOEXEC)) continue;
		if (record) { if (fd < (int)sizeof st_fd_inherited) st_fd_inherited[fd] = 1; continue; }
		if (fd < (int)sizeof st_fd_inherited && st_fd_inherited[fd]) continue;
		if (!st_fd_open_bad++) {
			char lp[64], t[128] = ""; snprintf(lp, sizeof lp, "/proc/self/fd/%d", fd);
			ssize_t n = readlink(lp, t, sizeof t - 1); if (n > 0) t[n] = 0;
			snprintf(st_fd_bad_what, sizeof st_fd_bad_what, "fd %d -> %s, starting %.80s", fd, t,
			         argv ? (argv[1] && argv[2] ? argv[2] : argv[0]) : "?");
		}
	}
	closedir(d);
}
static void st_fd_audit(char *const argv[]) { st_fd_audits++; st_fd_scan(0, argv); }
static const char *lock_path; static int lock_fd, lock_dir_fd; static int pw_lock(void);   /* (main's, below) */
static int logd_open(void);
static void st_cloexec(void)
{
	char tmpl[] = "/tmp/pon_watch_cloexec_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "spawn: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char dev[700], km[700], lk[700], dir[700], yd[700], root[700], c[800];
	snprintf(dev, sizeof dev, "%s/onu0", td); st_put(dev, "");
	snprintf(km, sizeof km, "%s/kmsg", td); st_put(km, "");
	snprintf(lk, sizeof lk, "%s/pon_watch.lock", td); snprintf(dir, sizeof dir, "%s/tree", td); snprintf(yd, sizeof yd, "%s/yield", td);
	snprintf(root, sizeof root, "%s/root", td); mkdir(root, 0755); snprintf(c, sizeof c, "%s/etc", root); mkdir(c, 0755);
	snprintf(c, sizeof c, "%s/etc/config", root); mkdir(c, 0755);
	{ char env[700], cfg[1600]; snprintf(env, sizeof env, "%s/env", td); st_put(env, "");          /* the U-Boot env the watch follows */
	  snprintf(c, sizeof c, "%s/etc/fw_env.config", root); snprintf(cfg, sizeof cfg, "%s 0x0 0x1000\n", env); st_put(c, cfg); }
	/* each descriptor the daemon keeps across its ticks, opened by the daemon's own code */
	int d1 = pw_dev_open(dev), d2 = pw_dev_open(dev);                                         /* the driver handles */
	const char *skp = kmsg_path; int skf = kmsg_fd; kmsg_path = km; kmsg_fd = -1;
	struct sb b = { 0 }; dmesg_delta(&b); int kf = kmsg_fd;                                     /* /dev/kmsg */
	const char *slp = lock_path, *sdir = O.dir; int slf = lock_fd, sldf = lock_dir_fd; lock_path = lk; O.dir = dir;
	int lrc = pw_lock();                                                                      /* the two locks */
	cred_watch_start(root); int cf = cred_ifd;                                                /* the credential watch */
	const char *syd = O.yield_dir; int syf = yield_ifd, syfl = yield_flag; O.yield_dir = yd; yield_ifd = -1;
	yield_start(); int yf = yield_ifd;                                                        /* the memory-request door */
	const char *sle = getenv("PW_HOST_LOGD_CMD"); char *slec = sle ? strdup(sle) : NULL;
	setenv("PW_HOST_LOGD_CMD", "echo one", 1); int lf = logd_open();                          /* logd's stream */
	long bad0 = st_fd_open_bad; char why[200]; int to = 0; struct sb o = { 0 };
	char *argv[] = { "/bin/sh", "-c", "ls /proc/$$/fd; :", NULL };
	int rc = run_capture(argv, &o, 4096, 5000, &to, why, sizeof why, "sh");                   /* + the capture pipe, at the start */
	int opened = d1 >= 0 && d2 >= 0 && kf >= 0 && lrc == 0 && lock_fd >= 0 && lock_dir_fd >= 0 && cf >= 0 && yf >= 0 && lf >= 0;
	if (!opened) printf("  (the descriptors: driver %d %d, kmsg %d, locks rc %d %d %d, cred %d, yield %d, logd %d)\n", d1, d2, kf, lrc, lock_fd, lock_dir_fd, cf, yf, lf);
	if (st_fd_open_bad != bad0 || rc || !o.s || strcmp(o.s, "0\n1\n2\n"))       /* a FAIL names what the child held */
		printf("  (rc %d %s; audit %ld -> %ld; the child: %s)\n", rc, rc ? why : "", bad0, st_fd_open_bad, o.s ? o.s : "");
	st(opened, "spawn: the selftest opened every descriptor the daemon keeps (driver handles, /dev/kmsg, both locks, both inotify watches, logd's stream) — else BROKEN PROBE");
	st(opened && rc == 0 && st_fd_open_bad == bad0 && o.s && !strcmp(o.s, "0\n1\n2\n"),
	   "spawn: every descriptor the logger holds when it starts a child is close-on-exec (driver handles, /dev/kmsg, both locks, both inotify watches, logd's stream, the capture pipe) and the child holds only 0-2");
	free(o.s); free(b.s);
	if (d1 >= 0) close(d1); if (d2 >= 0) close(d2);
	if (kf >= 0) close(kf); kmsg_fd = skf; kmsg_path = skp;
	if (lock_fd >= 0) close(lock_fd); if (lock_dir_fd >= 0) close(lock_dir_fd); lock_fd = slf; lock_dir_fd = sldf; lock_path = slp; O.dir = sdir;
	cred_watch_stop();
	if (yf >= 0) close(yf); yield_ifd = syf; yield_flag = syfl; O.yield_dir = syd;
	if (lf >= 0) close(lf);
	if (slec) { setenv("PW_HOST_LOGD_CMD", slec, 1); free(slec); } else unsetenv("PW_HOST_LOGD_CMD");
	while (waitpid(-1, NULL, WNOHANG) > 0) ;                                                   /* the fake logd's writer */
	snprintf(c, sizeof c, "rm -rf '%s'", td); if (system(c)) { /* best effort */ }
}
static void st_spawn(void)
{
	char tmpl[] = "/tmp/pon_watch_spawn_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "spawn: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char *argv[] = { "/bin/sh", "-c", "echo /proc/$$/fd/*", NULL }, why[200]; int to = 0;
	struct sb o = { 0 };
	int rc = run_capture(argv, &o, 4096, 5000, &to, why, sizeof why, "sh");
	{ /* the step trace's reap line: the exit, user / system CPU ms and major faults, then the command */
		const char *xt = NULL;
		for (unsigned long i = st_n; i-- > (st_n > ST_N ? st_n - ST_N : 0);) if (st_ring[i % ST_N].ev == 'X') { xt = st_ring[i % ST_N].txt; break; }
		int ok = xt && !strncmp(xt, "rc0 u", 5) && strstr(xt, " s") && strstr(xt, " mj") && strstr(xt, " echo /proc/");
		st(ok, "step trace: a reaped child's X line carries `rc<N> u<ms> s<ms> mj<N>` before its command");
	}
	st(rc == 0 && o.s && strstr(o.s, "/fd/0 ") && strstr(o.s, "/fd/2"), "spawn: a child starts, prints and is reaped");
	free(o.s);
	{ /* the child starts clean — no signal blocked, none ignored — whatever the logger has:
	     here SIGUSR2 blocked and SIGPIPE ignored around the start (the daemon ignores SIGPIPE) */
		char *a1[] = { "/bin/sh", "-c", "grep -E '^Sig(Blk|Ign):' /proc/$$/status", NULL }; struct sb o1 = { 0 };
		sigset_t u2, om; sigemptyset(&u2); sigaddset(&u2, SIGUSR2); sigprocmask(SIG_BLOCK, &u2, &om);
		struct sigaction ign = { .sa_handler = SIG_IGN }, opi; sigemptyset(&ign.sa_mask); sigaction(SIGPIPE, &ign, &opi);
		int r1 = run_capture(a1, &o1, 4096, 5000, &to, why, sizeof why, "sh");
		sigaction(SIGPIPE, &opi, NULL); sigprocmask(SIG_SETMASK, &om, NULL);
		st(r1 == 0 && o1.s && strstr(o1.s, "SigBlk:\t0000000000000000\n") && strstr(o1.s, "SigIgn:\t0000000000000000\n"),
		   "spawn: the child starts with no signal blocked and none ignored, whatever the logger's mask and ignored signals");
		free(o1.s);
	}
	{ /* what 0-2 are — stdin and stderr /dev/null, stdout the capture pipe — as the fork() child had them */
		char *a2[] = { "/bin/sh", "-c", "readlink /proc/$$/fd/0 /proc/$$/fd/1 /proc/$$/fd/2", NULL }; struct sb o2 = { 0 };
		/* the logger's own 0 and 2 are made files of the selftest's for the start (a selftest run with stdin on /dev/null
		   could not tell an inherited stdin from the child's own /dev/null) */
		char f0[700]; snprintf(f0, sizeof f0, "%s/logger_stdio", td); st_put(f0, "");
		int s0 = fcntl(0, F_DUPFD_CLOEXEC, 3), s2 = fcntl(2, F_DUPFD_CLOEXEC, 3), x = open(f0, O_RDWR | O_CLOEXEC);
		fflush(stderr); if (x >= 0) { dup2(x, 0); dup2(x, 2); close(x); }
		int r2 = run_capture(a2, &o2, 4096, 5000, &to, why, sizeof why, "sh");
		if (s0 >= 0) { dup2(s0, 0); close(s0); } if (s2 >= 0) { dup2(s2, 2); close(s2); }
		r2 = x >= 0 && s0 >= 0 && s2 >= 0 ? r2 : -9;
		st(r2 == 0 && o2.s && !strncmp(o2.s, "/dev/null\npipe:[", 16) && strstr(o2.s, "]\n/dev/null\n"),
		   "spawn: the child's stdin and stderr are /dev/null and its stdout is the capture pipe");
		free(o2.s);
	}
	{ /* its own process group (the leader: pgrp == its pid), not the logger's; and the logger's child */
		char *a3[] = { "/bin/sh", "-c", "echo $$; cat /proc/$$/stat", NULL }; struct sb o3 = { 0 };
		int r3 = run_capture(a3, &o3, 4096, 5000, &to, why, sizeof why, "sh");
		long cp = o3.s ? atol(o3.s) : 0, pp = 0, pg = 0; char stc = 0;
		const char *rp = o3.s ? strrchr(o3.s, ')') : NULL;
		if (rp && sscanf(rp + 1, " %c %ld %ld", &stc, &pp, &pg) != 3) pg = 0;
		st(r3 == 0 && cp > 1 && pg == cp && pg != (long)getpgrp() && pp == (long)getpid(),
		   "spawn: the child leads its own process group (the deadline kills its children with it), and its parent is the logger");
		free(o3.s);
	}
	{ /* a "logger" SIGTERMed while its child runs kills the child's whole group at once (run_capture's `cut`) — here the
	     shell's own child, a `sleep 30` — and returns: no child outlives the logger's stop */
		char pf[700], cmd[800]; snprintf(pf, sizeof pf, "%s/child.pid", td); unlink(pf);
		snprintf(cmd, sizeof cmd, "sleep 30 & echo $! > '%s'; wait", pf);
		pid_t h = fork();
		if (h == 0) {
			struct sigaction sa = { .sa_handler = on_term }; sigemptyset(&sa.sa_mask); sigaction(SIGTERM, &sa, NULL);
			char *a4[] = { "/bin/sh", "-c", cmd, NULL }, w4[200]; int t4 = 0; struct sb o4 = { 0 };
			int r4 = run_capture(a4, &o4, 4096, 25000, &t4, w4, sizeof w4, "sh");
			_exit(r4 && strstr(w4, "the logger is stopping") ? 0 : 1);
		}
		char pv[32] = ""; long gpid = 0; int alive = 0, dead = 0, hst = -1;
		for (int i = 0; h > 0 && i < 60 && !(gpid = atol(pv)); i++) { struct timespec ts = { 0, 50000000 }; nanosleep(&ts, NULL); read_str(pf, pv, sizeof pv); }
		if (gpid > 1) { struct timespec ts = { 0, 100000000 }; nanosleep(&ts, NULL); alive = !st_pid_dead(gpid); }
		struct timespec k0; clock_gettime(CLOCK_MONOTONIC, &k0);
		if (h > 0) kill(h, SIGTERM);
		for (int i = 0; h > 0 && i < 60; i++) { int s; if (waitpid(h, &s, WNOHANG) == h) { hst = s; break; } struct timespec ts = { 0, 50000000 }; nanosleep(&ts, NULL); }
		long kms = ms_since(&k0);
		if (h > 0 && hst < 0) { kill(h, SIGKILL); waitpid(h, NULL, 0); }
		for (int i = 0; gpid > 1 && i < 20 && !(dead = st_pid_dead(gpid)); i++) { struct timespec ts = { 0, 50000000 }; nanosleep(&ts, NULL); }
		if (gpid > 1 && !dead) kill((pid_t)gpid, SIGKILL);
		st(gpid > 1 && alive && hst >= 0 && WIFEXITED(hst) && WEXITSTATUS(hst) == 0 && kms < 2000 && dead,
		   "spawn: a SIGTERM while a child runs kills the child's process group at once (its own child too) and run_capture returns `stopping`");
	}
	char bf[700], pidf[700], c2[800]; snprintf(bf, sizeof bf, "%s/BUILD.txt", td); snprintf(pidf, sizeof pidf, "%s/grandchild.pid", td);
	snprintf(c2, sizeof c2, "sleep 30 & echo $! > '%s'; wait", pidf);
	const char *cmds[4][3] = { { "hangs", "echo before; sleep 30; echo never", "" }, { "fails", "echo kept; exit 1", "" },
	                           { "group", c2, "" }, { "after", "echo after", "" } };
	int sms = build_cmd_ms, spers = O.personal; build_cmd_ms = 1000; O.personal = 1;
	struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
	build_info_cmds(bf, cmds, 4);
	long took = ms_since(&t0);
	build_cmd_ms = sms; O.personal = spers;
	char pidv[32] = ""; read_str(pidf, pidv, sizeof pidv);
	long gpid = atol(pidv); int dead = 0;
	for (int i = 0; gpid > 1 && i < 40 && !(dead = st_pid_dead(gpid)); i++) { struct timespec ts = { 0, 50000000 }; nanosleep(&ts, NULL); }
	char *t = st_slurp(bf);
	st(took < 8000 && t && strstr(t, "===== hangs =====\nbefore\n# (pon_watch: the command did not finish within 1000 ms (killed) — the output above is what it printed until then)\n")
	   && !strstr(t, "never") && strstr(t, "===== fails =====\nkept\n=====") && strstr(t, "===== after =====\nafter\n"),
	   "BUILD.txt: a command that hangs is killed at its deadline and keeps what it printed (one note); a failing one keeps its output; the next one runs");
	st(gpid > 1 && dead, "BUILD.txt: the deadline kills the command's own children too (its process group)");
	free(t);
	snprintf(bf, sizeof bf, "rm -rf '%s'", td); if (system(bf)) { /* best effort */ }
}

static void st_textfile(const char *path, long size, unsigned long seed, const char *mode)
{
	FILE *f = fopen(path, mode); if (!f) return;
	static const char *const tpl[] = { "RAW ploamsg errorcode=0 curr_state=%lu previous_state=4\n", "gtcsg onu_id=%lu ds_state=3\n",
	                                   "netif lct0 carrier=1 rx=%lu tx=%lu\n", "onurg_0xBDC00108 val=0x%08lx\n" };
	unsigned long x = seed * 2654435761UL + 1; long w = 0; char ln[128];
	while (w < size) { x = x * 1103515245UL + 12345UL; int n = snprintf(ln, sizeof ln, tpl[(x >> 16) % 4], (x >> 8) % 100000, (x >> 3) % 1000);
	                   if (n > size - w) { n = (int)(size - w); } fwrite(ln, 1, (size_t)n, f); w += n; }
	fclose(f);
}
static struct sb st_gunzip(const char *path)
{
	struct sb z = { 0 }; gzFile g = gzopen(path, "rb"); char buf[4096]; int r;
	while (g && (r = gzread(g, buf, sizeof buf)) > 0) sb_add(&z, buf, (size_t)r);
	if (g) gzclose(g);
	return z;
}
/* 1 = the two tar streams hold the same members (README.md / INDEX.txt: content, INDEX's packed_ line aside; the rest: header too) */
static int st_same_tar(const struct sb *a, const struct sb *b)
{
	size_t oa = 0, ob = 0;
	while (oa + 512 <= a->n && ob + 512 <= b->n) {
		const char *ha = a->s + oa, *hb = b->s + ob;
		if (!ha[0] || !hb[0]) return !ha[0] && !hb[0] && a->n - oa == b->n - ob && !memcmp(ha, hb, a->n - oa);
		char sa[13], sbz[13]; memcpy(sa, ha + 124, 12); sa[12] = 0; memcpy(sbz, hb + 124, 12); sbz[12] = 0;
		size_t na = (size_t)strtoull(sa, NULL, 8), nb = (size_t)strtoull(sbz, NULL, 8);
		if (strncmp(ha, hb, 100)) return 0;
		int mem = !strcmp(ha, GUIDE_NAME) || !strcmp(ha, INDEX_NAME);
		if (!mem && (memcmp(ha, hb, 512) || na != nb || memcmp(ha + 512, hb + 512, na))) return 0;
		if (mem) {
			char *x = strndup(ha + 512, na), *y = strndup(hb + 512, nb), *px = strstr(x, "packed_utc="), *py = strstr(y, "packed_utc=");
			if (px) memmove(px, strchr(px, '\n') ? strchr(px, '\n') : px + strlen(px), strlen(strchr(px, '\n') ? strchr(px, '\n') : px + strlen(px)) + 1);
			if (py) memmove(py, strchr(py, '\n') ? strchr(py, '\n') : py + strlen(py), strlen(strchr(py, '\n') ? strchr(py, '\n') : py + strlen(py)) + 1);
			int same = !strcmp(x, y); free(x); free(y);
			if (!same) return 0;
		}
		oa += 512 + (na + 511) / 512 * 512; ob += 512 + (nb + 511) / 512 * 512;
	}
	return 0;
}
static void st_tamper_tmp(void)                     /* flip one byte in the middle of the archive just written */
{
	char t[600]; snprintf(t, sizeof t, "%s.%d.tmp", O.pack, (int)getpid());
	int fd = open(t, O_RDWR); struct stat st;
	if (fd < 0 || fstat(fd, &st)) { if (fd >= 0) close(fd); return; }
	unsigned char c; off_t at = st.st_size / 2;
	if (pread(fd, &c, 1, at) == 1) { c ^= 0x5a; if (pwrite(fd, &c, 1, at) != 1) { /* the clause sees it */ } }
	close(fd);
}
/* pk_pread for the pack's read-error clauses: the file with inode st_rd_ino fails every read (mode 1: EIO) or every other one
   (mode 2: EINTR, the reads between them short) */
static ino_t st_rd_ino;
static int st_rd_mode, st_rd_n;
static ssize_t st_pread(int fd, void *buf, size_t n, off_t at)
{
	struct stat s;
	if (st_rd_mode && !fstat(fd, &s) && s.st_ino == st_rd_ino) {
		if (st_rd_mode == 1) { errno = EIO; return -1; }
		if (st_rd_n++ % 2 == 0) { errno = EINTR; return -1; }
		if (n > 1000) n = 1000;
	}
	return pread(fd, buf, n, at);
}
/* the content of the tar member whose path ends with `tail` (its length in *len), NULL = none */
static const char *st_tar_member(const struct sb *z, const char *tail, size_t *len)
{
	size_t tl = strlen(tail);
	for (size_t o = 0; o + 512 <= z->n; ) {
		const char *h = z->s + o;
		if (!h[0]) break;
		char sz[13]; memcpy(sz, h + 124, 12); sz[12] = 0;
		size_t n = (size_t)strtoull(sz, NULL, 8), nl = strnlen(h, 100);
		if (nl >= tl && !memcmp(h + nl - tl, tail, tl) && o + 512 + n <= z->n) { *len = n; return h + 512; }
		o += 512 + (n + 511) / 512 * 512;
	}
	return NULL;
}
/* island_release() hands back ONLY the island's {0} pin, and gives the start mask */
/* uptime_s() reads the clock /proc/uptime shows: between two readings of the file, and in whole hundredths as the file has it */
static double st_proc_uptime(void) { double u = -1; FILE *f = fopen("/proc/uptime", "re"); if (f) { if (fscanf(f, "%lf", &u) != 1) u = -1; fclose(f); } return u; }
static void st_uptime(void)
{
	int ok = 1, n = 0;
	for (int i = 0; i < 200 && ok; i++, n++) {
		double a = st_proc_uptime(), u = uptime_s(), b = st_proc_uptime();
		ok = a > 0 && a <= u && u <= b && u == (double)(long long)(u * 100 + 0.5) / 100.0;
	}
	st(ok && n == 200, "uptime: the boot clock read directly equals /proc/uptime's reading (between two reads of the file, in hundredths)");
}
static void st_island(void)
{
	cpu_set_t mine, one, cur; CPU_ZERO(&mine);
	if (sched_getaffinity(0, sizeof mine, &mine) || CPU_COUNT(&mine) < 2 || !CPU_ISSET(0, &mine)) {
		st(0, "island: this host lets the selftest use fewer than 2 CPUs or not CPU 0 (BROKEN PROBE: the clause cannot run)");
		return;
	}
	cpu_set_t sv = aff_start; int svok = aff_start_ok; long svn = island_released;
	int c1 = -1; for (int i = 1; i < CPU_SETSIZE && c1 < 0; i++) if (CPU_ISSET(i, &mine)) c1 = i;
	/* (1) pinned to {0} with a wider start mask: released to exactly the start mask, counted */
	aff_start = mine; aff_start_ok = 1; island_released = 0;
	CPU_ZERO(&one); CPU_SET(0, &one); int p1 = !sched_setaffinity(0, sizeof one, &one);
	int r1 = island_release(); CPU_ZERO(&cur); sched_getaffinity(0, sizeof cur, &cur);
	int ok1 = p1 && r1 == 1 && CPU_EQUAL(&cur, &mine) && island_released == 1;
	/* (2) a start mask of {0} alone (the user's): nothing to give back */
	aff_start = one; sched_setaffinity(0, sizeof one, &one);
	int r2 = island_release(); CPU_ZERO(&cur); sched_getaffinity(0, sizeof cur, &cur);
	int ok2 = r2 == 0 && CPU_COUNT(&cur) == 1 && CPU_ISSET(0, &cur) && island_released == 1;
	/* (3) a mask that is not the island's (the user's taskset to another CPU): left alone */
	aff_start = mine; CPU_ZERO(&one); CPU_SET(c1, &one); sched_setaffinity(0, sizeof one, &one);
	int r3 = island_release(); CPU_ZERO(&cur); sched_getaffinity(0, sizeof cur, &cur);
	int ok3 = r3 == 0 && CPU_COUNT(&cur) == 1 && CPU_ISSET(c1, &cur) && island_released == 1;
	/* (4) no saved mask (island_mask_save() never ran): nothing */
	aff_start_ok = 0; CPU_ZERO(&one); CPU_SET(0, &one); sched_setaffinity(0, sizeof one, &one);
	int ok4 = island_release() == 0;
	sched_setaffinity(0, sizeof mine, &mine);
	aff_start = sv; aff_start_ok = svok; island_released = svn;
	st(ok1, "island: a pack pinned to CPU0 by the island gets the mask the daemon had before its first driver call back, counted");
	st(ok2 && ok3 && ok4, "island: a mask the island did not set (a start mask of CPU0 alone, another CPU, no saved mask) is left alone");
}

static void st_pack(void)
{
	char tmpl[] = "/tmp/pon_watch_pack_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "pack: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char tree[600], rd[700], p[800], pk[700];
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(rd, sizeof rd, "%s/20261007T010000Z-0000aaaa", tree); mkdir(rd, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td);
	for (int k = 0; k < 24; k++) { snprintf(p, sizeof p, "%s/%04d.txt", rd, k); st_textfile(p, k % 12 ? 7300 : 60000, (unsigned long)k + 1, "wb"); }
	snprintf(p, sizeof p, "%s/kernel.log", rd); st_textfile(p, 100000, 99, "wb");
	snprintf(p, sizeof p, "%s/CONSENT", rd); st_put(p, PD_INCLUDED "\n");
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status; int spers = O.personal;
	O.dir = tree; O.pack = pk; O.guide = ""; O.status = ""; O.personal = 1; run_dir[0] = 0; pw_daemon = 0;
	free(pk_prev); pk_prev = NULL; npk_prev = 0; pk_off = pk_fails = 0; pk_verify_failed = 0; pk_force_legacy = 0;
	int r1 = pack();
	for (int k = 24; k < 30; k++) { snprintf(p, sizeof p, "%s/%04d.txt", rd, k); st_textfile(p, 7300, (unsigned long)k + 1, "wb"); }
	snprintf(p, sizeof p, "%s/kernel.log", rd); st_textfile(p, 50000, 7, "ab");
	snprintf(p, sizeof p, "%s/0013.txt", rd); unlink(p);     /* 0014's dictionary is gone: it is compressed again */
	int r2 = pack(); long copied = pk_copied_kb, failed = pk_verify_failed;
	struct sb a = st_gunzip(pk);
	pk_force_legacy = 1; int r3 = pack(); pk_force_legacy = 0;
	struct sb b = st_gunzip(pk);
	st(!r1 && !r2 && !r3 && copied > 0 && !failed && a.n > 100000 && st_same_tar(&a, &b),
	   "pack: the second pack copies the unchanged segments, passes its check, and holds the same tar stream as the full gz writer");
	free(a.s); free(b.s);
	int r4 = pack();                                       /* a fresh table (the legacy pack dropped it) */
	snprintf(p, sizeof p, "%s/0030.txt", rd); st_textfile(p, 7300, 31, "wb");
	pk_tamper = st_tamper_tmp; int r5 = pack(); long f1 = pk_verify_failed; int off1 = pk_off; pk_tamper = NULL;
	struct sb c = st_gunzip(pk); pk_force_legacy = 1; pack(); pk_force_legacy = 0; struct sb d = st_gunzip(pk);
	st(!r4 && !r5 && f1 == 1 && !off1 && c.n > 100000 && st_same_tar(&c, &d),
	   "pack: a damaged copy fails the check and is replaced by a full repack — the archive is still the whole tree");
	free(c.s); free(d.s);
	int r7 = pack(); int ok7 = !r7 && !pk_fails;              /* an undamaged pack resets the count of failures in a row */
	pk_tamper = st_tamper_tmp;
	snprintf(p, sizeof p, "%s/0031.txt", rd); st_textfile(p, 7300, 32, "wb"); pack();
	snprintf(p, sizeof p, "%s/0032.txt", rd); st_textfile(p, 7300, 33, "wb"); pack();
	pk_tamper = NULL; int off2 = pk_off; long f2 = pk_verify_failed; int r6 = pack();
	st(ok7 && off2 && f2 == 3 && !r6 && !pk_copied_kb, "pack: two failed checks in a row turn the segmented writer off for the run (full gz packs from then on)");
	/* a file that cannot be read fails the pack — the previous report stays and the reason names the file — whether its segment
	   is compressed afresh or copied from the previous archive; an interrupted or short read is completed, never zero-filled */
	free(pk_prev); pk_prev = NULL; npk_prev = 0; pk_off = pk_fails = 0; pk_verify_failed = 0;
	pk_pread = st_pread; st_rd_mode = 0;
	int r8 = pack(); struct stat s8; int h8 = !stat(pk, &s8); struct sb e8 = st_gunzip(pk);
	snprintf(p, sizeof p, "%s/0040.txt", rd); st_textfile(p, 7300, 41, "wb");      /* a new file: a fresh segment */
	struct stat sf; st_rd_ino = stat(p, &sf) ? 0 : sf.st_ino; st_rd_mode = 1; pk_rd_why[0] = 0;
	int r9 = pack(); struct stat s9; struct sb e9 = st_gunzip(pk);
	int kept9 = h8 && !stat(pk, &s9) && s9.st_ino == s8.st_ino && e9.n == e8.n && !memcmp(e9.s, e8.s, e8.n);
	int why9 = strstr(pk_rd_why, "/0040.txt") && strstr(pk_rd_why, strerror(EIO));
	st(!r8 && r9 == -1 && R.pack_fail && kept9 && why9,
	   "pack: a new file that fails to read fails the pack: the previous report is kept and the reason names the file and the error");
	free(e8.s); free(e9.s);
	st_rd_mode = 0; int r10 = pack(); struct stat s10; int h10 = !stat(pk, &s10); struct sb e10 = st_gunzip(pk);
	snprintf(p, sizeof p, "%s/0005.txt", rd);                 /* unchanged: its segment is copied, then read by the check */
	st_rd_ino = stat(p, &sf) ? 0 : sf.st_ino; st_rd_mode = 1; pk_rd_why[0] = 0;
	int r11 = pack(); struct stat s11; struct sb e11 = st_gunzip(pk);
	int kept11 = h10 && !stat(pk, &s11) && s11.st_ino == s10.st_ino && e11.n == e10.n && !memcmp(e11.s, e10.s, e10.n);
	st(!r10 && r11 == -1 && R.pack_fail && kept11 && strstr(pk_rd_why, "/0005.txt") && strstr(pk_rd_why, strerror(EIO)),
	   "pack: a file whose segment is copied from the previous archive and then fails to read fails the pack: the previous report is kept, the reason said");
	free(e10.s); free(e11.s);
	snprintf(p, sizeof p, "%s/0041.txt", rd); st_textfile(p, 7300, 42, "wb");
	st_rd_ino = stat(p, &sf) ? 0 : sf.st_ino; st_rd_mode = 2; st_rd_n = 0;
	int r12 = pack(); int n12 = st_rd_n; st_rd_mode = 0;
	struct sb e12 = st_gunzip(pk); size_t ml = 0; const char *m12 = st_tar_member(&e12, "/0041.txt", &ml);
	char *f12 = st_slurp(p);
	st(!r12 && n12 > 2 && m12 && f12 && ml == strlen(f12) && !memcmp(m12, f12, ml),
	   "pack: a read interrupted (EINTR) and then short is retried until complete: the member holds the file's bytes");
	free(e12.s); free(f12);
	pk_pread = pread; st_rd_mode = 0;
	free(pk_prev); pk_prev = NULL; npk_prev = 0; pk_off = pk_fails = 0; pk_verify_failed = 0; pk_copied_kb = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}

static const char *st_health_cli(enum kind k, const char *cmd)
{
	(void)k;
	static const char *const r[][2] = { { "ploamsg", "errorcode=0 curr_state=5 previous_state=4" }, { "gtcsg", "errorcode=0 onu_id=15 ds_state=3" },
		{ "gtcrg", "errorcode=0 ranged_delay_enable=1 ranged_delay=198375" }, { "goiesg", "errorcode=0 state_history=\"9 8 4\" meas_power_1490_rssi=469" },
		{ "bosarsg", "errorcode=0 loss_of_signal=0 loss_of_lock=1" }, { "bosatsg", "errorcode=0 tx_enable=1" }, { "psmfsg", "errorcode=0 state_curr=2" },
		{ "lanssg", "errorcode=0 synce_lock_status=7" } };
	for (size_t i = 0; i < NELEM(r); i++) if (!strcmp(cmd, r[i][0])) return r[i][1];
	if (!strcmp(cmd, "gtctcg")) {                      /* a slow verb with many rows, none of which HEALTH reads */
		static char big[4096]; size_t o = 0;
		for (int i = 0; i < 200 && o + 32 < sizeof big; i++) o += (size_t)snprintf(big + o, sizeof big - o, "counter_%d=%d ", i, i);
		return big;
	}
	return NULL;
}
static void st_health(void)
{
	char tmpl[] = "/tmp/pon_watch_health_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "HEALTH: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	struct plan pl = { 0 }; FILE *null = fopen("/dev/null", "w");
	plan_parse(&pl, "core onu ploamsg\ncore onu gtcrg\ncore onu gtcsg\ncore optic goiesg\ncore optic bosarsg\ncore optic bosatsg\n"
	           "core onu psmfsg\ncore onu lanssg\nslow onu gtctcg\n", "selftest-health", null ? null : stderr);
	if (null) fclose(null);
	const char *(*sh)(enum kind, const char *) = cli_hook; cli_hook = st_health_cli;
	int sd = O.dmesg, sl = O.logread, sp = O.proc, se = O.slow_every, spers = O.personal;
	O.dmesg = O.logread = O.proc = 0; O.slow_every = 12; O.personal = 1;
	char s0[700]; snprintf(s0, sizeof s0, "%s/0000.txt", td);
	snapshot(&pl, 0, s0);
	char *x = st_slurp(s0);
	st(x && !strncmp(x, "HEALTH PLOAM=5 prev=4 onu_id=15 ds_state=3 ranged=1/198375 optic_fsm=9 los=0 lol=1 tx_en=1 p1490=469 psm=2 synce=7 dmesg_new= missing=0\n", 136)
	   && strstr(x, "\ngtctcg counter_199=199\n") && nkv == 21 && !strcmp(kv_get("bosarsg", "loss_of_lock"), "1") && !*kv_get("gtctcg", "counter_5"),
	   "HEALTH: built from the rows of its eight verbs; the other rows are written and not kept for lookup (21 rows kept, not 221)");
	free(x); free(pl.e); cli_hook = sh;
	O.dmesg = sd; O.logread = sl; O.proc = sp; O.slow_every = se; O.personal = spers;
	snprintf(s0, sizeof s0, "rm -rf '%s'", td); if (system(s0)) { /* best effort */ }
}

/* the stop within its budget, and the pins / dark baseline under memory trimming */
static void st_stop_budget(void)
{
	/* (1) a SIGTERM: no new child in a tick; a running one is stopped at once; the stop path's children get the budget */
	char why[200]; int to = 0; struct sb o = { 0 };
	char *slp[] = { "/bin/sleep", "30", NULL };
	stop_flag = 1; stop_phase = 0; clock_gettime(CLOCK_MONOTONIC, &stop_t0);
	struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
	int rc = run_capture(slp, &o, 4096, 20000, &to, why, sizeof why, "sleep");
	st(rc == -1 && ms_since(&t0) < 500 && strstr(why, "not run: the logger is stopping"),
	   "stop: after the SIGTERM no child starts in a tick (`not run: the logger is stopping`)");
	stop_flag = 0;
	void (*old_term)(int) = signal(SIGTERM, on_term);
	pid_t me = getpid(), k = fork();
	if (k == 0) { struct timespec ts = { 0, 300000000 }; nanosleep(&ts, NULL); kill(me, SIGTERM); _exit(0); }
	clock_gettime(CLOCK_MONOTONIC, &t0);
	rc = run_capture(slp, &o, 4096, 20000, &to, why, sizeof why, "sleep");
	long took = ms_since(&t0);
	if (k > 0) waitpid(k, NULL, 0);
	signal(SIGTERM, old_term);
	st(rc == -1 && stop_flag && took < 3000 && strstr(why, "was stopped: the logger is stopping"),
	   "stop: a child running when the SIGTERM comes is stopped at once, not at its deadline");
	char tmpl[] = "/tmp/pon_watch_stop_budget_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "stop: cannot create a selftest directory under /tmp (BROKEN PROBE)"); stop_flag = 0; return; }
	char bf[700]; snprintf(bf, sizeof bf, "%s/BUILD.txt", td);
	const char *cmds[2][3] = { { "slow", "echo first; sleep 30", "" }, { "next", "echo second", "" } };
	stop_phase = 1; stop_reserve_ms = 1000;
	clock_gettime(CLOCK_MONOTONIC, &stop_t0); stop_t0.tv_sec -= (STOP_BUDGET_MS - 1800) / 1000;   /* 1.8 s of the budget left */
	int spers = O.personal; O.personal = 1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	build_info_cmds(bf, cmds, 2);
	took = ms_since(&t0);
	O.personal = spers; stop_reserve_ms = 0;
	char *t = st_slurp(bf);
	st(took < 2500 && t && strstr(t, "===== slow =====\nfirst\n# (pon_watch: the command did not finish within ") &&
	   strstr(t, "===== next =====\n# (pon_watch: the command not run: the logger is stopping)\n"),
	   "stop: BUILD.txt at the stop gets what is left of the budget less the pack's share — a slow command is cut, the rest not run (one line each)");
	free(t); unlink(bf);
	stop_flag = 0; stop_phase = 0;
	free(o.s);

	/* (2) memory: the yield level's shortfall never takes a pin or the dark baseline; the floor's takes them, last */
	char rd[480]; snprintf(rd, sizeof rd, "%s/20261022T000000Z-00001111", td); mkdir(rd, 0755);
	static char blk[8192]; memset(blk, 'x', sizeof blk);
	const char *save_dir = O.dir; int save_cap = O.cap_kb, sres = O.mem_yield_kb; char save_run[512];
	snprintf(save_run, sizeof save_run, "%s", run_dir);
	O.dir = td; snprintf(run_dir, sizeof run_dir, "%s", rd); O.cap_kb = 1000000; O.mem_yield_kb = 20000;
	runst_reset(0);
	for (long n = 0; n <= 5; n++) {                               /* tick 0 slow+dark, 1-3 dark, 4 slow+dark, 5 dark: no light yet */
		char f[800]; snprintf(f, sizeof f, "%s/%04ld.txt", rd, n); write_file(f, blk, sizeof blk);
		track((double)n * 5, n, n == 0 || n == 4, "1", "0");
	}
	char pb[800], pp[800]; snprintf(pb, sizeof pb, "%s/BUILD.txt", rd); snprintf(pp, sizeof pp, "%s/PLAN.txt", rd);
	write_file(pb, blk, sizeof blk); write_file(pp, blk, 100);
	struct sb tr = { 0 }; rot_trace = &tr;
	rotate_mem(1000000, 5, 0);
	rot_trace = NULL;
	char p0[800], p4[800], p5[800]; snprintf(p0, sizeof p0, "%s/0000.txt", rd); snprintf(p4, sizeof p4, "%s/0004.txt", rd); snprintf(p5, sizeof p5, "%s/0005.txt", rd);
	struct sb j = { 0 }; status_json(&j, 1);
	st(!access(p0, F_OK) && !access(p4, F_OK) && !access(p5, F_OK) && !access(pb, F_OK) && !access(pp, F_OK) && R.mem_trims == 3 && j.s &&
	   strstr(j.s, "\"baseline_tick\":4,\"baseline_kept\":1,\"baseline_lost\":\"\"") && strstr(j.s, "\"pins\":1,\"pins_present\":1"),
	   "memory: the yield level's shortfall deletes 0001-0003 only — the pin 0000, the dark baseline 0004, BUILD.txt, PLAN.txt and the newest stay; status baseline_kept 1");
	free(j.s); j.s = NULL; free(tr.s); tr.s = NULL; tr.n = tr.cap = 0;
	rot_trace = &tr; rotate_mem(1000000, 5, 1); rot_trace = NULL;
	status_json(&j, 1);
	char want[4000]; snprintf(want, sizeof want, "%s\n%s\n%s\n%s\n", pb, pp, p0, p4);
	st(tr.s && !strcmp(tr.s, want) && !access(p5, F_OK) && j.s &&
	   strstr(j.s, "\"baseline_tick\":4,\"baseline_kept\":0,\"baseline_lost\":\"memory\"") && strstr(j.s, "\"pins\":1,\"pins_present\":0"),
	   "memory: under the floor they go too, last (BUILD.txt, PLAN.txt, then the pin 0000 and the baseline 0004), the newest never; status baseline_kept 0, lost \"memory\"");
	free(j.s); j.s = NULL; free(tr.s); tr.s = NULL; tr.n = tr.cap = 0;
	/* mem_tick: a reading under the yield level but over the floor keeps them; a reading under the floor does not */
	runst_reset(0); mem_reset();
	for (long n = 0; n <= 3; n++) { char f[800]; snprintf(f, sizeof f, "%s/%04ld.txt", rd, n); write_file(f, blk, sizeof blk); track((double)n * 5, n, n == 0, "1", "0"); }
	char mi[800]; snprintf(mi, sizeof mi, "%s/proc", td); mkdir(mi, 0755); snprintf(mi, sizeof mi, "%s/proc/meminfo", td);
	const char *ssr = sys_root; sys_root = td;
	st_put(mi, "MemAvailable:      15000 kB\n"); mem_tick(3);
	int kept0 = !access(p0, F_OK);
	char p1[800]; snprintf(p1, sizeof p1, "%s/0001.txt", rd); int gone1 = access(p1, F_OK) != 0;
	char fl[64]; snprintf(fl, sizeof fl, "MemAvailable:      %d kB\n", MEM_FLOOR_KB - 100); st_put(mi, fl); mem_tick(3);
	int gone0 = access(p0, F_OK) != 0;
	char p3[800]; snprintf(p3, sizeof p3, "%s/0003.txt", rd);
	st(kept0 && gone1 && gone0 && !access(p3, F_OK),
	   "memory: mem_tick with a reading under the yield level keeps the pin; a reading under the floor gives it up (the newest stays)");
	sys_root = ssr; mem_reset();
	O.dir = save_dir; O.cap_kb = save_cap; O.mem_yield_kb = sres; snprintf(run_dir, sizeof run_dir, "%s", save_run); runst_reset(0);
	snprintf(bf, sizeof bf, "rm -rf '%s'", td); if (system(bf)) { /* best effort */ }
}
/* the reactive yield (a reading under the yield level gives the history back at once, at a wait point) and the memory-request
   door (a request answered with what was given back; never a pin, the baseline, BUILD/PLAN, the newest snapshot or the logs) */
static void st_mem_yield(void)
{
	char tmpl[] = "/tmp/pon_watch_mem_yield_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "yield: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char rd[480], yd[480], mi[480], path[800];
	snprintf(rd, sizeof rd, "%s/tree/20261022T000000Z-00002222", td);
	snprintf(path, sizeof path, "%s/tree", td); mkdir(path, 0755); mkdir(rd, 0755);
	snprintf(yd, sizeof yd, "%s/door", td);
	snprintf(mi, sizeof mi, "%s/proc", td); mkdir(mi, 0755); snprintf(mi, sizeof mi, "%s/proc/meminfo", td);
	static char blk[8192]; memset(blk, 'y', sizeof blk);
	const char *save_dir = O.dir, *save_yd = O.yield_dir, *ssr = sys_root; int save_cap = O.cap_kb, sy = O.mem_yield_kb, spd = pw_daemon;
	char save_run[512]; snprintf(save_run, sizeof save_run, "%s", run_dir);
	snprintf(path, sizeof path, "%s/tree", td);
	O.dir = strdup(path); O.yield_dir = yd; O.cap_kb = 1000000; O.mem_yield_kb = 20000; sys_root = td;
	snprintf(run_dir, sizeof run_dir, "%s", rd);
	runst_reset(0); mem_reset();
	for (long n = 0; n <= 7; n++) {                               /* 0 slow+dark (the pin), 1-7 dark; slow at 0 only: base_cand 0 */
		snprintf(path, sizeof path, "%s/%04ld.txt", rd, n); write_file(path, blk, sizeof blk);
		track((double)n * 5, n, n == 0, "1", "0");
	}
	char pb[800], lg[800]; snprintf(pb, sizeof pb, "%s/BUILD.txt", rd); write_file(pb, blk, sizeof blk);
	snprintf(lg, sizeof lg, "%s/syslog.log", rd); write_file(lg, blk, sizeof blk);
	long one = walk(rd, NULL, NULL) / 10;                         /* KiB of one 8 KiB file on this filesystem */
	/* (1) the door: made at start, an earlier logger's answer removed, the request answered */
	mkdir(yd, 0755); snprintf(path, sizeof path, "%s/omcid.ack", yd); st_put(path, "stale\n");
	char foreign[800]; snprintf(foreign, sizeof foreign, "%s/Other.req", yd); st_put(foreign, "pon_watch-yield 1 5 100\n");
	yield_start();
	int stale_gone = access(path, F_OK) != 0;
	st_put(mi, "MemAvailable:      30000 kB\n");
	char rq[800], rqt[800]; snprintf(rq, sizeof rq, "%s/omcid.req", yd); snprintf(rqt, sizeof rqt, "%s/.omcid.req.tmp", yd);
	st_put(rqt, "pon_watch-yield 1 4242 ");                       /* written as the client does: temp, then rename */
	{ char b[64]; snprintf(b, sizeof b, "pon_watch-yield 1 4242 %ld\n", 2 * one); st_put(rqt, b); }
	int ren = !rename(rqt, rq);
	struct pollfd yp = { yield_ifd, POLLIN, 0 };
	int woke = yield_ifd >= 0 && poll(&yp, 1, 2000) == 1;
	pw_daemon = 1; R.tick = 7;
	mem_service(woke);
	char *a = st_slurp(path);
	char want[160]; snprintf(want, sizeof want, "pon_watch-yield 1 4242 %ld %ld 30000\n", 2 * one, 2 * one);
	snprintf(path, sizeof path, "%s/0001.txt", rd); int g1 = access(path, F_OK) != 0;
	snprintf(path, sizeof path, "%s/0002.txt", rd); int g2 = access(path, F_OK) != 0;
	snprintf(path, sizeof path, "%s/0003.txt", rd); int k3 = !access(path, F_OK);
	st(stale_gone && ren && woke && !strcmp(a, want) && access(rq, F_OK) != 0 && g1 && g2 && k3 && !access(foreign, F_OK) &&
	   R.yield_reqs == 1 && R.yield_freed_kb == 2 * one,
	   "yield: a request (temp + rename) wakes the daemon through inotify; the 2 oldest unpinned snapshots go, the answer carries "
	   "the id, asked, freed and MemAvailable; the request is removed; an earlier answer and a foreign name are never read as one");
	free(a);
	snprintf(path, sizeof path, "%s/omcid.ack", yd); unlink(path);
	{ char b[64]; snprintf(b, sizeof b, "pon_watch-yield 1 99 %ld\n", 100 * one); st_put(rqt, b); }
	ren = !rename(rqt, rq); yp.revents = 0; woke = poll(&yp, 1, 2000) == 1;
	mem_service(woke);
	a = st_slurp(path);
	snprintf(want, sizeof want, "pon_watch-yield 1 99 %ld %ld 30000\n", 100 * one, 4 * one);
	int core = !access(pb, F_OK) && !access(lg, F_OK);
	snprintf(path, sizeof path, "%s/0000.txt", rd); core &= !access(path, F_OK);
	snprintf(path, sizeof path, "%s/0007.txt", rd); core &= !access(path, F_OK);
	snprintf(path, sizeof path, "%s/0006.txt", rd); int g6 = access(path, F_OK) != 0;
	st(ren && woke && !strcmp(a, want) && core && g6,
	   "yield: a request larger than the history gets the history (3-6), never the pin, BUILD.txt, the logs or the newest snapshot");
	free(a);
	/* (3) a request that cannot be read: removed, no answer; yielding off: answered with 0 */
	snprintf(path, sizeof path, "%s/omcid.ack", yd); unlink(path);
	st_put(rqt, "pon_watch-yield 2 1 100\n"); ren = !rename(rqt, rq); yp.revents = 0; woke = poll(&yp, 1, 2000) == 1;
	mem_service(woke);
	int bad_ok = ren && woke && access(rq, F_OK) != 0 && access(path, F_OK) != 0;
	snprintf(path, sizeof path, "%s/0008.txt", rd); write_file(path, blk, sizeof blk); track(40, 8, 0, "1", "0"); R.tick = 8;
	O.mem_yield_kb = 0;
	st_put(rqt, "pon_watch-yield 1 7 100\n"); ren = !rename(rqt, rq); yp.revents = 0; woke = poll(&yp, 1, 2000) == 1;
	mem_service(woke);
	snprintf(path, sizeof path, "%s/omcid.ack", yd); a = st_slurp(path);
	snprintf(path, sizeof path, "%s/0007.txt", rd); int k7 = !access(path, F_OK);
	st(bad_ok && ren && woke && !strcmp(a, "pon_watch-yield 1 7 100 0 30000\n") && k7,
	   "yield: an unreadable request is removed unanswered; with --mem-yield-kb 0 a request is answered and nothing is deleted");
	free(a); O.mem_yield_kb = 20000;
	/* (4) REACTIVE: mem_service reads once a second; a reading under the yield level gives the history back at once */
	snprintf(path, sizeof path, "%s/omcid.ack", yd); unlink(path);
	for (long n = 9; n <= 11; n++) { snprintf(path, sizeof path, "%s/%04ld.txt", rd, n); write_file(path, blk, sizeof blk); track((double)n * 5, n, 0, "1", "0"); }
	R.tick = 11; mem_reset();
	st_put(mi, "MemAvailable:      25000 kB\n"); mem_service(0);
	long r0 = R.mem_reads, t0 = R.mem_trims;
	char low[64]; snprintf(low, sizeof low, "MemAvailable:      %ld kB\n", 20000 - one); st_put(mi, low);
	mem_service(0);                                              /* < MEM_POLL_MS since the last reading: not read */
	int not_yet = R.mem_reads == r0 && R.mem_trims == t0;
	mem_t.tv_sec -= 2;                                           /* a second later */
	mem_service(0);
	snprintf(path, sizeof path, "%s/0007.txt", rd); int g7 = access(path, F_OK) != 0;
	snprintf(path, sizeof path, "%s/0008.txt", rd); int k8 = !access(path, F_OK);
	st(not_yet && R.mem_reads == r0 + 1 && R.mem_trims == t0 + 1 && g7 && k8 && R.mem_drop_max_kb == 25000 - (20000 - one),
	   "yield: MemAvailable is read at most once a second at a wait point; a reading 1 file under the yield level deletes 1 file at once");
	/* (5) a fall steeper than the measured step: the level is the floor + that fall */
	mem_t.tv_sec -= 2; mem_prev = 30000 + MEM_FLOOR_KB;          /* the last reading: floor + 30000 */
	snprintf(low, sizeof low, "MemAvailable:      %d kB\n", 20000 + 2 * (int)one); st_put(mi, low);   /* fell 10000 - 2 files: over the yield */
	long t1 = R.mem_trims; mem_service(0);
	snprintf(path, sizeof path, "%s/0008.txt", rd); int g8 = access(path, F_OK) != 0;
	st(R.mem_trims > t1 && g8, "yield: a reading over the yield level after a fall larger than (yield - floor) still gives back (the slope)");
	/* (6) not in a pack (mem_busy), not outside the daemon */
	mem_t.tv_sec -= 2; st_put(mi, "MemAvailable:      1000 kB\n");
	long r2 = R.mem_reads; mem_busy = 1; mem_service(0); mem_busy = 0;
	pw_daemon = 0; mem_service(0); pw_daemon = 1;
	st(R.mem_reads == r2, "yield: no reading and no deletion inside a pack (it walks the tree) or outside the daemon");
	/* (7) a request while the daemon waits for a child (run_capture): answered before the child ends */
	for (long n = 12; n <= 14; n++) { snprintf(path, sizeof path, "%s/%04ld.txt", rd, n); write_file(path, blk, sizeof blk); track((double)n * 5, n, 0, "1", "0"); }
	R.tick = 14; st_put(mi, "MemAvailable:      30000 kB\n"); mem_reset();
	snprintf(path, sizeof path, "%s/omcid.ack", yd); unlink(path);
	pid_t wk = fork();
	if (wk == 0) {                                               /* the requester, 300 ms into the child's 2 s */
		struct timespec ts = { 0, 300000000 }; nanosleep(&ts, NULL);
		FILE *f = fopen(rqt, "w"); if (f) { fputs("pon_watch-yield 1 31 8\n", f); fclose(f); }
		if (rename(rqt, rq)) { /* reported by the clause */ }
		_exit(0);
	}
	char *argv2[] = { "/bin/sh", "-c", "sleep 2", NULL }, why2[200]; int to2 = 0; struct sb o2 = { 0 };
	struct timespec c0; clock_gettime(CLOCK_REALTIME, &c0);
	int rc2 = run_capture(argv2, &o2, 4096, 5000, &to2, why2, sizeof why2, "the child");
	if (wk > 0) waitpid(wk, NULL, 0);
	struct stat ast; long served_at = stat(path, &ast) ? 99999 :               /* ms after the child started: the answer's write */
		(long)(ast.st_mtim.tv_sec - c0.tv_sec) * 1000 + (ast.st_mtim.tv_nsec - c0.tv_nsec) / 1000000;
	a = st_slurp(path);
	st(rc2 == 0 && !strncmp(a, "pon_watch-yield 1 31 8 ", 23) && served_at < 1500,
	   "yield: a request made while the daemon waits for a child is answered before the child ends (run_capture's poll)");
	free(a); free(o2.s);
	/* (8) a re-pack waits while memory is falling, even well over the yield level */
	mem_t.tv_sec -= 2; mem_prev = 45000; st_put(mi, "MemAvailable:      40000 kB\n"); mem_service(0);
	int dip_fall = R.mem_dip;
	mem_t.tv_sec -= 2; st_put(mi, "MemAvailable:      40100 kB\n"); mem_service(0);
	st(dip_fall && !R.mem_dip, "yield: a re-pack waits while MemAvailable falls (5 MB in a second at 40 MB), not once it stops");
	/* (9) an OLT-image capture held (its file exists): the level is the reserve its admission promised, not the yield level */
	for (long n = 15; n <= 17; n++) { snprintf(path, sizeof path, "%s/%04ld.txt", rd, n); write_file(path, blk, sizeof blk); track((double)n * 5, n, 0, "1", "0"); }
	R.tick = 17; mem_reset();
	char cap[600]; snprintf(cap, sizeof cap, "%s/tmp", td); mkdir(cap, 0755); snprintf(cap, sizeof cap, "%s/tmp/olt_fw", td); mkdir(cap, 0755);
	snprintf(cap, sizeof cap, "%s/tmp/olt_fw/olt_image.bin", td);
	char ok_level[64]; snprintf(ok_level, sizeof ok_level, "MemAvailable:      %d kB\n", MEM_RESERVE_KB - (int)one);
	long tr0 = R.mem_trims;
	st_put(mi, ok_level); mem_service(0);                       /* over the yield level, under the reserve: no capture -> kept */
	int k15 = R.mem_trims == tr0;
	st_put(cap, "image");
	mem_t.tv_sec -= 2; mem_prev = -1; mem_service(0);           /* the same reading, a capture held -> one file goes */
	int g15 = R.mem_trims == tr0 + 1, held = mem_held;
	unlink(cap); mem_t.tv_sec -= 2; mem_prev = -1; long tr1 = R.mem_trims; mem_service(0);
	st(k15 && g15 && held && !mem_held && R.mem_trims == tr1,
	   "yield: while an OLT-image capture file exists the logger yields at the reserve (the capture's promise), at the yield level again once it is gone");
	/* (10) a scheduled pack gives way to memory (the old archive stays, the pack owed again); an explicit one does not */
	{
		const char *sp = O.pack, *sg = O.guide; char pk[600], pkt[640]; snprintf(pk, sizeof pk, "%s/report.tgz", td);
		O.pack = pk; O.guide = "";
		st_put(mi, "MemAvailable:      30000 kB\n");
		pk_abortable = 0; int r0 = pack(); struct stat s0; int have0 = !stat(pk, &s0);
		long ab0 = R.pack_aborts; pack_owed = 0;
		st_put(mi, "MemAvailable:      19999 kB\n");                /* 1 kB under the yield level (20,000 here) */
		pk_abortable = 1; int r1 = pack(); pk_abortable = 0; struct stat s1; int same = !stat(pk, &s1) && s1.st_ino == s0.st_ino && s1.st_mtime == s0.st_mtime;
		snprintf(pkt, sizeof pkt, "%s.%d.tmp", pk, (int)getpid());
		int notmp = access(pkt, F_OK) != 0, owed = pack_owed;
		struct timespec ts = { 1, 100000000 }; nanosleep(&ts, NULL);   /* (an archive's mtime is in seconds) */
		int r2 = pack(); struct stat s2; int newer = !stat(pk, &s2) && (s2.st_ino != s0.st_ino || s2.st_mtime != s0.st_mtime);
		st(r0 == 0 && have0 && r1 == -1 && R.pack_aborts == ab0 + 1 && owed && same && notmp && r2 == 0 && newer,
		   "yield: a scheduled pack gives way when memory is under the yield level (the old archive kept, no temporary left, the "
		   "pack owed again); an explicit pack (SIGUSR1) is made");
		pack_owed = 0; O.pack = sp; O.guide = sg;
	}
	if (yield_ifd >= 0) close(yield_ifd);
	yield_ifd = -1; yield_flag = 0; pw_daemon = spd; mem_reset();
	O.dir = save_dir; O.yield_dir = save_yd; O.cap_kb = save_cap; O.mem_yield_kb = sy; sys_root = ssr;
	snprintf(run_dir, sizeof run_dir, "%s", save_run); runst_reset(0);
	snprintf(path, sizeof path, "rm -rf '%s'", td); if (system(path)) { /* best effort */ }
}
/* a stopping logger still reads memory (the stop path's wait points), and the tree it leaves holds the unit at the reserve —
   before the last pack when a reading is already under the yield level, after it otherwise (the report keeps what it can) */
static int st_tar_has(const struct sb *z, const char *tail)   /* 1 = a member path in the tar stream ends with `tail` */
{
	size_t tl = strlen(tail);
	for (size_t o = 0; o + 512 <= z->n; ) {
		const char *h = z->s + o;
		if (!h[0]) break;
		size_t nl = strnlen(h, 100);
		if (nl >= tl && !memcmp(h + nl - tl, tail, tl)) return 1;
		char sz[13]; memcpy(sz, h + 124, 12); sz[12] = 0;
		size_t n = (size_t)strtoull(sz, NULL, 8);
		o += 512 + (n + 511) / 512 * 512;
	}
	return 0;
}
static void st_stop_reserve(void)
{
	char tmpl[] = "/tmp/pon_watch_stop_reserve_selftest.XXXXXX";
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "stop: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	char tree[400], er[480], rd[480], mi[480], path[800], pk[600];
	snprintf(tree, sizeof tree, "%s/tree", td); mkdir(tree, 0755);
	snprintf(er, sizeof er, "%s/20261001T000000Z-0000aaaa", tree); mkdir(er, 0755);       /* an earlier run: the history */
	snprintf(rd, sizeof rd, "%s/20261022T000000Z-00003333", tree); mkdir(rd, 0755);       /* this run */
	snprintf(mi, sizeof mi, "%s/proc", td); mkdir(mi, 0755); snprintf(mi, sizeof mi, "%s/proc/meminfo", td);
	snprintf(pk, sizeof pk, "%s/report.tgz", td);
	static char blk[8192]; memset(blk, 'z', sizeof blk);
	const char *save_dir = O.dir, *ssr = sys_root, *sp = O.pack, *sg = O.guide, *sst = O.status;
	int save_cap = O.cap_kb, sy = O.mem_yield_kb, spd = pw_daemon, sbd = build_done;
	char save_run[512]; snprintf(save_run, sizeof save_run, "%s", run_dir);
	O.dir = strdup(tree); O.cap_kb = 1000000; O.mem_yield_kb = 20000; sys_root = td; O.pack = pk; O.guide = ""; O.status = "";
	snprintf(run_dir, sizeof run_dir, "%s", rd);
	runst_reset(0); mem_reset();
	snprintf(path, sizeof path, "%s/CONSENT", er); st_put(path, "personal data: masked (no consent)\n");
	for (int n = 0; n <= 5; n++) { snprintf(path, sizeof path, "%s/%04d.txt", er, n); write_file(path, blk, sizeof blk); }
	consent_mark(rd);
	for (long n = 0; n <= 4; n++) {                               /* 0 slow + dark (the pin), 1-4 dark; 4 = the newest */
		snprintf(path, sizeof path, "%s/%04ld.txt", rd, n); write_file(path, blk, sizeof blk);
		track((double)n * 5, n, n == 0, "1", "0");
	}
	R.tick = 4;
	char pb[800], pp[800]; snprintf(pb, sizeof pb, "%s/BUILD.txt", rd); write_file(pb, blk, sizeof blk);
	snprintf(pp, sizeof pp, "%s/PLAN.txt", rd); write_file(pp, blk, sizeof blk);
	long one = walk(rd, NULL, NULL) / 7;                          /* KiB of one 8 KiB file on this filesystem */
#define ST_GONE(dir, f) (snprintf(path, sizeof path, "%s/%s", dir, f), access(path, F_OK) != 0)
	int core0 = !ST_GONE(rd, "0000.txt") && !ST_GONE(rd, "0004.txt") && !access(pb, F_OK) && !access(pp, F_OK);
	/* (1) the rest of a tick a SIGTERM cut: no reading; the stop path: read, and the shortfall goes */
	pw_daemon = 1;
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %ld kB\n", 20000 - one); st_put(mi, b); }
	stop_flag = 1; stop_phase = 0;
	long r0 = R.mem_reads; mem_service(0); int cut_quiet = R.mem_reads == r0 && !ST_GONE(er, "0000.txt");
	stop_phase = 1; mem_service(0);
	int read_stop = R.mem_reads == r0 + 1 && ST_GONE(er, "0000.txt") && !ST_GONE(er, "0001.txt");
	stop_flag = 0; stop_phase = 0;
	st(cut_quiet && read_stop, "stop: the rest of a tick a SIGTERM cut reads no memory; the stop path does, and a reading 1 file under "
	   "the yield level deletes 1 file (the earliest run's oldest)");
	/* (2) mem_leave: a reading over the yield level but under the reserve gives back to the RESERVE; never the pin, BUILD/PLAN or the
	   newest; nothing at or over the reserve, nothing with --mem-yield-kb 0 */
	mem_reset();
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %ld kB\n", (long)MEM_RESERVE_KB - 2 * one); st_put(mi, b); }
	long f2 = mem_leave();
	int two = f2 == 2 * one && ST_GONE(er, "0001.txt") && ST_GONE(er, "0002.txt") && !ST_GONE(er, "0003.txt") && !mem_leaving;
	mem_reset();
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %d kB\n", MEM_RESERVE_KB); st_put(mi, b); }
	long f3 = mem_leave();
	O.mem_yield_kb = 0;
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %d kB\n", MEM_FLOOR_KB + 1); st_put(mi, b); }
	long f4 = mem_leave();
	O.mem_yield_kb = 20000;
	st(two && f3 == 0 && f4 == 0 && !ST_GONE(er, "0003.txt"),
	   "stop: leaving, a reading over the yield level but 2 files under the reserve deletes 2 files; at the reserve nothing; with "
	   "--mem-yield-kb 0 nothing");
	/* (3) the last word at a reading over the yield level, under the reserve: the pack FIRST (the report has the history), then the
	   tree goes to the reserve */
	mem_reset(); build_done = 1;
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %ld kB\n", (long)MEM_RESERVE_KB - 2 * one); st_put(mi, b); }
	stop_last_word(); stop_phase = 0;
	struct sb z = st_gunzip(pk);
	int in3 = z.s && st_tar_has(&z, "0000aaaa/0003.txt") && st_tar_has(&z, "0000aaaa/0004.txt");
	free(z.s);
	st(in3 && ST_GONE(er, "0003.txt") && ST_GONE(er, "0004.txt") && !ST_GONE(er, "0005.txt"),
	   "stop: at a reading over the yield level the last pack is made first (it holds 0003 and 0004), then the 2 files under the "
	   "reserve are deleted from the tree");
	for (int n = 10; n <= 12; n++) { snprintf(path, sizeof path, "%s/%04d.txt", er, n); write_file(path, blk, sizeof blk); }
	mem_reset(); unlink(pk);
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %ld kB\n", 20000 - one); st_put(mi, b); }
	stop_last_word(); stop_phase = 0;
	z = st_gunzip(pk);
	int out4 = z.s && !st_tar_has(&z, "0000aaaa/0010.txt") && !st_tar_has(&z, "0000aaaa/0005.txt") &&
	           st_tar_has(&z, "00003333/0000.txt") && st_tar_has(&z, "00003333/0004.txt") && st_tar_has(&z, "00003333/BUILD.txt");
	free(z.s);
	int core4 = !ST_GONE(rd, "0000.txt") && !ST_GONE(rd, "0004.txt") && !access(pb, F_OK) && !access(pp, F_OK);
	st(core0 && out4 && core4 && ST_GONE(er, "0010.txt") && ST_GONE(rd, "0001.txt"),
	   "stop: at a reading under the yield level the tree goes to the reserve before the last pack (the report lacks what was "
	   "deleted); the pin 0000, the newest, BUILD.txt and PLAN.txt stay, in the tree and in the report");
	/* (5) the last pack gives way (here: a memory request waits) — the tree goes to the reserve, then what is left is packed whole */
	mkdir(er, 0755); snprintf(path, sizeof path, "%s/CONSENT", er); st_put(path, "personal data: masked (no consent)\n");
	for (int n = 20; n <= 22; n++) { snprintf(path, sizeof path, "%s/%04d.txt", er, n); write_file(path, blk, sizeof blk); }
	mem_reset();
	{ char b[64]; snprintf(b, sizeof b, "MemAvailable:      %ld kB\n", (long)MEM_RESERVE_KB - 2 * one); st_put(mi, b); }
	const char *syd = O.yield_dir; char ydir[540]; snprintf(ydir, sizeof ydir, "%s/door", td); O.yield_dir = ydir;
	int sifd = yield_ifd; yield_ifd = -1; yield_flag = 1;          /* a request waits (no inotify: the flag is the request) */
	long ab5 = R.pack_aborts;
	stop_last_word(); stop_phase = 0;
	yield_flag = 0; yield_ifd = sifd; O.yield_dir = syd;
	z = st_gunzip(pk);
	int gave = R.pack_aborts == ab5 + 1 && z.s && !st_tar_has(&z, "0000aaaa/0020.txt") && !st_tar_has(&z, "0000aaaa/0021.txt") &&
	           st_tar_has(&z, "0000aaaa/0022.txt") && st_tar_has(&z, "00003333/0000.txt") && pk_abortable == 0;
	free(z.s);
	st(gave, "stop: the last pack gives way like a scheduled one (a request waits): the tree goes to the reserve (0020, 0021), "
	   "then what is left is packed to its end (0022 and the pin in the report)");
#undef ST_GONE
	pw_daemon = spd; build_done = sbd; mem_reset();
	O.dir = save_dir; O.cap_kb = save_cap; O.mem_yield_kb = sy; sys_root = ssr; O.pack = sp; O.guide = sg; O.status = sst;
	snprintf(run_dir, sizeof run_dir, "%s", save_run); runst_reset(0);
	snprintf(path, sizeof path, "rm -rf '%s'", td); if (system(path)) { /* best effort */ }
}
static void st_lines(struct sb *b, const char *const *l) { for (; *l; l++) { sb_puts(b, *l); sb_puts(b, "\n"); } }
static void st_resets(void)
{
	char tmpl[] = "/tmp/pon_watch_resets_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "mib resets: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status; int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	static const char *const A = "20261027T100000Z-0000cccc";
	snprintf(p, sizeof p, "%s/%s", tree, A); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/%s/CONSENT", tree, A); st_put(p, PD_MASKED "\n");
	snprintf(p, sizeof p, "%s/%s/0000.txt", tree, A); st_put(p, "HEALTH PLOAM=5\n");
	static const char *const L[] = {
		"# pon_watch tick=0 uptime=90.0",
		"===== omci-trace: x --mask --last 1023 (the service structure) =====",
		"# omci_trace: 30 record(s) shown, 1000 written since the ring was created (it holds the last 1966), 0 skipped",
		"#100 t=98s down OLT>ONU tci=0x000f Get request class 256 (ONU-G) inst 0x0000 mask 0x8000",
		"#101 t=98s up ONU>OLT tci=0x000f Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x8000",
		"#102 t=99s down OLT>ONU tci=0x0010 Get request class 350 inst 0x0000 mask 0x0200",
		"#103 t=99s up ONU>OLT tci=0x0010 Get response class 350 inst 0x0000 result 4 (unknown ME) mask 0x0000",
		"#104 t=99s down OLT>ONU tci=0x0011 Get request class 256 (ONU-G) inst 0x0000 mask 0x8000",
		"#105 t=99s up ONU>OLT tci=0x0011 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x8000",
		"      attr 1 Vendor id = \"HWTC\"",
		"#106 t=100s down OLT>ONU tci=0x0012 Get request class 257 (ONU2-G) inst 0x0000 mask 0x4000",
		"#107 t=100s up ONU>OLT tci=0x0012 Get response class 257 (ONU2-G) inst 0x0000 result 0 (success) mask 0x4000",
		"#108 t=100s down OLT>ONU tci=0x0013 MIB reset request class 2 (ONU data) inst 0x0000",
		"#109 t=100s up ONU>OLT tci=0x0013 MIB reset response class 2 (ONU data) inst 0x0000 result 0 (success)",
		"#110 t=100s down OLT>ONU tci=0x0014 MIB reset request class 2 (ONU data) inst 0x0000",
		"#111 t=101s down OLT>ONU tci=0x0015 MIB upload request class 2 (ONU data) inst 0x0000",
		"#112 t=150s down OLT>ONU tci=0x0020 Get request class 350 inst 0x0000 mask 0x0200",
		"#113 t=150s up ONU>OLT tci=0x0020 Get response class 350 inst 0x0000 result 4 (unknown ME) mask 0x0000",
		"#114 t=150s down OLT>ONU tci=0x0021 Get request class 257 (ONU2-G) inst 0x0000 mask 0x4000",
		"#115 t=150s up ONU>OLT tci=0x0021 Get response class 257 (ONU2-G) inst 0x0000 result 0 (success) mask 0x4000",
		"#116 t=151s down OLT>ONU tci=0x0022 MIB reset request class 2 (ONU data) inst 0x0000",
		"# pon_watch tick=12 uptime=210.0",
		"#117 t=200s down OLT>ONU tci=0x0030 Get request class 351 inst 0x0000 mask 0x0008",
		"#118 t=200s up ONU>OLT tci=0x0030 Get response class 351 inst 0x0000 result 0 (success) mask 0x0000",
		"#119 t=200s down OLT>ONU tci=0x0030 Get request class 351 inst 0x0000 mask 0x0008",
		"#120 t=200s up ONU>OLT tci=0x0030 Get response class 351 inst 0x0000 result 0 (success) mask 0x0000",
		"#121 t=200s down OLT>ONU tci=0x0031 Get request class 257 (ONU2-G) inst 0x0000 mask 0x4000",
		"#122 t=200s up ONU>OLT tci=0x0031 Get response class 257 (ONU2-G) inst 0x0000 result 0 (success) mask 0x4000",
		"#123 t=201s down OLT>ONU tci=0x0032 MIB reset request class 2 (ONU data) inst 0x0000",
		"#124 t=300s down OLT>ONU tci=0x0040 Get request class 350 inst 0x0000 mask 0x0200",
		"#125 t=300s up ONU>OLT tci=0x0040 Get response class 350 inst 0x0000 result 4 (unknown ME) mask 0x0000",
		"#126 t=340s down OLT>ONU tci=0x0041 Get all alarms request class 2 (ONU data) inst 0x0000",
		"# pon_watch tick=24 uptime=345.0",
		"# omci_trace: 3 record(s) shown, 1010 written since the ring was created (it holds the last 1966), 0 skipped",
		"#126 t=340s down OLT>ONU tci=0x0041 Get all alarms request class 2 (ONU data) inst 0x0000",
		"#127 t=341s down OLT>ONU tci=0x0042 MIB reset request class 2 (ONU data) inst 0x0000",
		"#127 t=341s down OLT>ONU tci=0x0042 MIB reset request class 2 (ONU data) inst 0x0000",
		"# pon_watch tick=36 uptime=410.0",
		"# omci_trace: 3 record(s) shown, 3 written since the ring was created (it holds the last 1966), 0 skipped",
		"#1 t=400s down OLT>ONU tci=0x0050 Get request class 7 (Software image) inst 0x0001 mask 0xf000",
		"#2 t=400s up ONU>OLT tci=0x0050 Get response class 7 (Software image) inst 0x0001 result 0 (success) mask 0xf000",
		"#3 t=401s down OLT>ONU tci=0x0051 MIB reset request class 2 (ONU data) inst 0x0000",
		NULL };
	struct sb log = { 0 }; st_lines(&log, L);
	snprintf(p, sizeof p, "%s/%s/omci_trace.log", tree, A); write_file(p, log.s, log.n); free(log.s);
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; O.personal = 0; pw_daemon = 0; run_dir[0] = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n = -1; size_t il = 0;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	const char *it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	char *ix = it ? strndup(it, il) : strdup(""), want[400];
	const char *blk = strstr(ix, "## mib resets");
	if (!blk) blk = "";
	snprintf(want, sizeof want, "run pon_watch/%s records=31 seq=100-3 t=98-401s rings=2 restarts=5 reset_messages=6 newest_restart=#3 t=401s\n", A);
	st(strstr(blk, want) != NULL,
	   "mib resets: one line per run — records counted once (an overlapping read), its window, a re-created ring, 5 restarts of 6 reset messages (a reset sent twice in a row is ONE restart)");
	st(strstr(blk, "what made it restart: assist.json's omci.reset_loop finding") && !strstr(blk, "\n  before") &&
	   !strstr(blk, "\n  trigger"),
	   "mib resets: the block counts restarts and attributes none — its header points to the assistant's omci.reset_loop finding (one rule, one place)");
	free(ix); free(z.s);
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_svcmap(void)
{
	char tmpl[] = "/tmp/pon_watch_svcmap_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], sch[600], ng[600], doc[700];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "service map: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema, *sng = omng_dir;
	int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(ng, sizeof ng, "%s/omci-ng", td); mkdir(ng, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261029T100000Z-0000eeee", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261029T100000Z-0000eeee/0000.txt", tree); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\"}, \"bare\": [\"service_map\"], \"tools\": {\"service_map\": {"
	            " \"tool\": \"str|diagnostic\", \"v\": \"int|diagnostic\", \"services\": [\"list\", {\"id\": \"str|diagnostic\","
	            " \"gems\": [\"list\", \"int|diagnostic\", null], \"delivered\": \"str|diagnostic\"}, null]}}}\n");
	snprintf(doc, sizeof doc, "%s/service_map.json", ng);
	st_put(doc, "{\"tool\":\"service_map\",\"v\":1,\"services\":[{\"id\":\"bp:0x1103\",\"gems\":[316,319],\"delivered\":\"yes\"}],"
	            "\"zz_unknown\":\"ZZSMUNKNOWN\"}\n");
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = ""; strip_schema = sch; omng_dir = ng;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, il = 0; const char *at, *it;
	char *first = NULL;
	for (int pers = 0; pers < 2; pers++) {
		O.personal = pers; n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, SVCMAP_NAME, &al) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *a = at ? strndup(at, al) : strdup(""), *ix = it ? strndup(it, il) : strdup("");
		st(strstr(a, "\"bp:0x1103\"") && strstr(a, "[316,319]") && strstr(a, "\"delivered\":\"yes\"") && !strstr(a, "ZZSMUNKNOWN")
		   && strstr(ix, "\nservice_map=service_map.json bytes="),
		   pers ? "service map: consent ON — service_map.json at the archive root, the stripper's output (tool service_map); INDEX.txt says so"
		        : "service map: consent OFF — service_map.json at the archive root, whole (every field diagnostic), an unknown key dropped");
		if (!pers) first = strdup(a);
		else st(first && !strcmp(first, a), "service map: the same document in both consent modes (it holds no personal value)");
		free(a); free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	free(first);
	O.personal = 0;
	unlink(doc); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, SVCMAP_NAME, &al) && strstr(ix, "\nservice_map=not collected: omcid has not written "),
	     "service map: no file = no member and one INDEX.txt line saying why; the pack still succeeds");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	as_path = sas; strip_schema = ssch; omng_dir = sng; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}

static void st_agentdoc(void)
{
	char tmpl[] = "/tmp/pon_watch_agent_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], sch[600], ng[600], doc[700];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "agent: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema, *sng = omng_dir;
	int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(ng, sizeof ng, "%s/omci-ng", td); mkdir(ng, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261030T100000Z-0000abab", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261030T100000Z-0000abab/0000.txt", tree); st_put(p, "HEALTH PLOAM=1\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {\"agent\": {"
	            " \"history\": [\"list\", {\"id\": \"str|diagnostic\", \"by_close\": \"str?|diagnostic\", \"verdict\": \"str?|diagnostic\","
	            " \"old\": \"str?|personal\", \"new\": \"str?|personal\"}, null]}}}\n");
	snprintf(doc, sizeof doc, "%s/agent.json", ng);
	st_put(doc, "{\"schema\":\"omci-ng/1\",\"tool\":\"agent\",\"agent\":{\"history\":[{\"id\":\"E1\",\"by_close\":\"timer\","
	            "\"verdict\":\"undecided\",\"old\":\"ZZAGOLD\",\"new\":\"ZZAGNEW\"}],\"zz_unknown\":\"ZZAGUNKNOWN\"}}\n");
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = ""; strip_schema = sch; omng_dir = ng;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, il = 0; const char *at, *it;
	for (int pers = 0; pers < 2; pers++) {
		O.personal = pers; n = -1; R.pack_agent = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, AGENT_NAME, &al) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *a = at ? strndup(at, al) : strdup(""), *ix = it ? strndup(it, il) : strdup("");
		int base = strstr(a, "\"id\":\"E1\"") && strstr(a, "\"by_close\":\"timer\"") && strstr(a, "\"verdict\":\"undecided\"") &&
		           !strstr(a, "ZZAGUNKNOWN") && strstr(ix, "\nagent=agent.json bytes=") && R.pack_agent == 1;
		if (!pers)
			st(base && !strstr(a, "ZZAGOLD") && !strstr(a, "ZZAGNEW"),
			   "agent: consent OFF — agent.json at the archive root whatever the slow tier (who closed each experiment, its verdict), "
			   "no old / new value (personal), an unknown key dropped; INDEX.txt says so; status pack_agent 1");
		else
			st(base && strstr(a, "ZZAGOLD") && strstr(a, "ZZAGNEW"),
			   "agent: consent ON — agent.json at the archive root with each change's old and new value; status pack_agent 1");
		free(a); free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	O.personal = 0;
	unlink(doc); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, AGENT_NAME, &al) && strstr(ix, "\nagent=not collected: no ") && R.pack_agent == 0,
	     "agent: no agent.json = no member, one INDEX.txt line saying why, status pack_agent 0; the pack still succeeds");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	R.pack_agent = -1;
	as_path = sas; strip_schema = ssch; omng_dir = sng; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}

static void st_drops(void)
{
	char tmpl[] = "/tmp/pon_watch_drops_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], sch[600], ng[600], doc[700];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "drops: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema, *sng = omng_dir;
	int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(ng, sizeof ng, "%s/omci-ng", td); mkdir(ng, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261104T100000Z-0000cdcd", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261104T100000Z-0000cdcd/0000.txt", tree); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {\"drops\": {"
	            " \"recorded\": \"int|diagnostic\", \"records\": [\"list\", {\"id\": \"int|diagnostic\", \"trigger\": \"str|diagnostic\","
	            " \"wall\": \"str?|diagnostic\", \"ploam\": [\"list\", {\"name\": \"str|diagnostic\", \"info\": \"str|diagnostic\","
	            " \"maker\": \"str?|diagnostic\"}, null]}, null]}}}\n");
	snprintf(doc, sizeof doc, "%s/drops.json", ng);
	st_put(doc, "{\"schema\":\"omci-ng/1\",\"tool\":\"drops\",\"drops\":{\"recorded\":1,\"records\":[{\"id\":1,\"trigger\":\"o5_exit\","
	            "\"wall\":\"2026-11-03T13:28:47.452Z\",\"ploam\":[{\"name\":\"Deactivate_ONU-ID\",\"info\":\"\",\"maker\":null},"
	            "{\"name\":\"Assign_ONU-ID\",\"info\":\"assign=14 target=other\",\"maker\":\"ZTEG\"}]}],\"zz_unknown\":\"ZZDRUNKNOWN\"}}\n");
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = ""; strip_schema = sch; omng_dir = ng;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, il = 0; const char *at, *it;
	for (int pers = 0; pers < 2; pers++) {
		O.personal = pers; n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, DROPS_NAME, &al) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *a = at ? strndup(at, al) : strdup(""), *ix = it ? strndup(it, il) : strdup("");
		st(strstr(a, "\"trigger\":\"o5_exit\"") && strstr(a, "\"wall\":\"2026-11-03T13:28:47.452Z\"") &&
		   strstr(a, "\"name\":\"Deactivate_ONU-ID\"") && strstr(a, "\"info\":\"assign=14 target=other\",\"maker\":\"ZTEG\"") &&
		   !strstr(a, "ZZDRUNKNOWN") && strstr(ix, "\ndrops=drops.json bytes=") && strstr(ix, " recorded=1 "),
		   pers ? "drops: consent ON — drops.json at the archive root, whole; INDEX.txt says so"
		        : "drops: consent OFF — drops.json at the archive root whatever the slow tier, whole (the cause, target, maker code, "
		          "wall time), an unknown key dropped; INDEX.txt says so");
		free(a); free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	O.personal = 0;
	unlink(doc); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, DROPS_NAME, &al) && strstr(ix, "\ndrops=not collected: no "),
	     "drops: no drops.json = no member, one INDEX.txt line saying why; the pack still succeeds");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	as_path = sas; strip_schema = ssch; omng_dir = sng; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}

static void fh_reset(void) { free(fh_cache.s); memset(&fh_cache, 0, sizeof fh_cache); fh_cache_mode = -1; fh_note[0] = 0; }
static void st_flash(void)
{
	char tmpl[] = "/tmp/pon_watch_flash_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], sch[600], fake[600], argl[600];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "flash: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema, *sng = omng_dir, *sfh = fh_path;
	int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261105T100000Z-0000fefe", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261105T100000Z-0000fefe/0000.txt", tree); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {\"flash_health\": {"
	            " \"version\": \"int|diagnostic\", \"supported\": \"bool|diagnostic\", \"part\": \"str?|diagnostic\", \"jedec\": \"str?|diagnostic\","
	            " \"sysfs_part\": \"str?|diagnostic\", \"unique_id\": \"str?|personal\", \"unique_id_bits\": \"int?|diagnostic\"}}}\n");
	snprintf(fake, sizeof fake, "%s/omng", td); snprintf(argl, sizeof argl, "%s/argv.log", td);
	char sh[1400]; snprintf(sh, sizeof sh, "#!/bin/sh\necho \"$*\" >> '%s'\n"
	         "echo '{\"schema\":\"omci-ng/1\",\"tool\":\"flash_health\",\"flash_health\":{\"version\":1,\"supported\":false,\"part\":\"w25q128\","
	         "\"jedec\":\"ef4018\",\"sysfs_part\":\"w25q128\",\"unique_id\":\"0123456789abcdef\",\"unique_id_bits\":64,\"zz_unknown\":\"ZZFHUNKNOWN\"}}'\n"
	         "exit 1\n", argl);
	st_put(fake, sh); chmod(fake, 0755);
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = ""; strip_schema = sch; omng_dir = ""; fh_path = fake; fh_reset();
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, il = 0; const char *at, *it;
	long r0 = fh_runs;
	char first[2][400] = { "", "" };
	for (int pass = 0; pass < 3; pass++) {                    /* consent OFF, OFF again (the cache), ON */
		int pers = pass == 2;
		O.personal = pers; n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, FLASH_NAME, &al) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *a = at ? strndup(at, al) : strdup(""), *ix = it ? strndup(it, il) : strdup("");
		int base = strstr(a, "\"part\":\"w25q128\"") && strstr(a, "\"jedec\":\"ef4018\"") && !strstr(a, "ZZFHUNKNOWN")
		           && strstr(ix, "\nflash=flash_health.json bytes=") && strstr(ix, " part=w25q128 jedec=ef4018 sysfs_part=w25q128 ecc_supported=false ");
		if (pass < 2) snprintf(first[pass], sizeof first[pass], "%s", a);
		if (pass == 0)
			st(base && !strstr(a, "0123456789abcdef") && strstr(ix, "unique ID stripped, no consent"),
			   "flash: consent OFF — flash_health.json at the archive root (part, JEDEC ID; exit 1 of a part without ECC still collected), "
			   "the part's unique ID and an unknown key dropped; INDEX.txt names the part");
		else if (pass == 1)
			st(base && fh_runs - r0 == 1 && !strcmp(first[0], first[1]),
			   "flash: read once per run — a second pack reuses the first document (omng flash_health ran once)");
		else
			st(base && strstr(a, "\"unique_id\":\"0123456789abcdef\"") && fh_runs - r0 == 2,
			   "flash: consent ON — the part's unique ID kept (personal, the stripper's --keep-personal), still no unknown key");
		free(a); free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	struct sb args = { 0 }; sb_file(&args, argl);
	st(args.s && !strcmp(args.s, "flash_health --json --scan none\nflash_health --json --scan none\n"),
	   "flash: run as `omng flash_health --json --scan none` (the registers only, no ECC scan), once per consent mode");
	free(args.s);
	O.personal = 0; fh_reset(); fh_path = "/nonexistent-selftest/omng"; n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, FLASH_NAME, &al) && strstr(ix, "\nflash=not collected: omng is not installed"),
	     "flash: no omng = no flash_health.json, one INDEX.txt line saying why; the pack still succeeds");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	{ struct sb o = { 0 }; fh_reset(); fh_path = fake; stop_flag = 1; long r1 = fh_runs; int rc = flash_doc(&o); stop_flag = 0;
	  st(rc && fh_runs == r1 && strstr(fh_note, "the logger is stopping"), "flash: not started on the stop path (the pack's budget is the stop's)");
	  free(o.s); }
	fh_reset();
	as_path = sas; strip_schema = ssch; omng_dir = sng; fh_path = sfh; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_model(void)
{
	char tmpl[] = "/tmp/pon_watch_model_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], sch[600], fake[600], argl[600], mode[600];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "model: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema, *sng = omng_dir, *smr = mr_path;
	int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261203T100000Z-0000abab", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261203T100000Z-0000abab/0000.txt", tree); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\"}, \"bare\": [\"model_report\"], \"tools\": {\"model_report\": {"
	            " \"ok\": \"bool|diagnostic\", \"code\": \"str|diagnostic\", \"v\": \"int|diagnostic\", \"report\": \"str|diagnostic\","
	            " \"model\": {\"device\": \"str?|diagnostic\"}, \"fidelity\": {\"__nullable__\": true, \"g\": \"int|diagnostic\","
	            " \"ua\": [\"list\", \"str|diagnostic\", null], \"asked_unknown\": [\"list\", {\"attr\": \"str|diagnostic\", \"reads\": \"int|diagnostic\"}, null]},"
	            " \"olt\": {\"__optional__\": true, \"vendor\": \"str?|diagnostic\", \"version\": \"str?|personal\", \"equipment_id\": \"str?|personal\"},"
	            " \"requests\": [\"list\", {\"class\": \"int|diagnostic\", \"action\": \"str|diagnostic\", \"n\": \"int|diagnostic\"}, null, \"nullable\"]}}}\n");
	snprintf(fake, sizeof fake, "%s/omng", td); snprintf(argl, sizeof argl, "%s/argv.log", td); snprintf(mode, sizeof mode, "%s/mode", td);
	/* (mode "leak": the program prints the two personal members whatever it was asked — the stripper must still drop them) */
	char sh[2000]; snprintf(sh, sizeof sh, "#!/bin/sh\necho \"$*\" >> '%s'\nP=''\ncase \"$* $(cat '%s')\" in *--personal*|*leak*) "
	         "P=',\"version\":\"ZZMRVER1\",\"equipment_id\":\"ZZMREQ1\"' ;; esac\ncase \"$(cat '%s')\" in\n"
	         "fail) echo '{\"ok\":false,\"code\":\"usage\",\"error\":\"x\",\"rc\":2}'; exit 2 ;;\n"
	         "*) echo '{\"ok\":true,\"code\":\"model_report\",\"v\":1,\"report\":\"model_works\",\"model\":{\"device\":\"synth_sfu\"},"
	         "\"fidelity\":{\"g\":2,\"ua\":[\"263.5\",\"11.8\"],\"asked_unknown\":[{\"attr\":\"263.5\",\"reads\":3}]},\"olt\":{\"vendor\":\"HWTC\"'\"$P\"'},"
	         "\"requests\":[{\"class\":256,\"action\":\"get\",\"n\":5}],\"zz_unknown\":\"ZZMRUNKNOWN\"}' ;;\nesac\n", argl, mode, mode);
	st_put(fake, sh); chmod(fake, 0755); st_put(mode, "ok\n");
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = ""; strip_schema = sch; omng_dir = ""; mr_path = fake;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, il = 0; const char *at, *it;
	char *sect[2] = { NULL, NULL };
	for (int pers = 0; pers < 2; pers++) {
		O.personal = pers; n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, MODEL_NAME, &al) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *ix = it ? strndup(it, il) : strdup("");
		sect[pers] = at ? strndup(at, al) : strdup("");
		st(strstr(sect[pers], "\"asked_unknown\":[{\"attr\":\"263.5\",\"reads\":3}]") && strstr(sect[pers], "\"requests\":[{\"class\":256,\"action\":\"get\",\"n\":5}]")
		   && strstr(sect[pers], "\"vendor\":\"HWTC\"") && !strstr(sect[pers], "ZZMRUNKNOWN") && strstr(ix, "\nmodel=model.json bytes=")
		   && strstr(ix, pers ? "the OLT's version and equipment id KEPT (user consent)" : "no consent: without the OLT's version and equipment id"),
		   pers ? "model: consent ON — model.json at the archive root (the statement, asked_unknown, the tallies), no unknown key; INDEX.txt says so"
		        : "model: consent OFF — model.json at the archive root (the statement, asked_unknown, the tallies), no unknown key; INDEX.txt says so");
		free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	{   /* the two sections differ by exactly the OLT's version and equipment id */
		struct sb want = { 0 }; const char *cut = strstr(sect[0], "\"olt\":{\"vendor\":\"HWTC\"");
		if (cut) {
			size_t k = (size_t)(cut - sect[0]) + strlen("\"olt\":{\"vendor\":\"HWTC\"");
			sb_add(&want, sect[0], k); sb_puts(&want, ",\"version\":\"ZZMRVER1\",\"equipment_id\":\"ZZMREQ1\""); sb_puts(&want, sect[0] + k);
		}
		st(cut && !strstr(sect[0], "ZZMRVER1") && !strstr(sect[0], "ZZMREQ1") && want.s && !strcmp(want.s, sect[1]),
		   "model: the section with personal data = the one without + the OLT's version and equipment id, nothing else");
		free(want.s);
	}
	free(sect[0]); free(sect[1]);
	struct sb args = { 0 }; sb_file(&args, argl);
	st(args.s && !strcmp(args.s, "agent model_report --json\nagent model_report --json --personal\n"),
	   "model: run as `omng agent model_report --json` once per pack, `--personal` only with consent");
	free(args.s);
	/* the program printing the personal members without being asked: the stripper still drops them without consent */
	O.personal = 0; st_put(mode, "leak\n"); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	at = n > 0 ? st_member_text(&z, m, n, MODEL_NAME, &al) : NULL;
	{ char *a = at ? strndup(at, al) : strdup("");
	  st(strstr(a, "\"vendor\":\"HWTC\"") && !strstr(a, "ZZMRVER1") && !strstr(a, "ZZMREQ1"),
	     "model: consent OFF — the OLT's version and equipment id dropped by the stripper even when the program prints them");
	  free(a); free(z.s); memset(&z, 0, sizeof z); }
	st_put(mode, "ok\n");
	static const char *const bad[2][2] = { { "fail\n", "\nmodel=not collected: omng agent model_report refused it (exit 2)" },
	                                       { NULL, "\nmodel=not collected: omng is not installed" } };
	int okb = 1;
	for (int i = 0; i < 2; i++) {
		if (bad[i][0]) st_put(mode, bad[i][0]); else mr_path = "/nonexistent-selftest/omng";
		n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *ix = it ? strndup(it, il) : strdup("");
		if (!(n > 0 && !st_member_text(&z, m, n, MODEL_NAME, &al) && strstr(ix, bad[i][1]))) okb = 0;
		free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	st(okb, "model: omng refusing (exit 2) or not installed = no model.json and one INDEX.txt line saying why; the pack still succeeds");
	{ struct sb o = { 0 }; mr_path = fake; stop_flag = 1; long r1 = mr_runs; int rc = model_doc(&o); stop_flag = 0;
	  st(rc && mr_runs == r1 && strstr(mr_note, "the logger is stopping"), "model: not started on the stop path (the pack's budget is the stop's)");
	  free(o.s); }
	as_path = sas; strip_schema = ssch; omng_dir = sng; mr_path = smr; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_identity(void)
{
	char tmpl[] = "/tmp/pon_watch_ident_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], sch[600], ng[600], fake[600],
	     argl[600], reply[600], rcf[600], doc[700];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "identity: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema, *sng = omng_dir,
	           *sfh = fh_path, *spe = pe_path;
	int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(ng, sizeof ng, "%s/omci-ng", td); mkdir(ng, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261110T100000Z-0000abab", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261110T100000Z-0000abab/0000.txt", tree); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\", \"tool\": \"str|diagnostic\"}, \"tools\": {\"library\": {"
	            " \"devices\": [\"list\", {\"name\": \"str|diagnostic\", \"label\": \"str?|diagnostic\", \"evidence\": \"str|diagnostic\","
	            " \"lines\": \"int|diagnostic\", \"stack\": \"str?|diagnostic\"}, null],"
	            " \"stacks\": [\"list\", {\"name\": \"str|diagnostic\", \"maker\": \"str?|diagnostic\"}, null]}}}\n");
	snprintf(doc, sizeof doc, "%s/library.json", ng);
	st_put(doc, "{\"schema\":\"omci-ng/1\",\"tool\":\"library\",\"library\":{\"devices\":[{\"name\":\"fgw6\",\"label\":\"MEO FGW6\","
	            "\"evidence\":\"model\",\"lines\":2,\"stack\":\"broadcom\",\"zz_unknown\":\"ZZLBUNKNOWN\"}],"
	            "\"stacks\":[{\"name\":\"broadcom\",\"maker\":\"PTIN\"}]}}\n");
	/* the export (library format 4: the device entry and its model — the identity cells): label values (ZZLB*), the owner's
	   line texts, an unknown field, an unknown member, an older exporter's stack_rows, a credential-named key, a base member the digest
	   does not name — each a canary */
	const char *exp = "{\"format\":4,\"kind\":\"export\",\"made_with\":\"dev\","
	                  "\"device\":{\"name\":\"x_meo\",\"label\":\"x\",\"loid\":\"ZZLBLOIDKEY\",\"note\":\"caf\xc3\xa9\"},"
	                  "\"model\":{\"cells\":{\"256.1\":{\"text\":\"ZZLBVENDOR\"},\"257.1\":{\"text\":\"ZZLBEQUIP\"},"
	                  "\"257.2\":{\"v\":134}}},"
	                  "\"based_on\":{\"name\":\"fgw6\",\"key\":\"0123456789abcdef\",\"label\":\"MEO FGW6\",\"zz\":\"ZZBASEEXTRA\"},"
	                  "\"changes\":[{\"field\":\"ont_version\",\"from\":\"V1\",\"to\":\"ZZLBONTVER\"},"
	                  "{\"field\":\"vendor_id\",\"from\":\"SYNA\",\"to\":\"SYNV\"},"
	                  "{\"field\":\"omcc\",\"from\":\"160\",\"to\":\"134\"},{\"field\":\"policy\",\"row\":\"+unknown_class_4\"},"
	                  "{\"field\":\"zz_new\",\"to\":\"ZZNEWFIELD\"},{\"field\":\"sw_version_0\",\"to\":\"ZZLBSWVER\"}],"
	                  "\"stack_rows\":[\"+stack.ext_lengths\",\"ZZBADROW\"],"
	                  "\"line\":{\"operator\":\"ZZOPERATOR\",\"country\":\"PT\"},\"verdict\":{\"o5\":true},\"zz_member\":\"ZZMEMBER\"}";
	struct sb r = { 0 };
	sb_puts(&r, "{\"ok\":true,\"text\":"); json_str(&r, exp); sb_puts(&r, ",\"refused\":null}\n");
	{ char *e = strstr(r.s, "caf\xc3\xa9"); if (e) { struct sb t = { 0 }; sb_add(&t, r.s, (size_t)(e - r.s)); sb_puts(&t, "caf\\u00e9");
	  sb_puts(&t, e + 5); free(r.s); r = t; } }                      /* the reply escapes it: jx_unstr must decode it */
	snprintf(fake, sizeof fake, "%s/omng", td); snprintf(argl, sizeof argl, "%s/argv.log", td);
	snprintf(reply, sizeof reply, "%s/reply.json", td); snprintf(rcf, sizeof rcf, "%s/rc", td);
	st_put(reply, r.s); st_put(rcf, "0\n"); free(r.s);
	char sh[1400]; snprintf(sh, sizeof sh, "#!/bin/sh\necho \"$*\" >> '%s'\ncat '%s'\nexit $(cat '%s')\n", argl, reply, rcf);
	st_put(fake, sh); chmod(fake, 0755);
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = ""; strip_schema = sch; omng_dir = ng; fh_path = ""; pe_path = fake;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, ll = 0, il = 0; const char *at, *lt, *it;
	static const char *const LABELS[] = { "ZZLBVENDOR", "ZZLBEQUIP", "ZZLBONTVER", "ZZLBSWVER", "ZZOPERATOR", "ZZNEWFIELD", "ZZMEMBER",
	                                      "ZZBASEEXTRA", "ZZBADROW", "x_meo", "\"PT\"" };
	for (int pers = 0; pers < 2; pers++) {
		O.personal = pers; n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, PROFILE_NAME, &al) : NULL;
		lt = n > 0 ? st_member_text(&z, m, n, LIBRARY_NAME, &ll) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *a = at ? strndup(at, al) : strdup(""), *l = lt ? strndup(lt, ll) : strdup(""), *ix = it ? strndup(it, il) : strdup("");
		int leaks = 0, all = 1;
		for (size_t q = 0; q < NELEM(LABELS); q++) { if (strstr(a, LABELS[q])) leaks++; else all = 0; }
		if (!pers)
			st(at && !leaks && strstr(a, "\"based_on\":{\"name\":\"fgw6\",\"key\":\"0123456789abcdef\"}") && !strstr(a, "MEO FGW6") &&
			   strstr(a, "\"changes\":[{\"field\":\"vendor_id\",\"from\":\"SYNA\",\"to\":\"SYNV\"},{\"field\":\"omcc\",\"from\":\"160\",\"to\":\"134\"},"
			          "{\"field\":\"policy\",\"row\":\"+unknown_class_4\"}]") &&
			   !strstr(a, "stack_rows") && !strstr(a, "+stack.ext_lengths") && strstr(a, "\"withheld\":9}") && strstr(a, "\"consent\":false") &&
			   !strstr(a, "\"device\"") && !strstr(a, "\"model\"") && !strstr(a, "\"cells\"") && !strstr(a, "\"line\"") &&
			   strstr(ix, "\nprofile=profile.json bytes=") && strstr(ix, "no consent: based_on and 3 change row(s); 9 left out"),
			   "identity: consent OFF — profile.json holds based_on and the change rows of fields whose value is diagnostic, the vendor "
			   "id's among them (PROFILE_FIELDS' report column); every personal label value, the device entry and its model, the line texts, an unknown field / member, a "
			   "older exporter's stack_rows left out and counted, no stack_rows member written; INDEX.txt says so");
		else
			st(at && all && strstr(a, "caf\xc3\xa9") && !strstr(a, "ZZLBLOIDKEY") && strstr(a, "\"loid\":\"<blanked>\"") &&
			   strstr(ix, "\nprofile=profile.json bytes=") && strstr(ix, "the export, whole: user consent; 1 credential"),
			   "identity: consent ON — profile.json is the export whole (its \\u escapes decoded), a credential-named key blanked "
			   "all the same");
		st(lt && strstr(l, "\"name\":\"fgw6\"") && strstr(l, "\"evidence\":\"model\"") && strstr(l, "\"maker\":\"PTIN\"") &&
		   !strstr(l, "ZZLBUNKNOWN") && strstr(ix, "\nlibrary=library.json bytes="),
		   pers ? "identity: consent ON — library.json at the archive root through the stripper"
		        : "identity: consent OFF — library.json at the archive root through the stripper (tool library), an unknown key dropped");
		free(a); free(l); free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	struct sb args = { 0 }; sb_file(&args, argl);
	st(args.s && !strcmp(args.s, "profile export --json\nprofile export --json\n"),
	   "identity: the export is asked of `omng profile export --json`, once per pack");
	free(args.s);
	st(omng_skip(LIBRARY_NAME), "identity: library.json is the pack's, never the slow tick's (OMNG_SKIP)");
	st(profile_field_diag("omcc", 4) && profile_field_diag("policy", 6) && profile_field_diag("shape.template", 14) &&
	   profile_field_diag("vendor_id", 9) && !profile_field_diag("equipment_id", 12) && !profile_field_diag("sw_version_1", 12) &&
	   !profile_field_diag("credential.serial", 17) && !profile_field_diag("delivery.uvlan", 14) && !profile_field_diag("hardware.macs", 13) &&
	   !profile_field_diag("zz", 2),
	   "identity: the allow-list is PROFILE_FIELDS' report column — a diagnostic row travels, the vendor id's included; no "
	   "personal label value, credential, delivery, hardware or unknown field");
	/* the exporter refuses (its credential check, exit 4): no member, the field named, the value nowhere */
	O.personal = 0;
	st_put(reply, "{\"ok\":false,\"text\":null,\"refused\":{\"field\":\"label.equipment_id\",\"why\":\"holds ZZREFUSEDVALUE\"}}\n");
	st_put(rcf, "4\n"); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, PROFILE_NAME, &al) &&
	     strstr(ix, "\nprofile=not collected: the exporter's credential check refused it at label.equipment_id (exit 4)") &&
	     !strstr(ix, "ZZREFUSEDVALUE"),
	     "identity: an export the exporter's credential check refuses = no profile.json; INDEX.txt names the field, never the value");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	/* the refusal's kind: named when it is one of the exporter's fixed sentences, never when it is anything else */
	{ static const char *const rq[][2] = {
		{ "this unit's own value: the GPON serial", ": it holds this unit's own value: the GPON serial\n" },
		{ "what looks like a MAC address", ": it holds what looks like a MAC address\n" },
		{ "this unit's own value: ZZKINDVALUE7", " (exit 4)\n" },
		{ "this unit's own value: the GPON serial ZZKINDVALUE7", " (exit 4)\n" },
	  };
	  for (size_t q = 0; q < NELEM(rq); q++) {
		struct sb rj = { 0 };
		sb_puts(&rj, "{\"ok\":false,\"text\":null,\"refused\":{\"field\":\"model.cells.257.1.text\",\"why\":");
		json_str(&rj, rq[q][0]);
		sb_puts(&rj, ",\"advice\":\"change that value and try again\"}}\n");
		st_put(reply, rj.s); free(rj.s); st_put(rcf, "4\n"); n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *ix = it ? strndup(it, il) : strdup(""), want[200];
		snprintf(want, sizeof want, "\nprofile=not collected: the exporter's credential check refused it at model.cells.257.1.text (exit 4)%s",
		         q < 2 ? rq[q][1] : "\n");
		st(n > 0 && !st_member_text(&z, m, n, PROFILE_NAME, &al) && strstr(ix, want) && !strstr(ix, "ZZKINDVALUE7"),
		   q < 2 ? "identity: a refusal of a known kind = INDEX.txt names the field and the kind (the exporter's fixed sentence)"
		         : "identity: a refusal whose reason is not one of the exporter's fixed sentences = the field alone, its text nowhere");
		free(ix); free(z.s); memset(&z, 0, sizeof z);
	  } }
	st_put(reply, "{\"ok\":false,\"text\":null,\"refused\":null}\n"); st_put(rcf, "6\n"); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, PROFILE_NAME, &al) && strstr(ix, "\nprofile=not collected: omcid is not running"),
	     "identity: omcid not running (exit 6) = no profile.json, one INDEX.txt line saying so; the pack still succeeds");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	/* not the export's shape: without consent nothing of it is kept */
	r.s = NULL; r.n = r.cap = 0;
	sb_puts(&r, "{\"ok\":true,\"text\":"); json_str(&r, "{\"device\":{\"label\":{\"vendor_id\":\"ZZLBVENDOR\"}}}"); sb_puts(&r, "}\n");
	st_put(reply, r.s); free(r.s); st_put(rcf, "0\n"); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, PROFILE_NAME, &al) && strstr(ix, "\nprofile=not collected: the export is not one JSON document of its shape"),
	     "identity: a text that is not an export (no kind) = no profile.json without consent (fail closed)");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	unlink(doc); n = -1;
	if (!pack()) n = st_untar(pk, &z, m, 32);
	it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
	{ char *ix = it ? strndup(it, il) : strdup("");
	  st(n > 0 && !st_member_text(&z, m, n, LIBRARY_NAME, &ll) && strstr(ix, "\nlibrary=not collected: omcid has not written "),
	     "identity: no library.json = no member, one INDEX.txt line saying why");
	  free(ix); free(z.s); memset(&z, 0, sizeof z); }
	{ struct sb o = { 0 }; stop_flag = 1; long r0 = pe_runs; int rc = profile_doc(&o); stop_flag = 0;
	  st(rc && pe_runs == r0 && strstr(pe_note, "the logger is stopping"), "identity: the export is not asked for on the stop path");
	  free(o.s); }
	as_path = sas; strip_schema = ssch; omng_dir = sng; fh_path = sfh; pe_path = spe; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static void st_assist(void)
{
	char tmpl[] = "/tmp/pon_watch_assist_selftest.XXXXXX", p[700], tree[400], pk[600], guide[600], fake[600], argl[600], sch[600], mode[600];
	const char *td = mkdtemp(tmpl);
	if (!td) { st(0, "assist: cannot create a selftest directory under /tmp (BROKEN PROBE)"); return; }
	const char *sd = O.dir, *sp = O.pack, *sg = O.guide, *ss = O.status, *sas = as_path, *ssch = strip_schema; int spers = O.personal;
	snprintf(tree, sizeof tree, "%s/pon_watch", td); mkdir(tree, 0755);
	snprintf(pk, sizeof pk, "%s/r.tgz", td); snprintf(guide, sizeof guide, "%s/guide.md", td); st_put(guide, "G\n");
	snprintf(p, sizeof p, "%s/20261027T100000Z-0000dddd", tree); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/20261027T100000Z-0000dddd/0000.txt", tree); st_put(p, "HEALTH PLOAM=5\n");
	snprintf(sch, sizeof sch, "%s/schema.json", td);
	st_put(sch, "{\"envelope\": {\"schema\": \"str|diagnostic\"}, \"bare\": [\"assist\"], \"tools\": {\"assist\": {\"__optional__\": true,"
	            " \"version\": \"int|diagnostic\", \"stages\": [\"list\", {\"__optional__\": true, \"code\": \"str|diagnostic\", \"text\": \"str|personal\"}, null],"
	            " \"findings\": [\"list\", {\"__optional__\": true, \"code\": \"str|diagnostic\", \"text\": \"str|personal\", \"facts\": {\"__optional__\": true,"
	            " \"class\": \"int|diagnostic\", \"olt_vendor\": \"str|personal\"}}, null],"
	            " \"olt\": {\"__optional__\": true, \"__nullable__\": true, \"known\": \"bool|diagnostic\", \"vendor_id\": \"str?|personal\"}}}}\n");
	snprintf(fake, sizeof fake, "%s/omci_assist", td); snprintf(argl, sizeof argl, "%s/argv.log", td); snprintf(mode, sizeof mode, "%s/mode", td);
	char sh[2400]; snprintf(sh, sizeof sh, "#!/bin/sh\necho \"$*\" >> '%s'\ncase \"$(cat '%s')\" in\n"
	         "fail) echo partial; exit 1 ;;\n"
	         "short) [ \"$OMNG_MEM_BACKGROUND\" = 1 ] && exit 6; echo partial ;;\n"
	         "junk) echo 'not json' ;;\n"
	         "*) echo '{\"version\":1,\"stages\":[{\"code\":\"omci.errors\",\"text\":\"ZZASPERSONAL1\"}],\"findings\":[{\"code\":\"omci.reset_loop\","
	         "\"text\":\"ZZASPERSONAL2\",\"facts\":{\"class\":350,\"olt_vendor\":\"ZZASPERSONAL3\",\"ploam_password\":\"ZZASSECRET1\"}}],"
	         "\"olt\":{\"known\":true,\"vendor_id\":\"ZZASPERSONAL4\"},\"zz_unknown\":\"ZZASUNKNOWN\"}' ;;\nesac\n", argl, mode);
	st_put(fake, sh); chmod(fake, 0755); st_put(mode, "ok\n");
	O.dir = tree; O.pack = pk; O.guide = guide; O.status = ""; pw_daemon = 0; run_dir[0] = 0;
	as_path = fake; strip_schema = sch;
	omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	struct sb z = { 0 }; struct st_member m[32]; int n; size_t al = 0, il = 0; const char *at, *it;
	for (int pers = 0; pers < 2; pers++) {
		O.personal = pers; n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		at = n > 0 ? st_member_text(&z, m, n, ASSIST_NAME, &al) : NULL;
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *a = at ? strndup(at, al) : strdup(""), *ix = it ? strndup(it, il) : strdup("");
		if (!pers) {
			st(n >= 3 && !strcmp(m[2].name, ASSIST_NAME) && strstr(a, "\"omci.reset_loop\"") && strstr(a, "\"class\":350") && strstr(a, "\"known\":true"),
			   "assist: the Connection assistant's document is the archive's third root member, assist.json (its diagnostic fields)");
			st(!strstr(a, "ZZASPERSONAL") && !strstr(a, "ZZASUNKNOWN") && !strstr(a, "ZZASSECRET") && strstr(ix, "\nassist=assist.json bytes=")
			   && strstr(ix, "personal fields stripped, no consent"),
			   "assist: consent OFF — only the stripper's output (tool assist): no personal value, no unknown key, no credential; INDEX.txt says so");
		} else
			st(strstr(a, "ZZASPERSONAL1") && strstr(a, "ZZASPERSONAL3") && strstr(a, "ZZASPERSONAL4") && !strstr(a, "ZZASSECRET") && !strstr(a, "ZZASUNKNOWN")
			   && strstr(ix, "personal fields KEPT (user consent)"),
			   "assist: consent ON — the stripper with --keep-personal: personal values kept, still no credential and no unknown key");
		free(a); free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	struct sb args = { 0 }; sb_file(&args, argl);
	st(args.s && !strcmp(args.s, "--json\n--json\n") && as_runs >= 2,
	   "assist: run as `omci_assist --json` once per pack (the documents as they are: the logger rebuilds nothing)");
	free(args.s);
	O.personal = 0;
	/* "short" = the assistant run as a background run (OMNG_MEM_BACKGROUND=1) on a unit short of memory: exit 6 */
	static const char *const bad[4][2] = { { "fail\n", "assist=not collected: omci_assist refused it (exit 1)" },
	                                       { "junk\n", "assist=not collected: the stripper refused it (exit 2)" },
	                                       { "short\n", "assist=not collected: not run, the unit is short of memory (MemAvailable " },
	                                       { NULL, "assist=not collected: the assistant is not installed" } };
	int okb = 1;
	for (int i = 0; i < 4; i++) {
		if (bad[i][0]) st_put(mode, bad[i][0]); else as_path = "/nonexistent-selftest/omci_assist";
		n = -1;
		if (!pack()) n = st_untar(pk, &z, m, 32);
		it = n > 0 ? st_member_text(&z, m, n, INDEX_NAME, &il) : NULL;
		char *ix = it ? strndup(it, il) : strdup("");
		if (!(n > 0 && !st_member_text(&z, m, n, ASSIST_NAME, &al) && strstr(ix, bad[i][1]) && !strstr(ix, "partial"))) okb = 0;
		free(ix); free(z.s); memset(&z, 0, sizeof z);
	}
	st(okb, "assist: an assistant that fails, prints no document, is not run for want of memory (exit 6 of a background run) or is not installed = "
	        "no assist.json and one INDEX.txt line saying why; the pack still succeeds");
	{ struct sb o = { 0 }; stop_flag = 1; long r0 = as_runs; int rc = assist_doc(&o); stop_flag = 0;
	  st(rc && as_runs == r0 && strstr(as_note, "the logger is stopping"), "assist: not run on the stop path (the pack's budget is the stop's)"); free(o.s); }
	as_path = sas; strip_schema = ssch; omng_strip_schema_free(sc_cur); sc_cur = NULL; sc_have = 0;
	O.dir = sd; O.pack = sp; O.guide = sg; O.status = ss; O.personal = spers;
	snprintf(p, sizeof p, "rm -rf '%s'", td); if (system(p)) { /* best effort */ }
}
static int selftest(void)
{
	struct plan p = { 0 };
	report_learned = 1;
	fh_path = "";                                     /* no host omng in a pack — st_flash() runs its own fake */
	mr_path = "";                                     /* likewise — st_model() runs its own fake */
	st_fd_scan(1, NULL);                              /* what the selftest inherited is not the logger's (the audit skips it) */
	st(plan_parse(&p, BUILTIN_PLAN, "built-in", stderr) == 0, "the built-in plan parses");
	st(plan_validate(&p, stderr) == 0, "the built-in plan passes every safety rule");
	{ int keys = 0; for (int i = 0; i < p.n; i++) { uint32_t a; if (p.e[i].kind == K_REG && !parse_reg(p.e[i].text, &a) && in_u32(NEVER_REGS, NELEM(NEVER_REGS), a)) keys++; if ((p.e[i].kind == K_ONU) && !strncmp(p.e[i].text, "gtcpg", 5)) keys++; }
	  st(keys == 0, "the built-in plan collects no password and no key"); }
	st(plan_count(&p, T_LATCH, -1) == 1 && !O.latch, "gtcag is the latch tier, which is off by default");
	/* every rule must be able to FIRE: one mutation per hazard, each drawn from the hazard itself */
	st(plan_errors("core reg 0xBDC0010C\n") > 0, "control: usstat (clear-on-read) in a register tier is refused");
	st(plan_errors("slow reg 0xbdc00078\n") > 0, "control: dscntrstat in lower case is refused");
	st(plan_errors("secret onu gtcpg\n") > 0, "control: a 'secret' tier is refused outright");
	st(plan_errors("slow reg 0xBDC00044\n") > 0 && plan_errors("latch reg 0xbdc0004c\n") > 0, "control: an aes_dekey register is refused in every tier, any case");
	st(plan_errors("core reg 0xBDC006C\n") > 0, "control: a short (7-digit) register address is refused");
	st(plan_errors("slow reg 0xBDC00068\n") > 0 && plan_errors("slow reg 0xBDC002F0\n") > 0 && plan_errors("slow reg 0xBD808820\n") > 0
	   && plan_errors("slow reg 0xBD560004\n") > 0 && plan_errors("slow reg 0xBD5A0010\n") > 0 && plan_errors("slow reg 0xBD50002C\n") == 0
	   && plan_errors("slow reg 0xBD580000\n") == 0,
	   "control: the read-effect registers (MRX3 pop, BWMB_RD, SXGMII RXERR, FSQM IMQ/OMQ alloc, RCNT dec) are refused; OFSC and RCNT are not");
	st(plan_errors("slow reg 0xBD6006A8\n") > 0 && plan_errors("slow reg 0xBD6006E4\n") > 0 && plan_errors("slow reg 0xBD441028\n") > 0
	   && plan_errors("slow reg 0xBD600324\n") > 0 && plan_errors("slow reg 0xBD600220\n") == 0 && plan_errors("slow reg 0xBD6006A0\n") == 0,
	   "control: the LINK/MERGE/OCTRLC DATA0/DATA1 FIFO windows are refused; the LEN register beside them is not");
	st(plan_errors("change proc-onu merge\n") > 0 && plan_errors("change proc-optic merge\n") == 0,
	   "control: /proc/driver/onu/merge (its dump pops two FIFO entries) is refused, keyed to the onu driver");
	st(plan_errors("core onu gtcag\n") > 0, "control: gtcag outside the latch tier is refused");
	st(plan_errors("slow onu gtcpg\n") > 0 && plan_errors("latch onu gtc_password_get\n") > 0, "control: the PLOAM password verb is refused (short and long form)");
	st(plan_errors("slow onu gtccg\n") > 0 && plan_errors("core onu gtc_cfg_get\n") > 0 && plan_errors("slow onu wolcg 0\n") > 0 && plan_errors("slow onu wol_cfg_get 0\n") > 0,
	   "control: gtccg (PLOAM password in gtc_cfg_get) and wolcg (wake-on-LAN password) are refused, short and long form");
	{ struct sb r = { 0 }; sb_redacted(&r, "set ploam_password=ABCDEFGH key: 0123 dekey[2]=0xdeadbeef pwd=x Auth succeeded with blank password for 'root'");
	  st(r.s && !strstr(r.s, "ABCDEFGH") && !strstr(r.s, "0123") && !strstr(r.s, "deadbeef") && !strstr(r.s, "pwd=x") && strstr(r.s, "blank password for 'root'"),
	     "log redaction masks password=/key:/dekey[n]=/pwd= values (longer than the value) and leaves prose alone");
	  free(r.s); }
	st(plan_errors("slow onu gpegcg 0 1 0\n") > 0, "control: gpegcg with reset_mask 1 is refused (by position)");
	st(plan_errors("slow onu gpegcg 0 0 1\n") == 0, "control: gpegcg 0 0 1 (curr=1, reset_mask 0) is accepted");
	st(plan_errors("slow proc-onu gtc\n") > 0, "control: /proc/driver/onu/gtc is refused");
	st(plan_errors("slow proc-onu gtc_clear\n") > 0, "control: /proc/driver/onu/gtc_clear (reading it CLEARS the GTC alarm latches) is refused");
	st(plan_errors("slow proc-optic gtc_clear\n") == 0, "control: the gtc_clear refusal is keyed to the onu driver, not to the bare name");
	st(plan_errors("slow proc-optic ../../etc/shadow\n") > 0, "control: a proc path with '/' is refused");
	const char *setters[] = { "bosate", "calmlf", "psmcs", "gtccr", "psmfd", "opticr", "bosaasc" };
	int all = 1; char line[64];
	for (size_t i = 0; i < NELEM(setters); i++) { snprintf(line, sizeof line, "slow optic %s\n", setters[i]); if (plan_errors(line) == 0) all = 0; }
	st(all, "control: bosate calmlf psmcs gtccr psmfd opticr bosaasc are all refused (not getter-shaped)");
	st(plan_errors("sometimes onu ploamsg\n") > 0 && plan_errors("core disk ploamsg\n") > 0, "control: an unknown tier or kind is refused");
	/* the row rule, and that usage text is MISSING rather than data */
	struct sb b = { 0 }; nkv = 0;
	int rows = emit_rows(&b, "goiesg", "goiesg", "errorcode=0 chip=2594 state_history=\"9 8 4 3 2 1 6 0 0 0\" mode=2 ");
	st(rows == 4 && !strcmp(kv_get("goiesg", "chip"), "2594") && !strcmp(kv_get("goiesg", "state_history"), "\"9"), "a reply splits into one row per key=value token (a quoted array kept whole on the RAW line only)");
	int has = 0; { char c[] = "Usage: ploamsg [no parameters]", *s2 = NULL; for (char *t = strtok_r(c, " \n", &s2); t; t = strtok_r(NULL, " \n", &s2)) if (is_row(t)) has = 1; }
	st(!has, "usage text has no key=value row, so it is reported MISSING, not captured");
	st(!is_row("=x") && !is_row("Key=1") && is_row("rx_offset=-4096"), "the row pattern is ^[a-z_0-9]+=");
	free(b.s);
	/* options that would make the daemon spin, never rotate, or pack itself */
	st(O.interval > 0 && O.slow_every >= 0 && O.cap_kb >= 0 && O.pack_level >= 0 && O.pack_level <= 9, "interval, slow_every, cap_kb and pack_level are in range");
	size_t dl = strlen(O.dir);
	st(!(O.pack && !strncmp(O.pack, O.dir, dl) && O.pack[dl] == '/'), "the pack file is outside the directory it packs");
	{   /* the first pack's line says what the main loop does — a timed re-pack only with the slow tier on */
		int si = O.interval, ss = O.slow_every, sp = O.pack_every; char t0[128], t1[128];
		O.interval = 5; O.pack_every = 5;
		O.slow_every = 0; pack_refresh_text(t0, sizeof t0);
		O.slow_every = 12; pack_refresh_text(t1, sizeof t1);
		O.interval = si; O.slow_every = ss; O.pack_every = sp;
		st(!strstr(t0, "every") && strstr(t0, "download") && !strcmp(t1, "refreshed every 300s"),
		   "pack line: no timed refresh claimed with the slow tier off (not 'every 25s'); 'every 300s' at 12 x 5 s, pack_every 5");
	}
	/* rotation age order: numeric within a run, runs by tag, BUILD/PLAN after the snapshots of their run */
	{ const char *v[] = { "/t/B/0000.txt", "/t/A/BUILD.txt", "/t/B/10000.txt", "/t/A/9999.txt", "/t/B/9999.txt", "/t/A/0001.txt" };
	  const char *want[] = { "/t/A/0001.txt", "/t/A/9999.txt", "/t/A/BUILD.txt", "/t/B/0000.txt", "/t/B/9999.txt", "/t/B/10000.txt" };
	  char *w[6]; for (int i = 0; i < 6; i++) w[i] = (char *)v[i];
	  qsort(w, 6, sizeof w[0], cmp_age);
	  int okk = 1; for (int i = 0; i < 6; i++) if (strcmp(w[i], want[i])) okk = 0;
	  st(okk, "rotation age order: 9999.txt is older than 10000.txt, BUILD.txt after its run's snapshots, runs by tag"); }
	/* readiness and the attempt timeline, driven tick by tick (5 s ticks, slow every 12th) */
	{
		struct verdict v; double t = 1000; long n = 0;
		snprintf(run_dir, sizeof run_dir, "/nonexistent-selftest");
		runst_reset(t);
		readiness(&R, t, &v);
		st(v.state == R_STARTING && !v.ready, "readiness: before the first tick the state is 'starting'");
		for (; n < 20; n++, t += 5) track(t, n, n % 12 == 0, "1", "0");            /* 100 s dark */
		readiness(&R, t - 5, &v);
		st(v.state == R_BASELINE && !v.dark_ok && v.baseline_at == 1000 + BASELINE_S, "readiness: 95 s of dark is 'baseline', complete at start + 300 s");
		for (; n < 80; n++, t += 5) track(t, n, n % 12 == 0, "1", "0");            /* 400 s dark */
		readiness(&R, t - 5, &v);
		st(v.state == R_WAIT_FIBRE && v.dark_ok && !v.ready, "readiness: >= 300 s of dark is 'wait_fibre' (baseline held, not ready without light)");
		long light = n; double light_t = t;
		track(t, n, n % 12 == 0, "2", "1"); n++; t += 5;                          /* light: O2, ds sync */
		readiness(&R, t - 5, &v);
		st(v.state == R_RANGING && v.ready_at == light_t + DP2_S && v.dark_ok, "readiness: first light is 'ranging', ready by light + 300 s if O5 never comes");
		st(R.light_tick == light && is_pin(0) && is_pin(light - 1) && is_pin(72) && is_pin(light), "pins: 0000, the last dark tick, the last dark SLOW tick and first light");
		for (int k = 0; k < 3; k++, n++, t += 5) track(t, n, n % 12 == 0, k < 2 ? "4" : "5", "3");
		readiness(&R, t - 5, &v);
		st(v.state == R_O5_SETTLING && v.ready_at == light_t + DP3_S && is_pin(n - 1), "readiness: O5 is 'o5_settling' until light + 1200 s; the first O5 tick is pinned");
		for (int k = 0; k < 4; k++, n++, t += 5) track(t, n, n % 12 == 0, "1", "0");
		for (int k = 0; k < 300; k++, n++, t += 5) track(t, n, n % 12 == 0, "5", "3");
		readiness(&R, t - 5, &v);
		st(v.state == R_READY && v.ready && R.attempts == 1 && R.o5_losses == 1 && R.o5_entries == 2,
		   "readiness: a short PLOAM loss stays inside the attempt (1 loss, 2 entries) and the capture is 'ready' at light + 1200 s");
		st(!is_pin(light + PIN_LIT_TICKS) && is_pin(light + PIN_LIT_TICKS - 1), "pins: exactly PIN_LIT_TICKS ticks from first light");
		for (int k = 0; k < 70; k++, n++, t += 5) track(t, n, n % 12 == 0, "1", "0");  /* 350 s unplugged */
		double relit = t;
		track(t, n, 0, "3", "2"); n++; t += 5;
		readiness(&R, t - 5, &v);
		st(R.attempts == 2 && v.state == R_RANGING && v.ready_at == relit + DP2_S && R.o5_entries == 0, "readiness: light after >= 300 s dark is a NEW attempt with its own clock");
		for (int k = 0; k < 70; k++, n++, t += 5) track(t, n, 0, "3", "2");
		readiness(&R, t - 5, &v);
		st(v.state == R_NO_O5 && v.ready, "readiness: no O5 by light + 300 s is a complete (failure) capture — runbook decision point 2");
		runst_reset(0); n = 0; t = 0;
		for (; n < 400; n++, t += 5) track(t, n, n % 12 == 0, "5", "3");          /* lit from the first tick */
		readiness(&R, t - 5, &v);
		st(v.ready && !v.dark_ok, "readiness: a run that starts lit is ready but flagged 'no dark baseline'");
		{   /* an exit from O5 undone within one tick: O5 on both ticks, the change stamp moved */
			static const char *const stp[] = { "1000", "1000", "1000", "8000", "8000", "", "8000", "12000", "12000" };
			runst_reset(0);
			for (long k = 0; k < (long)NELEM(stp); k++) { track_stamp = stp[k]; track(k * 5.0, k, 0, "5", "3"); }
			track_stamp = NULL;
			st(R.o5_losses == 2 && R.o5_entries == 3,
			   "readiness: two exits from O5 each undone within a tick (the PLOAM change stamp moved, the state read O5) = 2 losses, "
			   "3 entries; a tick without a stamp counts nothing");
			runst_reset(0);
			for (long k = 0; k < 4; k++) track(k * 5.0, k, 0, "5", "3");
			st(R.o5_losses == 0 && R.o5_entries == 1, "readiness: no stamp read (NULL) = the state alone decides");
		}
		runst_reset(0);
		for (long k = 0; k < 200; k++) track((double)k, k, 0, k % 2 ? "5" : "1", k % 2 ? "3" : "0");
		st(npins <= MAX_PINS && is_pin(0), "pins: bounded at MAX_PINS, 0000 never dropped");
		{
			struct sb cb = { 0 };
			runst_reset(0);
			change_pass_in_snapshot(&cb, 36, "PASS-BODY\n", 10);
			st(is_pin(36) && cb.s && strstr(cb.s, "is in this snapshot (kept from rotation)\nPASS-BODY\n") && !is_pin(37),
			   "change tier: a pass change.log cannot hold stays in its snapshot, and that snapshot is pinned");
			free(cb.s);
			runst_reset(0);
		}
		st(!is_row("") && snap_tick("0042.txt") == 42 && snap_tick("BUILD.txt") == -1 && snap_tick("12.txt.tmp") == -1, "snapshot names parse to ticks, nothing else does");
		struct sb j = { 0 }; json_str(&j, "a\"b\\c\n");
		st(j.s && !strcmp(j.s, "\"a\\\"b\\\\c\\u000a\""), "status JSON escapes quote, backslash and control characters");
		free(j.s);
		runst_reset(0);
		track(0, 0, 1, "1", "0"); track(5, 1, 0, "1", "2");
		st(R.in_light && R.light_tick == 1, "light: downstream sync (ds_state leaves HUNT) counts as light while PLOAM still reads O1");
		/* rotate() on a real directory: the cap is honoured, the oldest UNPINNED snapshot goes first, pins survive */
		char tmpl[] = "/tmp/pon_watch_selftest.XXXXXX";
		const char *td = mkdtemp(tmpl);
		if (td) {
			const char *save_dir = O.dir; int save_cap = O.cap_kb;
			char path[600]; static char blk[8192];
			snprintf(run_dir, sizeof run_dir, "%s/RUN", td); mkdir(run_dir, 0755);
			O.dir = td; O.cap_kb = 300;              /* 14 pins x 8 KiB = 112 KiB <= half the cap */
			runst_reset(0);
			for (long k = 0; k < 60; k++) {
				snprintf(path, sizeof path, "%s/%04ld.txt", run_dir, k);
				FILE *f = fopen(path, "w"); if (f) { fwrite(blk, 1, sizeof blk, f); fclose(f); }
				track(k * 5.0, k, 0, k < 3 ? "1" : "5", k < 3 ? "0" : "3");
				rotate();
			}
			snprintf(path, sizeof path, "%s/0000.txt", run_dir); int p0 = !access(path, F_OK);
			snprintf(path, sizeof path, "%s/0003.txt", run_dir); int p3 = !access(path, F_OK);
			snprintf(path, sizeof path, "%s/0059.txt", run_dir); int p59 = !access(path, F_OK);
			snprintf(path, sizeof path, "%s/0001.txt", run_dir); int p1 = !access(path, F_OK);
			snprintf(path, sizeof path, "%s/0015.txt", run_dir); int p15 = !access(path, F_OK);
			st(R.tree_kb <= 300 && p0 && p3 && p59 && !p1 && !p15 && R.evicted > 0 && R.pins_honoured && R.history_from_up > 0,
			   "rotate: stays under the cap, keeps pinned 0000 and first light 0003, evicts the oldest UNPINNED first (0001, 0015 gone; 0059 kept)");
			O.cap_kb = 40; rotate();
			st(R.tree_kb <= 40 && !R.pins_honoured, "rotate: pins that would take more than half the cap are not honoured — the cap is a hard bound");
			snprintf(path, sizeof path, "rm -rf '%s'", td); if (system(path)) { /* best effort */ }
			char tmpl2[] = "/tmp/pon_watch_rot_selftest.XXXXXX";
			const char *t2 = mkdtemp(tmpl2);
			if (t2) {
				static const char *const fx[] = { "20261001T000000Z-0000aaaa/0005.txt", "20261001T000000Z-0000aaaa/9999.txt",
				                                  "20261001T000000Z-0000aaaa/10000.txt", "20261001T000000Z-0000aaaa/BUILD.txt",
				                                  "20261001T000000Z-0000aaaa/kernel.log", "20261002T000000Z-0000bbbb/0000.txt",
				                                  "20261002T000000Z-0000bbbb/0001.txt", "20261002T000000Z-0000bbbb/0002.txt" };
				snprintf(path, sizeof path, "%s/20261001T000000Z-0000aaaa", t2); mkdir(path, 0755);
				snprintf(path, sizeof path, "%s/20261002T000000Z-0000bbbb", t2); mkdir(path, 0755);
				for (size_t k = 0; k < NELEM(fx); k++) { snprintf(path, sizeof path, "%s/%s", t2, fx[k]); write_file(path, blk, sizeof blk); }
				const char *save_dir = O.dir; int save_cap = O.cap_kb;
				struct sb tr = { 0 };
				O.dir = t2; snprintf(run_dir, sizeof run_dir, "%s/20261002T000000Z-0000bbbb", t2); runst_reset(0); pin(0); R.tick = 2;
				long kb0 = walk(t2, NULL, NULL); O.cap_kb = (int)(kb0 * 3 / 8);       /* 8 equal files: keep 3 */
				rot_trace = &tr; rotate(); rot_trace = NULL;
				char want[1200]; snprintf(want, sizeof want, "%s/%s\n%s/%s\n%s/%s\n%s/%s\n%s/%s\n", t2, fx[0], t2, fx[1], t2, fx[2], t2, fx[3], t2, fx[4]);
				snprintf(path, sizeof path, "%s/20261001T000000Z-0000aaaa", t2);
				st(tr.s && !strcmp(tr.s, want) && R.tree_kb == kb0 * 3 / 8 && R.evicted == 0 && R.evicted_max_tick == -1 && R.old_files == 1
				   && R.old_runs_removed == 1 && access(path, F_OK),
				   "rotate: one walk, one sort — the older run's snapshots by number (9999 before 10000), its BUILD.txt, then its kernel.log and its directory, before anything of this run");
				free(tr.s);
				O.dir = save_dir; O.cap_kb = save_cap;
				snprintf(path, sizeof path, "rm -rf '%s'", t2); if (system(path)) { /* best effort */ }
			} else st(0, "rotate: cannot create a selftest directory under /tmp (BROKEN PROBE)");
			/* earlier runs' own files in their order, CONSENT last, foreign files kept; this run's logs never;
			   for memory: the shortfall deleted beyond the cap, the newest snapshot kept, counted */
			char tmpl3[] = "/tmp/pon_watch_mem_selftest.XXXXXX";
			const char *t3 = mkdtemp(tmpl3);
			if (t3) {
				static const char *const fa[] = { "20261001T000000Z-0000aaaa/0001.txt", "20261001T000000Z-0000aaaa/CONSENT",
				    "20261001T000000Z-0000aaaa/change.log", "20261001T000000Z-0000aaaa/kernel.log", "20261001T000000Z-0000aaaa/mib.log",
				    "20261001T000000Z-0000aaaa/omci_trace.log", "20261001T000000Z-0000aaaa/syslog.log", "20261001T000000Z-0000aaaa/foreign.dat",
				    "20261001T120000Z-0000cccc/0002.txt", "20261001T120000Z-0000cccc/CONSENT", "20261001T120000Z-0000cccc/kernel.log",
				    "20261002T000000Z-0000bbbb/0000.txt", "20261002T000000Z-0000bbbb/0001.txt", "20261002T000000Z-0000bbbb/0002.txt",
				    "20261002T000000Z-0000bbbb/0003.txt", "20261002T000000Z-0000bbbb/CONSENT", "20261002T000000Z-0000bbbb/kernel.log",
				    "20261002T000000Z-0000bbbb/syslog.log", "once/once.txt", "once/CONSENT" };
				/* "once" (a --once capture) sorts AFTER this run: its once.txt goes in that order, and its CONSENT only after it */
				const char *rn[] = { "20261001T000000Z-0000aaaa", "20261001T120000Z-0000cccc", "20261002T000000Z-0000bbbb", "once" };
				for (size_t k = 0; k < NELEM(rn); k++) { snprintf(path, sizeof path, "%s/%s", t3, rn[k]); mkdir(path, 0755); }
				for (size_t k = 0; k < NELEM(fa); k++) { snprintf(path, sizeof path, "%s/%s", t3, fa[k]); write_file(path, blk, sizeof blk); }
				const char *save_dir = O.dir; int save_cap = O.cap_kb;
				O.dir = t3; snprintf(run_dir, sizeof run_dir, "%s/%s", t3, rn[2]); runst_reset(0); pin(0); R.tick = 3;
				long kb0 = walk(t3, NULL, NULL), one = kb0 / (long)NELEM(fa);
				struct sb tr = { 0 };
				O.cap_kb = (int)(kb0 - 8 * one); rot_trace = &tr; rotate(); rot_trace = NULL;
				char want[2400]; int w = 0;
				static const int o1[] = { 0, 8, 2, 4, 5, 6, 3, 1 };   /* A's and C's snapshots; A's change, mib, trace, syslog, kernel, CONSENT */
				for (size_t k = 0; k < NELEM(o1); k++) w += snprintf(want + w, sizeof want - (size_t)w, "%s/%s\n", t3, fa[o1[k]]);
				snprintf(path, sizeof path, "%s/%s", t3, fa[7]);
				st(tr.s && !strcmp(tr.s, want) && !access(path, F_OK) && R.old_files == 6 && R.old_runs_removed == 0 && R.mem_trims == 0,
				   "rotate: earlier runs' snapshots, then the oldest run's own files (change, mib, trace, syslog, kernel, CONSENT last); a foreign file stays");
				free(tr.s); tr.s = NULL; tr.n = tr.cap = 0;
				O.cap_kb = (int)(kb0 - 11 * one); rot_trace = &tr; rotate(); rot_trace = NULL;
				w = 0;
				static const int o2[] = { 10, 9, 12 };                 /* C's kernel.log, its CONSENT, then this run's oldest unpinned
				                                                          (not once/CONSENT: once.txt is still there) */
				for (size_t k = 0; k < NELEM(o2); k++) w += snprintf(want + w, sizeof want - (size_t)w, "%s/%s\n", t3, fa[o2[k]]);
				snprintf(path, sizeof path, "%s/%s", t3, rn[1]);
				st(tr.s && !strcmp(tr.s, want) && access(path, F_OK) && R.old_runs_removed == 1 && R.evicted == 1,
				   "rotate: the next run's files, its CONSENT last and its directory removed, and only then this run's oldest unpinned snapshot");
				free(tr.s); tr.s = NULL; tr.n = tr.cap = 0;
				O.cap_kb = 0; R.now_up = 77.5; rot_trace = &tr; rotate_mem(3 * one, 3, 0); rot_trace = NULL;
				w = 0;
				/* for memory: this run's 0002, once.txt (cmp order), once's CONSENT before this run's pin 0000; never 0003 (keep) */
				static const int o3[] = { 13, 18, 19 };
				for (size_t k = 0; k < NELEM(o3); k++) w += snprintf(want + w, sizeof want - (size_t)w, "%s/%s\n", t3, fa[o3[k]]);
				int logs = 1; for (int k = 14; k < 18; k++) { snprintf(path, sizeof path, "%s/%s", t3, fa[k]); logs &= !access(path, F_OK); }
				st(tr.s && !strcmp(tr.s, want) && logs && R.mem_trims == 3 && R.mem_trim_kb == 3 * one && R.mem_first_trim_up == 77.5,
				   "memory: the shortfall is deleted beyond the cap in rotation's order; the newest snapshot, this run's logs and CONSENT stay");
				free(tr.s); tr.s = NULL; tr.n = tr.cap = 0;
				O.cap_kb = 1; rotate();                                /* the cap alone, far below what is left */
				int keep_all = 1; for (int k = 15; k < 18; k++) { snprintf(path, sizeof path, "%s/%s", t3, fa[k]); keep_all &= !access(path, F_OK); }
				snprintf(path, sizeof path, "%s/%s", t3, fa[11]); int p0gone = access(path, F_OK) != 0;
				snprintf(path, sizeof path, "%s/%s", t3, fa[14]); int p3gone = access(path, F_OK) != 0;
				st(keep_all && p0gone && p3gone, "rotate: a cap below everything deletes every snapshot of this run, never its logs or CONSENT");
				free(tr.s); tr.s = NULL; tr.n = tr.cap = 0;
				O.cap_kb = 1000000; long t0 = R.mem_trims; rotate_mem(0, 3, 0);
				st(R.mem_trims == t0, "memory: no shortfall, under the cap — nothing is deleted");
				/* the reading, the shortfall and the pack gate */
				char mi[600]; snprintf(mi, sizeof mi, "%s/proc", t3); mkdir(mi, 0755);
				snprintf(mi, sizeof mi, "%s/proc/meminfo", t3);
				st_put(mi, "MemTotal:          58464 kB\nMemFree:            4128 kB\nMemAvailable:      17184 kB\nBuffers:              32 kB\n");
				const char *ssr = sys_root; sys_root = t3; int sres = O.mem_yield_kb;
				long av = mem_avail_read();
				O.mem_yield_kb = 20000;
				st(av == 17184 && mem_deficit(av, 0) == 2816 && mem_deficit(20000, 0) == 0 && mem_deficit(-1, 0) == 0 &&
				   mem_deficit(5000, 0) == 15000 && mem_deficit(12000, 1000) == 8000 && (O.mem_yield_kb = 0, mem_deficit(100, 0) == 0),
				   "memory: MemAvailable is read from /proc/meminfo; the shortfall is the yield level - the READING (not the rest level), none unread or off");
				O.mem_yield_kb = 20000;
				st(mem_deficit(15000, 11000) == MEM_FLOOR_KB + 11000 - 15000 && mem_deficit(15000, 20000 - MEM_FLOOR_KB) == 5000 &&
				   mem_deficit(30000, 25000) == MEM_FLOOR_KB + 25000 - 30000,
				   "memory: a fall since the last reading steeper than the measured step raises the level to the floor + that fall");
				O.mem_yield_kb = 5000;
				st(mem_floor() == 5000 && mem_deficit(4000, 0) == 1000, "memory: the floor is never above the yield level");
				O.mem_yield_kb = 20000;
				R.mem_dip = 1; R.pack_deferred = 0; pack_owed = 0;
				int g1 = pack_gate(1, 0), g2 = pack_gate(1, 0), d1 = (int)R.pack_deferred, g3 = pack_gate(1, 1);
				R.mem_dip = 0; int g4 = pack_gate(0, 0), g5 = pack_gate(0, 0);
				st(!g1 && !g2 && d1 == 1 && g3 && !pack_gate(0, 0) && (R.mem_dip = 1, !pack_gate(1, 0)) && (R.mem_dip = 0, pack_gate(0, 0)) && !g4 && !g5,
				   "memory: a pack due while memory is low is put off once (counted once) and made at the first tick it is back; an explicit one never waits");
				/* an episode: low -> one start line, at the yield level + MEM_BACK_KB -> one end line */
				mem_reset(); runst_reset(0); pin(0); R.tick = 3; O.cap_kb = 1000000;
				snprintf(path, sizeof path, "%s/%s/0009.txt", t3, rn[2]); write_file(path, blk, sizeof blk);
				int e0 = mem_episode; mem_tick(3); int e1 = mem_episode;
				st_put(mi, "MemAvailable:      20500 kB\n"); mem_tick(3); int e2 = mem_episode;
				char mi2[64]; snprintf(mi2, sizeof mi2, "MemAvailable:      %d kB\n", 20000 + MEM_BACK_KB); st_put(mi, mi2); mem_tick(3); int e3 = mem_episode;
				st(!e0 && e1 && e2 && !e3 && R.mem_trims >= 1 && R.mem_low_ticks == 1 && R.mem_min_avail_kb == 17184,
				   "memory: an episode starts with the first deletion and ends only MEM_BACK_KB over the yield level");
				/* INDEX.txt's memory line: only when something was deleted for memory, a pack put off or an earlier run's files removed */
				struct flist ef = { 0 }; struct sb ix1 = { 0 }, ix2 = { 0 };
				int spd = pw_daemon; pw_daemon = 1; const char *sst = O.status; O.status = "";
				index_build(&ix1, &ef, &ef, &ef, 0);
				R.mem_trims = 0; R.pack_deferred = 0; R.old_files = 0; index_build(&ix2, &ef, &ef, &ef, 0);
				st(ix1.s && strstr(ix1.s, "\nmemory yield_kb=20000 trims=") && strstr(ix1.s, " requests=0 given_kb=0\n") && ix2.s && !strstr(ix2.s, "\nmemory "),
				   "report: INDEX.txt carries the memory line when the logger deleted for memory, and none when it did not");
				free(ix1.s); free(ix2.s); pw_daemon = spd; O.status = sst;
				sys_root = ssr; O.mem_yield_kb = sres; pack_owed = 0; mem_reset();
				O.dir = save_dir; O.cap_kb = save_cap;
				snprintf(path, sizeof path, "rm -rf '%s'", t3); if (system(path)) { /* best effort */ }
			} else st(0, "memory: cannot create a selftest directory under /tmp (BROKEN PROBE)");
			O.dir = save_dir; O.cap_kb = save_cap;
		} else st(0, "rotate: cannot create a selftest directory under /tmp (BROKEN PROBE)");
		runst_reset(0); run_dir[0] = 0;
	}
	st(!(O.status && !strncmp(O.status, O.dir, dl) && O.status[dl] == '/'), "the status file is outside the directory it describes");
	st(!O.personal, "personal data is OFF unless --collect-personal is given (consent is explicit)");
	const char *smc = mib_cli, *ssr = sys_root, *sub = ubus_path;   /* hermetic: no MIB build, no host /proc, no ubus */
	mib_cli = ""; sys_root = "/nonexistent-selftest"; ubus_path = "";
	const char *sap = as_path; as_path = "";                   /* hermetic: no assistant (st_assist runs its fake) */
	const char *spe = pe_path; pe_path = "";                   /* hermetic: no exporter (st_identity runs its fake) */
		{ const char *sod = omng_dir, *sot = ot_path; omng_dir = ""; ot_path = ""; st_personal(); omng_dir = sod; ot_path = sot; }   /* its own run: no omci-ng dir, no trace */
	{ const char *sot = ot_path; ot_path = ""; st_cred(); ot_path = sot; }
	st_cred_relearn();
	{ const char *sot = ot_path; ot_path = ""; st_omng(); ot_path = sot; }
	st_identity_docs();
	st_g1b_fix();
	st_reattack();
	st_logd();                                  /* logd's stream -> logread's lines */
	st_stall();
	st_otrace();
	st_kept();
	st_scrub();
	st_report();
	st_resets();                                /* INDEX.txt's `## mib resets` block */
	st_assist();                                /* assist.json, the Connection assistant's document, stripped */
	st_svcmap();                                /* service_map.json, omcid's Service Map, at the archive root */
	st_agentdoc();                              /* agent.json, the agent API's experiments, at the archive root */
	st_drops();                                 /* drops.json, omci_ngd's frozen drop records, at the archive root */
	st_flash();                                 /* flash_health.json, the stick's SPI flash part, at the archive root */
	st_model();                                 /* model.json, the model section, at the archive root */
	st_identity();                              /* profile.json (the identity's export) and library.json, at the archive root */
	{ const char *sod = omng_dir, *sot = ot_path; omng_dir = ""; ot_path = ""; st_gem(); omng_dir = sod; ot_path = sot; }   /* per-GEM traffic: no omci-ng dir, no trace */
	{ const char *sod = omng_dir, *sot = ot_path; omng_dir = ""; ot_path = ""; st_bp(); omng_dir = sod; ot_path = sot; }    /* per-bridge-port traffic */
	st_cpu();                                   /* SMP: per-CPU busy, affinity, the island's and the EEPROM engine's files */
	st_proc_tier();
	st_rxev();                                  /* mod_optic's receive-path event counters, every tick + the step trace */
	st_uptime();                                /* the boot clock read as /proc/uptime shows it */
	st_island();                                /* pack() off the island's CPU0 pin */
	{ const char *sod = omng_dir, *sot = ot_path; omng_dir = ""; ot_path = ""; st_change(); omng_dir = sod; ot_path = sot; }
	st_steptrace();                             /* the step trace: written on a PLOAM state change and on SIGUSR2 */
	st_steptrace_mask();
	st_oom_paths();
	st_dark_baseline();                                 /* the dark baseline's one slow snapshot with the slow tier off; none while lit */
	st_o5_unsettled();                                 /* slow snapshots IN O5 on a line whose O5 never settles; traces age with their tick */
	st_spawn();
	st_cloexec();                               /* every descriptor the daemon keeps is close-on-exec */
	st_md5();
	st_chip_files();
	st_stop_budget();                                  /* the stop budget; pins and the dark baseline under memory trimming */
	st_mem_yield();                                  /* the reactive yield and the memory-request door */
	st_stop_reserve();                                  /* a stopping logger reads memory; the tree it leaves holds the reserve */
	st_pack();
	{ const char *sod = omng_dir, *sot = ot_path; omng_dir = ""; ot_path = ""; st_health(); omng_dir = sod; ot_path = sot; }
	{ /* every child start's audit (st_fd_audit, inside each start of the selftest) — last, when every start is counted */
		if (st_fd_open_bad) printf("  (first: %s)\n", st_fd_bad_what);
		char m[160]; snprintf(m, sizeof m, "spawn: at every child start of the selftest (%ld) the logger held no descriptor without close-on-exec", st_fd_audits);
		st(st_fd_audits >= 20 && !st_fd_open_bad, m);
	}
	mib_cli = smc; sys_root = ssr; ubus_path = sub; as_path = sap; pe_path = spe;
	free(p.e);
	printf("pon_watch selftest %s\n", st_fail ? "FAILED" : "PASSED");
	return st_fail ? 2 : 0;
}

#endif /* PW_SELFTEST */
/* ------------------------------------------------------------------ main */
static void on_usr1(int s) { (void)s; pack_now = 1; }
static void on_usr2(int s) { (void)s; st_dump_now = 1; }
static void st_dump(long tick, const char *why)
{
	if (!run_dir[0]) return;
	char p[600]; snprintf(p, sizeof p, "%s/steptrace_%04ld.txt", run_dir, tick);
	struct sb f = { 0 };
	unsigned long was_n = st_dumped_n; long was_tick = st_dumped_tick;
	struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
	uint32_t now = (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000L);
	char since[96] = "";
	if (st_dumped_tick >= 0) snprintf(since, sizeof since, " after those of steptrace_%04ld.txt (the previous trace),", st_dumped_tick);
	sb_printf(&f, "# pon_watch step trace: %s · seconds on CLOCK_MONOTONIC (events.json mono_ms / 1000), now %u.%03u · the steps%s at most the last %u s, of %lu events"
	        " · ev: S step, I driver call begin, i driver call end, F program started, X program reaped (exit, user / system CPU ms,"
	        " major faults, command), m MemAvailable, M memory trim\n",
	        why, now / 1000, now % 1000, since, ST_KEEP_MS / 1000, st_n);
	unsigned long from = st_n > ST_N ? st_n - ST_N : 0;
	if (st_dumped_n > from) from = st_dumped_n;
	st_dumped_n = st_n; st_dumped_tick = tick;
	for (unsigned long i = from; i < st_dumped_n; i++) {
		const struct st_ent *e = &st_ring[i % ST_N];
		if (now - e->ms > ST_KEEP_MS) continue;
		sb_printf(&f, "%u.%03u cpu%u %c %s\n", e->ms / 1000, e->ms % 1000, e->cpu, e->ev, e->txt);
	}
	/* mod_optic's receive-path event counters at the dump — each kind's newest events, on this trace's clock (ms) */
	char rp[600]; snprintf(rp, sizeof rp, "%s/optic/rx_events", proc_root);
	struct sb r = { 0 }; sb_file(&r, rp);
	if (r.s) {
		sb_printf(&f, "# rx_events at the dump (%s: counts since the optic driver loaded, times in ms on this trace's clock):\n", rp);
		char *save = NULL;
		for (char *ln = strtok_r(r.s, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) sb_printf(&f, "# %s\n", ln);
	}
	free(r.s);
	char lp[600]; snprintf(lp, sizeof lp, "%s/onu/lof_events", proc_root);
	struct sb l = { 0 }; sb_file(&l, lp);
	if (l.s) {
		sb_printf(&f, "# lof_events at the dump (%s: the gtc_ds interrupt's own stamps, seconds on this trace's clock):\n", lp);
		char *save = NULL;
		for (char *ln = strtok_r(l.s, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) sb_printf(&f, "# %s\n", ln);
	}
	free(l.s);
	pd_mask(&f);
	if (write_file(p, f.s, f.n)) {
		fprintf(stderr, "[pon_watch] cannot write %s: %s\n", p, strerror(errno));
		st_dumped_n = was_n; st_dumped_tick = was_tick;
	}
	free(f.s);
}
/* after each snapshot: the PLOAM state's entry time (ploamsg elapsed_msec) moved since the previous tick = a state change, even
   one undone within the 5 s between two ticks — write the trace; and SIGUSR2's request */
static void st_check(long n)
{
	const char *el = kv_get("ploamsg", "elapsed_msec");
	int usr2 = st_dump_now; st_dump_now = 0;
	if (*el && *st_prev && strcmp(el, st_prev)) {
		char w[176]; snprintf(w, sizeof w, "the PLOAM state's entry time moved %s -> %s ms (now O%s, before O%s)%s", st_prev, el,
		                     kv_get("ploamsg", "curr_state"), kv_get("ploamsg", "previous_state"), usr2 ? " + SIGUSR2" : "");
		st_dump(n, w);
	} else if (usr2) st_dump(n, "SIGUSR2");            /* one file per tick: a second dump would replace the first's steps */
	if (*el) snprintf(st_prev, sizeof st_prev, "%s", el);
}
static void usage(FILE *f)
{
	fputs("usage: pon_watch [options] [--daemon | --once [FILE] | --pack-only | --scrub-omci FILE | --plan | --plan-dump | --selftest]\n"
	      "  (--selftest exists in a test build of this program only; without it, exit 2)\n"
	      "  -i, --interval SEC      seconds between snapshots (5)\n"
	      "  -s, --slow-every N      run the slow tier every Nth tick (12 ⇒ 60 s); 0 = off: then only once per\n"
	      "                          dark stretch, after 300 s of dark — the dark baseline. The CHANGE tier (static\n"
	      "                          configuration) runs on a slow tick when the MIB key settles on a new value, at the latest\n"
	      "                          at the 10th slow tick, and every 10th from the 2nd when there is no MIB key\n"
	      "  credentials (passwords, keys, the LOID, goi_config, the recorder's ME list) are blanked in BOTH modes\n"
	      "  -d, --dir DIR           snapshot directory (/tmp/pon_watch) — tmpfs IS RAM\n"
	      "  -c, --cap-kb KB         cap on the whole tree, oldest snapshot deleted first (4096; 0 = none); an earlier run's\n"
	      "                          files go, once its snapshots are gone, before this run loses any; this run's logs never\n"
	      "      --mem-yield-kb KB   MemAvailable is read once a second; under KB the history (never the pins, logs, BUILD/PLAN\n"
	      "                          or the newest snapshot) is deleted in the same order until it is back (" PW_STR(MEM_YIELD_KB) "; 0 = off)\n"
	      "      --yield-dir DIR     where a program asks the logger for memory before a big /tmp write (" YIELD_DIR "; '' = off)\n"
	      "      --latch            ALSO poll gtcag — it CLEARS latched alarms omcid reports (off)\n"
	      "      --collect-personal  the user CONSENTS to personal data in the log: GPON serial, MACs, IPs, host names,\n"
	      "                          a LOID in a log line unmasked (off: masked before anything is written; passwords, keys,\n"
	      "                          and the LOID in UCI / JSON / the MIB are never collected, either way)\n"
	      "      --no-dmesg | --no-logread | --no-proc   skip that part of the snapshot (--no-proc: the /proc/driver dumps,\n"
	      "                          the optic receive-path event counters (every tick),\n"
	      "                          the kernel counter files with /proc/gpon_island and the EEPROM engine's stats, the\n"
	      "                          interface statistics and the ubus documents)\n"
	      "      --omci-ng-dir DIR   omci-utils-ng status documents, DIR/*.json, collected every slow tick (/var/run/omci-ng;\n"
	      "                          '' = off): ONLY the stripper's output — every field the schema does not class diagnostic\n"
	      "                          removed (--keep-personal with --collect-personal), secret fields always; a failure is a note.\n"
	      "                          The MIB key is DIR/omcid.json's mib_state (the running omcid's); when it has settled on a\n"
	      "                          new value: `--omci-mib --build` and a change-tier pass\n"
	      "      --schema PATH       the stripper's schema (/usr/share/omci-ng/status_schema_v1.json; the stripper is built in)\n"
	      "      --omci-trace PATH   the OMCI recording's reader (" OMNG_BIN_OMCI_TRACE "; '' = off), run every slow tick:\n"
      "                          what was recorded since the last read (the first time the last " PW_STR(OT_LAST) " messages);\n"
      "                          run with --mask (every byte omci_trace marks secret is blanked before it prints),\n"
      "                          credentials blanked again by pon_watch (both modes); without --collect-personal the\n"
      "                          service structure is kept and identity / address values are masked (ME_STRUCT)\n"
	      "      --omci-mib PATH     the MIB's producer (/usr/bin/omci_mib; '' = no build): the MIB's ONE source is\n"
	      "                          <omci-ng dir>/mib.json, collected into <run>/mib.log each time it changed, through the\n"
	      "                          stripper (tool mib: the service structure without consent, --keep-personal with it)\n"
	      "  -p, --pack FILE         report archive, rewritten every --pack-every slow ticks, at SIGUSR1 and at a stop\n"
	      "                          ('' = off; /tmp/pon_report.tgz)\n"
	      "      --pack-level N      gzip level 0-9 (6)      --pack-every N   every Nth slow tick (5); SIGUSR1 = now\n"
	      "  -P, --plan-file FILE    load the verb plan from FILE (format: --plan-dump) instead of the built-in one\n"
	      "      --status FILE       daemon state as JSON, rewritten every tick (/var/run/pon_watch.json; '' = off)\n"
	      "      --defer-start SEC   write BUILD.txt and the first pack SEC after start, not at start (60; 0 = at start):\n"
	      "                          keeps their CPU out of the boot tail; SIGUSR1 or a stop before then still packs everything\n"
	      "      --guide PATH        the reader's guide packed as README.md at the archive root (/usr/share/pon_watch/README.md;\n"
	      "                          missing = a one-line note); every pack also carries INDEX.txt (runs, ticks, files, timeline,\n"
	      "                          each MIB reset with the request right before it)\n"
	      "      --assist PATH       the Connection assistant (/usr/bin/omci_assist; '' = off): each pack runs it with --json\n"
	      "                          and stores its document as assist.json, ONLY through the stripper (tool assist)\n"
	      "                          each pack also stores profile.json (`omng profile export --json`: the identity in force,\n"
	      "                          whole with consent, only based_on and the change rows of diagnostic values without) and\n"
	      "                          library.json (the identity library, through the stripper: tool library)\n"
	      "      --pack-only         re-pack --dir into --pack once and exit; touches no device (for a STOPPED logger)\n"
	      "      --scrub-omci FILE   print FILE (an OMCI log: this unit's, or another ONT's) as a report made\n"
	      "                          WITHOUT personal data exports it (omci_trace --mask --hex, the line filter, pd_mask); touches no\n"
	      "                          device, runs beside a running logger; with --pcap: its messages\n"
	      "                          as a pcap file for Wireshark, the same values masked\n"
	      "      --onu-dev PATH | --optic-dev PATH   device nodes (/dev/onu0, /dev/optic0)\n"
	      "  exit: 0 ok · 1 snapshot incomplete (--once) · 2 BROKEN PROBE · 3 refused (unsafe plan / bad option)\n", f);
}
#define OPT_ERR_MAX 8
static char opt_err[OPT_ERR_MAX][200]; static int nopt_err;
static int intarg(const char *s, int lo, int hi, const char *name, int keep)
{
	char *e; long v = strtol(s, &e, 10);
	if (*s == 0 || *e || v < lo || v > hi) {
		if (nopt_err < OPT_ERR_MAX)
			snprintf(opt_err[nopt_err++], sizeof opt_err[0], "%s: '%s' is not an integer in %d..%d|%d", name, s, lo, hi, keep);
		return keep;
	}
	return (int)v;
}
static const char *lock_path = "/var/run/pon_watch.lock";
static int lock_fd = -1, lock_dir_fd = -1;                    /* held open until exit: the kernel releases both locks */
static long lock_holder(int fd)
{
	char b[24] = ""; ssize_t n = pread(fd, b, sizeof b - 1, 0);
	if (n > 0) b[n] = 0;
	long pid = atol(b);
	return pid > 0 ? pid : -1;
}
static int pw_lock(void)
{
	if (lock_path && *lock_path) {
		lock_fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
		if (lock_fd < 0) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot open the lock file %s: %s\n", lock_path, strerror(errno)); return 2; }
		if (flock(lock_fd, LOCK_EX | LOCK_NB)) {
			if (errno != EWOULDBLOCK) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot lock %s: %s\n", lock_path, strerror(errno)); return 2; }
			long h = lock_holder(lock_fd);
			char who[40] = ""; if (h > 0) snprintf(who, sizeof who, " (pid %ld)", h);
			fprintf(stderr, "[pon_watch] not started: a logger is already running%s, and a second one would delete its files. "
			        "The running one is left as it is\n", who);
			return 3;
		}
		char b[24]; int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
		if (ftruncate(lock_fd, 0) || pwrite(lock_fd, b, (size_t)n, 0) != n) { /* only the refusal's quote is lost */ }
	}
	if (mkdir(O.dir, 0755) && errno != EEXIST) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot mkdir %s\n", O.dir); return 2; }
	lock_dir_fd = open(O.dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (lock_dir_fd < 0) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot open %s: %s\n", O.dir, strerror(errno)); return 2; }
	if (flock(lock_dir_fd, LOCK_EX | LOCK_NB)) {
		if (errno != EWOULDBLOCK) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot lock %s: %s\n", O.dir, strerror(errno)); return 2; }
		fprintf(stderr, "[pon_watch] not started: another logger writes %s, and a second one would delete its files. "
		        "It is left as it is\n", O.dir);
		return 3;
	}
	return 0;
}
int main(int argc, char **argv)
{
	enum { M_DAEMON, M_ONCE, M_PLAN, M_DUMP, M_SELFTEST, M_PACK, M_SCRUB } mode = M_DAEMON;
	const char *scrub_in = NULL; int scrub_pcap = 0;
	const char *once_out = NULL;
	static const struct option lo[] = {
		{ "interval", 1, 0, 'i' }, { "slow-every", 1, 0, 's' }, { "dir", 1, 0, 'd' }, { "cap-kb", 1, 0, 'c' },
		{ "latch", 0, 0, 'L' }, { "no-dmesg", 0, 0, 1 }, { "no-logread", 0, 0, 2 },
		{ "no-proc", 0, 0, 3 }, { "pack", 1, 0, 'p' }, { "pack-level", 1, 0, 4 }, { "pack-every", 1, 0, 5 },
		{ "plan-file", 1, 0, 'P' }, { "onu-dev", 1, 0, 6 }, { "optic-dev", 1, 0, 7 }, { "daemon", 0, 0, 8 },
		{ "once", 0, 0, 9 }, { "plan", 0, 0, 10 }, { "plan-dump", 0, 0, 11 }, { "selftest", 0, 0, 12 },
		{ "status", 1, 0, 13 }, { "pack-only", 0, 0, 14 }, { "collect-personal", 0, 0, 15 },
		{ "omci-ng-dir", 1, 0, 16 }, { "schema", 1, 0, 17 }, { "omci-trace", 1, 0, 18 },
		{ "defer-start", 1, 0, 21 }, { "guide", 1, 0, 22 }, { "omci-mib", 1, 0, 23 },
		{ "mem-yield-kb", 1, 0, 24 }, { "yield-dir", 1, 0, 26 }, { "assist", 1, 0, 27 },
		{ "scrub-omci", 1, 0, 28 }, { "pcap", 0, 0, 29 },
#ifdef PW_TEST_SEAM
		{ "lock", 1, 0, 25 },                                 /* a test build's lock file (pw_lock, the test seam above) */
#endif
		{ "help", 0, 0, 'h' }, { 0, 0, 0, 0 } };
	int c;
	while ((c = getopt_long(argc, argv, "i:s:d:c:p:P:h", lo, NULL)) != -1) {
		switch (c) {
		case 'i': O.interval = intarg(optarg, 1, 86400, "--interval", O.interval); break;
		case 's': O.slow_every = intarg(optarg, 0, 100000, "--slow-every", O.slow_every); break;
		case 'd': O.dir = optarg; break;
		case 'c': O.cap_kb = intarg(optarg, 0, 1 << 20, "--cap-kb", O.cap_kb); break;
		case 'L': O.latch = 1; break;
		case 1: O.dmesg = 0; break;
		case 2: O.logread = 0; break;
		case 3: O.proc = 0; break;
		case 'p': O.pack = optarg; break;
		case 4: O.pack_level = intarg(optarg, 0, 9, "--pack-level", O.pack_level); break;
		case 5: O.pack_every = intarg(optarg, 1, 100000, "--pack-every", O.pack_every); break;
		case 'P': O.plan_file = optarg; break;
		case 6: O.onu_dev = optarg; break;
		case 7: O.optic_dev = optarg; break;
		case 8: mode = M_DAEMON; break;
		case 9: mode = M_ONCE; break;
		case 10: mode = M_PLAN; break;
		case 11: mode = M_DUMP; break;
		case 12: mode = M_SELFTEST; break;
		case 13: O.status = optarg; break;
		case 14: mode = M_PACK; break;
		case 15: O.personal = 1; break;
		case 16: omng_dir = optarg; break;
		case 18: ot_path = optarg; break;
		case 21: O.defer_s = intarg(optarg, 0, 3600, "--defer-start", O.defer_s); break;
		case 22: O.guide = optarg; break;
		case 23: mib_cli = optarg; break;
		case 24: O.mem_yield_kb = intarg(optarg, 0, 1 << 20, "--mem-yield-kb", O.mem_yield_kb); break;
		case 26: O.yield_dir = optarg; break;
#ifdef PW_TEST_SEAM
		case 25: lock_path = optarg; break;
#endif
		case 27: as_path = optarg; break;
		case 28: mode = M_SCRUB; scrub_in = optarg; break;
		case 29: scrub_pcap = 1; break;
		case 17: strip_schema = optarg; break;
		case 'h': usage(stdout); return 0;
		default: usage(stderr); return 3;
		}
	}
	if (mode == M_ONCE && optind < argc) once_out = argv[optind++];
	if (optind < argc) { fprintf(stderr, "[pon_watch] unexpected argument '%s'\n", argv[optind]); usage(stderr); return 3; }
	const int daemon_mode = mode == M_DAEMON;
	for (int i = 0; i < nopt_err; i++) {
		char *bar = strrchr(opt_err[i], '|'); if (bar) *bar++ = 0;
		if (daemon_mode) fprintf(stderr, "[pon_watch] %s — the logger runs with %s instead\n", opt_err[i], bar ? bar : "the built-in value");
		else fprintf(stderr, "[pon_watch] %s\n", opt_err[i]);
	}
	if (nopt_err && !daemon_mode) return 3;
	if (mode == M_SELFTEST) {
#ifdef PW_SELFTEST
		return selftest();
#else
		fprintf(stderr, "[pon_watch] this build has no selftest (it is in the test build only)\n");   /* exit 2: BROKEN PROBE */
		return 2;
#endif
	}
#ifdef PW_TEST_SEAM
	if (getenv("PW_TEST_SYSROOT")) sys_root = getenv("PW_TEST_SYSROOT");   /* the lifecycle test's /proc/meminfo (test builds only) */
	if (getenv("PW_TEST_OMNG")) pe_path = getenv("PW_TEST_OMNG");          /* the identity export's program (test builds only) */
#endif

	/* the plan: built-in unless --plan-file; validated either way, and an unsafe plan never runs. A plan file the DAEMON cannot use
	   (unreadable, unparsable, unsafe) is refused and the daemon logs with the built-in plan instead of exiting into procd's respawn
	   loop; every other mode refuses it (exit 3), as before */
	struct plan plan = { 0 };
	if (O.plan_file) {
		struct sb t = { 0 }; sb_file(&t, O.plan_file);
		int bad = 0;
		if (!t.s) { fprintf(stderr, "[pon_watch] cannot read plan file %s\n", O.plan_file); bad = 1; }
		else if (plan_parse(&plan, t.s, O.plan_file, stderr)) bad = 1;
		else if (plan_validate(&plan, stderr)) { fprintf(stderr, "[pon_watch] REFUSED: the plan breaks a safety rule (above)\n"); bad = 1; }
		free(t.s);
		if (bad && !daemon_mode) return 3;
		if (bad) {
			fprintf(stderr, "[pon_watch] the plan file %s is not used — the logger runs with its built-in plan\n", O.plan_file);
			free(plan.e); memset(&plan, 0, sizeof plan); O.plan_file = NULL;
		}
	}
	if (!O.plan_file && plan_parse(&plan, BUILTIN_PLAN, "built-in", stderr)) return 3;
	if (plan_validate(&plan, stderr)) { fprintf(stderr, "[pon_watch] REFUSED: the plan breaks a safety rule (above)\n"); return 3; }
	size_t dl = strlen(O.dir);
	if (O.pack && *O.pack && !strncmp(O.pack, O.dir, dl) && O.pack[dl] == '/') {
		fprintf(stderr, "[pon_watch] REFUSED: --pack %s is inside --dir %s (it would pack itself)%s\n", O.pack, O.dir,
		        daemon_mode ? " — the logger runs with no report archive" : "");
		if (!daemon_mode) return 3;
		O.pack = "";
	}
	if (O.status && *O.status && !strncmp(O.status, O.dir, dl) && O.status[dl] == '/') {
		fprintf(stderr, "[pon_watch] REFUSED: --status %s is inside --dir %s (it would be packed and rotated)%s\n", O.status, O.dir,
		        daemon_mode ? " — the logger runs with no status file" : "");
		if (!daemon_mode) return 3;
		O.status = "";
	}
	if (mode == M_SCRUB) return scrub_omci(scrub_in, scrub_pcap);
	if (mode == M_PACK) {                               /* no device, no plan run, no status write: the archive only */
		if (!O.pack || !*O.pack) { fprintf(stderr, "[pon_watch] --pack-only: no --pack file\n"); return 3; }
		report_purge();                                 /* consent off — a report not shown to be without it goes first */
		pack_tmp_sweep();                               /* what a pack killed mid-write left, every mode */
		struct stat st;
		if (stat(O.dir, &st) || !S_ISDIR(st.st_mode)) { fprintf(stderr, "[pon_watch] BROKEN PROBE: %s is not a directory\n", O.dir); return 2; }
		if (!O.personal) {                              /* a stopped logger has no next start — its consent runs go now */
			int lk = open(O.dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
			if (lk >= 0 && !flock(lk, LOCK_EX | LOCK_NB)) {
				int g = consent_purge(NULL);
				if (g) printf("[pon_watch] removed %d earlier run(s) recorded with personal data (consent is off now)\n", g);
			}
			if (lk >= 0) close(lk);                     /* (closing drops the lock) */
		}
		if (pack()) { fprintf(stderr, "[pon_watch] --pack-only: cannot write %s\n", O.pack); return 2; }
		printf("[pon_watch] packed %s (%ld KB)\n", O.pack, R.pack_kb);
		return 0;
	}
	if (mode == M_PLAN) { print_plan(stdout, &plan); return 0; }
	if (mode == M_DUMP) { dump_plan(stdout, &plan, 0); return 0; }
	if (daemon_mode) { int lr = pw_lock(); if (lr) return lr; }   /* one logger per unit, one per tree (pw_lock) */
	if (daemon_mode) {
		/* THE FIRST READING BEFORE ANYTHING ELSE. Whatever is in the tree now is an earlier logger's (run_dir is not made
		   yet), and that logger is gone: its history is given back to the yield level at once — not after the credential read,
		   pd_learn's child and the first snapshot's children (seconds, more under the reclaim a short unit is in) — and every
		   wait point from here on reads memory (pw_daemon). */
		runst_reset(uptime_s());
		pw_daemon = 1;
		mem_check(-1);
	}

	cli_buf = xmalloc(PW_ONU_BUF > PW_OPTIC_BUF ? PW_ONU_BUF : PW_OPTIC_BUF);
	island_mask_save();                                 /* the mask before the island's pin (no driver call yet) */
	fd_onu = pw_dev_open(O.onu_dev);
	fd_optic = pw_dev_open(O.optic_dev);
	if (fd_onu < 0) { fprintf(stderr, "[pon_watch] BROKEN PROBE: %s: %s — is mod_onu loaded?\n", O.onu_dev, strerror(errno)); return 2; }
	if (fd_optic < 0) fprintf(stderr, "[pon_watch] ⚠ %s: %s — optic verbs will be MISSING\n", O.optic_dev, strerror(errno));
	signal(SIGPIPE, SIG_IGN);
	signal(SIGTERM, on_term); signal(SIGINT, on_term);
	cred_watch_start(pw_test_root());                   /* watch first — a write from here on is seen (cred_refresh) */
	report_learned = 1;
	cred_learn(1);                                      /* the unit's serial digits and credential values, BOTH modes */
	if (!O.personal) pd_learn();                        /* roles, the unit's MACs/node name — in memory only */

	if (mkdir(O.dir, 0755) && errno != EEXIST) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot mkdir %s\n", O.dir); return 2; }
	if (mode == M_ONCE) {
		char d[512], b[600];
		snprintf(d, sizeof d, "%s/once", O.dir); mkdir(d, 0755); consent_mark(d);
		snprintf(b, sizeof b, "%s/once.txt", d);
		O.slow_every = 1;                                   /* a one-shot is a full snapshot */
		once_mode = 1;                                      /* ... the change tier included */
		int m = snapshot(&plan, 0, b);
		struct stat st; stat(b, &st);
		if (once_out) {
			struct sb t = { 0 }; sb_file(&t, b); write_file(once_out, t.s ? t.s : "", t.n); free(t.s);
			printf("[pon_watch] %lld bytes -> %s\n", (long long)st.st_size, once_out);
		} else { struct sb t = { 0 }; sb_file(&t, b); if (t.s) fputs(t.s, stdout); free(t.s); printf("# [pon_watch] snapshot size %lld bytes\n", (long long)st.st_size); }
		return m ? 1 : 0;
	}

	/* daemon */
	char bootid[40] = "", tag[64], d[512], ts[32];
	read_str("/proc/sys/kernel/random/boot_id", bootid, sizeof bootid);
	char bid[9] = ""; int j = 0; for (int i = 0; bootid[i] && j < 8; i++) if (bootid[i] != '-') bid[j++] = bootid[i]; bid[j] = 0;
	utc_now(ts, sizeof ts, "%Y%m%dT%H%M%SZ");
	snprintf(tag, sizeof tag, "%s-%s", ts, bid);
	snprintf(d, sizeof d, "%s/%s", O.dir, tag);
	if (mkdir(d, 0755)) { fprintf(stderr, "[pon_watch] BROKEN PROBE: cannot mkdir %s\n", d); return 2; }
	snprintf(run_dir, sizeof run_dir, "%s", d);
	consent_mark(d);
	printf("[pon_watch] logging to %s every %ds (cap %dKB); report file: %s; %s\n", d, O.interval, O.cap_kb, O.pack && *O.pack ? O.pack : "none", pd_header());
	if (!O.personal) { int g = consent_purge(d); if (g) printf("[pon_watch] removed %d earlier run(s) recorded with personal data (consent is off now)\n", g); }
	report_purge();                                     /* the report file too, judged by its own INDEX.txt — before status_write */
	pack_tmp_sweep();                                   /* what a pack killed mid-write left, every mode — before status_write */
	fflush(stdout);
	plan_write(d, &plan);
	stop_in_ram = in_ram(O.dir) && (!O.pack || !*O.pack || in_ram(O.pack));
	pw_daemon = 1; build_done = 0;
	yield_start();                                      /* the memory-request door (after pw_lock: one logger answers) */
	if (!O.defer_s) build_ensure();
	R.tree_kb0 = R.tree_kb = walk(O.dir, NULL, NULL);
	status_write(1);                                    /* "starting": the page sees the daemon before tick 0 ends */
	signal(SIGUSR1, on_usr1); signal(SIGUSR2, on_usr2);   /* (SIGTERM / SIGINT: before the first child, above) */
	struct timespec next; clock_gettime(CLOCK_MONOTONIC, &next);
	int announced = 0, packed_once = 0; long slow_ticks = 0;
	for (long n = 0; !stop_flag; n++) {
		char b[600];
		snprintf(b, sizeof b, "%s/%04ld.txt", d, n);
		{
			struct stat rs;
			if (stat(d, &rs)) {
				if (mkdir(O.dir, 0755) && errno != EEXIST) { /* reported by the write below */ }
				if (!mkdir(d, 0755)) {
					consent_mark(d);
					fprintf(stderr, "[pon_watch] its directory %s was deleted by something else; it is made again (what was in it is gone)\n", d);
				}
			}
		}
		double up = uptime_s();
		PW_DOING("snapshot");
		tick_up = up; R.missing = snapshot(&plan, n, b); tick_up = -1;
		PW_DOING("tick end");
		int slow = snap_slow;                            /* what snapshot() ran (slow_due: the slow tier's ticks, or the dark baseline) */
		/* the rows the snapshot just emitted (kvs survive until the next snapshot) */
		track_stamp = kv_get("ploamsg", "elapsed_msec");
		track(up, n, slow, kv_get("ploamsg", "curr_state"), kv_get("gtcsg", "ds_state"));
		st_check(n);                                     /* the step trace: a PLOAM state change since the last tick, or SIGUSR2 */
		mem_tick(n);                                    /* rotation: the cap, and memory */
		if (build_due(uptime_s() - R.started_up)) build_ensure();   /* not held back by a pack put off for memory */
		int sched = O.slow_every > 0 && slow && slow_ticks++ % O.pack_every == 0;   /* the dark baseline schedules no pack */
		if (pack_gate(pack_due(sched, packed_once, uptime_s() - R.started_up, pack_now), pack_now)) {
			pk_abortable = !pack_now;                        /* a scheduled pack gives way to memory; SIGUSR1's never */
			PW_DOING("report pack");
			pack_now = 0; packed_once = 1;
			int pr = pack_report();
			pk_abortable = 0;
			if (!pr && !announced && O.pack && *O.pack) {
				char rt[128]; pack_refresh_text(rt, sizeof rt);
				struct stat st; if (!stat(O.pack, &st)) { printf("[pon_watch] report packed: %s (%lld KB) — %s\n", O.pack, (long long)(st.st_size + 1023) / 1024, rt); fflush(stdout); announced = 1; }
			}
		}
		R.now_up = uptime_s();
		status_write(1);
		/* start-to-start period: the interval is the snapshot RATE, whatever one snapshot costs */
		next.tv_sec += O.interval;
		struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
		if (now.tv_sec > next.tv_sec + O.interval) next = now;   /* fell behind (suspend, stall): do not burst */
		/* the sleep is a poll on the memory-request door, woken at least once a second to read MemAvailable (mem_service) */
		PW_DOING("sleep");
		while (!stop_flag && !pack_now) {
			clock_gettime(CLOCK_MONOTONIC, &now);
			long left = (long)(next.tv_sec - now.tv_sec) * 1000 + (next.tv_nsec - now.tv_nsec) / 1000000;
			if (left <= 0) break;
			struct pollfd yp = { yield_ifd, POLLIN, 0 };
			int r = poll(&yp, yield_ifd >= 0 ? 1 : 0, mem_due_ms((int)(left > MEM_POLL_MS ? MEM_POLL_MS : left)));
			mem_service(r > 0 && (yp.revents & POLLIN));
		}
	}
	stop_last_word();
	if (stop_flag) { printf("[pon_watch] stopped %ld ms after the signal%s\n", STOP_BUDGET_MS - stop_left_ms(),
	                        O.pack && *O.pack ? (R.pack_fail ? "; the last report pack FAILED" : "; report packed") : ""); fflush(stdout); }
	R.now_up = uptime_s();
	status_write(0);
	return 0;
}
