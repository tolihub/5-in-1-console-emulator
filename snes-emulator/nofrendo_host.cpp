#include "nofrendo_host.h"
#include "shared_state.h"
#include <circle/timer.h>
#include <circle/logger.h>
#include <string.h>

#define __time_t_defined
#define _TIME_T_DECLARED

extern "C" {
#include "../nofrendo/src/nofrendo/nofrendo.h"
#include "../nofrendo/src/nofrendo/osd.h"
#include "../nofrendo/src/nofrendo/event.h"
#include "../nofrendo/src/nofrendo/nes/nes.h"
#include "../nofrendo/src/nofrendo/nes/nesinput.h"
#include "../nofrendo/src/nofrendo/gui.h"
}

static const u8 *s_pRomData = nullptr;
static unsigned s_nRomSize = 0;
static u16 *s_pFrameBuffer = nullptr;
static u16 s_Palette555[256];
static const int s_NesSampleRate = 44100;
static const int s_NesSampleBits = 16;
static u16 s_LastPad1 = 0;
static u16 s_LastPad2 = 0;
static volatile boolean s_RequestSingleFrame = FALSE;
static volatile int s_ForcedTickCounter = 0;
static bitmap_t s_DummyScreen = {
    NES_SCREEN_WIDTH,
    NES_SCREEN_HEIGHT,
    NES_SCREEN_WIDTH,
    false,
    nullptr
};

void NofrendoHostSetROMData(const u8 *pData, unsigned nSize) {
    s_pRomData = pData;
    s_nRomSize = nSize;
}

void NofrendoHostBeginFrame(u16 *pFrameBuffer) {
    s_pFrameBuffer = pFrameBuffer;
}

void NofrendoHostResetInput() {
    s_LastPad1 = 0;
    s_LastPad2 = 0;
    s_RequestSingleFrame = FALSE;
}

void NofrendoHostRequestSingleFrame() {
    s_RequestSingleFrame = TRUE;
    s_ForcedTickCounter++;
}

static void DispatchButtonEvent(int eventId, boolean isPressed, boolean wasPressed) {
    if (isPressed == wasPressed) {
        return;
    }
    event_t evt = event_get(eventId);
    if (evt != nullptr) {
        evt(isPressed ? INP_STATE_MAKE : INP_STATE_BREAK);
    }
}

static void HandlePadEvents(u16 pad, u16 prev, boolean secondPad) {
    const int up = secondPad ? event_joypad2_up : event_joypad1_up;
    const int down = secondPad ? event_joypad2_down : event_joypad1_down;
    const int left = secondPad ? event_joypad2_left : event_joypad1_left;
    const int right = secondPad ? event_joypad2_right : event_joypad1_right;
    const int a = secondPad ? event_joypad2_a : event_joypad1_a;
    const int b = secondPad ? event_joypad2_b : event_joypad1_b;
    const int start = secondPad ? event_joypad2_start : event_joypad1_start;
    const int select = secondPad ? event_joypad2_select : event_joypad1_select;

    const boolean aPressed = ((pad & (1 << 4)) != 0) || ((pad & (1 << 6)) != 0);
    const boolean bPressed = ((pad & (1 << 5)) != 0) || ((pad & (1 << 7)) != 0);
    const boolean aWasPressed = ((prev & (1 << 4)) != 0) || ((prev & (1 << 6)) != 0);
    const boolean bWasPressed = ((prev & (1 << 5)) != 0) || ((prev & (1 << 7)) != 0);

    DispatchButtonEvent(up, (pad & (1 << 0)) != 0, (prev & (1 << 0)) != 0);
    DispatchButtonEvent(down, (pad & (1 << 1)) != 0, (prev & (1 << 1)) != 0);
    DispatchButtonEvent(left, (pad & (1 << 2)) != 0, (prev & (1 << 2)) != 0);
    DispatchButtonEvent(right, (pad & (1 << 3)) != 0, (prev & (1 << 3)) != 0);
    DispatchButtonEvent(a, aPressed, aWasPressed);
    DispatchButtonEvent(b, bPressed, bWasPressed);
    DispatchButtonEvent(start, (pad & (1 << 10)) != 0, (prev & (1 << 10)) != 0);
    DispatchButtonEvent(select, (pad & (1 << 11)) != 0, (prev & (1 << 11)) != 0);
}

extern "C" char *osd_getromdata(const char *name) {
    (void)name;
    (void)s_nRomSize;
    return (char *)s_pRomData;
}

extern "C" void osd_unloadromdata() {
    s_pRomData = nullptr;
    s_nRomSize = 0;
}

extern "C" void ppu_scanline_blit(uint8_t *bmp, int scanline, bool draw_flag) {
    if (!draw_flag || s_pFrameBuffer == nullptr) {
        return;
    }
    if (scanline < 0 || scanline >= NES_SCREEN_HEIGHT) {
        return;
    }

    uint8_t *src = bmp + 8;
    u16 *dst = s_pFrameBuffer + scanline * NES_SCREEN_WIDTH;
    for (int x = 0; x < NES_SCREEN_WIDTH; x++) {
        dst[x] = s_Palette555[src[x]];
    }
}

extern "C" int osd_init(void) {
    return 0;
}

extern "C" void osd_shutdown(void) {}

extern "C" int osd_main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    return 0;
}

extern "C" void osd_getmouse(int *x, int *y, int *button) {
    if (x) *x = 0;
    if (y) *y = 0;
    if (button) *button = 0;
}

