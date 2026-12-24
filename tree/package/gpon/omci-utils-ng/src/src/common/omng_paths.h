/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_PATHS_H
#define OMNG_PATHS_H
#define OMNG_PROGRAM_PATH "/usr/sbin/omng"

#define OMNG_SBIN "/usr/sbin/"
#define OMNG_LIBEXEC "/usr/libexec/omci-ng/"          /* internal programs: run by procd, omcid, the monitor, rpcd only */

/* the note in RAM that an upgrade stops the services next, or that a restart has: its time, whole seconds of /proc/uptime
 * (omng_line.h omng_line_upgrade_near) */
#define OMNG_UPGRADE_NOTE "/var/run/omci-ng/upgrade_begins"

/* mod_onu's word to the OLT before a restart: "on" / "off", and "now" for at once (omng_line.h) */
#define OMNG_GOODBYE_PARAM "/sys/module/mod_onu/parameters/dying_gasp"
/* mod_onu's own switch of the PON line, "on" / "off" */
#define OMNG_PON_LINE_PARAM "/sys/module/mod_onu/parameters/pon_line"
#define OMNG_BIN_CONFIG_ONU OMNG_SBIN "config_onu"
#define OMNG_BIN_OMCI_TRACE OMNG_SBIN "omci_trace"
#define OMNG_BIN_OMCID OMNG_SBIN "omcid"
#define OMNG_BIN_ONU OMNG_SBIN "onu"
#define OMNG_BIN_OPTIC OMNG_SBIN "optic"
#define OMNG_BIN_SFP_I2C OMNG_SBIN "sfp_i2c"
#define OMNG_BIN_STICK_ID OMNG_SBIN "stick_id"
#define OMNG_BIN_GPIO_SETUP OMNG_SBIN "gpio_setup.sh"
#define OMNG_BIN_MONITOR OMNG_LIBEXEC "monitor"
#define OMNG_BIN_DEBUG OMNG_LIBEXEC "debug"
#define OMNG_BIN_OMCI_ASSIST "/usr/bin/omci_assist"  /* the Connection assistant (ucode, package omci-utils-ng-assist — optional) */
#define OMNG_BIN_FW_PRINTENV OMNG_SBIN "fw_printenv"   /* uboot-envtools: the boot loader's settings, read */
#define OMNG_BIN_UCODE "/usr/bin/ucode"
/* the agent API's write verbs and THE trial mechanism, the journal (ucode, package omci-utils-ng-assist — optional): `omng
 * profile import` tries an imported profile through it */
#define OMNG_AGENT_PROG "/usr/share/omci-ng/agent/agent.uc"

#define OMNG_MODELS_DIR "/etc/omci-ng/models"

/* the GitHub issue backend: the program (rpcd luci.gpon gh_* and `omng agent issue --submit` run it), the
 * owner's GitHub login (the device flow's OAuth token, 0600: outside /etc/omci-ng — kept by sysupgrade and in every backup —
 * and outside /var/run/omci-ng — the logger collects that; in no keep.d list: a sysupgrade or a restored backup does not carry
 * it), a login waiting for the owner's code (RAM: a reboot ends it) and their lock, the pinned roots (gh_issue_ca.pem), the
 * image's release file */
#define OMNG_BIN_GH_ISSUE OMNG_LIBEXEC "gh_issue"
#define OMNG_GH_TOKEN "/etc/omci_github.token"
#define OMNG_GH_PENDING "/var/run/omci_github.login"
#define OMNG_GH_LOCK "/var/run/omci_github.lock"
#define OMNG_GH_LAST "/var/run/omci_github.last"          /* the last post (a retry of the same words within 10 min answers it) */
#define OMNG_GH_CA "/usr/share/omci-ng/gh_issue_ca.pem"
#define OMNG_GH_JOB "/var/run/omci_github.job"
#define OMNG_GH_JOB_LOCK "/var/run/omci_github.job.lock"  /* held for the whole send, by gh_issue or its --detach child */
#define OMNG_GH_JOB_IN "/var/run/omci_github.job.in"      /* a --detach send's input, read once by the child */
/* a secret gist the module posted for words whose issue it could not post (the browser way links it; a second send reuses it) */
#define OMNG_GH_KEPT "/var/run/omci_github.gist"
/* the browser way's ONE file: the report judged for it, with the line details it may carry (0600; the page downloads it — the
 * luci-app-gpon ACL grants this one path; the next fallback replaces it) */
#define OMNG_GH_FILE "/tmp/omci_github_report.tgz"
#define OMNG_RELEASE "/etc/peterpon_release"                /* the image's identity: read with omng_release_get (omng_release.h) */
#define OMNG_OS_RELEASE "/usr/lib/os-release"               /* base-files' os-release(5): the same reader */
#define OMNG_PONWATCH_DOC "/var/run/pon_watch.json"
#define OMNG_PONWATCH_PACK "/tmp/pon_report.tgz"
/* the logger program — gh_issue's foreign session is exported by ITS no-consent export
 * (`pon_watch --scrub-omci FILE`: the one scrubber) — and the foreign session's own directory (0700, RAM; one session at a time:
 * a new id replaces it) */
#define OMNG_BIN_PON_WATCH OMNG_SBIN "pon_watch"
#define OMNG_GH_FOREIGN "/tmp/omci-ng-foreign"

#define OMNG_APK_LISTS "/lib/apk/packages"

/* The VENDOR's release file: read only as one of the release files of a slot that may hold a foreign (stock) image
 * (slot_inspect; ocal's vendor read). Our image does not carry it. */
#define OMNG_VENDOR_IMAGE_VERSION "/opt/lantiq/image_version"
#endif
