// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026, Xiamatsu. All rights reserved.

/*- Includes ----------------------------------------------------------------*/
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "xiprog.h"
#include "dbg.h"
#include "stlink.h"

/*- Definitions -------------------------------------------------------------*/
#define STLINK_GET_VERSION              0xF1
#define STLINK_DEBUG_COMMAND            0xF2
#define STLINK_DFU_COMMAND              0xF3
#define STLINK_SWIM_COMMAND             0xF4
#define STLINK_GET_CURRENT_MODE         0xF5

#define STLINK_DFU_EXIT                 0x07

#define STLINK_SWIM_EXIT                0x01

#define STLINK_DEBUG_FORCEDEBUG         0x02
#define STLINK_DEBUG_READMEM_32BIT      0x07
#define STLINK_DEBUG_WRITEMEM_32BIT     0x08
#define STLINK_DEBUG_READMEM_8BIT       0x0C
#define STLINK_DEBUG_WRITEMEM_8BIT      0x0D

#define STLINK_DEBUG_ENTER_SWD          0xA3

#define STLINK_DEBUG_EXIT               0x21

#define STLINK_DEBUG_APIV2_ENTER        0x30
#define STLINK_DEBUG_APIV2_READ_IDCODES 0x31
#define STLINK_DEBUG_APIV2_RESETSYS     0x32
#define STLINK_DEBUG_APIV2_GETLASTRWSTATUS  0x3B
#define STLINK_DEBUG_APIV2_DRIVE_NRST   0x3C
#define STLINK_DEBUG_APIV2_GETLASTRWSTATUS2 0x3E
#define STLINK_DEBUG_APIV2_SWD_SET_FREQ 0x43
#define STLINK_DEBUG_APIV2_READ_DAP_REG 0x45
#define STLINK_DEBUG_APIV2_WRITE_DAP_REG 0x46

#define STLINK_DEBUG_PORT_ACCESS        0xffff

#define STLINK_DEBUG_APIV2_DRIVE_NRST_LOW  0x00
#define STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH 0x01

#define STLINK_DEBUG_ERR_OK             0x80
#define STLINK_SWD_AP_WAIT              0x10
#define STLINK_SWD_DP_WAIT              0x14
#define STLINK_JTAG_CMD_WAIT            0x07

#define STLINK_CMD_SIZE                 16
#define STLINK_MEM8_BLOCK               64
#define STLINK_MEM32_BLOCK              6144
#define STLINK_WAIT_RETRIES             8

#define STLINK_F_HAS_GETLASTRWSTATUS2   (1 << 0)
#define STLINK_F_HAS_SWD_SET_FREQ       (1 << 1)
#define STLINK_F_HAS_DAP_REG            (1 << 2)

/*- Types -------------------------------------------------------------------*/
typedef struct
{
  int      stlink_v;
  int      jtag_v;
  int      swim_v;
  uint16_t vid;
  uint16_t pid;
  uint32_t flags;
  bool     entered;
} stlink_info_t;

/*- Variables ---------------------------------------------------------------*/
static stlink_info_t g_stlink;

/*- Implementations ---------------------------------------------------------*/

