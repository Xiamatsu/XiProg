// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026, Xiamatsu. All rights reserved.

#ifndef _XIPROG_H_
#define _XIPROG_H_

/*- Includes ----------------------------------------------------------------*/
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdbool.h>

#define __XIPROG_VERSION__  0.10

/*- Definitions -------------------------------------------------------------*/
#define ARRAY_SIZE(x)  ((int)(sizeof(x) / sizeof(0[x])))
#define BITS_IN_BYTE   8
#define BITS_IN_HALF   16
#define BITS_IN_WORD   32

/*- Prototypes --------------------------------------------------------------*/
void verbose(char *fmt, ...);
void message(char *fmt, ...);
void warning(char *fmt, ...);
void check(bool cond, char *fmt, ...);
void error_exit(char *fmt, ...);
void sleep_ms(int ms);
void perror_exit(char *text);
int round_up(int value, int multiple);
void *buf_alloc(int size);
void buf_free(void *buf);
int load_file(char *name, uint8_t *data, int size);
void save_file(char *name, uint8_t *data, int size);
uint8_t *mem_find(uint8_t *haystack, int haystack_size, uint8_t *needle, int needle_size);

#endif // _XIPROG_H_

