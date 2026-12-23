// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the SSH transport (tr.h) — libssh2 1.11 over mbedTLS, non-blocking, every wait bounded.
 *
 * ALGORITHMS: the modern ones first, then what the units' dropbear builds speak (the list the maintainers' own tools use,
 * ssh_config.gpon: diffie-hellman-group1-sha1 / group14-sha1, the ssh-rsa host key, aes128-cbc / 3des-cbc / aes128-ctr). A name
 * libssh2 was not built with is left out by libssh2 itself (libssh2_session_method_pref strips it).
 * LOGIN: the server's method list decides — "password" with the password; "keyboard-interactive" with the same password as the
 * answer to every prompt; a key file instead of the password when PONF_KEY_ENV names one (a module set up with keys); "none"
 * accepted when the server needs no credential.
 * THE HOST KEY is read after the handshake and kept in the transport for the caller to show (type + SHA256 fingerprint); it is
 * never compared with a stored one and never stored.
 * A COMMAND: one session channel, `exec`, stdin written while stdout / stderr are read (a large upload and a chatty command never
 * block each other), end of file after the last stdin byte, then the exit status. On the time limit the channel is closed
 * (dropbear then ends the command with SIGHUP) and the result says timed_out. Bytes count as sent once the module's side of the
 * channel has room for them, so what is said to have gone is at most that window ahead of what the module has taken.
 */
#include "tr.h"
#include "bar.h"
#include <libssh2.h>
#include <stdlib.h>
#include <string.h>

#define KEX_PREFS "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256,ecdh-sha2-nistp384,ecdh-sha2-nistp521," \
		  "diffie-hellman-group16-sha512,diffie-hellman-group18-sha512,diffie-hellman-group14-sha256," \
		  "diffie-hellman-group-exchange-sha256,diffie-hellman-group14-sha1,diffie-hellman-group-exchange-sha1," \
		  "diffie-hellman-group1-sha1"
#define HOSTKEY_PREFS "ssh-ed25519,ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521,rsa-sha2-512,rsa-sha2-256,ssh-rsa"
#define CIPHER_PREFS "aes128-ctr,aes192-ctr,aes256-ctr,aes256-gcm@openssh.com,aes128-gcm@openssh.com,aes128-cbc,aes192-cbc," \
		     "aes256-cbc,3des-cbc"
#define MAC_PREFS "hmac-sha2-256,hmac-sha2-512,hmac-sha1,hmac-sha1-96,hmac-md5,hmac-md5-96"

struct ssh {
	sock_t s;
	LIBSSH2_SESSION *ses;
	unsigned timeout_ms;
	const char *password;      /* while the login runs: the keyboard-interactive answer */
};

static bool g_inited;

const char *tr_ssh_version(void)
{
	return "libssh2 " LIBSSH2_VERSION " (mbedTLS)";
}

/* wait for the socket in the direction libssh2 is blocked on; false when the deadline passed */
static bool ssh_wait(struct ssh *h, uint64_t deadline)
{
	uint64_t now = now_ms();
	if (now >= deadline)
		return false;
	unsigned left = deadline - now < 200 ? (unsigned)(deadline - now) : 200;
	int dir = libssh2_session_block_directions(h->ses);
	net_wait(h->s, dir & LIBSSH2_SESSION_BLOCK_INBOUND || !dir, dir & LIBSSH2_SESSION_BLOCK_OUTBOUND, left);
	return true;
}

static void ssh_errmsg(struct transport *t, struct ssh *h, const char *what)
{
	char *m = NULL;
	int ml = 0;
	if (h->ses)
		libssh2_session_last_error(h->ses, &m, &ml, 0);
	snprintf(t->err, sizeof t->err, "%s%s%s", what, m && ml ? ": " : "", m && ml ? m : "");
}

static void kbd_answer(const char *name, int name_len, const char *instruction, int instruction_len, int num_prompts,
		       const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts, LIBSSH2_USERAUTH_KBDINT_RESPONSE *responses, void **abstract)
{
	struct ssh *h = *abstract;
	for (int i = 0; i < num_prompts; i++) {
		const char *p = h->password ? h->password : "";
		responses[i].text = strdup(p);                /* libssh2 frees it with its own free (the default: free) */
		responses[i].length = (unsigned)strlen(p);
	}
}

