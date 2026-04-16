/*
Gwenesis : Genesis & megadrive Emulator.

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version.
This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
You should have received a copy of the GNU General Public License along with
this program. If not, see <http://www.gnu.org/licenses/>.

__author__ = "bzhxx"
__contact__ = "https://github.com/bzhxx"
__license__ = "GPLv3"

*/
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "gwenesis_io.h"
#include "gwenesis_savestate.h"
#include "m68k.h"

unsigned char button_state[3]= {0xff,0xff,0xff};

/* 6-button pad state */
int gwenesis_io_pad_6button = 0;
static unsigned char button_state_extra[3] = {0xff, 0xff, 0xff}; /* X,Y,Z,Mode (active low) */
static int th_counter[3] = {0, 0, 0};          /* TH transition counter (0-7) */
static int th_last_cycle[3] = {0, 0, 0};       /* m68k cycle at last TH transition */

/* Button mapping 
    7 6 5 4 3 2 1 0
Start A B C R L D U 
*/
static unsigned char gwenesis_io_pad_state[3] = {0x33,0x33,0x33};

#define GWENESIS_IO_VERSION 0x81 /* oversea NTSC model version 81 */
/*
$A10003	:	MODE 	VMOD 	DISK 	RSV 	VER3 	VER2 	VER1 	VER0
MODE (R) 	0: Domestic Model
  	        1: Overseas Model
VMOD (R) 	0: NTSC CPU clock 7.67 MHz
  	        1: PAL CPU clock 7.60 MHz
RSV (R) 	Currently not used
VER3-0 (R)	MEGA DRIVE version is indicated by $0-$F. The present hardware version is indicated by $0. 
$A10003	: DATA 1 ( CTRL1 )
$A10005	: DATA 2 ( CTRL2 )
$A10007	: DATA 3 ( EXP )
$A10009	: CTRL 1
$A1000B	: CTRL 2
$A1000D	: CTRL 3
$A1000F	: TxDATA 1
$A10011	: RxDATA 1
$A10013	: S-CTRL 1
$A10015	: TxDATA 2
$A10017	: RxDATA 2
$A10019	: S-CTRL 2
$A1001B	: TxDATA 3
$A1001D	: RxDATA 3
$A1001F	: S-CTRL 3 

DATA shows the status of each port. The I/O direction of each bit is set by CTRL and S-CTRL.
DATA =	PD7 	PD6 	PD5 	PD4 	PD3 	PD2 	PD1 	PD0

PD7 (RW)
PD6 (RW) TH
PD5 (RW) TR
PD4 (RW) TL
PD3 (RW) RIGHT
PD2 (RW) LEFT
PD1 (RW) DOWN
PD0 (RW) UP 

TH = 0
PD7 0
PD6 TH=0
PD5 Start
PD4 A
PD3 0
PD2 0
PD1 DOWN
PD0 UP    

TH = 1
PD7 0
PD6 TH=1
PD5 B
PD4 C
PD3 RIGHT
PD2 LEFT
PD1 DOWN
PD0 UP   


CTRL designates the I/O direction of each port and the INTERRUPT CONTROL of TH.
CTRL = 	INT 	PC6 	PC5 	PC4 	PC3 	PC2 	PC1 	PC0

INT (RW)	0: TH-INT PROHIBITED
	1: TH-INT ALLOWED
PC6 (RW)	0: PD6 INPUT MODE
	1: OUTPUT MODE
PC5 (RW)	0: PD5 INPUT MODE
	1: OUTPUT MODE
PC4 (RW)	0: PD4 INPUT MODE
	1: OUTPUT MODE
PC3 (RW)	0: PD3 INPUT MODE
	1: OUTPUT MODE
PC2 (RW)	0: PD2 INPUT MODE
	1: OUTPUT MODE
PC1 (RW)	0: PD1 INPUT MODE
	1: OUTPUT MODE
PC0 (RW)	0: PD0 INPUT MODE
	1: OUTPUT MODE  

S-CTRL is for the status, etc. of each port's mode change, baud rate and SERIAL.

S-CTRL = BPS1 	BPS0 	SIN 	SOUT 	RINT 	RERR 	RRDY 	TFUL

SIN (RW) 	0: TR-PARALLEL MODE
	1: SERIAL IN
SOUT (RW)	0: TL-PARALLEL MODE
	1: SERIAL OUT
RINT (RW)	0: Rxd READY INTERRUPT PROHIBITED
	1: Rxd READY INTERRUPT ALLOWED
RERR (R) 	0:
	1: Rxd ERROR
RRDY (R) 	0:
	1: Rxd READY
TFUL (R) 	0:
	1: Txd FULL 
*/

unsigned char io_reg[16] = {GWENESIS_IO_VERSION, /* 0x1 Version */
                             0x7f, 0x7f, 0x7f,   /* 0x3-5-7 JOYPAD DATA 1 2 & EXT */
                             0x00, 0x00, 0x00,   /* 0x9-A-C JOYPAD CTRL 1 2 & EXT */
                             0xff,    0,    0,   /* PORT 1 */
                             0xff,    0,    0,   /* PORT 2 */
                             0xff,    0,    0};  /* PORT 3 */

void gwenesis_io_pad_release_button(int pad, int button)
{
    if (button < 8)
        button_state[pad] |= (1 << button);
    else
        button_state_extra[pad] |= (1 << (button - 8));
}