//-----------------------------------------------------------------------------
static uint16_t get_le16(const uint8_t *p)
{
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

//-----------------------------------------------------------------------------
static uint32_t get_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
      ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

//-----------------------------------------------------------------------------
static void put_le16(uint8_t *p, uint16_t value)
{
  p[0] = value & 0xff;
  p[1] = (value >> 8) & 0xff;
}

//-----------------------------------------------------------------------------
static void put_le32(uint8_t *p, uint32_t value)
{
  p[0] = value & 0xff;
  p[1] = (value >> 8) & 0xff;
  p[2] = (value >> 16) & 0xff;
  p[3] = (value >> 24) & 0xff;
}

//-----------------------------------------------------------------------------
static bool stlink_status_is_wait(uint8_t status)
{
  return (STLINK_SWD_AP_WAIT == status) ||
      (STLINK_SWD_DP_WAIT == status) ||
      (STLINK_JTAG_CMD_WAIT == status);
}

//-----------------------------------------------------------------------------
static const char *stlink_status_str(uint8_t status)
{
  switch (status)
  {
    case STLINK_DEBUG_ERR_OK:        return "OK";
    case 0x81:                       return "fault";
    case STLINK_JTAG_CMD_WAIT:       return "command wait";
    case 0x09:                       return "get IDCODE error";
    case 0x0c:                       return "write error";
    case 0x0d:                       return "write verify error";
    case 0x0e:                       return "already opened in another mode";
    case STLINK_SWD_AP_WAIT:         return "SWD AP wait";
    case 0x11:                       return "SWD AP fault";
    case 0x12:                       return "SWD AP error";
    case 0x13:                       return "SWD AP parity error";
    case STLINK_SWD_DP_WAIT:         return "SWD DP wait";
    case 0x15:                       return "SWD DP fault";
    case 0x16:                       return "SWD DP error";
    case 0x17:                       return "SWD DP parity error";
    case 0x18:                       return "SWD AP WDATA error";
    case 0x19:                       return "SWD AP sticky error";
    case 0x1a:                       return "SWD AP sticky overrun error";
    case 0x1d:                       return "bad AP error";
    default:                         return "unknown error";
  }
}

//-----------------------------------------------------------------------------
static void stlink_send_cmd(uint8_t cmd0, uint8_t subcmd, const uint8_t *params, int param_size)
{
  uint8_t cmd[STLINK_CMD_SIZE];

  memset(cmd, 0, sizeof(cmd));

  check(param_size <= (STLINK_CMD_SIZE - 2), "ST-Link: command parameters too long");

  cmd[0] = cmd0;
  cmd[1] = subcmd;

  if (param_size > 0)
    memcpy(&cmd[2], params, param_size);

  dbg_stlink_write(cmd, sizeof(cmd));
}

//-----------------------------------------------------------------------------
static void stlink_debug_cmd(uint8_t subcmd, const uint8_t *params, int param_size,
    uint8_t *resp, int resp_size, const char *name)
{
  stlink_send_cmd(STLINK_DEBUG_COMMAND, subcmd, params, param_size);

  if (resp_size > 0)
  {
    int res = dbg_stlink_read(resp, resp_size);
    check(res == resp_size, "ST-Link: short response during %s (%d/%d)",
        name, res, resp_size);
  }
}

//-----------------------------------------------------------------------------
static void stlink_debug_cmd_checked(uint8_t subcmd, const uint8_t *params, int param_size,
    uint8_t *resp, int resp_size, const char *name)
{
  for (int retry = 0; retry < STLINK_WAIT_RETRIES; retry++)
  {
    stlink_debug_cmd(subcmd, params, param_size, resp, resp_size, name);

    uint8_t status = resp[0];

    if (STLINK_DEBUG_ERR_OK == status)
      return;

    if (stlink_status_is_wait(status))
    {
      sleep_ms(1 << retry);
      continue;
    }

    error_exit("ST-Link: %s failed: %s (0x%02x)", name, stlink_status_str(status), status);
  }

  error_exit("ST-Link: %s timed out", name);
}

//-----------------------------------------------------------------------------
static uint8_t stlink_get_rw_status(void)
{
  uint8_t resp[12] = { 0 };
  int size = (g_stlink.flags & STLINK_F_HAS_GETLASTRWSTATUS2) ? 12 : 2;
  uint8_t subcmd = (g_stlink.flags & STLINK_F_HAS_GETLASTRWSTATUS2) ?
      STLINK_DEBUG_APIV2_GETLASTRWSTATUS2 : STLINK_DEBUG_APIV2_GETLASTRWSTATUS;

  stlink_debug_cmd(subcmd, NULL, 0, resp, size, "read RW status");

  return resp[0];
}

//-----------------------------------------------------------------------------
static void stlink_check_rw_status(uint8_t status, const char *name)
{
  if (STLINK_DEBUG_ERR_OK == status)
    return;

  error_exit("ST-Link: %s failed: %s (0x%02x)", name, stlink_status_str(status), status);
}

//-----------------------------------------------------------------------------
static void stlink_get_version(void)
{
  uint8_t resp[6] = { 0 };

  stlink_send_cmd(STLINK_GET_VERSION, 0, NULL, 0);

  int res = dbg_stlink_read(resp, sizeof(resp));
  check(res == (int)sizeof(resp), "ST-Link: short version response (%d/%d)",
      res, (int)sizeof(resp));

  uint16_t version = ((uint16_t)resp[0] << 8) | resp[1];

  g_stlink.stlink_v = (version >> 12) & 0x0f;
  g_stlink.jtag_v   = (version >> 6) & 0x3f;
  g_stlink.swim_v   = version & 0x3f;
  g_stlink.vid      = get_le16(&resp[2]);
  g_stlink.pid      = get_le16(&resp[4]);

  check(2 == g_stlink.stlink_v, "unsupported ST-Link version %d (ST-Link/V2 required)",
      g_stlink.stlink_v);

  g_stlink.flags = 0;

  if (g_stlink.jtag_v >= 15)
    g_stlink.flags |= STLINK_F_HAS_GETLASTRWSTATUS2;

  if (g_stlink.jtag_v >= 22)
    g_stlink.flags |= STLINK_F_HAS_SWD_SET_FREQ;

  if (g_stlink.jtag_v >= 24)
    g_stlink.flags |= STLINK_F_HAS_DAP_REG;
}

//-----------------------------------------------------------------------------
const char *stlink_get_version_string(void)
{
  static char buf[32];

  if (0x374a == g_stlink.pid || 0x374b == g_stlink.pid || 0x3752 == g_stlink.pid)
    snprintf(buf, sizeof(buf), "V%dJ%dM%d",
        g_stlink.stlink_v, g_stlink.jtag_v, g_stlink.swim_v);
  else
    snprintf(buf, sizeof(buf), "V%dJ%dS%d",
        g_stlink.stlink_v, g_stlink.jtag_v, g_stlink.swim_v);

  return buf;
}

//-----------------------------------------------------------------------------
static uint8_t stlink_get_current_mode(void)
{
  uint8_t resp[2] = { 0 };

  stlink_send_cmd(STLINK_GET_CURRENT_MODE, 0, NULL, 0);

  int res = dbg_stlink_read(resp, sizeof(resp));
  check(res == (int)sizeof(resp), "ST-Link: short mode response (%d/%d)",
      res, (int)sizeof(resp));

  return resp[0];
}

//-----------------------------------------------------------------------------
void stlink_init(void)
{
  memset(&g_stlink, 0, sizeof(g_stlink));

  stlink_get_version();

  // Leave whatever mode the probe was in before selecting SWD.
  uint8_t mode = stlink_get_current_mode();

  if (0x00 == mode) // DFU
    stlink_send_cmd(STLINK_DFU_COMMAND, STLINK_DFU_EXIT, NULL, 0);
  else if (0x02 == mode) // DEBUG
    stlink_send_cmd(STLINK_DEBUG_COMMAND, STLINK_DEBUG_EXIT, NULL, 0);
  else if (0x03 == mode) // SWIM
    stlink_send_cmd(STLINK_SWIM_COMMAND, STLINK_SWIM_EXIT, NULL, 0);

  g_stlink.entered = false;
}

//-----------------------------------------------------------------------------
void stlink_enter_swd(void)
{
  uint8_t params[1] = { STLINK_DEBUG_ENTER_SWD };

  if (g_stlink.entered)
    stlink_exit_debug();

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_ENTER, params, sizeof(params),
      (uint8_t[2]){ 0 }, 2, "enter SWD mode");

  g_stlink.entered = true;
}