extern "C" void osd_getinput(void) {
    u16 pad1 = g_SharedState.pad1;
    u16 pad2 = g_SharedState.pad2;
    HandlePadEvents(pad1, s_LastPad1, FALSE);
    HandlePadEvents(pad2, s_LastPad2, TRUE);
    s_LastPad1 = pad1;
    s_LastPad2 = pad2;

    if (s_RequestSingleFrame) {
        nes_poweroff();
        s_RequestSingleFrame = FALSE;
    }
}

extern "C" int osd_installtimer(int frequency, void *func, int funcsize, void *counter, int countersize) {
    (void)frequency;
    (void)func;
    (void)funcsize;
    (void)counter;
    (void)countersize;
    return 0;
}

extern "C" void osd_fullname(char *fullname, const char *shortname) {
    strncpy(fullname, shortname, PATH_MAX);
    fullname[PATH_MAX - 1] = '\0';
}

extern "C" char *osd_newextension(char *string, char *ext) {
    int l = strlen(string);
    while (l && string[l] != '.') {
        l--;
    }
    if (l) {
        string[l] = 0;
    }
    strcat(string, ext);
    return string;
}

extern "C" int osd_makesnapname(char *filename, int len) {
    (void)filename;
    (void)len;
    return -1;
}

extern "C" int osd_nofrendo_ticks(void) {
    if (s_RequestSingleFrame) {
        static int last_returned_counter = -1;
        static int return_val = 0;
        if (s_ForcedTickCounter != last_returned_counter) {
            last_returned_counter = s_ForcedTickCounter;
            return_val = s_ForcedTickCounter;
        } else {
            return_val = s_ForcedTickCounter + 1;
        }
        return return_val;
    }
    return (int)(CTimer::GetClockTicks64() / 16667);
}

extern "C" void osd_setsound(void (*playfunc)(void *buffer, int size)) {
    (void)playfunc;
}

extern "C" void osd_getsoundinfo(sndinfo_t *info) {
    info->sample_rate = s_NesSampleRate;
    info->bps = s_NesSampleBits;
}

static int host_vid_init(int width, int height) {
    (void)width;
    (void)height;
    return 0;
}

static void host_vid_shutdown(void) {}

static int host_vid_setmode(int width, int height) {
    (void)width;
    (void)height;
    return 0;
}

static void host_vid_setpalette(rgb_t *pal) {
    for (int i = 0; i < 256; i++) {
        // Match the active 16-bit path used by the rest of the emulator pipeline.
        s_Palette555[i] =
            ((pal[i].r >> 3) << 11) |
            ((pal[i].g >> 2) << 5) |
            (pal[i].b >> 3);
    }
}

static void host_vid_clear(uint8 color) {
    (void)color;
}

static bitmap_t *host_vid_lock_write(void) {
    return &s_DummyScreen;
}

static void host_vid_free_write(int num_dirties, rect_t *dirty_rects) {
    (void)num_dirties;
    (void)dirty_rects;
}

static void host_vid_custom_blit(bitmap_t *primary, int num_dirties, rect_t *dirty_rects) {
    (void)primary;
    (void)num_dirties;
    (void)dirty_rects;
}

static viddriver_t s_HostVideoDriver = {
    "mega-snes-pi-nofrendo",
    host_vid_init,
    host_vid_shutdown,
    host_vid_setmode,
    host_vid_setpalette,
    host_vid_clear,
    host_vid_lock_write,
    host_vid_free_write,
    host_vid_custom_blit,
    false
};

extern "C" void osd_getvideoinfo(vidinfo_t *info) {
    info->default_width = NES_SCREEN_WIDTH;
    info->default_height = NES_SCREEN_HEIGHT;
    info->driver = &s_HostVideoDriver;
}

extern "C" void gui_tick(int ticks) {
    (void)ticks;
}

extern "C" void gui_setrefresh(int frequency) {
    (void)frequency;
}

extern "C" void gui_sendmsg(int color, char *format, ...) {
    (void)color;
    (void)format;
}

extern "C" int gui_init(void) {
    return 0;
}

extern "C" void gui_shutdown(void) {}
extern "C" void gui_frame(bool draw) { (void)draw; }
extern "C" void gui_togglefps(void) {}
extern "C" void gui_togglegui(void) {}
extern "C" void gui_togglewave(void) {}
extern "C" void gui_togglepattern(void) {}
extern "C" void gui_toggleoam(void) {}
extern "C" void gui_decpatterncol(void) {}
extern "C" void gui_incpatterncol(void) {}
extern "C" void gui_savesnap(void) {}
extern "C" void gui_togglesprites(void) {}
extern "C" void gui_togglefs(void) {}
extern "C" void gui_displayinfo() {}
extern "C" void gui_toggle_chan(int chan) { (void)chan; }
extern "C" void gui_setfilter(int filter_type) { (void)filter_type; }

extern "C" {
rgb_t gui_pal[GUI_TOTALCOLORS] = {
    { 0x00, 0x00, 0x00 },
    { 0x3F, 0x3F, 0x3F },
    { 0x7F, 0x7F, 0x7F },
    { 0xBF, 0xBF, 0xBF },
    { 0xFF, 0xFF, 0xFF },
    { 0xFF, 0x00, 0x00 },
    { 0x00, 0xFF, 0x00 },
    { 0x00, 0x00, 0xFF },
    { 0xFF, 0xFF, 0x00 },
    { 0xFF, 0xAF, 0x00 },
    { 0xFF, 0x00, 0xFF },
    { 0x3F, 0x7F, 0x7F },
    { 0x00, 0x2A, 0x00 },
    { 0x00, 0x00, 0x3F }
};
}

extern "C" void main_insert(const char *filename, system_t type) {
    (void)filename;
    (void)type;
}

extern "C" void main_eject(void) {}
extern "C" void main_quit(void) {}
