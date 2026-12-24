/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "crc32/crc32.h"
#include "omng_bootjob.h"
#include "omng_envsafe.h"

#ifdef HOST_TEST
#define ROOT (getenv("BRA_ROOT") ? getenv("BRA_ROOT") : "")
#else
#define ROOT ""
#endif

/* the one partition named uboot_env: its number and size; -1 = there is none, or more than one */
static int env_part(unsigned long long *size)
{
	char path[256], line[128], name[64];
	unsigned long long sz;
	int idx, found = -1, n = 0;
	FILE *f;

	snprintf(path, sizeof(path), "%s/proc/mtd", ROOT);
	f = fopen(path, "re");
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f))
		if (sscanf(line, "mtd%d: %llx %*x \"%63[^\"]\"", &idx, &sz, name) == 3 && !strcmp(name, "uboot_env")) {
			found = idx;
			*size = sz;
			n++;
		}
	fclose(f);
	return n == 1 ? found : -1;
}

/* does this copy (its checksum, with two copies a flag, the variables) name a job? 1 also when it is not whole */
static int copy_names_job(const u8 *env, u32 head)
{
	static const char *const job[] = OMNG_BOOTJOBS;
	const char *p = (const char *)env + head, *end = (const char *)env + OMNG_ENVSAFE_COPY_SIZE;
	u32 crc = (u32)env[0] << 24 | (u32)env[1] << 16 | (u32)env[2] << 8 | env[3];

	if (crc32_ieee(0, p, (size_t)(end - p)) != crc)
		return 1;
	while (p < end && *p) {
		size_t len = strnlen(p, (size_t)(end - p));

		for (size_t i = 0; i < sizeof(job) / sizeof(job[0]); i++) {
			size_t n = strlen(job[i]);

			if (len > n && p[n] == '=' && !memcmp(p, job[i], n))
				return 1;
		}
		p += len + 1;
	}
	return 0;
}

static int job_waits(void)
{
	static u8 env[OMNG_ENVSAFE_COPY_SIZE];
	unsigned long long size = 0;
	int idx = env_part(&size), fd, r = 0;
	u32 copies = idx < 0 ? 0 : omng_envsafe_copies(size);
	char path[256];

	if (!copies)
		return 1;
	snprintf(path, sizeof(path), "%s/dev/mtd%d", ROOT, idx);
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 1;
	for (u32 i = 0; i < copies && !r; i++)
		r = pread(fd, env, sizeof(env), (off_t)i * OMNG_ENVSAFE_COPY1_OFF) != (ssize_t)sizeof(env) ||
		    copy_names_job(env, copies == 2 ? 5 : 4);
	close(fd);
	return r;
}

static int parse_cpu(const char *s, int *cpu)
{
	char *end;
	long v;

	errno = 0;
	v = strtol(s, &end, 10);
	if (errno || end == s || *end || v < 0 || v > 1L << 20)
		return -1;
	*cpu = (int)v;
	return 0;
}

/* pin to one CPU; 0 = done, -1 = not possible (the caller reads anyway) */
static int pin_cpu(int cpu)
{
	cpu_set_t set;

	if (cpu >= CPU_SETSIZE)
		return -1;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	return sched_setaffinity(0, sizeof(set), &set) ? -1 : 0;
}

/* one byte of every page: each page is brought in, its cluster decoded once. 0 = read, -1 = no such regular file */
static int touch_file(const char *path, long page, long long *bytes)
{
	struct stat st;
	char b;
	int fd;

	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
		close(fd);
		return -1;
	}
	for (off_t o = 0; o < st.st_size; o += page)
		if (pread(fd, &b, 1, o) != 1)
			break;
	close(fd);
	*bytes += st.st_size;
	return 0;
}

int main(int argc, char **argv)
{
	int cpu = 1, c, nfiles = 0, nmissing = 0, pinned;
	long page = sysconf(_SC_PAGESIZE);
	long long bytes = 0;
	char line[4096];
	FILE *list;

	if (argc == 2 && !strcmp(argv[1], "-j"))
		return job_waits();
	while ((c = getopt(argc, argv, "c:")) != -1) {
		if (c != 'c' || parse_cpu(optarg, &cpu)) {
			fprintf(stderr, "usage: boot_readahead [-c CPU] LIST | -j\n");
			return 2;
		}
	}
	if (optind != argc - 1) {
		fprintf(stderr, "usage: boot_readahead [-c CPU] LIST | -j\n");
		return 2;
	}
	if (page <= 0)
		page = 4096;
	pinned = pin_cpu(cpu) == 0;
	list = fopen(argv[optind], "re");
	if (!list) {
		fprintf(stderr, "boot_readahead: %s: %s (nothing read)\n", argv[optind], strerror(errno));
		return 0;
	}
	while (fgets(line, sizeof(line), list)) {
		size_t n = strcspn(line, "\r\n");

		if (!line[n] && !feof(list)) {
			/* longer than any path: skip the rest of the line, count it missing */
			while ((c = fgetc(list)) != EOF && c != '\n')
				;
			nmissing++;
			continue;
		}
		line[n] = '\0';
		if (!line[0] || line[0] == '#')
			continue;
		if (touch_file(line, page, &bytes))
			nmissing++;
		else
			nfiles++;
	}
	fclose(list);
	fprintf(stderr, "boot_readahead: %d files, %lld bytes, %d missing, cpu %d%s\n", nfiles, bytes, nmissing, cpu,
		pinned ? "" : " (not pinned)");
	return 0;
}