//-----------------------------------------------------------------------------
void stlink_exit_debug(void)
{
  if (!g_stlink.entered)
    return;

  stlink_send_cmd(STLINK_DEBUG_COMMAND, STLINK_DEBUG_EXIT, NULL, 0);

  g_stlink.entered = false;
}

//-----------------------------------------------------------------------------
void stlink_reset_link(void)
{
  stlink_exit_debug();
  stlink_enter_swd();
}

//-----------------------------------------------------------------------------
void stlink_reset_sys(void)
{
  uint8_t resp[2];

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_RESETSYS, NULL, 0,
      resp, sizeof(resp), "reset system");
}

//-----------------------------------------------------------------------------
void stlink_drive_nrst(int state)
{
  uint8_t params[1] = {
    state ? STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH : STLINK_DEBUG_APIV2_DRIVE_NRST_LOW
  };
  uint8_t resp[2];

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_DRIVE_NRST, params, sizeof(params),
      resp, sizeof(resp), state ? "release NRST" : "assert NRST");
}

//-----------------------------------------------------------------------------
void stlink_set_swdclk(uint32_t freq_hz)
{
  static const struct
  {
    uint32_t khz;
    uint16_t divisor;
  } speeds[] =
  {
    { 4000,   0 },
    { 1800,   1 },
    { 1200,   2 },
    {  950,   3 },
    {  480,   7 },
    {  240,  15 },
    {  125,  31 },
    {  100,  40 },
    {   50,  79 },
    {   25, 158 },
    {   15, 265 },
    {    5, 798 },
  };

  if (!(g_stlink.flags & STLINK_F_HAS_SWD_SET_FREQ))
  {
    verbose("ST-Link firmware does not support SWD clock configuration\n");
    return;
  }

  uint32_t khz = (freq_hz + 500) / 1000;
  int best = ARRAY_SIZE(speeds) - 1;

  // Select the highest supported frequency that does not exceed the request.
  for (int i = 0; i < ARRAY_SIZE(speeds); i++)
  {
    if (khz >= speeds[i].khz)
    {
      best = i;
      break;
    }
  }

  uint8_t params[2];
  uint8_t resp[2];

  put_le16(params, speeds[best].divisor);

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_SWD_SET_FREQ, params, sizeof(params),
      resp, sizeof(resp), "set SWD clock");
}

