#ifndef NES_ORCHESTRATOR_H
#define NES_ORCHESTRATOR_H

#include <circle/types.h>
#include <ff.h>

struct nes_s;

class CNESOrchestrator {
public:
    CNESOrchestrator(FATFS *pFileSystem);
    ~CNESOrchestrator();

    boolean Initialize();
    boolean LoadROM(const char *pRomName, unsigned nRomSize);
    void RunFrame();

    void SaveState(int slot = 0);
    void LoadState(int slot = 0);
    boolean IsPAL() const;

    void CaptureRewindState();
    void RewindState();

private:
    static const int RewindSlots = 6;
    static const int RewindSlotBase = 4; // use slots 4..9 to avoid clobbering user slot 0

    FATFS *m_pFileSystem;
    u8 *m_pRomBuffer;
    unsigned m_nRomCapacity;
    boolean m_bRomLoaded;
    boolean m_bInitialized;
    boolean m_bIsPAL;
    char m_CurrentRomName[128];
    nes_s *m_pMachine;
    unsigned long long m_FrameCounter;
    int m_nRewindWriteIdx;
    int m_nRewindCount;
    u32 m_nRewindFrameCounter;
};

#endif
