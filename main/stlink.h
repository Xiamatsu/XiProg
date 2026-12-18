// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026, Xiamatsu. All rights reserved.

#ifndef _STLINK_H_
#define _STLINK_H_

/*- Includes ----------------------------------------------------------------*/
#include <stdint.h>
#include <stdbool.h>

/*- Prototypes --------------------------------------------------------------*/
void stlink_init(void);
void stlink_enter_swd(void);
void stlink_exit_debug(void);
void stlink_reset_link(void);
void stlink_reset_sys(void);
void stlink_drive_nrst(int state);
void stlink_set_swdclk(uint32_t freq_hz);
uint32_t stlink_read_idcode(void);
const char *stlink_get_version_string(void);
bool stlink_has_dap_reg(void);
uint32_t stlink_read_dp_reg(uint16_t addr);
void stlink_write_dp_reg(uint16_t addr, uint32_t value);

uint8_t stlink_read_byte(uint32_t addr);
uint16_t stlink_read_half(uint32_t addr);
uint32_t stlink_read_word(uint32_t addr);
void stlink_write_byte(uint32_t addr, uint8_t data);
void stlink_write_half(uint32_t addr, uint16_t data);
void stlink_write_word(uint32_t addr, uint32_t data);
void stlink_read_memory(uint32_t addr, uint8_t *data, int size);
void stlink_write_memory(uint32_t addr, uint8_t *data, int size);

#endif // _STLINK_H_
