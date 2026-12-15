/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_build.h — which build of omci-utils-ng this program is: the line `-v` (and `-h`'s first line) prints. */
#ifndef OMNG_BUILD_H
#define OMNG_BUILD_H

#include "io/io.h"
#include <stddef.h>

#define OMNG_BUILD_RECORD "/usr/share/omci-ng/SOURCE"

/* the record's first line, control characters made spaces; NULL when the file is missing or empty. Read once per process. */
static inline const char *omng_build_record(void)
{
	static char rec[1024];
	static int done;
	if (!done) {
		long n = io_read_file(OMNG_BUILD_RECORD, rec, sizeof rec);
		size_t i = 0;
		done = 1;
		if (n <= 0) {
			rec[0] = 0;
		} else {
			while (rec[i] && rec[i] != '\n')
				i++;
			rec[i] = 0;
			for (size_t k = 0; k < i; k++)
				if ((unsigned char)rec[k] < 0x20 || rec[k] == 0x7f)
					rec[k] = ' ';
		}
	}
	return rec[0] ? rec : NULL;
}

#endif
