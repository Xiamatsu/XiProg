// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026, Xiamatsu. All rights reserved.

// /*-- Includes ----------------------------------------------------------------*/
#include <unistd.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "target.h"
#include "xiprog.h"
#include "dap.h"

/*- Definitions -------------------------------------------------------------*/
#define FLASH_ADDR             ((uint32_t)0x1FFF0000)
//#define FLASH_PAGE_SIZE        256

#define DHCSR                  0xe000edf0
#define DHCSR_DEBUGEN          (1 << 0)
#define DHCSR_HALT             (1 << 1)
#define DHCSR_DBGKEY           (0xa05f << 16)

#define DEMCR                  0xe000edfc
#define DEMCR_VC_CORERESET     (1 << 0)

#define AIRCR                  0xe000ed0c
#define AIRCR_VECTKEY          (0x05fa << 16)
#define AIRCR_SYSRESETREQ      (1 << 2)

#define RCC_CR                 0x40021000
#define RCC_ICSCR              0x40021004
#define RCC_CR_HSIRDY          (1 << 10)

#define RCC_HSI_CONST_BASE     0x1FFF3200
#define RCC_HSI_CONST_DELTA    0x00000008
#define RCC_HSI_CONST_24M      0x1FFF3220

#define FLASH_ACR              0x40022000
#define FLASH_KEYR             0x40022008
#define FLASH_OPTKEYR          0x4002200c
#define FLASH_SR               0x40022010
#define FLASH_CR               0x40022014
#define FLASH_OPTR             0x40022020
#define FLASH_SDKR             0x40022024
#define FLASH_BTCR             0x40022028
#define FLASH_WRPR             0x4002202c

#define FLASH_TS0              0x40022100 
#define FLASH_TS1              0x40022104 
#define FLASH_TS2P             0x40022108 
#define FLASH_TPS3             0x4002210C 
#define FLASH_TS3              0x40022110 
#define FLASH_PERTPE           0x40022114
#define FLASH_SMERTPE          0x40022118
#define FLASH_PRGTPE           0x4002211C
#define FLASH_PRETPE           0x40022120

#define FLASH_CONST_BASE       0x1FFF3238
#define FLASH_CONST_DELTA      0x00000028

#define DBG_IDCODE             0x40015800

#define FLASH_KEYR_KEY1        0x45670123
#define FLASH_KEYR_KEY2        0xcdef89ab

#define FLASH_OPTKEYR_KEY1     0x08192a3b
#define FLASH_OPTKEYR_KEY2     0x4c5d6e7f

#define FLASH_SYSKEYR_KEY1     0x62734051
#define FLASH_SYSKEYR_KEY2     0x46ce57df

#define FLASH_SR_EOP           (1 << 0)
#define FLASH_SR_WRPERR        (1 << 4)
#define FLASH_SR_OPTVERR       (1 << 15)
#define FLASH_SR_BSY           (1 << 16)

#define FLASH_SR_ALL_ERRORS    (FLASH_SR_WRPERR | FLASH_SR_OPTVERR)

#define FLASH_SYSCR_PG         (1 << 0)
#define FLASH_SYSCR_PER        (1 << 1)

#define FLASH_CR_PG            (1 << 0)
#define FLASH_CR_PER           (1 << 1)
#define FLASH_CR_MER           (1 << 2)
#define FLASH_CR_SER           (1 << 11)
#define FLASH_CR_OPTSTRT       (1 << 17)
#define FLASH_CR_PGSTRT        (1 << 19)
#define FLASH_CR_EOPIE         (1 << 24)
#define FLASH_CR_ERRIE         (1 << 25)
#define FLASH_CR_OBL_LAUNCH    (1 << 27)
#define FLASH_CR_OPT_LOCK      (1 << 30)
#define FLASH_CR_LOCK          (1 << 31)

#define FLASH_OPTR_RDP_MASK    ((uint32_t)0x000000ff)

#define STATUS_INTERVAL        2 // pages

/*- Types -------------------------------------------------------------------*/
typedef struct
{
  uint32_t  idcode;
  char      *family;
  char      *name;
  uint32_t  flash_size;
  uint32_t  max_flash_size;
  uint32_t  page_size;
  uint32_t  flash_syskeyr;
  uint32_t  flash_syscr;
  uint32_t  tag_addr;
  uint32_t  hsi_trim_24m;
  uint32_t  options_optr;
  uint32_t  flash_const;
  uint32_t  flash_const_inc;
} device_t;