void gwenesis_io_pad_press_button(int pad, int button)
{
    if (button < 8)
        button_state[pad] &= ~(1 << button);
    else
        button_state_extra[pad] &= ~(1 << (button - 8));
}

static inline void gwenesis_io_pad_write(int pad, int value)
{
    unsigned char mask = io_reg[pad + 4];
    unsigned char old_state = gwenesis_io_pad_state[pad];

    gwenesis_io_pad_state[pad] &= ~mask;
    gwenesis_io_pad_state[pad] |= value & mask;

    /* 6-button protocol: count TH (bit 6) transitions */
    if (gwenesis_io_pad_6button) {
        if ((gwenesis_io_pad_state[pad] ^ old_state) & 0x40) {
            th_counter[pad]++;
            if (th_counter[pad] >= 8)
                th_counter[pad] = 0;
            th_last_cycle[pad] = m68k_cycles_master();
        }
    }
}

static inline unsigned char gwenesis_io_pad_read(int pad)
{
    unsigned char value;

    /* get host button */
    gwenesis_io_get_buttons();

    /* 6-button timeout: reset counter if no TH transition for ~1.5ms
     * (80000 master clock cycles at 53.69 MHz) */
    if (gwenesis_io_pad_6button && th_counter[pad] > 0) {
        int elapsed = m68k_cycles_master() - th_last_cycle[pad];
        if (elapsed < 0 || elapsed > 80000)
            th_counter[pad] = 0;
    }

    value = gwenesis_io_pad_state[pad] & 0x40;
    value |= 0x3f;

    if (value & 0x40) {
        /* TH = 1 */
        if (gwenesis_io_pad_6button && th_counter[pad] == 6) {
            /* Cycle 7: C B Mode X Y Z */
            return 0x40 | (button_state[pad] & 0x30)
                        | (button_state_extra[pad] & 0x0F);
        }
        value &= (button_state[pad] & 0x3f);
    } else {
        /* TH = 0 */
        if (gwenesis_io_pad_6button && th_counter[pad] == 5) {
            /* Cycle 6: Start A 0 0 0 0 */
            return ((button_state[pad] >> 2) & 0x30);
        }
        if (gwenesis_io_pad_6button && th_counter[pad] == 7) {
            /* Cycle 8: Start A 1 1 1 1 */
            return ((button_state[pad] >> 2) & 0x30) | 0x0F;
        }
        value &= ((button_state[pad] & 3) | ((button_state[pad] >> 2) & 0x30));
    }
    return value;
}

void gwenesis_io_write_ctrl(unsigned int address, unsigned int value)
{

    address >>= 1;
 
    // JOYPAD DATA
    if (address >= 0x1 && address <= 0x3)
    {

        io_reg[address] = value;
        gwenesis_io_pad_write(address - 1, value);
        return;
    }
    // JOYPAD CTRL
    else if (address >= 0x4 && address <= 0x6)
    {
        if (io_reg[address] != value)
        {
            io_reg[address] = value;
            gwenesis_io_pad_write(address - 4, io_reg[address - 3]);
        }
        return;
    }

    return;
}

unsigned int gwenesis_io_read_ctrl(unsigned int address)
{
    address >>= 1;
    if (address >= 0x1 && address < 0x4)
    {
        unsigned char mask = 0x80 | io_reg[address + 3];
        unsigned char value;
        value = io_reg[address] & mask;
        value |= gwenesis_io_pad_read(address - 1) & ~mask;

        return value;
    }
    else
    {
        return io_reg[address];
    }
}

void gwenesis_io_set_reg(unsigned int reg, unsigned int value) {
    io_reg[reg] = value;
    return;
}

void gwenesis_io_save_state() {
    SaveState* state;
    state = saveGwenesisStateOpenForWrite("io");
    saveGwenesisStateSetBuffer(state, "button_state", button_state, sizeof(button_state));
    saveGwenesisStateSetBuffer(state, "gwenesis_io_pad_state", gwenesis_io_pad_state, sizeof(gwenesis_io_pad_state));
    saveGwenesisStateSetBuffer(state, "io_reg", io_reg, sizeof(io_reg));
    saveGwenesisStateSetBuffer(state, "btn_state_extra", button_state_extra, sizeof(button_state_extra));
    saveGwenesisStateSetBuffer(state, "th_counter", th_counter, sizeof(th_counter));
    saveGwenesisStateSet(state, "pad_6button", gwenesis_io_pad_6button);
}

void gwenesis_io_load_state() {
    SaveState* state = saveGwenesisStateOpenForRead("io");
    saveGwenesisStateGetBuffer(state, "button_state", button_state, sizeof(button_state));
    saveGwenesisStateGetBuffer(state, "gwenesis_io_pad_state", gwenesis_io_pad_state, sizeof(gwenesis_io_pad_state));
    saveGwenesisStateGetBuffer(state, "io_reg", io_reg, sizeof(io_reg));
    saveGwenesisStateGetBuffer(state, "btn_state_extra", button_state_extra, sizeof(button_state_extra));
    saveGwenesisStateGetBuffer(state, "th_counter", th_counter, sizeof(th_counter));
    gwenesis_io_pad_6button = saveGwenesisStateGet(state, "pad_6button");
}
