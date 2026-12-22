/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the set-up of a module that runs Peter-Pon — its address on the router's network, its root password, its GPON
 * identity — through the ONE interface the firmware has for exactly this, the one its own pages use:
 *   the values   UCI options (network.lct.* as LuCI's interface page writes them for the management interface `lct`;
 *                gpon.onu.* and network.host_dev.macaddr as the GPON identity page writes them), the ONT model one of the
 *                firmware's own list (luci.gpon profile_library: omcid's library of models)
 *   check        `config_onu key_check`: every value checked by the module's own validator before anything is stored; one value
 *                it refuses and NOTHING is stored
 *   store        `uci batch` (the values on its standard input, never on a command line), with its commit
 *   apply        `config_onu reload` (what Save & Apply runs), `passwd root` (what the System page's password runs) and, when
 *                a network option changed, the network's reload — started on the module by itself, since a new address cuts
 *                the connection; then this program reconnects at the new address and reads back
 *   read back    each value compared ON the module with the one sent (the answer is same / differs: the value does not come
 *                back), then what the module presents now
 * Identity values (serial, PLOAM password, LOID and its password, MAC) and the passwords never appear in a document, a message
 * or the log: a state says set / unset unless the caller asked to see the values (show).
 */
#ifndef PONF_SETUP_H
#define PONF_SETUP_H

#include "engine.h"

enum {
	SU_ADDRESS, SU_NETMASK, SU_GATEWAY, SU_DNS, SU_ROOTPW, SU_MODEL, SU_SERIAL, SU_PLOAM_FMT, SU_PLOAM, SU_LOID, SU_LOIDPW,
	SU_MAC, SU_N
};
struct su_item {
	const char *key;            /* the --from file's KEY, the pages' field */
	const char *uci;            /* the UCI option (NULL: the root password) */
	const char *label;
	bool priv;                  /* an identity value or a password: never shown unless asked */
	bool hidden;                /* asked without echo */
	bool removable;             /* KEY= (empty) removes it */
};
extern const struct su_item su_items[SU_N];

/* what to change: given[i] with v[i] (an empty value removes the setting) */
struct su_values {
	bool given[SU_N];
	char *v[SU_N];
};
void su_values_free(struct su_values *v);
/* the --from file: KEY=VALUE lines, '#' comments, blank lines; an unknown key or a key twice is refused (RC_USAGE) */
int su_parse_file(const char *path, struct su_values *v, char *err, size_t errlen);
/* one value given as text (the pages, the prompts): RC_OK or RC_USAGE */
int su_set(struct su_values *v, const char *key, const char *value, char *err, size_t errlen);

/* what the module holds now */
struct su_state {
	int set[SU_N];              /* 1 / 0 / -1 unknown */
	char *value[SU_N];          /* the non-private values; every value when read with show */
	struct buf models;          /* a JSON array of {name, label}, the firmware's list ("[]" when it gives none) */
	bool models_known;
};
void su_state_free(struct su_state *s);
int su_state_read(struct transport *t, bool show, struct su_state *s, char *err, size_t errlen);
void su_state_json(const struct su_state *s, struct buf *out);

/* check, store, apply, read back (the transport may be replaced by the connection at the new address): RC_OK, RC_REFUSED
 * (a value refused: NOTHING stored; result {"refused": [{key, option, reason}]}, the reason with every value masked out),
 * RC_FAIL (err says what is stored and how to reach the module; result {"password_set": true} when the module password was
 * set before the step that failed: root logs in with the new one) */
int su_apply(struct transport *t, const char *address, const char *login, const char *password, const struct su_values *v,
	     const struct progress *p, struct buf *result, char *err, size_t errlen);

/* connect and probe, Peter-Pon only (RC_REFUSED otherwise, the connection closed); revision = its release */
int su_open(struct transport *t, const char *address, const char *login, const char *password, char *revision, size_t revcap,
	    char *err, size_t errlen);
/* the whole call for the pages: connect, probe (Peter-Pon only: RC_REFUSED otherwise), the state, and with v the apply.
 * result = {"state": …} or {"state": …, "apply": …} */
int engine_setup(const char *address, const char *login, const char *password, const struct su_values *v, bool show,
		 const struct progress *p, struct buf *result, char *err, size_t errlen);

#endif