/*- Variables ---------------------------------------------------------------*/
static device_t devices[] =
{
  { 0x60001000, "py32system", "PY32F030x", 0x0D80, 0x1000, 128, 0x4002229C, 0x4002239C, 0x1FFF0D80, 0x1FFF0F10, 0x1FFF0E80, 0x1FFF0F6C, 4 },
  { 0x06188061, "py32system", "PY32F040x", 0x2F00, 0x3800, 256, 0x400222B8, 0x400222BC, 0x1FFF2F00, 0x1FFF3220, 0x1FFF3100, 0x1FFF32D8, 8 },
};

static device_t target_device;
static target_options_t target_options;
static bool locked;

static uint32_t rcc_icscr_save; 

/*- Implementations ---------------------------------------------------------*/

//-----------------------------------------------------------------------------
static void flash_wait_done(void)
{
    while (dap_read_word(FLASH_SR) & FLASH_SR_BSY);

    uint32_t sr = dap_read_word(FLASH_SR);

    if (sr & FLASH_SR_ALL_ERRORS)
        error_exit("flash operation failed. FLASH_SR = 0x%08x", sr);
}

//-----------------------------------------------------------------------------
static void target_select(target_options_t *options)
{
    char* ts;
    uint32_t idcode, code, k;
    uint32_t tagaddress;
    char     ch, msz, tc;

    dap_disconnect();
    dap_connect(DAP_INTERFACE_SWD);
    dap_reset_pin(0);
    dap_reset_link();

    // Stop the core
    dap_write_word(DHCSR, DHCSR_DBGKEY | DHCSR_DEBUGEN | DHCSR_HALT);
    dap_write_word(DEMCR, DEMCR_VC_CORERESET);
    dap_write_word(AIRCR, AIRCR_VECTKEY | AIRCR_SYSRESETREQ);

    dap_reset_pin(1);
    sleep_ms(10);

    idcode = dap_read_word(DBG_IDCODE);
    //verbose("test4 \n");
    
    for (int i = 0; i < ARRAY_SIZE(devices); i++) {
        if (devices[i].idcode != idcode)
            continue;

        tagaddress = devices[i].tag_addr;    
        ts = (char *)malloc(20);
        ts[0] = 'P'; ts[1] = 'Y'; ts[2] = '3'; ts[3] = '2'; ts[4] = 'F'; ts[5] = '0';     
        k = 6;
        code   = dap_read_word( tagaddress + 4 );
        if ( code != 0xFFFFFFFF ) {
            tc = (char)(code & 0x7F); 
            if ( tc == '2' )      {
                k = 9; 
                ts[6] = '0'; ts[7] = '2'; ts[8] = 'A';
            } else {
                k = 8; 
                ts[6] = (char)(code/256 & 0x7F); 
                ts[7] = tc;
            } 

            //ts[k++] = (char)(code/256 & 0x7F); 
            //ts[k++] = (char)(code & 0x7F);

            code   = dap_read_word( tagaddress + 8 );
            ts[k++] = (char)((code & 0xFF000000)/256/256/256); 
            ts[k++] = (char)((code & 0xFF0000)/256/256); 
            msz = (char)((code & 0xFF00)/256); 
            ts[k++] = msz; 
            ts[k++] = (char)(code & 0xFF); 
            code   = dap_read_word( tagaddress + 12 );
            ts[k++] = (char)((code & 0xFF000000)/256/256/256);  
            ch = (char)((code & 0xFF0000)/256/256); 
            ts[k++] = ch != '0' ? ch : 0; 
            ch = (char)((code & 0xFF00)/256); 
            ts[k++] = ch != '0' ? ch : 0; 
            ch = (char)(code & 0xFF);
            ts[k++] = ch != '0' ? ch : 0; 
            ts[k] = 0;
        } else { 
            ts[k++] = 'x'; 
            ts[k++] = 'x'; 
            ts[k++] = ' '; 
            ts[k++] = '?'; 
            ts[k] = 0;
        }    
        devices[i].name = ts; 

        rcc_icscr_save = dap_read_word( RCC_ICSCR );

        code = dap_read_half( devices[i].hsi_trim_24m );
        dap_write_half( RCC_ICSCR, code );

        while ( (dap_read_word( RCC_CR ) & RCC_CR_HSIRDY) == 0 );


        code = dap_read_word( devices[i].flash_const );
        dap_write_word( FLASH_TS0, ( code >> 0 ) & 0x00FF );
        dap_write_word( FLASH_TS3, ( code >> 8 ) & 0x00FF );
        dap_write_word( FLASH_TS1, ( code >> 16 ) & 0x01FF );
        code = dap_read_word( devices[i].flash_const + devices[i].flash_const_inc );
        dap_write_word( FLASH_TS2P, ( code >> 0 ) & 0x00FF );
        dap_write_word( FLASH_TPS3, ( code >> 16 ) & 0x07FF );
        code = dap_read_word( devices[i].flash_const + devices[i].flash_const_inc*2 );
        dap_write_word( FLASH_PERTPE, ( code >> 0 ) & 0x1FFFF );
        code = dap_read_word( devices[i].flash_const + devices[i].flash_const_inc*3 );
        dap_write_word( FLASH_SMERTPE, ( code >> 0 ) & 0x1FFFF );
        code = dap_read_word( devices[i].flash_const + devices[i].flash_const_inc*4 );
        dap_write_word( FLASH_PRGTPE, ( code >> 0 ) & 0xFFFF );
        dap_write_word( FLASH_PRETPE, ( code >> 16 ) & 0xFFFF );

        target_device = devices[i];
        target_options = *options;

        if ( target_options.extra ) target_device.flash_size = target_device.max_flash_size;

        target_check_options(&target_options, target_device.flash_size, target_device.page_size);

        verbose("Target at tag: %s - 0x%04x(%d) byte sysflash\n", target_device.name, target_device.flash_size, target_device.flash_size);
        //verbose("offset = 0x%08x; size = 0x%08x\n", target_options.offset, target_options.size );

        locked = (0xaa != (dap_read_word(target_device.options_optr) & FLASH_OPTR_RDP_MASK));

        //if (locked && !options->unlock)
            //error_exit("target is locked, unlock is necessary");

        dap_write_word_req(FLASH_KEYR, FLASH_KEYR_KEY1);
        dap_write_word_req(FLASH_KEYR, FLASH_KEYR_KEY2);
        dap_write_word_req(FLASH_OPTKEYR, FLASH_OPTKEYR_KEY1);
        dap_write_word_req(FLASH_OPTKEYR, FLASH_OPTKEYR_KEY2);
        dap_write_word_req(target_device.flash_syskeyr, FLASH_SYSKEYR_KEY1);
        dap_write_word_req(target_device.flash_syskeyr, FLASH_SYSKEYR_KEY2);
        dap_write_word_req(FLASH_CR, 0);
        dap_transfer();

        check(0 == dap_read_word(FLASH_CR), "Failed to unlock the flash for write operation. Try to power cycle the target.");

        return;
    }

    error_exit("unknown target device (DBG_IDCODE = 0x%08x)", idcode);
}

