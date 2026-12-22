/* SPDX-License-Identifier: GPL-2.0-only */
#include "sv.h"
#include "omng_status.h"
#include "str/str.h"
#include <string.h>
#include <errno.h>
#include <stdio.h>

/* ---------------------------------------------------------------------------------------------- the walk */
static struct { u64 ino; u32 path; } dirq[SV_MAX_DIRS];
static char dirpath[SV_DIRPATH_POOL];
static u32 dp_used, ndir;
static struct { u64 ino; u32 name; u16 nlen; } ents[SV_MAX_ENTRIES];
static char names[SV_NAME_POOL];
static u32 nm_used, nents;
static bool ent_trunc;

static int collect_cb(void *ctx, const char *name, u32 nlen, u64 ino)
{
	(void)ctx;
	if (nents >= SV_MAX_ENTRIES || nm_used + nlen + 1u > SV_NAME_POOL) {
		ent_trunc = true;
		return 0;
	}
	memcpy(names + nm_used, name, nlen);
	names[nm_used + nlen] = 0;
	ents[nents].ino = ino;
	ents[nents].name = nm_used;
	ents[nents].nlen = (u16)nlen;
	nents++;
	nm_used += nlen + 1u;
	return 0;
}

struct counter {
	u64 n;
};

static int count_sink(void *ctx, const u8 *p, u32 n)
{
	(void)p;
	((struct counter *)ctx)->n += n;
	return 0;
}

static void fail(struct sv_walk *w, const char *dir, const char *name)
{
	w->failed++;
	if (w->nfail >= SV_FAIL_LIST) return;
	snprintf(w->fail_path[w->nfail], sizeof w->fail_path[0], "%s%s%s", dir, (dir[0] && dir[1]) && name ? "/" : "",
		 name ? name : "");
	w->nfail++;
}

void sv_walk_tree(struct si *s, const struct si_fsops *ops, void *fs, struct sv_walk *w)
{
	u64 root;
	memset(w, 0, sizeof *w);
	dp_used = ndir = 0;
	if (!ops->readdir || ops->root(fs, &root) < 0) {
		fail(w, "/", NULL);
		return;
	}
	strlcpy(dirpath, "/", sizeof dirpath);
	dp_used = 2;
	dirq[ndir].ino = root;
	dirq[ndir].path = 0;
	ndir++;
	u32 head = 0;
	while (head < ndir && !s->timed_out) {
		const char *dp = dirpath + dirq[head].path;
		u64 dino = dirq[head].ino;
		head++;
		w->dirs++;
		nents = nm_used = 0;
		ent_trunc = false;
		if (ops->readdir(fs, dino, collect_cb, NULL) < 0) {
			fail(w, dp, NULL);
			continue;
		}
		if (ent_trunc) w->truncated = true;
		for (u32 i = 0; i < nents && !s->timed_out; i++) {
			const char *nm = names + ents[i].name;
			u32 mode;
			u64 size;
			if (ops->stat(fs, ents[i].ino, &mode, &size) < 0) {
				fail(w, dp, nm);
				continue;
			}
			switch (mode & SI_S_IFMT) {
			case SI_S_IFDIR: {
				u32 dl = (u32)strlen(dp), need = dl + 1u + ents[i].nlen + 1u;
				if (ndir >= SV_MAX_DIRS || dp_used + need > SV_DIRPATH_POOL) {
					w->truncated = true;
					break;
				}
				char *np = dirpath + dp_used;
				snprintf(np, need, "%s%s%s", dl > 1 ? dp : "", "/", nm);
				dirq[ndir].ino = ents[i].ino;
				dirq[ndir].path = dp_used;
				ndir++;
				dp_used += need;
				break;
			}
			case SI_S_IFREG:
			case SI_S_IFLNK: {
				struct counter c = { 0 };
				int r = ops->read(fs, ents[i].ino, 0, size, count_sink, &c);
				if (r < 0 || c.n != size) {
					fail(w, dp, nm);
					break;
				}
				if ((mode & SI_S_IFMT) == SI_S_IFREG) {
					w->files++;
					w->bytes += c.n;
				} else {
					w->links++;
				}
				break;
			}
			default:
				w->others++;
				break;
			}
		}
	}
	w->done = !s->timed_out && !w->truncated && head == ndir;
}

/* ---------------------------------------------------------------------------------------------- the superblock CRC */
u32 sv_crc32c(u32 crc, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		crc ^= p[i];
		for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0x82f63b78u & (0u - (crc & 1u)));
	}
	return crc;
}

