/*
** Nofrendo (c) 1998-2000 Matthew Conte (matt@conte.com)
**
**
** This program is free software; you can redistribute it and/or
** modify it under the terms of version 2 of the GNU Library General 
** Public License as published by the Free Software Foundation.
**
** This program is distributed in the hope that it will be useful, 
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU 
** Library General Public License for more details.  To obtain a 
** copy of the GNU Library General Public License, write to the Free 
** Software Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
**
** Any permitted reproduction of these routines, in whole or in part,
** must bear this legend.
**
**
** map5.c
**
** mapper 5 interface
** $Id: map005.c,v 1.2 2001/04/27 14:37:11 neil Exp $
*/

#include <noftypes.h>
#include <string.h>
#include <nes_mmc.h>
#include <nes.h>
#include <log.h>
#if AUDIO
#include "mmc5_snd.h"
#endif

/* TODO: there's lots of info about this mapper now;
** let's implement it correctly/completely
*/

static struct
{
   int scanline, line_counter;
   bool enabled;
   uint8 status;
} irq;

static uint8 prg_mode;
static uint8 prg_banks[4];
static uint8 exram[0x400];
static uint8 fill_nt[0x400];
static uint8 nt_mode;

static void map5_sync_nametable(void)
{
   uint8 *nt_base;
   int i;

   /* Build a canonical base pointer to CIRAM. */
   ppu_mirror(0, 1, 2, 3);
   nt_base = ppu_getpage(8) + 0x2000;

   for (i = 0; i < 4; i++)
   {
      uint8 sel = (nt_mode >> (i * 2)) & 0x03;
      uint32 region_base = 0x2000 + (i << 10);
      uint8 *ptr;

      switch (sel)
      {
      case 0: /* CIRAM NT0 */
         ptr = nt_base + 0x0000 - region_base;
         break;
      case 1: /* CIRAM NT1 */
         ptr = nt_base + 0x0400 - region_base;
         break;
      case 2: /* ExRAM */
         ptr = exram - region_base;
         break;
      case 3: /* Fill mode */
      default:
         ptr = fill_nt - region_base;
         break;
      }

      ppu_setpage(1, 8 + i, ptr);
   }
   ppu_mirrorhipages();
}

static void map5_set_fill_tile(uint8 value)
{
   int i;
   for (i = 0; i < 0x3C0; i++)
      fill_nt[i] = value;
}

static void map5_set_fill_attr(uint8 value)
{
   uint8 packed = (value & 3);
   int i;
   packed |= (packed << 2);
   packed |= (packed << 4);
   for (i = 0x3C0; i < 0x400; i++)
      fill_nt[i] = packed;
}

static void map5_sync_prg(void)
{
   uint8 b0 = prg_banks[0] & 0x7F;
   uint8 b1 = prg_banks[1] & 0x7F;
   uint8 b2 = prg_banks[2] & 0x7F;
   uint8 b3 = prg_banks[3] & 0x7F;

   switch (prg_mode & 3)
   {
   case 0:
      mmc_bankrom(32, 0x8000, b3 >> 2);
      break;
   case 1:
      mmc_bankrom(16, 0x8000, b1 >> 1);
      mmc_bankrom(16, 0xC000, b3 >> 1);
      break;
   case 2:
      mmc_bankrom(16, 0x8000, b1 >> 1);
      mmc_bankrom(8, 0xC000, b2);
      mmc_bankrom(8, 0xE000, b3);
      break;
   case 3:
   default:
      mmc_bankrom(8, 0x8000, b0);
      mmc_bankrom(8, 0xA000, b1);
      mmc_bankrom(8, 0xC000, b2);
      mmc_bankrom(8, 0xE000, b3);
      break;
   }
}

/* MMC5 - Castlevania III, etc */
static void map5_hblank(int vblank)
{
   int scanline = nes_getcontextptr()->scanline;

   /* MMC5 scanline IRQs only track active rendering scanlines. */
   if (vblank || scanline >= 240 || !ppu_enabled())
   {
      irq.status &= ~(0x40 | 0x80);
      irq.line_counter = 0;
      return;
   }

   if (0 == (irq.status & 0x40))
   {
      irq.status |= 0x40;   /* in-frame */
      irq.status &= ~0x80;  /* irq pending */
      irq.line_counter = 0;
   }
   else
   {
      irq.line_counter++;
      if (irq.line_counter == irq.scanline)
      {
         irq.status |= 0x80;
         if (irq.enabled)
            nes_irq();
      }
   }
}