//-----------------------------------------------------------------------------
static void target_deselect(void)
{
  //uint32_t code;

  dap_write_word(RCC_ICSCR, rcc_icscr_save);

  while ( (dap_read_word( RCC_CR ) & RCC_CR_HSIRDY) == 0 );
  dap_write_word(DEMCR, 0);
  dap_write_word(AIRCR, AIRCR_VECTKEY | AIRCR_SYSRESETREQ);

  target_free_options(&target_options);
}

//-----------------------------------------------------------------------------
static void target_erase(void) {
    uint32_t addr = FLASH_ADDR + target_options.offset;
    uint32_t number_of_pages;
    uint32_t size = target_options.size;
    
    if (locked)
        error_exit("target is locked, unlock is necessary");
    
    //  chech  size
    if ( size > (target_device.flash_size - target_options.offset) ) {
        size = target_device.flash_size - target_options.offset;
        verbose( "Srink size for erase:  0x%04x\n", size );
    }   

    number_of_pages = (size + target_device.page_size - 1) / target_device.page_size;

    for (uint32_t page = 0; page < number_of_pages; page++) {
        // Erase Page
        dap_write_word_req(target_device.flash_syscr, FLASH_SYSCR_PER);
        dap_write_word_req(addr + page * target_device.page_size, 0xFF);
        dap_transfer();

        flash_wait_done();

        dap_write_word(target_device.flash_syscr, 0);
        if (0 == (page % STATUS_INTERVAL))
            verbose(".");
    }
}


//-----------------------------------------------------------------------------
static void target_lock(void)
{
  uint32_t value = (dap_read_word(target_device.options_optr) & 0xff00) | 0x55;

  if (locked)
      error_exit("target is locked yet, unlock is necessary");

  dap_write_word_req(FLASH_OPTR, value);
  dap_write_word_req(FLASH_CR, FLASH_CR_OPTSTRT);
  dap_write_word_req(0x40022080, 0);
  dap_transfer();

  flash_wait_done();
}

//-----------------------------------------------------------------------------
static void target_unlock(void)
{
    uint32_t value = (dap_read_word(target_device.options_optr) & 0xff00) | 0xaa;

    dap_write_word_req(FLASH_OPTR, value);
    dap_write_word_req(FLASH_CR, FLASH_CR_OPTSTRT);
    dap_write_word_req(0x40022080, 0);
    dap_transfer();

    flash_wait_done();
}