int sv_erofs_sb_crc(const u8 *blk, u32 blksz)
{
	/* DATA: the kernel's erofs_superblock_csum_verify: crc32c(~0, the block from offset 1024 with the checksum field zeroed),
	 * no final xor; feature_compat bit 0 = SB_CHKSUM; checked against built_images/flash_r658.bin (0xeba50d8f) */
	static u8 tmp[65536];
	if (blksz <= 1024u + 128u || blksz > sizeof tmp + 1024u) return -1;
	const u8 *sb = blk + 1024;
	u32 compat = (u32)sb[8] | ((u32)sb[9] << 8) | ((u32)sb[10] << 16) | ((u32)sb[11] << 24);
	if (!(compat & 1u)) return -1;
	u32 want = (u32)sb[4] | ((u32)sb[5] << 8) | ((u32)sb[6] << 16) | ((u32)sb[7] << 24);
	u32 n = blksz - 1024u;
	memcpy(tmp, sb, n);
	memset(tmp + 4, 0, 4);
	return sv_crc32c(0xffffffffu, tmp, n) == want ? 1 : 0;
}

/* ---------------------------------------------------------------------------------------------- the ECC accounting */
const char *sv_region_name(u32 r)
{
	static const char *const n[SV_R_N] = { "kernel", "rootfs", "rest" };
	return r < SV_R_N ? n[r] : "?";
}

void sv_ecc_feed(struct sv_ecc *e, u64 abs, const u8 *st, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		u64 a = abs + (u64)i * 16u;
		u32 r = 0;
		while (r < SV_R_N - 1 && a >= e->r_end[r]) r++;
		e->units[r]++;
		u8 v = st[i];
		if (v == 0xff) {
			e->unreadable[r]++;
			continue;
		}
		if (v & 1) e->eccdi[r]++;
		if (v & 2) e->eeccd[r]++;
		if (v & 4) e->eecc[r]++;
		if ((v & 6) && !e->first_event) e->first_event = (u32)a;
	}
}

/* ---------------------------------------------------------------------------------------------- the verdict */
static bool has_err(const struct si *s, const char *code)
{
	for (u32 i = 0; i < s->nerr; i++)
		if (str_eq(s->err[i], code)) return true;
	return false;
}

static bool ecc_events(const struct sv_run *r)
{
	return r->ecc.scanned && (r->ecc.eeccd[SV_R_KERNEL] + r->ecc.eecc[SV_R_KERNEL] + r->ecc.eeccd[SV_R_ROOTFS] +
				  r->ecc.eecc[SV_R_ROOTFS]) > 0;
}

const char *sv_verdict(const struct sv_run *r)
{
	const struct si *s = r->s;
	if (has_err(s, "slot_erased")) return "empty";
	if (has_err(s, "uimage_bad_hcrc") || has_err(s, "uimage_bad_dcrc") || has_err(s, "uimage_beyond_slot")) return "damaged";
	if (s->timed_out || has_err(s, "timeout")) return "incomplete";
	if (!s->have_uimage) return "unknown";
	if (!s->rootfs_type || r->sb_crc == 0) return "damaged";
	if (!r->walked || r->w.failed) return "damaged";
	if (r->cmp_done && !r->cmp_equal) return "damaged";
	if (!r->w.done || (r->cmp_file && !r->cmp_done) || (r->ecc.requested && !r->ecc.done)) return "incomplete";
	if (ecc_events(r)) return "intact_corrected";
	return "intact";
}

int sv_exit_code(const struct sv_run *r)
{
	const char *v = sv_verdict(r);
	if (str_eq(v, "intact") || str_eq(v, "intact_corrected")) return 0;
	if (str_eq(v, "incomplete")) return 2;
	return 1;
}

/* ---------------------------------------------------------------------------------------------- the document */
static void key(strbuf *sb, const char *k)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
}

static void key_u(strbuf *sb, const char *k, u64 v)
{
	key(sb, k);
	sb_putu64(sb, v);
}

static void key_b(strbuf *sb, const char *k, bool v)
{
	key(sb, k);
	omng_json_bool(sb, v);
}

static void key_s(strbuf *sb, const char *k, const char *v)
{
	key(sb, k);
	if (v) omng_json_str(sb, v);
	else sb_puts(sb, "null");
}

static void list_item(strbuf *sb, bool *first, const char *v)
{
	if (!*first) sb_putc(sb, ',');
	omng_json_str(sb, v);
	*first = false;
}

