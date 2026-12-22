// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: the two child modes, each a fresh process so that liberofs' global state (g_sbi, cfg, mkfs's statics) is
 * never reused:
 *   --x-read IMAGE TAR   read an EROFS image with liberofs (the reader fsck.erofs uses: every directory checked with
 *                        erofs_iterate_dir(fsck=true), every file and link decompressed in full, the superblock checksum
 *                        verified) and write its canonical tar (tar.c) — the tree as this program compares it;
 *   --x-mkfs ARGS...     erofs-utils 1.9.4's own mkfs.erofs main (mkfs/main.c, compiled in as erofs_mkfs_main) with ARGS,
 *                        under umask 022 and without SOURCE_DATE_EPOCH, as the build runs it (include/image.mk).
 * Refused (rc 1, said on stderr): an inode with extended attributes, a hard link, a device / fifo / socket — the release's
 * rootfs has none (it is built with -x-1 and has no hard links), so any of them means "not the image we know".
 */
#include "lr.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <erofs/internal.h>
#include <erofs/dir.h>
#include <erofs/config.h>
#include <erofs/io.h>

int liberofs_global_init(void);
void liberofs_global_exit(void);
int erofs_mkfs_main(int argc, char **argv);

struct rd {
	struct erofs_dir_context ctx;	/* first: erofs_iterate_dir hands it back to the callback */
	struct tree *t;
	const char *path;
};

static int visit(struct tree *t, const char *path, erofs_nid_t nid, erofs_nid_t pnid);

static int dirent_cb(struct erofs_dir_context *ctx)
{
	struct rd *r = (struct rd *)ctx;
	size_t lp = strlen(r->path);
	char *child;
	int ret;

	if (ctx->dot_dotdot)
		return 0;
	if (!ctx->de_namelen || memchr(ctx->dname, '/', ctx->de_namelen) || memchr(ctx->dname, 0, ctx->de_namelen))
		return -EINVAL;
	child = xmalloc(lp + ctx->de_namelen + 2);
	if (lp)
		sprintf(child, "%s/", r->path);
	else
		child[0] = 0;
	memcpy(child + strlen(child), ctx->dname, ctx->de_namelen);
	child[(lp ? lp + 1 : 0) + ctx->de_namelen] = 0;
	ret = visit(r->t, child, ctx->de_nid, ctx->dir->nid);
	free(child);
	return ret;
}

static int read_all(struct erofs_inode *inode, uint8_t **out)
{
	struct erofs_vfile vf;
	uint8_t *p = xmalloc((size_t)inode->i_size + 1);
	int ret = erofs_iopen(&vf, inode);

	if (!ret && inode->i_size)
		ret = erofs_pread(&vf, p, (size_t)inode->i_size, 0);
	if (ret) {
		free(p);
		return ret;
	}
	p[inode->i_size] = 0;
	*out = p;
	return 0;
}

static int visit(struct tree *t, const char *path, erofs_nid_t nid, erofs_nid_t pnid)
{
	struct erofs_inode inode = { .sbi = &g_sbi, .nid = nid };
	struct node *nd;
	int ret = erofs_read_inode_from_disk(&inode);

	if (ret) {
		fprintf(stderr, "add-languages: /%s: cannot read its inode (%d)\n", path, ret);
		return ret;
	}
	if (inode.xattr_isize) {
		fprintf(stderr, "add-languages: /%s has extended attributes — not the release's file system\n", path);
		return -EINVAL;
	}
	if (!S_ISDIR(inode.i_mode) && inode.i_nlink != 1) {
		fprintf(stderr, "add-languages: /%s is a hard link — not the release's file system\n", path);
		return -EINVAL;
	}
	if (!S_ISDIR(inode.i_mode) && !S_ISREG(inode.i_mode) && !S_ISLNK(inode.i_mode)) {
		fprintf(stderr, "add-languages: /%s is a device, fifo or socket — not the release's file system\n", path);
		return -EINVAL;
	}
	nd = tree_add(t, path, inode.i_mode);
	nd->uid = inode.i_uid;
	nd->gid = inode.i_gid;
	if (S_ISREG(inode.i_mode)) {
		ret = read_all(&inode, &nd->data);
		nd->size = inode.i_size;
	} else if (S_ISLNK(inode.i_mode)) {
		uint8_t *l;

		ret = read_all(&inode, &l);
		if (!ret)
			nd->link = (char *)l;
	} else {
		struct rd r = {
			.ctx = { .flags = EROFS_READDIR_VALID_PNID, .pnid = pnid, .dir = &inode, .cb = dirent_cb },
			.t = t,
			.path = path,
		};

		ret = erofs_iterate_dir(&r.ctx, true);
	}
	if (ret)
		fprintf(stderr, "add-languages: /%s: cannot read it back (%d)\n", path, ret);
	return ret;
}