//-----------------------------------------------------------------------------
static void target_program(void) {
    uint32_t addr = FLASH_ADDR + target_options.offset;
    uint32_t offs = 0;
    uint32_t number_of_pages;
    uint32_t *buf = (uint32_t *)target_options.file_data;
    uint32_t size = target_options.file_size;
    int      word_size = target_device.page_size / sizeof(uint32_t);

    if (locked)
        error_exit("target is locked, unlock is necessary");

    number_of_pages = (size + target_device.page_size - 1) / target_device.page_size;

    for (uint32_t page = 0; page < number_of_pages; page++) {
        // Erase Page
        dap_write_word_req(target_device.flash_syscr, FLASH_SYSCR_PER);
        dap_write_word_req(addr, 0xFF);
        dap_transfer();

        flash_wait_done();

        // Program Page
        dap_write_word(target_device.flash_syscr, FLASH_SYSCR_PG);

        for (int i = 0; i < word_size; i++) {
            if (i == (word_size-1))
                dap_write_word(FLASH_CR, FLASH_CR_PGSTRT);

            dap_write_word_req(addr, buf[offs]);
            addr += sizeof(uint32_t);
            offs++;
        }
        dap_transfer();
        flash_wait_done();

        dap_write_word(target_device.flash_syscr, 0);

        if (0 == (page % STATUS_INTERVAL))
          verbose(".");
    }

    //dap_write_word(target_device.flash_syscr, 0);
}

//-----------------------------------------------------------------------------
static void target_verify(void)
{
  uint32_t addr = FLASH_ADDR + target_options.offset;
  uint32_t block_size;
  uint32_t offs = 0;
  uint8_t *bufb;
  uint8_t *bufa = target_options.file_data;
  uint32_t size = target_options.file_size;
  int page = 0;

  if (locked)
      error_exit("target is locked, unlock is necessary");


  bufb = buf_alloc(target_device.page_size);

  while (size)
  {
    dap_read_block(addr, bufb, target_device.page_size);

    block_size = (size > target_device.page_size) ? target_device.page_size : size;

    for (int i = 0; i < (int)block_size; i++)
    {
      if (bufa[offs + i] != bufb[i])
      {
        verbose("\nat address 0x%x expected 0x%02x, read 0x%02x\n",
            addr + i, bufa[offs + i], bufb[i]);
        buf_free(bufb);
        error_exit("verification failed");
      }
    }

    addr += target_device.page_size;
    offs += target_device.page_size;
    size -= block_size;

    if (0 == (page++ % STATUS_INTERVAL))
      verbose(".");
  }

  buf_free(bufb);
}

//-----------------------------------------------------------------------------
static void target_read(void) {
    uint32_t addr = FLASH_ADDR + target_options.offset;
    uint32_t offs = 0;
    uint8_t *buf = target_options.file_data;
    uint32_t size = target_options.size;
    int page = 0;

    if (locked)
        error_exit("target is locked, unlock is necessary");

    if ( size > (target_device.flash_size - target_options.offset) ) {
        size = target_device.flash_size - target_options.offset;
        verbose( "\nSrink size for read:  0x%04x\n", size );
    }   

    while (size) {
        dap_read_block(addr, &buf[offs], target_device.page_size);

        addr += target_device.page_size;
        offs += target_device.page_size;
        size -= target_device.page_size;

        if (0 == (page++ % STATUS_INTERVAL))
          verbose(".");
    }

    save_file(target_options.name, buf, target_options.size);
}

//-----------------------------------------------------------------------------
static int target_fuse_read(int section, uint8_t *data) {
    uint32_t value;

    if (0 == section)
        value = dap_read_word(target_device.options_optr);
    else
        return 0;

    data[0] = value;
    data[1] = value >> 8;
    data[2] = value >> 16;
    data[3] = value >> 24;

    return 4;
}

//-----------------------------------------------------------------------------
static void target_fuse_write(int, uint8_t*) {
    error_exit("fuse change - not supported for this target, only read OPTR and lock/unlock");
}

//-----------------------------------------------------------------------------
static char *target_enumerate(int i)
{
  if (i < ARRAY_SIZE(devices))
    return devices[i].family;

  return NULL;
}

//-----------------------------------------------------------------------------
static char target_help[] =
  "Fuses:\n"
  "  The option bytes are represented by the following sections (32-bits each):\n"
  "    0 - OPTR (User Options)\n";

//-----------------------------------------------------------------------------
target_ops_t target_puya_py32system_ops =
{
  .select    = target_select,
  .deselect  = target_deselect,
  .erase     = target_erase,
  .lock      = target_lock,
  .unlock    = target_unlock,
  .program   = target_program,
  .verify    = target_verify,
  .read      = target_read,
  .fread     = target_fuse_read,
  .fwrite    = target_fuse_write,
  .enumerate = target_enumerate,
  .help      = target_help,
};


