/* See LICENSE for licence details. */
/* Capture stub for ewrite() — include instead of util.h when testing mouse.h */
#ifndef YAFT_EWRITE_CAP_H
#define YAFT_EWRITE_CAP_H

#include <stddef.h>
#include <string.h>
#include <sys/types.h>

enum { EWRITE_CAP_SIZE = 4096 };

static char ewrite_cap_buf[EWRITE_CAP_SIZE];
static size_t ewrite_cap_len;
static int ewrite_cap_last_fd = -1;

static inline void ewrite_cap_reset(void)
{
	ewrite_cap_len = 0;
	ewrite_cap_buf[0] = '\0';
	ewrite_cap_last_fd = -1;
}

static inline const char *ewrite_cap_data(void)
{
	return ewrite_cap_buf;
}

static inline size_t ewrite_cap_length(void)
{
	return ewrite_cap_len;
}

/* Production mouse.h / paste paths call this; capture instead of writing a fd */
static inline ssize_t ewrite(int fd, const void *buf, size_t size)
{
	const char *p = (const char *)buf;

	ewrite_cap_last_fd = fd;
	if (buf == NULL || size == 0)
		return 0;
	if (ewrite_cap_len + size >= EWRITE_CAP_SIZE)
		size = EWRITE_CAP_SIZE - 1 - ewrite_cap_len;
	if (size == 0)
		return 0;
	memcpy(ewrite_cap_buf + ewrite_cap_len, p, size);
	ewrite_cap_len += size;
	ewrite_cap_buf[ewrite_cap_len] = '\0';
	return (ssize_t)size;
}

static inline int ewrite_cap_eq(const void *expect, size_t n)
{
	if (ewrite_cap_len != n)
		return 0;
	return memcmp(ewrite_cap_buf, expect, n) == 0;
}

static inline int ewrite_cap_streq(const char *s)
{
	size_t n = strlen(s);
	return ewrite_cap_eq(s, n);
}

#endif /* YAFT_EWRITE_CAP_H */
