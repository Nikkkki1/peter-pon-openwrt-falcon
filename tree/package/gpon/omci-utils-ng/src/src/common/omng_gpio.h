/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_GPIO_H
#define OMNG_GPIO_H

#include "base/base.h"
#include <string.h>

/* the decimal at s (up to the first non-digit); -1 when there is none */
static inline long omng_gpio_dec(const char *s)
{
	long v = 0;
	int d = 0;
	while (*s >= '0' && *s <= '9' && d < 10) {
		v = v * 10 + (*s++ - '0');
		d++;
	}
	return d ? v : -1;
}

/* PURE: the bank a gpiochip label names — "gpio" + one or two digits, nothing after but the newline (gpio-falcon.c's
 * labels) — or -1 when the chip is no falcon bank */
static inline long omng_gpio_bank(const char *label)
{
	if (strncmp(label, "gpio", 4) != 0)
		return -1;
	long bank = omng_gpio_dec(label + 4);
	const char *e = label + 4;
	while (*e >= '0' && *e <= '9') e++;
	if (bank < 0 || e - (label + 4) > 2 || (*e && *e != '\n'))
		return -1;
	return bank;
}

/* PURE: the number of the line at `off` of a bank whose base/ngpio texts are given; -1 past its last line or unparsable */
static inline long omng_gpio_line(const char *base, const char *ngpio, u32 off)
{
	long b = omng_gpio_dec(base), n = omng_gpio_dec(ngpio);
	if (b < 0 || n < 0 || (long)off >= n)
		return -1;
	return b + (long)off;
}

/* PURE: one chip's answer for SoC pin `pin`: its number when the chip is the pin's bank, -2 when the chip is a falcon bank
 * but not the pin's, -3 when it is no falcon bank, -1 when it is the pin's bank and the pin is past its last line */
static inline long omng_gpio_chip(const char *label, const char *base, const char *ngpio, u32 pin)
{
	long bank = omng_gpio_bank(label);
	if (bank < 0)
		return -3;
	if ((u32)bank != pin / 32u)
		return -2;
	return omng_gpio_line(base, ngpio, pin % 32u);
}

long omng_gpio_num_at(const char *root, u32 pin);
long omng_gpio_num(u32 pin);   /* = omng_gpio_num_at("", pin) */

#endif