//-----------------------------------------------------------------------------
uint32_t stlink_read_idcode(void)
{
  uint8_t resp[12] = { 0 };

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_READ_IDCODES, NULL, 0,
      resp, sizeof(resp), "read IDCODE");

  return get_le32(&resp[4]);
}

//-----------------------------------------------------------------------------
bool stlink_has_dap_reg(void)
{
  return 0 != (g_stlink.flags & STLINK_F_HAS_DAP_REG);
}

//-----------------------------------------------------------------------------
void stlink_write_dp_reg(uint16_t addr, uint32_t value)
{
  if (!stlink_has_dap_reg())
  {
    static bool warned = false;

    if (!warned)
    {
      verbose("ST-Link firmware does not support direct DAP register access\n");
      warned = true;
    }

    return;
  }

  uint8_t params[8] = { 0 };
  uint8_t resp[2];

  put_le16(&params[0], STLINK_DEBUG_PORT_ACCESS);
  put_le16(&params[2], addr);
  put_le32(&params[4], value);

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_WRITE_DAP_REG, params, sizeof(params),
      resp, sizeof(resp), "write DP register");
}

//-----------------------------------------------------------------------------
uint32_t stlink_read_dp_reg(uint16_t addr)
{
  uint8_t params[4] = { 0 };
  uint8_t resp[8] = { 0 };

  check(stlink_has_dap_reg(), "ST-Link firmware does not support direct DAP register access");

  put_le16(&params[0], STLINK_DEBUG_PORT_ACCESS);
  put_le16(&params[2], addr);

  stlink_debug_cmd_checked(STLINK_DEBUG_APIV2_READ_DAP_REG, params, sizeof(params),
      resp, sizeof(resp), "read DP register");

  return get_le32(&resp[4]);
}

//-----------------------------------------------------------------------------
static void stlink_mem8_read(uint32_t addr, uint8_t *data, int size)
{
  uint8_t params[10] = { 0 };
  uint8_t resp[2] = { 0 };

  check(size > 0 && size <= STLINK_MEM8_BLOCK, "ST-Link: invalid 8-bit read size %d", size);

  put_le32(&params[0], addr);
  put_le16(&params[4], (uint16_t)size);
  params[6] = 0; // AP 0
  params[7] = 0;
  params[8] = 0;
  params[9] = 0;

  int read_size = (1 == size) ? 2 : size;
  uint8_t *dst = (1 == size) ? resp : data;

  for (int retry = 0; retry < STLINK_WAIT_RETRIES; retry++)
  {
    stlink_debug_cmd(STLINK_DEBUG_READMEM_8BIT, params, sizeof(params), NULL, 0, "read memory");

    int res = dbg_stlink_read(dst, read_size);
    check(res == read_size, "ST-Link: short memory read (%d/%d)", res, read_size);

    uint8_t status = stlink_get_rw_status();

    if (STLINK_DEBUG_ERR_OK == status)
    {
      if (1 == size)
        data[0] = resp[0];
      return;
    }

    if (stlink_status_is_wait(status))
    {
      sleep_ms(1 << retry);
      continue;
    }

    stlink_check_rw_status(status, "read memory");
  }

  error_exit("ST-Link: read memory timed out");
}

