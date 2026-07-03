#include "nes_orchestrator.h"
#include "shared_state.h"
#include "nofrendo_host.h"
#include <circle/alloc.h>
#include <circle/logger.h>
#include <circle/timer.h>
#include <circle/synchronize.h>
#include <stdio.h>
#include <string.h>

#define __time_t_defined
#define _TIME_T_DECLARED

extern "C" {
#include "../nofrendo/src/nofrendo/nofrendo.h"
#include "../nofrendo/src/nofrendo/event.h"
#include "../nofrendo/src/nofrendo/osd.h"
#include "../nofrendo/src/nofrendo/gui.h"
#include "../nofrendo/src/nofrendo/vid_drv.h"
#include "../nofrendo/src/nofrendo/nes/nes.h"
#include "../nofrendo/src/nofrendo/nes/nesstate.h"
#include "../nofrendo/src/statefile_wrapper.h"
}

static const char FromOrchestrator[] = "orchestrator";

CNESOrchestrator::CNESOrchestrator(FATFS *pFileSystem)
    : m_pFileSystem(pFileSystem),
      m_pRomBuffer(nullptr),
      m_nRomCapacity(0),
      m_bRomLoaded(FALSE),
      m_bInitialized(FALSE),
      m_bIsPAL(FALSE),
      m_pMachine(nullptr),
      m_FrameCounter(0),
      m_nRewindWriteIdx(0),
      m_nRewindCount(0),
      m_nRewindFrameCounter(0) {
    m_CurrentRomName[0] = '\0';
}

CNESOrchestrator::~CNESOrchestrator() {
    if (m_pMachine != nullptr) {
        nes_destroy(&m_pMachine);
        m_pMachine = nullptr;
    }
    if (m_bInitialized) {
        vid_shutdown();
        gui_shutdown();
        osd_shutdown();
    }
    if (m_pRomBuffer != nullptr) {
        delete[] m_pRomBuffer;
        m_pRomBuffer = nullptr;
    }
}

boolean CNESOrchestrator::Initialize() {
    if (!m_bInitialized) {
        if (osd_init() != 0) {
            CLogger::Get()->Write(FromOrchestrator, LogError, "osd_init failed");
            return FALSE;
        }
        if (gui_init() != 0) {
            CLogger::Get()->Write(FromOrchestrator, LogError, "gui_init failed");
            return FALSE;
        }
        
        vidinfo_t video;
        osd_getvideoinfo(&video);
        if (vid_init(video.default_width, video.default_height, video.driver) != 0) {
            CLogger::Get()->Write(FromOrchestrator, LogError, "vid_init failed");
            return FALSE;
        }
        
        event_init();
        event_set_system(system_nes);
        m_bInitialized = TRUE;
    }

    m_bRomLoaded = FALSE;
    return TRUE;
}

boolean CNESOrchestrator::LoadROM(const char *pRomName, unsigned nRomSize) {
    CLogger::Get()->Write(FromOrchestrator, LogNotice, "Loading ROM: %s (size %u)", pRomName, nRomSize);

    if (m_pMachine != nullptr) {
        nes_destroy(&m_pMachine);
    }

    if (nRomSize > m_nRomCapacity) {
        u8 *pNew = new u8[nRomSize];
        if (pNew == nullptr) {
            CLogger::Get()->Write(FromOrchestrator, LogError, "Failed to allocate NES ROM buffer (%u bytes)", nRomSize);
            return FALSE;
        }
        if (m_pRomBuffer != nullptr) {
            delete[] m_pRomBuffer;
        }
        m_pRomBuffer = pNew;
        m_nRomCapacity = nRomSize;
    }

    FIL file;
    FRESULT res = f_open(&file, pRomName, FA_READ);
    if (res != FR_OK) {
        CLogger::Get()->Write(FromOrchestrator, LogError, "Failed to open NES ROM file: %s (error %d)", pRomName, res);
        return FALSE;
    }

    UINT bytesRead = 0;
    res = f_read(&file, m_pRomBuffer, nRomSize, &bytesRead);
    f_close(&file);
    if (res != FR_OK || bytesRead != nRomSize) {
        CLogger::Get()->Write(FromOrchestrator, LogError, "Failed to read NES ROM file: %s", pRomName);
        return FALSE;
    }

    NofrendoHostSetROMData(m_pRomBuffer, nRomSize);
    NofrendoHostResetInput();

    m_pMachine = nes_create();
    if (m_pMachine == nullptr) {
        CLogger::Get()->Write(FromOrchestrator, LogError, "nes_create failed");
        return FALSE;
    }

    if (nes_insertcart(pRomName, m_pMachine) != 0) {
        CLogger::Get()->Write(FromOrchestrator, LogError, "nes_insertcart failed for %s", pRomName);
        // nes_insertcart() tears down the machine internally on failure.
        // Avoid double-destroying the same instance here.
        m_pMachine = nullptr;
        m_bRomLoaded = FALSE;
        return FALSE;
    }

    // Nofrendo refresh mode is selected at build time via the PAL define.
    m_bIsPAL = (NES_REFRESH_RATE == 50) ? TRUE : FALSE;

    state_setslot(0);
    m_FrameCounter = 0;
    m_nRewindWriteIdx = 0;
    m_nRewindCount = 0;
    m_nRewindFrameCounter = 0;
    strncpy(m_CurrentRomName, pRomName, sizeof(m_CurrentRomName) - 1);
    m_CurrentRomName[sizeof(m_CurrentRomName) - 1] = '\0';
    m_bRomLoaded = TRUE;
    return TRUE;
}

