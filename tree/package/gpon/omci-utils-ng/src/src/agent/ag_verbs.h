/* SPDX-License-Identifier: GPL-2.0-only */
/* ag_verbs.h — generated from the agent reference's source: the verb table and every C verb's options (agent.c parses
 * with it and prints --help from it; GUIDE.md prints the same table). Do not edit. */
#ifndef AG_VERBS_H
#define AG_VERBS_H

enum { AGO_FLAG, AGO_U32, AGO_STR };
struct ag_opt { const char *name; u8 kind; u32 lo, hi; };      /* AGO_U32: lo..hi, hi 0 = no upper bound */
struct ag_verb { const char *name, *args; bool writes, sys, ucode; const struct ag_opt *opts; u32 nopts; };

static const struct ag_opt AGO_help[] = {
	{ "--all", AGO_FLAG, 0, 0 },
};
static const struct ag_opt AGO_state[] = {
	{ "--full", AGO_FLAG, 0, 0 },
};
static const struct ag_opt AGO_events[] = {
	{ "--since", AGO_STR, 0, 0 },
	{ "--wait", AGO_U32, 0, 25 },
	{ "--kinds", AGO_STR, 0, 0 },
	{ "--max", AGO_U32, 1, 1000 },
};
static const struct ag_opt AGO_trace[] = {
	{ "--since", AGO_U32, 0, 0 },
	{ "--last", AGO_U32, 1, 0 },
	{ "--from-ms", AGO_STR, 0, 0 },
	{ "--to-ms", AGO_STR, 0, 0 },
	{ "--seq", AGO_STR, 0, 0 },
	{ "--class", AGO_STR, 0, 0 },
	{ "--action", AGO_STR, 0, 0 },
	{ "--dir", AGO_STR, 0, 0 },
	{ "--raw", AGO_FLAG, 0, 0 },
	{ "--summary", AGO_FLAG, 0, 0 },
	{ "--wait", AGO_U32, 0, 25 },
};
static const struct ag_opt AGO_live[] = {
	{ "--since", AGO_U32, 0, 0 },
	{ "--last", AGO_U32, 1, 1440 },
	{ "--from-ms", AGO_STR, 0, 0 },
	{ "--metrics", AGO_STR, 0, 0 },
};
static const struct ag_opt AGO_history[] = {
	{ "--last", AGO_U32, 1, 1000 },
	{ "--id", AGO_STR, 0, 0 },
};
static const struct ag_opt AGO_report[] = {
	{ "--wait", AGO_U32, 0, 120 },
};
static const struct ag_opt AGO_issue[] = {
	{ "--symptom", AGO_STR, 0, 0 },
	{ "--kind", AGO_STR, 0, 0 },
	{ "--last", AGO_U32, 0, 50 },
	{ "--wait", AGO_U32, 0, 120 },
	{ "--submit", AGO_FLAG, 0, 0 },
	{ "--accept-one-way=github", AGO_FLAG, 0, 0 },
	{ "--country", AGO_STR, 0, 0 },
	{ "--isp", AGO_STR, 0, 0 },
	{ "--ont", AGO_STR, 0, 0 },
	{ "--olt-maker", AGO_STR, 0, 0 },
};
static const struct ag_opt AGO_inspect[] = {
	{ "--timeout", AGO_U32, 1, 25 },
};
static const struct ag_opt AGO_wait[] = {
	{ "--until", AGO_STR, 0, 0 },
	{ "--timeout", AGO_U32, 0, 3600 },
};
static const struct ag_opt AGO_model_report[] = {
	{ "--original", AGO_STR, 0, 0 },
	{ "--personal", AGO_FLAG, 0, 0 },
};