static void ssh_close(struct transport *t)
{
	struct ssh *h = t->impl;
	if (!h)
		return;
	if (h->ses) {
		uint64_t dl = now_ms() + 2000;
		while (libssh2_session_disconnect(h->ses, "done") == LIBSSH2_ERROR_EAGAIN && ssh_wait(h, dl))
			;
		libssh2_session_free(h->ses);
	}
	if (h->s != SOCK_BAD)
		net_close(h->s);
	free(h);
	t->impl = NULL;
}

static int ssh_run(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, unsigned still_ms,
		   tr_sink sink, void *sctx, struct tr_res *r)
{
	struct ssh *h = t->impl;
	uint64_t dl = timeout_ms ? now_ms() + timeout_ms : UINT64_MAX;
	LIBSSH2_CHANNEL *ch;
	int rc;

	/* the channel and the exec are not the command's time: the session's own limit bounds them */
	uint64_t odl = now_ms() + h->timeout_ms;
	while (!(ch = libssh2_channel_open_session(h->ses))) {
		if (libssh2_session_last_errno(h->ses) != LIBSSH2_ERROR_EAGAIN || !ssh_wait(h, odl)) {
			ssh_errmsg(t, h, "the module did not open a channel");
			t->lost = true;
			return -1;
		}
	}
	while ((rc = libssh2_channel_exec(ch, cmd)) == LIBSSH2_ERROR_EAGAIN)
		if (!ssh_wait(h, odl))
			break;
	if (rc) {
		ssh_errmsg(t, h, "the module did not start the command");
		libssh2_channel_free(ch);
		t->lost = rc != LIBSSH2_ERROR_CHANNEL_REQUEST_DENIED;
		return -1;
	}
	size_t sent = 0;
	bool eof_sent = false, stop = false, ended = false;
	char b[32768];
	uint64_t moved = now_ms();
	for (;;) {
		bool progress = false;
		if (!eof_sent && sent < inlen) {
			ssize_t w = libssh2_channel_write(ch, (const char *)in + sent, inlen - sent);
			if (w > 0) {
				sent += (size_t)w;
				progress = true;
				bar_bytes(BAR_SENT, (size_t)w);
			} else if (w != LIBSSH2_ERROR_EAGAIN) {
				ssh_errmsg(t, h, "sending to the module failed");
				t->lost = true;
				libssh2_channel_free(ch);
				return -1;
			}
		}
		if (!eof_sent && sent == inlen) {
			int e = libssh2_channel_send_eof(ch);
			if (e == 0)
				eof_sent = true;
			else if (e != LIBSSH2_ERROR_EAGAIN) {
				ssh_errmsg(t, h, "the module's channel closed early");
				t->lost = true;
				libssh2_channel_free(ch);
				return -1;
			}
		}
		for (int stream = 0; stream < 2; stream++) {
			ssize_t n;
			while ((n = libssh2_channel_read_ex(ch, stream ? SSH_EXTENDED_DATA_STDERR : 0, b, sizeof b)) > 0) {
				progress = true;
				bar_bytes(stream ? BAR_NONE : BAR_GOT, (size_t)n);
				if (stream)
					buf_add(&r->err, b, (size_t)n);
				else if (sink) {
					if (sink(sctx, b, (size_t)n)) {
						stop = true;
						break;
					}
				} else
					buf_add(&r->out, b, (size_t)n);
			}
			if (n < 0 && n != LIBSSH2_ERROR_EAGAIN) {
				ssh_errmsg(t, h, "reading from the module failed");
				t->lost = true;
				libssh2_channel_free(ch);
				return -1;
			}
		}
		if (stop)
			break;
		if (libssh2_channel_eof(ch) && eof_sent)
			break;
		if (tr_stopped(t)) {
			ended = true;
			break;
		}
		if (now_ms() >= dl) {
			r->timed_out = true;
			break;
		}
		if (progress)
			moved = now_ms();
		else if (still_ms && now_ms() - moved >= still_ms) {
			tr_still(t, still_ms);
			libssh2_channel_free(ch);
			return -1;
		} else
			ssh_wait(h, dl);
	}
	if (r->timed_out || stop || ended) {
		/* abandon the command: close our side and free the channel without waiting for the module's answer */
		uint64_t cdl = now_ms() + 1000;
		while (libssh2_channel_close(ch) == LIBSSH2_ERROR_EAGAIN && ssh_wait(h, cdl))
			;
		libssh2_channel_free(ch);
		r->rc = -1;
		return ended ? -1 : 0;
	}
	uint64_t cdl = now_ms() + h->timeout_ms;
	while ((rc = libssh2_channel_close(ch)) == LIBSSH2_ERROR_EAGAIN && ssh_wait(h, cdl))
		;
	while ((rc = libssh2_channel_wait_closed(ch)) == LIBSSH2_ERROR_EAGAIN && ssh_wait(h, cdl))
		;
	char *sig = NULL;
	libssh2_channel_get_exit_signal(ch, &sig, NULL, NULL, NULL, NULL, NULL);
	r->rc = sig ? -1 : libssh2_channel_get_exit_status(ch);
	if (sig)
		libssh2_free(h->ses, sig);
	libssh2_channel_free(ch);
	return 0;
}