void CNESOrchestrator::RunFrame() {
    if (!m_bRomLoaded || m_pMachine == nullptr) {
        return;
    }

    while (g_SharedState.video_frame_ready) {
        CTimer::SimpleusDelay(100);
    }

    int idx = g_SharedState.emu_write_idx;
    g_SharedState.start_line[idx] = 0;
    g_SharedState.game_w[idx] = 256;
    g_SharedState.game_h[idx] = 240;

    NofrendoHostBeginFrame(g_SharedState.emu_frame_buffer[idx]);
    nes_setcontext(m_pMachine);

    m_FrameCounter++;

    nes_emulate_frame();

#if AUDIO
    if (m_pMachine->apu != nullptr) {
        int remaining = m_pMachine->apu->num_samples;
        static int16 mono16_buf[1024];
        static uint8 mono8_buf[1024];
        static s16 stereo_buf[2048];
        while (remaining > 0) {
            int chunk = remaining;
            if (chunk > 1024) {
                chunk = 1024;
            }

            if (m_pMachine->apu->sample_bits == 16) {
                m_pMachine->apu->process(mono16_buf, chunk);
                for (int i = 0; i < chunk; i++) {
                    stereo_buf[i * 2] = mono16_buf[i];
                    stereo_buf[i * 2 + 1] = mono16_buf[i];
                }
            } else {
                m_pMachine->apu->process(mono8_buf, chunk);
                for (int i = 0; i < chunk; i++) {
                    s16 sample = (s16)(((int)mono8_buf[i] - 128) << 8);
                    stereo_buf[i * 2] = sample;
                    stereo_buf[i * 2 + 1] = sample;
                }
            }
            g_SharedState.audio_ring_buffer.Write(stereo_buf, chunk);
            remaining -= chunk;
        }
    }
#endif

    nes_getcontext(m_pMachine);
    CaptureRewindState();

    g_SharedState.emu_read_idx = idx;
    g_SharedState.emu_write_idx = 1 - idx;
    DataMemBarrier();
    g_SharedState.video_frame_ready = TRUE;
}

void CNESOrchestrator::SaveState(int slot) {
    if (!m_bRomLoaded || m_pMachine == nullptr) {
        return;
    }
    nes_setcontext(m_pMachine);
    statefile_set_rewind_mode(0);
    state_setslot(slot);
    state_save();
    nes_getcontext(m_pMachine);
}

void CNESOrchestrator::LoadState(int slot) {
    if (!m_bRomLoaded || m_pMachine == nullptr) {
        return;
    }
    nes_setcontext(m_pMachine);
    statefile_set_rewind_mode(0);
    state_setslot(slot);
    state_load();
    nes_getcontext(m_pMachine);
}

boolean CNESOrchestrator::IsPAL() const {
    return m_bIsPAL;
}

void CNESOrchestrator::CaptureRewindState() {
    if (!m_bRomLoaded || m_pMachine == nullptr) {
        return;
    }

    m_nRewindFrameCounter++;
    u32 framesPerSec = IsPAL() ? 50 : 60;
    if (m_nRewindFrameCounter < framesPerSec) {
        return;
    }
    m_nRewindFrameCounter = 0;

    int slot = RewindSlotBase + m_nRewindWriteIdx;
    nes_setcontext(m_pMachine);
    statefile_set_rewind_mode(1);
    state_setslot_silent(slot);
    if (state_save() == 0) {
        m_nRewindWriteIdx = (m_nRewindWriteIdx + 1) % RewindSlots;
        if (m_nRewindCount < RewindSlots) {
            m_nRewindCount++;
        }
    }

    // Keep the user-facing save/load slot stable.
    state_setslot_silent(0);
    statefile_set_rewind_mode(0);
    nes_getcontext(m_pMachine);
}

void CNESOrchestrator::RewindState() {
    if (!m_bRomLoaded || m_pMachine == nullptr || m_nRewindCount == 0) {
        return;
    }

    // Oldest captured state: index 0 when buffer not full; otherwise current write index.
    int loadIdx = (m_nRewindCount == RewindSlots) ? m_nRewindWriteIdx : 0;
    int slot = RewindSlotBase + loadIdx;

    nes_setcontext(m_pMachine);
    statefile_set_rewind_mode(1);
    state_setslot_silent(slot);
    if (state_load() == 0) {
        // Start a fresh rewind window from this loaded point.
        m_nRewindWriteIdx = 0;
        m_nRewindCount = 0;
        m_nRewindFrameCounter = 0;
    }

    state_setslot_silent(0);
    statefile_set_rewind_mode(0);
    nes_getcontext(m_pMachine);
}