//-----------------------------------------------------------------------------
static void stlink_mem8_write(uint32_t addr, uint8_t *data, int size)
{
  uint8_t params[10] = { 0 };

  check(size > 0 && size <= STLINK_MEM8_BLOCK, "ST-Link: invalid 8-bit write size %d", size);

  put_le32(&params[0], addr);
  put_le16(&params[4], (uint16_t)size);
  params[6] = 0; // AP 0
  params[7] = 0;
  params[8] = 0;
  params[9] = 0;

  stlink_debug_cmd(STLINK_DEBUG_WRITEMEM_8BIT, params, sizeof(params), NULL, 0, "write memory");

  dbg_stlink_write(data, size);

  uint8_t status = stlink_get_rw_status();

  if (STLINK_DEBUG_ERR_OK == status)
    return;

  if (stlink_status_is_wait(status))
  {
    // See stlink_mem32_write(): a busy flash controller can leave a sticky
    // WAIT status after the write has already been accepted.
    return;
  }

  stlink_check_rw_status(status, "write memory");
}

//-----------------------------------------------------------------------------
static void stlink_mem32_read(uint32_t addr, uint8_t *data, int size)
{
  uint8_t params[10] = { 0 };

  check(0 == (addr & 3) && 0 == (size & 3) && size > 0 && size <= STLINK_MEM32_BLOCK,
      "ST-Link: invalid 32-bit read (addr = 0x%08x, size = %d)", addr, size);

  put_le32(&params[0], addr);
  put_le16(&params[4], (uint16_t)size);
  params[6] = 0; // AP 0
  params[7] = 0;
  params[8] = 0;
  params[9] = 0;

  for (int retry = 0; retry < STLINK_WAIT_RETRIES; retry++)
  {
    stlink_debug_cmd(STLINK_DEBUG_READMEM_32BIT, params, sizeof(params), NULL, 0, "read memory");

    int res = dbg_stlink_read(data, size);
    check(res == size, "ST-Link: short memory read (%d/%d)", res, size);

    uint8_t status = stlink_get_rw_status();

    if (STLINK_DEBUG_ERR_OK == status)
      return;

    if (stlink_status_is_wait(status))
    {
      sleep_ms(1 << retry);
      continue;
    }

    stlink_check_rw_status(status, "read memory");
  }

  error_exit("ST-Link: read memory timed out");
}

//-----------------------------------------------------------------------------
static void stlink_mem32_write(uint32_t addr, uint8_t *data, int size)
{
  uint8_t params[10] = { 0 };

  check(0 == (addr & 3) && 0 == (size & 3) && size > 0 && size <= STLINK_MEM32_BLOCK,
      "ST-Link: invalid 32-bit write (addr = 0x%08x, size = %d)", addr, size);

  put_le32(&params[0], addr);
  put_le16(&params[4], (uint16_t)size);
  params[6] = 0; // AP 0
  params[7] = 0;
  params[8] = 0;
  params[9] = 0;

  stlink_debug_cmd(STLINK_DEBUG_WRITEMEM_32BIT, params, sizeof(params), NULL, 0, "write memory");

  dbg_stlink_write(data, size);

  uint8_t status = stlink_get_rw_status();

  if (STLINK_DEBUG_ERR_OK == status)
    return;

  if (stlink_status_is_wait(status))
  {
    // Flash erase/program writes can complete the bus transaction before the
    // flash controller is ready, leaving a sticky WAIT status. Re-issuing the
    // write here would re-trigger the operation (e.g. erase the page again).
    return;
  }

  stlink_check_rw_status(status, "write memory");
}

//-----------------------------------------------------------------------------
static void stlink_mem8_read_block(uint32_t addr, uint8_t *data, int size)
{
  while (size > 0)
  {
    int chunk = (size > STLINK_MEM8_BLOCK) ? STLINK_MEM8_BLOCK : size;

    stlink_mem8_read(addr, data, chunk);

    addr += chunk;
    data += chunk;
    size -= chunk;
  }
}

//-----------------------------------------------------------------------------
static void stlink_mem8_write_block(uint32_t addr, uint8_t *data, int size)
{
  while (size > 0)
  {
    int chunk = (size > STLINK_MEM8_BLOCK) ? STLINK_MEM8_BLOCK : size;

    stlink_mem8_write(addr, data, chunk);

    addr += chunk;
    data += chunk;
    size -= chunk;
  }
}