static const struct tr_ops ssh_ops = { ssh_run, ssh_close };

static bool has_method(const char *list, const char *m)
{
	size_t n = strlen(m);
	for (const char *p = list; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL)
		if (!strncmp(p, m, n) && (p[n] == ',' || p[n] == 0))
			return true;
	return false;
}

int tr_ssh_open(struct transport *t, const char *host, const char *port, const char *login, const char *password,
		unsigned timeout_ms)
{
	struct ssh *h = xcalloc(1, sizeof *h);
	int rc;
	t->kind = "ssh";
	t->impl = h;
	t->ops = &ssh_ops;
	h->timeout_ms = timeout_ms;
	h->s = SOCK_BAD;
	if (!g_inited) {
		if (net_init() || libssh2_init(0)) {
			snprintf(t->err, sizeof t->err, "the SSH library could not start");
			return -1;
		}
		g_inited = true;
	}
	h->s = net_connect(host, port, timeout_ms, t->err, sizeof t->err);
	if (h->s == SOCK_BAD) {
		tr_close(t);
		return -1;
	}
	h->ses = libssh2_session_init_ex(NULL, NULL, NULL, h);
	if (!h->ses) {
		snprintf(t->err, sizeof t->err, "the SSH library could not start a session");
		tr_close(t);
		return -1;
	}
	libssh2_session_set_blocking(h->ses, 0);
	libssh2_session_method_pref(h->ses, LIBSSH2_METHOD_KEX, KEX_PREFS);
	libssh2_session_method_pref(h->ses, LIBSSH2_METHOD_HOSTKEY, HOSTKEY_PREFS);
	libssh2_session_method_pref(h->ses, LIBSSH2_METHOD_CRYPT_CS, CIPHER_PREFS);
	libssh2_session_method_pref(h->ses, LIBSSH2_METHOD_CRYPT_SC, CIPHER_PREFS);
	libssh2_session_method_pref(h->ses, LIBSSH2_METHOD_MAC_CS, MAC_PREFS);
	libssh2_session_method_pref(h->ses, LIBSSH2_METHOD_MAC_SC, MAC_PREFS);
	uint64_t dl = now_ms() + timeout_ms;
	while ((rc = libssh2_session_handshake(h->ses, (libssh2_socket_t)h->s)) == LIBSSH2_ERROR_EAGAIN)
		if (!ssh_wait(h, dl))
			break;
	if (rc) {
		ssh_errmsg(t, h, rc == LIBSSH2_ERROR_EAGAIN ? "the SSH handshake did not finish in time"
							     : "the SSH handshake with the module failed");
		tr_close(t);
		return -1;
	}
	size_t klen = 0;
	int ktype = 0;
	libssh2_session_hostkey(h->ses, &klen, &ktype);
	const char *kt = ktype == LIBSSH2_HOSTKEY_TYPE_RSA ? "ssh-rsa" : ktype == LIBSSH2_HOSTKEY_TYPE_DSS ? "ssh-dss"
		       : ktype == LIBSSH2_HOSTKEY_TYPE_ECDSA_256 ? "ecdsa-sha2-nistp256"
		       : ktype == LIBSSH2_HOSTKEY_TYPE_ECDSA_384 ? "ecdsa-sha2-nistp384"
		       : ktype == LIBSSH2_HOSTKEY_TYPE_ECDSA_521 ? "ecdsa-sha2-nistp521"
		       : ktype == LIBSSH2_HOSTKEY_TYPE_ED25519 ? "ssh-ed25519" : "unknown";
	snprintf(t->host_key_type, sizeof t->host_key_type, "%s", kt);
	const uint8_t *hh = (const uint8_t *)libssh2_hostkey_hash(h->ses, LIBSSH2_HOSTKEY_HASH_SHA256);
	if (hh) {
		char b64[64];
		base64_of(hh, 32, b64, sizeof b64);
		snprintf(t->host_key_sha256, sizeof t->host_key_sha256, "SHA256:%s", b64);
	}
	const char *kx = libssh2_session_methods(h->ses, LIBSSH2_METHOD_KEX);
	const char *cr = libssh2_session_methods(h->ses, LIBSSH2_METHOD_CRYPT_CS);
	snprintf(t->kex, sizeof t->kex, "%s", kx ? kx : "");
	snprintf(t->cipher, sizeof t->cipher, "%s", cr ? cr : "");

	/* the login */
	char *list = NULL;
	while (!(list = libssh2_userauth_list(h->ses, login, (unsigned)strlen(login))) &&
	       libssh2_session_last_errno(h->ses) == LIBSSH2_ERROR_EAGAIN)
		if (!ssh_wait(h, dl))
			break;
	if (!list && libssh2_userauth_authenticated(h->ses))
		return 0;                                   /* "none" was enough */
	if (!list) {
		ssh_errmsg(t, h, "the module did not say how to log in");
		tr_close(t);
		return -1;
	}
	const char *key = getenv(PONF_KEY_ENV);
	const char *how;
	if (key && *key && has_method(list, "publickey")) {
		how = "the key";
		/* the public half from KEY.pub beside it when there is one (libssh2's mbedTLS backend derives it otherwise) */
		struct buf pub = { 0 };
		buf_printf(&pub, "%s.pub", key);
		FILE *pf = fopen(buf_str(&pub), "rb");
		if (pf)
			fclose(pf);
		while ((rc = libssh2_userauth_publickey_fromfile_ex(h->ses, login, (unsigned)strlen(login), pf ? buf_str(&pub) : NULL,
								     key, NULL)) == LIBSSH2_ERROR_EAGAIN)
			if (!ssh_wait(h, dl))
				break;
		buf_free(&pub);
	} else if (has_method(list, "password")) {
		how = "the password";
		while ((rc = libssh2_userauth_password_ex(h->ses, login, (unsigned)strlen(login), password ? password : "",
							  (unsigned)strlen(password ? password : ""), NULL)) == LIBSSH2_ERROR_EAGAIN)
			if (!ssh_wait(h, dl))
				break;
	} else if (has_method(list, "keyboard-interactive")) {
		how = "the password";
		h->password = password;
		while ((rc = libssh2_userauth_keyboard_interactive_ex(h->ses, login, (unsigned)strlen(login), kbd_answer)) ==
		       LIBSSH2_ERROR_EAGAIN)
			if (!ssh_wait(h, dl))
				break;
		h->password = NULL;
	} else {
		snprintf(t->err, sizeof t->err, "the module offers no login this program can use (it offers: %s)", list);
		tr_close(t);
		return -1;
	}
	if (rc) {
		if (rc == LIBSSH2_ERROR_AUTHENTICATION_FAILED || rc == LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED)
			snprintf(t->err, sizeof t->err, "the module refused the login %s with %s", login, how);
		else {
			char w[64];
			snprintf(w, sizeof w, "the login failed (libssh2 error %d)", rc);
			ssh_errmsg(t, h, w);
		}
		tr_close(t);
		return -1;
	}
	return 0;
}