static void map5_write(uint32 address, uint8 value)
{
   /* ExRAM CPU window. */
   if (address >= 0x5C00 && address <= 0x5FFF)
   {
      exram[address & 0x3FF] = value;
      return;
   }

   switch (address)
   {
   case 0x5100:
      /* PRG page size setting */
      prg_mode = value & 3;
      map5_sync_prg();
      break;

   case 0x5101:
      /* CHR page size setting */
      /* 0:8k 1:4k 2:2k 3:1k */
      break;

   case 0x5104:
      /* GFX mode setting */
      /*
      00:split mode
      01:split & exgraffix
      10:ex-ram
      11:exram + write protect
      */
      break;
   
   case 0x5105:
      nt_mode = value;
      map5_sync_nametable();
      break;

   case 0x5106:
      map5_set_fill_tile(value);
      map5_sync_nametable();
      break;

   case 0x5107:
      map5_set_fill_attr(value);
      map5_sync_nametable();
      break;
   
   case 0x5113:
      /* ram page for $6000-7FFF? bit 2*/
      break;
   
   case 0x5114:
   case 0x5115:
   case 0x5116:
   case 0x5117:
      prg_banks[address & 3] = value;
      map5_sync_prg();
      break;

   case 0x5120:
      mmc_bankvrom(1, 0x0000, value);
      break;

   case 0x5121:
      mmc_bankvrom(1, 0x0400, value);
      break;

   case 0x5122:
      mmc_bankvrom(1, 0x0800, value);
      break;

   case 0x5123:
      mmc_bankvrom(1, 0x0C00, value);
      break;

   case 0x5124:
   case 0x5125:
   case 0x5126:
   case 0x5127:
      mmc_bankvrom(1, 0x1000 + ((address - 0x5124) << 10), value);
      break;

   case 0x5128:
      mmc_bankvrom(1, 0x1000, value);
      break;

   case 0x5129:
      mmc_bankvrom(1, 0x1400, value);
      break;

   case 0x512A:
      mmc_bankvrom(1, 0x1800, value);
      break;

   case 0x512B:
      mmc_bankvrom(1, 0x1C00, value);
      break;

   case 0x5203:
      irq.scanline = value;
      break;

   case 0x5204:
      irq.enabled = (value & 0x80) ? true : false;
      if (!irq.enabled)
         irq.status &= ~0x80;
      break;

   default:
#ifdef NOFRENDO_DEBUG
      log_printf("unknown mmc5 write: $%02X to $%04X\n", value, address);
#endif /* NOFRENDO_DEBUG */
      break;
   }
}

static uint8 map5_read(uint32 address)
{
   if (address >= 0x5C00 && address <= 0x5FFF)
      return exram[address & 0x3FF];

   /* Castlevania 3 IRQ counter */
   if (address == 0x5204)
   {
      /* bit 6=in-frame, bit 7=IRQ pending */
      uint8 status = irq.status;
      irq.status &= 0x40;
      return status;
   }
   else
   {
#ifdef NOFRENDO_DEBUG
      log_printf("invalid MMC5 read: $%04X", address);
#endif
      return 0xFF;
   }
}

static void map5_init(void)
{
   int last8k = (mmc_getinfo()->rom_banks * 2) - 1;
   memset(exram, 0, sizeof(exram));
   nt_mode = 0x44; /* default to vertical on power-up */
   map5_set_fill_tile(0);
   map5_set_fill_attr(0);
   map5_sync_nametable();

   prg_mode = 3;
   prg_banks[0] = 0;
   prg_banks[1] = 1;
   prg_banks[2] = (last8k > 0) ? (last8k - 1) : 0;
   prg_banks[3] = (last8k > 0) ? last8k : 0;
   map5_sync_prg();

   irq.scanline = 0;
   irq.line_counter = 0;
   irq.enabled = false;
   irq.status = 0;
}

/* incomplete SNSS definition */
static void map5_getstate(SnssMapperBlock *state)
{
   state->extraData.mapper5.dummy = 0;
}

static void map5_setstate(SnssMapperBlock *state)
{
   UNUSED(state);
}

static map_memwrite map5_memwrite[] =
{
   /* $5000 - $5015 handled by sound */
   { 0x5016, 0x5FFF, map5_write },
   { 0x8000, 0xFFFF, map5_write },
   {     -1,     -1, NULL }
};

static map_memread map5_memread[] = 
{
   { 0x5204, 0x5204, map5_read },
   {     -1,     -1, NULL }
};

mapintf_t map5_intf =
{
   5, /* mapper number */
   "MMC5", /* mapper name */
   map5_init, /* init routine */
   NULL, /* vblank callback */
   map5_hblank, /* hblank callback */
   map5_getstate, /* get state (snss) */
   map5_setstate, /* set state (snss) */
   map5_memread, /* memory read structure */
   map5_memwrite, /* memory write structure */
#if AUDIO
   &mmc5_ext /* external sound device */
#endif
};
/*
** $Log: map005.c,v $
** Revision 1.2  2001/04/27 14:37:11  neil
** wheeee
**
** Revision 1.1  2001/04/27 12:54:40  neil
** blah
**
** Revision 1.1.1.1  2001/04/27 07:03:54  neil
** initial
**
** Revision 1.2  2000/11/25 20:32:33  matt
** scanline interface change
**
** Revision 1.1  2000/10/24 12:19:32  matt
** changed directory structure
**
** Revision 1.11  2000/10/22 19:17:46  matt
** mapper cleanups galore
**
** Revision 1.10  2000/10/21 19:33:37  matt
** many more cleanups
**
** Revision 1.9  2000/10/17 03:23:16  matt
** added mmc5 sound interface
**
** Revision 1.8  2000/10/10 13:58:17  matt
** stroustrup squeezing his way in the door
**
** Revision 1.7  2000/08/16 02:50:11  matt
** random mapper cleanups
**
** Revision 1.6  2000/07/15 23:52:19  matt
** rounded out a bunch more mapper interfaces
**
** Revision 1.5  2000/07/10 13:51:25  matt
** using generic nes_irq() routine now
**
** Revision 1.4  2000/07/10 05:29:03  matt
** cleaned up some mirroring issues
**
** Revision 1.3  2000/07/06 02:48:43  matt
** clearly labelled structure members
**
** Revision 1.2  2000/07/05 05:04:51  matt
** fixed h-blank callback
**
** Revision 1.1  2000/07/04 23:11:45  matt
** initial revision
**
*/