//-----------------------------------------------------------------------------
static void stlink_mem32_read_block(uint32_t addr, uint8_t *data, int size)
{
  while (size > 0)
  {
    int chunk = (size > STLINK_MEM32_BLOCK) ? STLINK_MEM32_BLOCK : size;

    stlink_mem32_read(addr, data, chunk);

    addr += chunk;
    data += chunk;
    size -= chunk;
  }
}

//-----------------------------------------------------------------------------
static void stlink_mem32_write_block(uint32_t addr, uint8_t *data, int size)
{
  while (size > 0)
  {
    int chunk = (size > STLINK_MEM32_BLOCK) ? STLINK_MEM32_BLOCK : size;

    stlink_mem32_write(addr, data, chunk);

    addr += chunk;
    data += chunk;
    size -= chunk;
  }
}

//-----------------------------------------------------------------------------
void stlink_read_memory(uint32_t addr, uint8_t *data, int size)
{
  if (size <= 0)
    return;

  if (addr & 3)
  {
    int head = 4 - (addr & 3);

    if (head > size)
      head = size;

    stlink_mem8_read_block(addr, data, head);

    addr += head;
    data += head;
    size -= head;
  }

  if (size >= 4)
  {
    int middle = size & ~3;

    stlink_mem32_read_block(addr, data, middle);

    addr += middle;
    data += middle;
    size -= middle;
  }

  if (size > 0)
    stlink_mem8_read_block(addr, data, size);
}

//-----------------------------------------------------------------------------
void stlink_write_memory(uint32_t addr, uint8_t *data, int size)
{
  if (size <= 0)
    return;

  if (addr & 3)
  {
    int head = 4 - (addr & 3);

    if (head > size)
      head = size;

    stlink_mem8_write_block(addr, data, head);

    addr += head;
    data += head;
    size -= head;
  }

  if (size >= 4)
  {
    int middle = size & ~3;

    stlink_mem32_write_block(addr, data, middle);

    addr += middle;
    data += middle;
    size -= middle;
  }

  if (size > 0)
    stlink_mem8_write_block(addr, data, size);
}

//-----------------------------------------------------------------------------
uint8_t stlink_read_byte(uint32_t addr)
{
  uint8_t value = 0;

  stlink_mem8_read(addr, &value, 1);

  return value;
}

//-----------------------------------------------------------------------------
void stlink_write_byte(uint32_t addr, uint8_t data)
{
  stlink_mem8_write(addr, &data, 1);
}

//-----------------------------------------------------------------------------
uint32_t stlink_read_word(uint32_t addr)
{
  if (addr & 3)
  {
    uint8_t data[4];

    stlink_mem8_read_block(addr, data, sizeof(data));

    return get_le32(data);
  }

  uint8_t data[4];

  stlink_mem32_read(addr, data, sizeof(data));

  return get_le32(data);
}

//-----------------------------------------------------------------------------
void stlink_write_word(uint32_t addr, uint32_t data)
{
  uint8_t buf[4];

  put_le32(buf, data);

  if (addr & 3)
    stlink_mem8_write_block(addr, buf, sizeof(buf));
  else
    stlink_mem32_write(addr, buf, sizeof(buf));
}

//-----------------------------------------------------------------------------
uint16_t stlink_read_half(uint32_t addr)
{
  if (addr & 1)
  {
    uint8_t data[2];

    stlink_mem8_read_block(addr, data, sizeof(data));

    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
  }

  uint32_t value = stlink_read_word(addr & ~3u);

  return (addr & 2) ? (value >> 16) : (value & 0xffff);
}

//-----------------------------------------------------------------------------
void stlink_write_half(uint32_t addr, uint16_t data)
{
  if (addr & 1)
  {
    uint8_t buf[2];

    buf[0] = data & 0xff;
    buf[1] = (data >> 8) & 0xff;
    stlink_mem8_write_block(addr, buf, sizeof(buf));
    return;
  }

  uint32_t aligned = addr & ~3u;
  uint32_t value = stlink_read_word(aligned);

  if (addr & 2)
    value = (value & 0x0000ffff) | ((uint32_t)data << 16);
  else
    value = (value & 0xffff0000) | data;

  stlink_write_word(aligned, value);
}