void sv_render(strbuf *sb, const struct sv_run *r)
{
	const struct si *s = r->s;
	bool first;
	sb_puts(sb, "{\"version\":" SV_VERSION);
	key_s(sb, "verdict", sv_verdict(r));
	key(sb, "slot");
	if (r->slot >= 0) sb_printf(sb, "%d", (int)r->slot);
	else sb_puts(sb, "null");
	key(sb, "mtd");
	if (r->mtd >= 0) sb_printf(sb, "%d", (int)r->mtd);
	else sb_puts(sb, "null");
	key_s(sb, "dev", r->dev);
	key_b(sb, "running", r->booted);
	omng_json_kv_tri(sb, "committed", r->committed_known, r->committed);
	omng_json_kv_tri(sb, "valid", r->valid_known, r->valid);
	key_b(sb, "retired", r->retired);
	key_u(sb, "offset", r->slot_off);
	key_u(sb, "size", r->slot_size);
	key(sb, "kernel");
	if (s->have_uimage) {
		sb_puts(sb, "{\"name\":");
		omng_json_str(sb, s->uimg.name);
		key_u(sb, "size", s->uimg.size);
		key_b(sb, "header_crc_ok", true);
		omng_json_kv_tri(sb, "data_crc_ok", s->uimg.dcrc_done, s->uimg.dcrc_ok);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	key(sb, "rootfs");
	sb_puts(sb, "{\"type\":");
	if (s->rootfs_type) omng_json_str(sb, s->rootfs_type);
	else sb_puts(sb, "null");
	key(sb, "offset");
	if (s->rootfs_type) sb_putu64(sb, s->rootfs_off);
	else sb_puts(sb, "null");
	key(sb, "bytes");
	if (s->rootfs_sized) sb_putu64(sb, s->rootfs_bytes);
	else sb_puts(sb, "null");
	key(sb, "superblock_crc_ok");
	if (r->sb_crc >= 0) omng_json_bool(sb, r->sb_crc == 1);
	else sb_puts(sb, "null");
	key_b(sb, "walked", r->walked);
	key_u(sb, "dirs", r->w.dirs);
	key_u(sb, "files", r->w.files);
	key_u(sb, "links", r->w.links);
	key_u(sb, "other", r->w.others);
	key_u(sb, "file_bytes", r->w.bytes);
	key_u(sb, "unreadable", r->w.failed);
	key(sb, "unreadable_paths");
	sb_putc(sb, '[');
	first = true;
	for (u32 i = 0; i < r->w.nfail; i++) list_item(sb, &first, r->w.fail_path[i]);
	sb_putc(sb, ']');
	key_b(sb, "complete", r->w.done);
	key_u(sb, "decoded_extents", s->cache_fills);
	key_u(sb, "extents_too_big", s->cache_too_big);
	sb_putc(sb, '}');
	key(sb, "overlay");
	if (r->overlay_off) {
		sb_puts(sb, "{\"offset\":");
		sb_putu64(sb, r->overlay_off);
		key_u(sb, "bytes", r->slot_off + r->slot_size > r->overlay_off ? r->slot_off + r->slot_size - r->overlay_off : 0);
		key_s(sb, "kind", r->overlay_kind);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	key(sb, "ecc");
	sb_puts(sb, "{\"part\":");
	if (r->part[0]) omng_json_str(sb, r->part);
	else sb_puts(sb, "null");
	key_b(sb, "supported", r->ecc.supported);
	key_b(sb, "requested", r->ecc.requested);
	key_b(sb, "scanned", r->ecc.scanned);
	key_b(sb, "complete", r->ecc.done);
	key(sb, "regions");
	sb_putc(sb, '[');
	for (u32 k = 0; k < SV_R_N; k++) {
		sb_puts(sb, k ? ",{\"region\":" : "{\"region\":");
		omng_json_str(sb, sv_region_name(k));
		key_u(sb, "units", r->ecc.units[k]);
		key_u(sb, "eccdi", r->ecc.eccdi[k]);
		key_u(sb, "eeccd", r->ecc.eeccd[k]);
		key_u(sb, "eecc", r->ecc.eecc[k]);
		key_u(sb, "unreadable", r->ecc.unreadable[k]);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	key(sb, "first_event");
	if (r->ecc.first_event) sb_putu(sb, r->ecc.first_event);
	else sb_puts(sb, "null");
	sb_putc(sb, '}');
	key(sb, "compare");
	if (r->cmp_file) {
		sb_puts(sb, "{\"done\":");
		omng_json_bool(sb, r->cmp_done);
		key_b(sb, "file_unusable", r->cmp_file_bad);
		key_u(sb, "bytes", r->cmp_bytes);
		omng_json_kv_tri(sb, "equal", r->cmp_done, r->cmp_equal);
		key(sb, "first_difference");
		if (r->cmp_done && !r->cmp_equal) sb_putu64(sb, r->cmp_first_diff);
		else sb_puts(sb, "null");
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	/* what was proven, and what this run cannot prove */
	key(sb, "proves");
	sb_putc(sb, '[');
	first = true;
	if (s->have_uimage && s->uimg.dcrc_done && s->uimg.dcrc_ok) list_item(sb, &first, "kernel_crc");
	if (r->sb_crc == 1) list_item(sb, &first, "rootfs_superblock");
	if (r->walked && r->w.done && !r->w.failed) list_item(sb, &first, "rootfs_readable");
	if (r->ecc.scanned && r->ecc.done && !ecc_events(r)) list_item(sb, &first, "ecc_clean");
	if (r->cmp_done && r->cmp_equal) list_item(sb, &first, "identical_to_file");
	sb_putc(sb, ']');
	key(sb, "cannot_prove");
	sb_putc(sb, '[');
	first = true;
	if (!(r->cmp_done && r->cmp_equal)) list_item(sb, &first, "rootfs_content");
	list_item(sb, &first, "overlay_content");
	if (!r->ecc.supported) list_item(sb, &first, "weak_cells");
	else list_item(sb, &first, "multi_bit_errors");
	if (r->ecc.scanned && (r->ecc.eccdi[SV_R_KERNEL] + r->ecc.eccdi[SV_R_ROOTFS]))
		list_item(sb, &first, "units_programmed_twice");
	sb_putc(sb, ']');
	key(sb, "errors");
	sb_putc(sb, '[');
	first = true;
	for (u32 i = 0; i < s->nerr; i++) list_item(sb, &first, s->err[i]);
	sb_putc(sb, ']');
	key_u(sb, "read_bytes", s->read_bytes);
	key_u(sb, "cost_ms", r->cost_ms);
	sb_putc(sb, '}');
}

void sv_render_text(strbuf *sb, const struct sv_run *r)
{
	const struct si *s = r->s;
	sb_printf(sb, "slot check (read only): image%d on %s%s\n", (int)r->slot, r->dev, r->booted ? " — the running slot" : "");
	sb_printf(sb, "  verdict         : %s\n", sv_verdict(r));
	if (s->have_uimage)
		sb_printf(sb, "  kernel          : %s, %u bytes, CRC %s\n", s->uimg.name, s->uimg.size,
			     s->uimg.dcrc_done ? (s->uimg.dcrc_ok ? "ok" : "BAD") : "not checked");
	else
		sb_puts(sb, "  kernel          : none found\n");
	if (s->rootfs_type && !r->walked && r->cmp_done && !r->cmp_equal)
		sb_printf(sb, "  root file system: %s, superblock CRC %s, not read further: the slot is not the file's image\n",
			     s->rootfs_type, r->sb_crc < 0 ? "n/a" : r->sb_crc ? "ok" : "BAD");
	else if (s->rootfs_type)
		sb_printf(sb, "  root file system: %s, superblock CRC %s, %u files + %u links in %u directories read, %u unreadable%s\n",
			     s->rootfs_type, r->sb_crc < 0 ? "n/a" : r->sb_crc ? "ok" : "BAD", r->w.files, r->w.links, r->w.dirs,
			     r->w.failed, r->w.done ? "" : " (NOT COMPLETE)");
	for (u32 i = 0; i < r->w.nfail; i++) sb_printf(sb, "    unreadable: %s\n", r->w.fail_path[i]);
	if (r->ecc.scanned)
		sb_printf(sb, "  flash ECC       : kernel %u corrected, root file system %u corrected, rest %u corrected%s\n",
			     r->ecc.eeccd[SV_R_KERNEL] + r->ecc.eecc[SV_R_KERNEL], r->ecc.eeccd[SV_R_ROOTFS] + r->ecc.eecc[SV_R_ROOTFS],
			     r->ecc.eeccd[SV_R_REST] + r->ecc.eecc[SV_R_REST], r->ecc.done ? "" : " (NOT COMPLETE)");
	else if (!r->ecc.supported)
		sb_puts(sb, "  flash ECC       : this flash chip has no internal error checking\n");
	else if (!r->ecc.requested)
		sb_puts(sb, "  flash ECC       : not checked (--no-ecc)\n");
	if (r->cmp_file) {
		if (!r->cmp_done) sb_printf(sb, "  compare         : %s could not be used\n", r->cmp_file);
		else if (r->cmp_equal) sb_printf(sb, "  compare         : identical to %s (%llu bytes)\n", r->cmp_file,
						  (unsigned long long)r->cmp_bytes);
		else sb_printf(sb, "  compare         : DIFFERS from %s at byte %llu\n", r->cmp_file,
				  (unsigned long long)r->cmp_first_diff);
	}
	if (!(r->cmp_done && r->cmp_equal))
		sb_puts(sb, "  not proven      : the files' content (the root file system keeps no checksum of it); compare with"
			    " the firmware file to prove it\n");
}
