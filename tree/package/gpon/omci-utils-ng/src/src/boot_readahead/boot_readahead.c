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

	while ((c = getopt(argc, argv, "c:")) != -1) {
		if (c != 'c' || parse_cpu(optarg, &cpu)) {
			fprintf(stderr, "usage: boot_readahead [-c CPU] LIST\n");
			return 2;
		}
	}
	if (optind != argc - 1) {
		fprintf(stderr, "usage: boot_readahead [-c CPU] LIST\n");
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