static int x_read(const char *img, const char *out)
{
	struct tree t = { 0 };
	struct buf tar = { 0 };
	char err[256];
	int ret;

	if (liberofs_global_init())
		return RC_FAIL;
	cfg.c_dbg_lvl = -1;	/* our own messages only */
	ret = erofs_dev_open(&g_sbi, img, O_RDONLY);
	if (ret) {
		fprintf(stderr, "add-languages: cannot open %s as a file system (%d)\n", img, ret);
		return RC_FAIL;
	}
	ret = erofs_read_superblock(&g_sbi);
	if (!ret && erofs_sb_has_sb_chksum(&g_sbi) && erofs_superblock_csum_verify(&g_sbi))
		ret = -EBADMSG;
	if (ret) {
		fprintf(stderr, "add-languages: %s has no valid EROFS superblock (%d)\n", img, ret);
		return RC_FAIL;
	}
	/* as fsck.erofs: the packed (fragments) file is loaded once and decompressed in full, so every file's tail is read
	 * from it instead of re-decompressing its pcluster per file (10 s -> 1 s here) */
	if (erofs_sb_has_fragments(&g_sbi) && g_sbi.packed_nid > 0) {
		struct erofs_inode pi = { .sbi = &g_sbi, .nid = g_sbi.packed_nid };
		uint8_t *pd = NULL;

		ret = erofs_packedfile_init(&g_sbi, false);
		if (!ret)
			ret = erofs_read_inode_from_disk(&pi);
		if (!ret)
			ret = read_all(&pi, &pd);
		free(pd);
		if (ret) {
			fprintf(stderr, "add-languages: %s: cannot read its packed file (%d)\n", img, ret);
			return RC_FAIL;
		}
	}
	ret = visit(&t, "", g_sbi.root_nid, g_sbi.root_nid);
	if (erofs_sb_has_fragments(&g_sbi) && g_sbi.packed_nid > 0)
		erofs_packedfile_exit(&g_sbi);
	erofs_put_super(&g_sbi);
	erofs_dev_close(&g_sbi);
	liberofs_global_exit();
	if (ret)
		return RC_FAIL;
	/* the canonical stream; mtime 0 here: the parent compares trees, and the times are mkfs's -T for every inode */
	if (tar_write_tree(&t, 0, &tar, err, sizeof(err))) {
		fprintf(stderr, "add-languages: %s\n", err);
		return RC_FAIL;
	}
	if (write_file(out, tar.p, tar.n)) {
		fprintf(stderr, "add-languages: cannot write %s\n", out);
		return RC_FAIL;
	}
	return RC_OK;
}

int child_main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "--x-read"))
		return x_read(argv[2], argv[3]);
	if (argc >= 3 && !strcmp(argv[1], "--x-mkfs")) {
		argv[1] = "mkfs.erofs";
		umask(022);
#ifdef _WIN32
		_putenv("SOURCE_DATE_EPOCH=");
#else
		unsetenv("SOURCE_DATE_EPOCH");
#endif
		return erofs_mkfs_main(argc - 1, argv + 1) ? RC_FAIL : RC_OK;
	}
	fprintf(stderr, "add-languages: unknown internal mode\n");
	return RC_USAGE;
}