/* the inspect verb's programs: only these words run (help inspect) */
enum { AGR_FLAG, AGR_U32, AGR_WORD, AGR_ENUM, AGR_PATH };
struct ag_rd_opt { const char *name; u8 kind; const char *vals; bool req; };    /* AGR_ENUM: vals "a|b"; req: the form needs it */
struct ag_read { const char *name, *run, *pos; const struct ag_rd_opt *opts; u32 nopts; };   /* run "omng" = an applet; pos NULL or its positionals in order, space-separated: "mtd", "path", "e:a|b" */
static const struct ag_rd_opt AGR_omci_assist_0[] = {
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_omci_assist_1[] = {
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_omci_mib_2[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--text", AGR_FLAG, NULL, false },
	{ "--list", AGR_FLAG, NULL, false },
	{ "--share", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_omci_trace_3[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--assist", AGR_FLAG, NULL, false },
	{ "--raw", AGR_FLAG, NULL, false },
	{ "--mask", AGR_FLAG, NULL, false },
	{ "--no-mask", AGR_FLAG, NULL, false },
	{ "--since", AGR_U32, NULL, false },
	{ "--last", AGR_U32, NULL, false },
};
static const struct ag_rd_opt AGR_vlan_hw_4[] = {
	{ "--gem-ids", AGR_WORD, NULL, false },
	{ "--gem-max", AGR_U32, NULL, false },
};
static const struct ag_rd_opt AGR_qos_hw_5[] = {
	{ "--gem-ids", AGR_WORD, NULL, false },
	{ "--gem-max", AGR_U32, NULL, false },
	{ "--drops", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_us_grant_6[] = {
	{ "--window", AGR_U32, NULL, false },
	{ "--no-split", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_mgmt_probe_7[] = {
	{ "--window", AGR_U32, NULL, false },
	{ "--vlan", AGR_U32, NULL, false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_health_9[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--scan", AGR_ENUM, "none|linux|all", false },
};
static const struct ag_rd_opt AGR_slot_inspect_10[] = {
	{ "--slot", AGR_ENUM, "0|1", false },
};
static const struct ag_rd_opt AGR_stick_id_12[] = {
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_map_13[] = {
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_map_14[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--no-settings", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_map_15[] = {
	{ "--settings", AGR_ENUM, "own|today", false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_map_16[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--no-settings", AGR_FLAG, NULL, false },
	{ "--replace-other", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_map_17[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--boundary", AGR_U32, NULL, false },
	{ "--factory", AGR_FLAG, NULL, false },
	{ "--single", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_flash_map_18[] = {
	{ "--json", AGR_FLAG, NULL, true },
	{ "--plan", AGR_FLAG, NULL, false },
	{ "--sums", AGR_FLAG, NULL, false },
	{ "--part", AGR_ENUM, "all|uboot_env|uboot|image0|image1", false },
};
static const struct ag_rd_opt AGR_flash_test_19[] = {
	{ "--slot", AGR_ENUM, "free|0|1", false },
	{ "--patterns", AGR_WORD, NULL, false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_slot_verify_20[] = {
	{ "--slot", AGR_ENUM, "running|free|0|1", false },
	{ "--no-ecc", AGR_FLAG, NULL, false },
	{ "--timeout-ms", AGR_U32, NULL, false },
	{ "--compare", AGR_PATH, NULL, false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_unit_env_21[] = {
	{ "--archive", AGR_PATH, NULL, false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_unit_env_22[] = {
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_unit_env_23[] = {
	{ "--plan", AGR_FLAG, NULL, true },
	{ "--full", AGR_FLAG, NULL, false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_unit_env_24[] = {
	{ "--plan", AGR_FLAG, NULL, true },
	{ "--other-slot", AGR_FLAG, NULL, false },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_omci_qos_prov_25[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--text", AGR_FLAG, NULL, false },
	{ "--no-hw", AGR_FLAG, NULL, false },
	{ "--iop-mask", AGR_U32, NULL, false },
};
static const struct ag_rd_opt AGR_logread_26[] = {
	{ "-e", AGR_WORD, NULL, false },
	{ "-l", AGR_U32, NULL, false },
};
static const struct ag_rd_opt AGR_profile_27[] = {
	{ "--json", AGR_FLAG, NULL, false },
	{ "--operator", AGR_WORD, NULL, false },
	{ "--country", AGR_WORD, NULL, false },
};
static const struct ag_rd_opt AGR_profile_28[] = {
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_rd_opt AGR_profile_29[] = {
	{ "--plan", AGR_FLAG, NULL, true },
	{ "--json", AGR_FLAG, NULL, false },
};
static const struct ag_read AG_READS[] = {
	{ "omci_assist", "/usr/bin/omci_assist", NULL, AGR_omci_assist_0, ARRAY_LEN(AGR_omci_assist_0) },
	{ "omci_assist", "/usr/bin/omci_assist", "e:rescue", AGR_omci_assist_1, ARRAY_LEN(AGR_omci_assist_1) },
	{ "omci_mib", "/usr/bin/omci_mib", NULL, AGR_omci_mib_2, ARRAY_LEN(AGR_omci_mib_2) },
	{ "omci_trace", "omng", NULL, AGR_omci_trace_3, ARRAY_LEN(AGR_omci_trace_3) },
	{ "vlan_hw", "omng", NULL, AGR_vlan_hw_4, ARRAY_LEN(AGR_vlan_hw_4) },
	{ "qos_hw", "omng", NULL, AGR_qos_hw_5, ARRAY_LEN(AGR_qos_hw_5) },
	{ "us_grant", "omng", NULL, AGR_us_grant_6, ARRAY_LEN(AGR_us_grant_6) },
	{ "mgmt_probe", "omng", NULL, AGR_mgmt_probe_7, ARRAY_LEN(AGR_mgmt_probe_7) },
	{ "goi_decode", "omng", NULL, NULL, 0 },
	{ "flash_health", "omng", NULL, AGR_flash_health_9, ARRAY_LEN(AGR_flash_health_9) },
	{ "slot_inspect", "omng", "mtd", AGR_slot_inspect_10, ARRAY_LEN(AGR_slot_inspect_10) },
	{ "uboot_inspect", "omng", NULL, NULL, 0 },
	{ "stick_id", "omng", NULL, AGR_stick_id_12, ARRAY_LEN(AGR_stick_id_12) },
	{ "flash_map", "omng", "e:show|status", AGR_flash_map_13, ARRAY_LEN(AGR_flash_map_13) },
	{ "flash_map", "omng", "e:copy e:plan", AGR_flash_map_14, ARRAY_LEN(AGR_flash_map_14) },
	{ "flash_map", "omng", "e:start e:plan", AGR_flash_map_15, ARRAY_LEN(AGR_flash_map_15) },
	{ "flash_map", "omng", "e:upgrade e:plan path", AGR_flash_map_16, ARRAY_LEN(AGR_flash_map_16) },
	{ "flash_map", "omng", "e:layout e:plan", AGR_flash_map_17, ARRAY_LEN(AGR_flash_map_17) },
	{ "flash_map", "omng", "e:backup", AGR_flash_map_18, ARRAY_LEN(AGR_flash_map_18) },
	{ "flash_test", "omng", "e:plan|status", AGR_flash_test_19, ARRAY_LEN(AGR_flash_test_19) },
	{ "slot_verify", "omng", NULL, AGR_slot_verify_20, ARRAY_LEN(AGR_slot_verify_20) },
	{ "unit_env", "omng", "e:plan", AGR_unit_env_21, ARRAY_LEN(AGR_unit_env_21) },
	{ "unit_env", "omng", "e:calgate e:status", AGR_unit_env_22, ARRAY_LEN(AGR_unit_env_22) },
	{ "unit_env", "omng", "e:envtest|rebuild", AGR_unit_env_23, ARRAY_LEN(AGR_unit_env_23) },
	{ "unit_env", "omng", "e:reset", AGR_unit_env_24, ARRAY_LEN(AGR_unit_env_24) },
	{ "omci_qos_prov", "/usr/bin/omci_qos_prov", NULL, AGR_omci_qos_prov_25, ARRAY_LEN(AGR_omci_qos_prov_25) },
	{ "logread", "/sbin/logread", NULL, AGR_logread_26, ARRAY_LEN(AGR_logread_26) },
	{ "profile", "omng", "e:export", AGR_profile_27, ARRAY_LEN(AGR_profile_27) },
	{ "profile", "omng", "e:list", AGR_profile_28, ARRAY_LEN(AGR_profile_28) },
	{ "profile", "omng", "e:import path", AGR_profile_29, ARRAY_LEN(AGR_profile_29) },
	{ "apk", "/usr/bin/apk", "e:info", NULL, 0 },
};

/* the status documents (status_schema_v1.json tools + _doc.json src): get doc:NAME takes the help doc.NAME
 * topic's name; file = its file under /var/run/omci-ng without .json; src = where a document that is NO file (file NULL)
 * comes from — a file's src is its path, derived from file (NULL here) */
struct ag_doc { const char *name, *file, *src; };
static const struct ag_doc AG_DOCS[] = {
	{ "uboot_env", "uboot_env", NULL },
	{ "cred_change", "cred_change", NULL },
	{ "monitor", "monitor", NULL },
	{ "sfp_i2c", "sfp_i2c", NULL },
	{ "omci_ngd", "ngd", NULL },
	{ "ngd_events", "events", NULL },
	{ "live", "live_now", NULL },
	{ "live_slow", NULL, "omng agent live (ubus call omci_ngd live, watch false)" },
	{ "live_inv", "live_inv", NULL },
	{ "qos_hw", NULL, "omng qos_hw" },
	{ "vlan_hw", NULL, "omng vlan_hw" },
	{ "slot_inspect", NULL, "omng slot_inspect /dev/mtdN --json" },
	{ "uboot_inspect", NULL, "omng uboot_inspect --json" },
	{ "mib", "mib", NULL },
	{ "qos_prov", NULL, "omci_qos_prov --json" },
	{ "us_grant", NULL, "omng us_grant --json" },
	{ "mgmt_probe", NULL, "omng mgmt_probe --json" },
	{ "flash_health", NULL, "omng flash_health --json" },
	{ "flash_test", "flash_test", NULL },
	{ "flash_map", "flash_map", NULL },
	{ "service_map", "service_map", NULL },
	{ "tv", "tv", NULL },
	{ "slot_verify", NULL, "/var/run/omci-ng/slot_verify.SLOT.json" },
	{ "omcid", "omcid", NULL },
	{ "persona", "persona", NULL },
	{ "owner", "owner", NULL },
	{ "omci_stats", "omci_stats", NULL },
	{ "olt_requests", "olt_requests", NULL },
	{ "model_report", NULL, "omng agent model_report --json" },
	{ "olt_asked", "olt_asked", NULL },
	{ "library", "library", NULL },
	{ "unit_env", NULL, "omng unit_env plan --json" },
	{ "unit_env_vars", NULL, "omng unit_env plan --json" },
	{ "unit_env_reset", "unit_env_reset", NULL },
	{ "unit_env_envtest", "unit_env_envtest", NULL },
	{ "unit_env_calgate", NULL, "omng unit_env calgate --json" },
	{ "stick_id", NULL, "omng stick_id --json" },
	{ "boot", "boot", NULL },
	{ "assist", NULL, "omci_assist --json" },
	{ "agent", "agent", NULL },
	{ "drops", "drops", NULL },
};

static const struct ag_verb VERBS[] = {
	{ "help", "[TOPIC[,TOPIC...]] [--all] [--json]", false, false, false, AGO_help, ARRAY_LEN(AGO_help) },
	{ "status", "[--json]", false, false, false, NULL, 0 },
	{ "state", "[--full] [--json]", false, false, false, AGO_state, ARRAY_LEN(AGO_state) },
	{ "events", "[--since C] [--wait S] [--kinds K,...] [--max N] [--json]", false, false, false, AGO_events, ARRAY_LEN(AGO_events) },
	{ "trace", "[--since C] [--last N] [--from-ms MS] [--to-ms TEXT] [--seq TEXT] [--class TEXT] [--action TEXT] [--dir up|down] [--raw] [--summary] [--wait S] [--json]", false, false, false, AGO_trace, ARRAY_LEN(AGO_trace) },
	{ "live", "[--since C] [--last N] [--from-ms MS] [--metrics LIST] [--json]", false, false, false, AGO_live, ARRAY_LEN(AGO_live) },
	{ "get", "TARGET... [--json]", false, false, false, NULL, 0 },
	{ "history", "[--last N] [--id EID] [--json]", false, false, false, AGO_history, ARRAY_LEN(AGO_history) },
	{ "report", "[--wait S] [--json]", false, false, false, AGO_report, ARRAY_LEN(AGO_report) },
	{ "issue", "--symptom TEXT [--kind bug|feature] [--last N] [--wait S] [--submit] [--accept-one-way=github] [--country TEXT] [--isp TEXT] [--ont TEXT] [--olt-maker TEXT] [--json]", true, false, false, AGO_issue, ARRAY_LEN(AGO_issue) },
	{ "inspect", "-- PROGRAM ARGS... [--timeout S] [--json]", false, false, false, AGO_inspect, ARRAY_LEN(AGO_inspect) },
	{ "wait", "--until TEXT [--timeout S] [--json]", false, false, false, AGO_wait, ARRAY_LEN(AGO_wait) },
	{ "telemetry", "[--json]", false, false, false, NULL, 0 },
	{ "model_report", "[--original yes|no|unknown] [--personal] [--json]", false, false, false, AGO_model_report, ARRAY_LEN(AGO_model_report) },
	{ "monitor_key", "[status|on|off|rotate|token] [--json]", false, false, false, NULL, 0 },
	{ "try", "CHANGE... [--dry-run] [--revert-after S] [--bounded] [--wait] [--permanent] [--keep-if-held] [--across-reboot] [--heartbeat S] [--join EID] [--note TEXT] [--i-understand] [--accept-one-way=DOOR] [--json]", true, false, true, NULL, 0 },
	{ "confirm", "[EID] [--json]", true, false, true, NULL, 0 },
	{ "revert", "[EID] [--force] [--why TEXT] [--i-understand] [--json]", true, false, true, NULL, 0 },
	{ "extend", "[EID] --by S [--json]", true, false, true, NULL, 0 },
	{ "do", "reregister|restart:SERVICE|reboot [--why TEXT] [--i-understand] [--json]", true, false, true, NULL, 0 },
	{ "run", "[--why TEXT] [--timeout S] [--accept-one-way=DOOR] [--json] -- COMMAND ARGS...", true, false, true, NULL, 0 },
	{ "timer", "[--json]", false, true, false, NULL, 0 },
	{ "boot", "[rest] [--json]", false, true, false, NULL, 0 },
	{ "off", "[--json]", false, true, false, NULL, 0 },
	{ "close", "revert timer|switch, or keep timer [--why TEXT] [--trigger deadline|refused|disabled] [--json]", false, true, true, NULL, 0 },
	{ "collect", "EID [--json]", false, true, true, NULL, 0 },
	{ "fingerprint", "[--json]", false, true, false, NULL, 0 },
	{ "auth", "[--json]", false, true, false, NULL, 0 },
	{ "idle", "[--json]", false, true, false, NULL, 0 },
	{ "doc", "[--json]", false, true, true, NULL, 0 },
};

#endif
