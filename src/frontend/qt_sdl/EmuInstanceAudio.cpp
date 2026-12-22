/*
    Copyright 2016-2025 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

#include "Config.h"
#include "NDS.h"
#include "SPU.h"
#include "Platform.h"
#include "main.h"

#include "mic_blow.h"

using namespace melonDS;

#define INTERNAL_FRAME_RATE 59.8260982880808f

// --- AUDIO OUTPUT -----------------------------------------------------------


void EmuInstance::audioInit()
{
    audioVolume = localCfg.GetInt("Audio.Volume");
    audioDSiVolumeSync = localCfg.GetBool("Audio.DSiVolumeSync");

    audioMuted = false;
    audioSyncCond = SDL_CreateCond();
    audioSyncLock = SDL_CreateMutex();

    audioFreq = 48000; // TODO: make both of these configurable?
    audioBufSize = 512;

    SDL_AudioSpec whatIwant, whatIget;
    memset(&whatIwant, 0, sizeof(SDL_AudioSpec));
    whatIwant.freq = audioFreq;
    whatIwant.format = AUDIO_S16LSB;
    whatIwant.channels = 2;
    whatIwant.samples = audioBufSize;
    whatIwant.callback = audioCallback;
    whatIwant.userdata = this;
    audioDevice = SDL_OpenAudioDevice(NULL, 0, &whatIwant, &whatIget, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!audioDevice)
    {
        Platform::Log(Platform::LogLevel::Error, "Audio init failed: %s\n", SDL_GetError());
    }
    else
    {
        audioFreq = whatIget.freq;
        audioBufSize = whatIget.samples;
        Platform::Log(Platform::LogLevel::Info, "Audio output frequency: %d Hz\n", audioFreq);
        Platform::Log(Platform::LogLevel::Info, "Audio output buffer size: %d samples\n", audioBufSize);
        SDL_PauseAudioDevice(audioDevice, 1);
    }

    audioSampleFrac = 0;

    audioMusicNormal = globalCfg.GetBool("Audio.MusicNormalSpeed");
    musicVolume = std::clamp(globalCfg.GetInt("Audio.MusicVolume"), 0, 100);
    sfxVolume = std::clamp(globalCfg.GetInt("Audio.SFXVolume"), 0, 100);

    micStarted = false;
    micDevice = 0;
    micWavBuffer = nullptr;
    micBuffer = nullptr;

    micLock = SDL_CreateMutex();

    setupMicInputData();
}

void EmuInstance::audioDeInit()
{
    if (audioDevice) SDL_CloseAudioDevice(audioDevice);
    audioDevice = 0;
    micClose();
    micStarted = false;

    if (audioSyncCond) SDL_DestroyCond(audioSyncCond);
    audioSyncCond = nullptr;

    if (audioSyncLock) SDL_DestroyMutex(audioSyncLock);
    audioSyncLock = nullptr;

    if (micWavBuffer) delete[] micWavBuffer;
    micWavBuffer = nullptr;

    if (micLock) SDL_DestroyMutex(micLock);
    micLock = nullptr;
}

void EmuInstance::audioMute()
{
    audioMuted = false;
    if (numEmuInstances() < 2) return;

    switch (mpAudioMode)
    {
        case 1: // only instance 1
            if (instanceID > 0) audioMuted = true;
            break;

        case 2: // only currently focused instance
            audioMuted = true;
            for (int i = 0; i < kMaxWindows; i++)
            {
                if (!windowList[i]) continue;
                if (windowList[i]->isFocused())
                {
                    audioMuted = false;
                    break;
                }
            }
            break;
    }
}

void EmuInstance::audioSync()
{
    if (audioDevice)
    {
        SDL_LockMutex(audioSyncLock);
        while (nds->SPU.GetOutputSize() >= audioFreq / INTERNAL_FRAME_RATE)
        {
            int ret = SDL_CondWaitTimeout(audioSyncCond, audioSyncLock, 500);
            if (ret == SDL_MUTEX_TIMEDOUT) break;
        }
        SDL_UnlockMutex(audioSyncLock);
    }
}

int EmuInstance::audioGetNumSamplesOut(int outlen)
{
    float f_len_in = outlen * (curFPS/targetFPS);
    f_len_in += audioSampleFrac;
    int len_in = (int)floor(f_len_in);
    audioSampleFrac = f_len_in - len_in;

    return len_in;
}

// Fast-forward audio
//
// Stock melonDS, when the emulator runs faster than real time (fast-forward or
// uncapped framerate), plays ~10 ms of audio, throws away everything that was
// produced in between, plays the next 10 ms, etc. Every seam lands at a random
// point of the waveform, which produces the harsh crackling/buzzing sound.
//
// Here, when running fast, each output block is taken from the newest audio and
// spliced to the previous block at the point where the waveforms match best
// (cross-correlation), with a short crossfade. Audio keeps its normal pitch and
// plays "skipping ahead" smoothly instead of crackling.

static inline int monoAt(const s16* buf, int frame)
{
    return ((int)buf[frame*2] + (int)buf[frame*2+1]) >> 1;
}

bool EmuInstance::audioFastCallback(s16* out, int len)
{
    const int ovl = kAudioOverlap;
    const int search = kAudioSearch;
    if (len + ovl + search > kAudioFastBufLen) return false;

    // grab everything the emulator produced since the last callback
    SDL_LockMutex(audioSyncLock);
    int avail = nds->SPU.GetOutputSize();
    if (avail > kAudioFastBufLen) avail = kAudioFastBufLen;
    int got = (avail > 0) ? nds->SPU.ReadOutput(audioFastBuf, avail) : 0;
    SDL_CondSignal(audioSyncCond);
    SDL_UnlockMutex(audioSyncLock);

    if (got < 1)
    {
        // nothing at all: the caller outputs silence, fade in from it next time
        memset(audioTail, 0, sizeof(audioTail));
        audioTailValid = true;
        return false;
    }

    if (got < len + ovl)
    {
        // underflow (barely faster than real time): play what we have, faded in
        // from the previous block, and hold the last frame to fill the gap
        int n = std::min(got, len);
        for (int i = 0; i < n; i++)
        {
            int w = (audioTailValid && i < ovl) ? (i * 256) / ovl : 256;
            for (int c = 0; c < 2; c++)
                out[i*2+c] = (s16)((audioTail[i*2+c] * (256 - w) + audioFastBuf[i*2+c] * w) >> 8);
        }
        for (int i = n; i < len; i++)
            ((u32*)out)[i] = ((u32*)out)[n-1];
        // continuation of a held frame is the same frame
        for (int i = 0; i < ovl; i++)
            ((u32*)audioTail)[i] = ((u32*)out)[len-1];
        audioTailValid = true;
        return true;
    }

    // possible start positions for this block: the newest part of the buffer
    int last = got - (len + ovl);
    int first = std::max(0, last - search);
    int best = last;

    if (audioTailValid && last > first)
    {
        // find where the new audio best continues the previous block
        // (normalized cross-correlation, so loud passages don't win by default)
        double bestScore = -1e300;
        for (int start = first; start <= last; start += 2)
        {
            double xy = 0, yy = 1;
            for (int i = 0; i < ovl; i += 2)
            {
                int y = monoAt(audioFastBuf, start + i);
                xy += (double)monoAt(audioTail, i) * y;
                yy += (double)y * y;
            }
            double score = xy / sqrt(yy);
            if (score > bestScore) { bestScore = score; best = start; }
        }
    }

    const s16* src = &audioFastBuf[best * 2];
    memcpy(out, src, len * 2 * sizeof(s16));

    if (audioTailValid)
    {
        // crossfade from the previous block's continuation into the new block
        for (int i = 0; i < ovl; i++)
        {
            int w = (i * 256) / ovl;
            for (int c = 0; c < 2; c++)
                out[i*2 + c] = (s16)((audioTail[i*2 + c] * (256 - w) + src[i*2 + c] * w) >> 8);
        }
    }

    // remember what follows this block, for the next splice
    memcpy(audioTail, &src[len * 2], ovl * 2 * sizeof(s16));
    audioTailValid = true;
    return true;
}

// Audio at x1 while sped up
//
// Music and sound effects in DS games are driven by the game's own sound driver
// (NitroSDK, running on the ARM7): a periodic alarm wakes it up every ~5.2 ms to
// advance sequences, envelopes and modulation, and to program the SPU channels.
// At xN, all of that runs N times too fast. To get exactly the x1 sound:
//  - the alarm period is multiplied by N, so the sound driver runs at x1;
//  - the SPU gets an audio clock N times slower (SPU::SetTimeScale), so samples
//    play at their real pitch and output is produced in real time.
// The game itself still runs at xN. If no NitroSDK sound driver is found,
// nothing is touched and the regular fast-forward audio is used.

namespace
{
constexpr u32 kSndFrameTicks = 0xAA8;   // SND_PROC_INTERVAL, in 64-cycle timer ticks

bool ptrOk(u32 p) { return p == 0 || (p >= 0x02000000 && p < 0x04000000); }

// 'off' is the offset of the 'period' field (u64) of a periodic OSAlarm
bool sndAlarmLooksValid(const u8* w, u32 off, u32 wsize, u32 period)
{
    if (off < 0x10 || off + 0x10 > wsize) return false;
    auto r32 = [&](u32 o) { return (u32)(w[o] | (w[o+1] << 8) | (w[o+2] << 16) | (w[o+3] << 24)); };
    if (r32(off) != period || r32(off + 4) != 0) return false;     // period
    if (!ptrOk(r32(off - 4)) || !ptrOk(r32(off - 8))) return false; // next, prev
    u32 startLo = r32(off + 8), startHi = r32(off + 12);
    u32 fireLo = r32(off - 0x10), fireHi = r32(off - 0x0C);
    if (startLo == 0 && startHi == 0) return false;
    if (fireHi < startHi || (fireHi == startHi && fireLo < startLo)) return false;
    return true;
}
}

void EmuInstance::audioTimeScaleUpdate(bool active, double speed)
{
    if (!nds) return;
    const u8* wram = nds->ARM7WRAM;
    const u32 wsize = nds->ARM7WRAMSize;

    u32 want = kSndFrameTicks;
    if (active && speed > 1.02)
        want = (u32)lround(kSndFrameTicks * std::clamp(speed, 1.0, 16.0));

    if (want == kSndFrameTicks && !sndAlarmWritten)
    {
        audioTimeScaleSet(1.0);
        if (!sndStreamAlarms.empty()) sndStreamAlarmsUpdate(1.0);
        return;
    }

    // find (or revalidate) the sound driver alarm in ARM7 WRAM
    if (sndAlarmAddr)
    {
        u32 off = (sndAlarmAddr - 0x03800000) & (wsize - 1);
        if (!sndAlarmLooksValid(wram, off, wsize, kSndFrameTicks) &&
            !(sndAlarmWritten && sndAlarmLooksValid(wram, off, wsize, sndAlarmWritten)))
            sndAlarmAddr = 0;
    }
    if (!sndAlarmAddr)
    {
        sndAlarmWritten = 0;
        sndStreamAlarms.clear();
        audioTimeScaleSet(1.0);
        if (want == kSndFrameTicks) return;
        if (sndScanCooldown > 0) { sndScanCooldown--; return; }
        for (u32 off = 0x10; off + 0x10 <= wsize; off += 4)
        {
            if (wram[off] != (kSndFrameTicks & 0xFF) || wram[off+1] != (kSndFrameTicks >> 8)) continue;
            if (sndAlarmLooksValid(wram, off, wsize, kSndFrameTicks)) { sndAlarmAddr = 0x03800000 + off; break; }
        }
        if (!sndAlarmAddr) { sndScanCooldown = 120; return; }
        Platform::Log(Platform::LogLevel::Info, "NitroSDK sound alarm found at %08X\n", sndAlarmAddr);
    }

    // hysteresis: only change the period when the difference exceeds 0.5%
    u32 cur = sndAlarmWritten ? sndAlarmWritten : kSndFrameTicks;
    if (want != kSndFrameTicks && cur != kSndFrameTicks &&
        std::abs((double)want - cur) < cur * 0.005)
        want = cur;

    if (want != cur)
    {
        // NitroSDK computes the next fire time as start + n*period: rebase 'start'
        // on the already scheduled fire time, or changing the period skips ticks
        u32 off = (sndAlarmAddr - 0x03800000) & (wsize - 1);
        u32 fireLo = wram[off-0x10] | (wram[off-0x0F] << 8) | (wram[off-0x0E] << 16) | (wram[off-0x0D] << 24);
        u32 fireHi = wram[off-0x0C] | (wram[off-0x0B] << 8) | (wram[off-0x0A] << 16) | (wram[off-0x09] << 24);
        nds->ARM7Write32(sndAlarmAddr + 8, fireLo);
        nds->ARM7Write32(sndAlarmAddr + 12, fireHi);
        nds->ARM7Write32(sndAlarmAddr, want);
    }
    sndAlarmWritten = (want != kSndFrameTicks) ? want : 0;

    audioTimeScaleSet((double)want / kSndFrameTicks);
    sndStreamAlarmsUpdate((double)want / kSndFrameTicks);
}

// Alarm layout (NitroSDK, 4-byte aligned): handler, arg, tag, fire (u64),
// prev, next, period (u64), start (u64)
void EmuInstance::sndStreamAlarmsUpdate(double scale)
{
    auto ramOk = [](u32 a) { return (a >= 0x02000000 && a < 0x03000000) || (a >= 0x037F8000 && a < 0x03810000); };
    auto rd = [this](u32 a) { return nds->ARM7Read32(a); };

    // rewrite an alarm's period; NitroSDK schedules start + n*period, so
    // 'start' moves to the next fire time to keep the timing continuous
    auto setPeriod = [&](u32 alarm, u32 period)
    {
        nds->ARM7Write32(alarm + 0x24, rd(alarm + 0x0C));
        nds->ARM7Write32(alarm + 0x28, rd(alarm + 0x10));
        nds->ARM7Write32(alarm + 0x1C, period);
    };

    std::vector<u32> found;
    const u32 mainAlarm = sndAlarmAddr - 0x1C;
    if (sndAlarmAddr)
    {
        // the queue is a linked list: go back to its head, then walk it
        u32 a = mainAlarm;
        for (int i = 0; i < 64; i++)
        {
            u32 prev = rd(a + 0x14);
            if (!ramOk(prev) || prev == a) break;
            a = prev;
        }
        for (int i = 0; i < 64 && ramOk(a); i++)
        {
            if (a != mainAlarm && rd(a + 0x20) == 0 && rd(a + 0x1C) != 0)
            {
                // the driver's alarms pass (id << 8) | alarm number as argument
                u32 handler = rd(a), arg = rd(a + 4);
                bool match = sndStreamHandler ? (handler == sndStreamHandler)
                                              : (arg != 0 && arg < 0x10000 && (arg & 0xFF) < 8 && ramOk(handler));
                if (match)
                {
                    sndStreamHandler = handler;
                    found.push_back(a);
                }
            }
            u32 next = rd(a + 0x18);
            if (next == a) break;
            a = next;
        }
    }

    std::vector<SndStreamAlarm> kept;
    for (u32 a : found)
    {
        u32 period = rd(a + 0x1C);
        SndStreamAlarm entry {a, period, period};
        for (const SndStreamAlarm& old : sndStreamAlarms)
        {
            // still the period we wrote: same stream, keep its original period
            if (old.addr == a && old.written == period) { entry = old; break; }
        }

        u32 target = entry.orig;
        if (scale > 1.01)
            target = (u32)std::min<double>(lround(entry.orig * scale), 0xFFFFFFFF);
        if (target != period)
            setPeriod(a, target);
        entry.written = target;

        if (target != entry.orig)
            kept.push_back(entry);
    }
    sndStreamAlarms = std::move(kept);
}

void EmuInstance::audioTimeScaleSet(double scale)
{
    bool was = audioTimeScale >= 1.01, now = scale >= 1.01;
    audioTimeScale = scale;
    nds->SPU.SetTimeScale(scale);
    if (was == now) return;
    // while sped up, speed varies from frame to frame: a ~170 ms buffer absorbs it.
    // Back at x1, return to the stock (low latency) buffer size.
    nds->SPU.SetOutputLimit(now ? 8192 : 0);
    if (!now) nds->SPU.TrimOutput();
}

// Music / sound effects volumes
//
// In the NitroSDK sound driver, each SPU channel is driven by a track (SNDTrack)
// that belongs to a player (SNDPlayer). Music and jingles use players with many
// tracks, sound effects and cries use players with one or two. When a channel is
// keyed on (and once per frame), we look up which player owns it and apply the
// matching gain in the SPU mixer. Game memory is never written.

namespace
{
constexpr u32 kPlayerSize = 0x24, kTrackSize = 0x40, kChannelSize = 0x54, kMaxTracks = 32;

bool sndPlayersLookValid(const u8* w, u32 off, u32 wsize)
{
    if (off < 16 * kChannelSize || off + 16 * kPlayerSize > wsize) return false;
    for (u32 i = 0; i < 16; i++)
    {
        const u8* pl = w + off + i * kPlayerSize;
        if (pl[1] != i) return false;                          // myNo
        if (w[off - 16 * kChannelSize + i * kChannelSize] != i) return false;  // channel array right before
    }
    return true;
}
}

bool EmuInstance::soundLocatePlayers()
{
    const u8* w = nds->ARM7WRAM;
    const u32 wsize = nds->ARM7WRAMSize;
    if (sndPlayersAddr && !sndPlayersLookValid(w, (sndPlayersAddr - 0x03800000) & (wsize - 1), wsize))
        sndPlayersAddr = 0;
    if (!sndPlayersAddr)
    {
        if (sndPlayersCooldown > 0) { sndPlayersCooldown--; return false; }
        for (u32 off = 16 * kChannelSize; off + 16 * kPlayerSize <= wsize; off += 4)
        {
            if (w[off + 1] != 0 || w[off + kPlayerSize + 1] != 1) continue;
            if (sndPlayersLookValid(w, off, wsize)) { sndPlayersAddr = 0x03800000 + off; break; }
        }
        if (!sndPlayersAddr) { sndPlayersCooldown = 120; return false; }
    }
    return true;
}

// gain (out of 256) for channel c, based on the player that drives it
int EmuInstance::soundGainForChannel(int c)
{
    if (musicVolume == 100 && sfxVolume == 100) return 256;
    const int gMusic = musicVolume * 256 / 100;
    const int gSfx = sfxVolume * 256 / 100;
    if (!sndPlayersAddr) return gSfx;

    const u8* w = nds->ARM7WRAM;
    const u32 wsize = nds->ARM7WRAMSize;
    const u32 pOff = (sndPlayersAddr - 0x03800000) & (wsize - 1);
    const u32 cOff = pOff - 16 * kChannelSize;
    const u32 tAddr = sndPlayersAddr + 16 * kPlayerSize;

    const u8* ch = w + cOff + c * kChannelSize;
    u32 cbFunc = ch[0x48] | (ch[0x49] << 8) | (ch[0x4A] << 16) | (ch[0x4B] << 24);
    u32 cbData = ch[0x4C] | (ch[0x4D] << 8) | (ch[0x4E] << 16) | (ch[0x4F] << 24);
    if (!cbFunc || cbData < tAddr || cbData >= tAddr + kMaxTracks * kTrackSize || ((cbData - tAddr) % kTrackSize))
        return gSfx;
    const u32 track = (cbData - tAddr) / kTrackSize;

    for (int i = 0; i < 16; i++)
    {
        const u8* pl = w + pOff + i * kPlayerSize;
        if (!(pl[0] & 1)) continue;
        int ntracks = 0; bool owns = false;
        for (int t = 0; t < 16; t++)
        {
            u8 idx = pl[8 + t];
            if (idx == 0xFF) continue;
            ntracks++;
            if (idx == track) owns = true;
        }
        if (owns)
        {
            // a player counts as music once it has had 3+ tracks, until it stops
            if (ntracks >= 3) sndPlayerIsMusic[i] = true;
            return sndPlayerIsMusic[i] ? gMusic : gSfx;
        }
    }
    return gSfx;
}

void EmuInstance::soundMixUpdate()
{
    if (!nds) return;
    if (!nds->SPU.KeyOnGainHook)
        nds->SPU.KeyOnGainHook = [this](int c) { return soundGainForChannel(c); };

    bool want = (musicVolume != 100 || sfxVolume != 100);
    if (!want)
    {
        if (sndGainsActive)
        {
            for (int c = 0; c < 16; c++) nds->SPU.SetChannelGain(c, 256);
            sndGainsActive = false;
        }
        return;
    }
    if (!soundLocatePlayers()) return;

    const u8* w = nds->ARM7WRAM;
    const u32 pOff = (sndPlayersAddr - 0x03800000) & (nds->ARM7WRAMSize - 1);
    for (int i = 0; i < 16; i++)
        if (!(w[pOff + i * kPlayerSize] & 1)) sndPlayerIsMusic[i] = false;

    // refresh channels that are already playing (e.g. after a slider change)
    for (int c = 0; c < 16; c++)
        nds->SPU.SetChannelGain(c, soundGainForChannel(c));
    sndGainsActive = true;
}

void EmuInstance::audioTimeScaleRestore()
{
    // savestates always store the original period, so they load fine anywhere
    if (nds && sndAlarmAddr && sndAlarmWritten)
    {
        const u8* wram = nds->ARM7WRAM;
        u32 off = (sndAlarmAddr - 0x03800000) & (nds->ARM7WRAMSize - 1);
        nds->ARM7Write32(sndAlarmAddr + 8, wram[off-0x10] | (wram[off-0x0F] << 8) | (wram[off-0x0E] << 16) | (wram[off-0x0D] << 24));
        nds->ARM7Write32(sndAlarmAddr + 12, wram[off-0x0C] | (wram[off-0x0B] << 8) | (wram[off-0x0A] << 16) | (wram[off-0x09] << 24));
        nds->ARM7Write32(sndAlarmAddr, kSndFrameTicks);
        sndAlarmWritten = 0;
    }
    if (nds && !sndStreamAlarms.empty())
        sndStreamAlarmsUpdate(1.0);
}

void EmuInstance::audioCallback(void* data, Uint8* stream, int len)
{
    EmuInstance* inst = (EmuInstance*)data;
    len /= (sizeof(s16) * 2);

    // running faster than real time: time-stretch instead of chopping
    const double timeScale = inst->audioTimeScale;
    if (inst->curFPS > inst->targetFPS * 1.05 && timeScale < 1.01)
    {
        double skew = std::clamp(inst->targetFPS / INTERNAL_FRAME_RATE, 0.995, 1.005);
        inst->nds->SPU.SetOutputSkew(skew);

        bool ok = inst->audioFastCallback((s16*)stream, len);
        if (!ok || inst->audioMuted)
        {
            memset(stream, 0, len*sizeof(s16)*2);
            return;
        }
        if (inst->audioVolume < 256)
        {
            s16* samples = (s16*) stream;
            for (int i = 0; i < len * 2; i++)
                samples[i] = ((s32) samples[i] * inst->audioVolume) >> 8;
        }
        return;
    }

    if (inst->audioTailValid)
    {
        // leaving fast mode: drop the backlog so normal playback resumes with low latency
        inst->audioTailValid = false;
        inst->nds->SPU.TrimOutput();
    }

    double skew = std::clamp(inst->targetFPS / INTERNAL_FRAME_RATE, 0.995, 1.005);
    inst->nds->SPU.SetOutputSkew(skew);

    int len_in = (timeScale >= 1.01) ? len : inst->audioGetNumSamplesOut(len);
    if (len_in > inst->audioBufSize) len_in = inst->audioBufSize;
    s16 buf_in[inst->audioBufSize*2];

    SDL_LockMutex(inst->audioSyncLock);
    int num_in = inst->nds->SPU.ReadOutput((s16*) stream, len_in);
    SDL_CondSignal(inst->audioSyncCond);
    SDL_UnlockMutex(inst->audioSyncLock);

    if ((num_in < 1) || inst->audioMuted)
    {
        memset(stream, 0, len*sizeof(s16)*2);
        return;
    }

    if (inst->audioVolume < 256)
    {
        s16* samples = (s16*) stream;
        for (int i = 0; i < num_in * 2; i++)
            samples[i] = ((s32) samples[i] * inst->audioVolume) >> 8;
    }

    int margin = 6;
    if (num_in < len_in-margin)
    {
        int last = num_in-1;

        for (int i = num_in; i < len_in-margin; i++)
            ((u32*)stream)[i] = ((u32*)stream)[last];
    }
}


// --- MIC INPUT --------------------------------------------------------------


void EmuInstance::micOpen()
{
    memset(micExtBuffer, 0, sizeof(micExtBuffer));
    micExtBufferWritePos = 0;
    micExtBufferCount = 0;
    micBufferReadPos = 0;

    if (micDevice) return;

    if (micInputType != micInputType_External)
    {
        micDevice = 0;
        return;
    }

    int numMics = SDL_GetNumAudioDevices(1);
    if (numMics == 0)
        return;

    micFreq = 48000;
    micBufSize = 1024;
    SDL_AudioSpec whatIwant, whatIget;
    memset(&whatIwant, 0, sizeof(SDL_AudioSpec));
    whatIwant.freq = micFreq;
    whatIwant.format = AUDIO_S16LSB;
    whatIwant.channels = 1;
    whatIwant.samples = micBufSize;
    whatIwant.callback = micCallback;
    whatIwant.userdata = this;
    const char* mic = NULL;
    if (micDeviceName != "")
    {
        mic = micDeviceName.c_str();
    }
    micDevice = SDL_OpenAudioDevice(mic, 1, &whatIwant, &whatIget, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!micDevice)
    {
        Platform::Log(Platform::LogLevel::Error, "Mic init failed: %s\n", SDL_GetError());
    }
    else
    {
        micFreq = whatIget.freq;
        micBufSize = whatIget.samples;
        Platform::Log(Platform::LogLevel::Info, "Mic output frequency: %d Hz\n", micFreq);
        Platform::Log(Platform::LogLevel::Info, "Mic output buffer size: %d samples\n", micBufSize);
        SDL_PauseAudioDevice(micDevice, 0);
    }

    micSampleFrac = 0;
}

void EmuInstance::micClose()
{
    if (micDevice)
        SDL_CloseAudioDevice(micDevice);

    micDevice = 0;
}

void EmuInstance::micStart()
{
    micStarted = true;
    micOpen();
}

void EmuInstance::micStop()
{
    micClose();
    micStarted = false;
}

void EmuInstance::micLoadWav(const std::string& name)
{
    SDL_AudioSpec format;
    memset(&format, 0, sizeof(SDL_AudioSpec));

    if (micWavBuffer) delete[] micWavBuffer;
    micWavBuffer = nullptr;
    micWavLength = 0;

    u8* buf;
    u32 len;
    if (!SDL_LoadWAV(name.c_str(), &format, &buf, &len))
        return;

    if (len > 0x4000000)
    {
        SDL_FreeWAV(buf);
        return;
    }

    SDL_AudioCVT cvt;
    int cvtres = SDL_BuildAudioCVT(&cvt,
        format.format, format.channels, format.freq,
        AUDIO_S16LSB, 1, 47743);

    if (cvtres < 0)
    {
        // failure
        SDL_FreeWAV(buf);
        return;
    }

    if (cvtres == 0)
    {
        // no conversion needed
        micWavLength = len >> 1;
        micWavBuffer = new s16[micWavLength];
        memcpy(micWavBuffer, buf, len);
    }
    else
    {
        // apply conversion
        cvt.len = len;
        cvt.buf = new u8[cvt.len * cvt.len_mult];
        memcpy(cvt.buf, buf, len);

        if (SDL_ConvertAudio(&cvt) < 0)
        {
            delete[] cvt.buf;
            SDL_FreeWAV(buf);
            return;
        }

        micWavLength = cvt.len_cvt >> 1;
        micWavBuffer = new s16[micWavLength];
        memcpy(micWavBuffer, cvt.buf, cvt.len_cvt);
        delete[] cvt.buf;
    }

    SDL_FreeWAV(buf);
}

void EmuInstance::setupMicInputData()
{
    if (micWavBuffer != nullptr)
    {
        delete[] micWavBuffer;
        micWavBuffer = nullptr;
        micWavLength = 0;
    }

    micInputType = globalCfg.GetInt("Mic.InputType");
    micDeviceName = globalCfg.GetString("Mic.Device");
    micWavPath = globalCfg.GetString("Mic.WavPath");

    switch (micInputType)
    {
        case micInputType_Silence:
            micBuffer = nullptr;
            micBufferLength = 0;
            break;
        case micInputType_External:
            micBuffer = micExtBuffer;
            micBufferLength = sizeof(micExtBuffer) / sizeof(s16);
            break;
        case micInputType_Noise:
            micBuffer = (s16*)&mic_blow[0];
            micBufferLength = sizeof(mic_blow) / sizeof(s16);
            break;
        case micInputType_Wav:
            micLoadWav(micWavPath);
            micBuffer = micWavBuffer;
            micBufferLength = micWavLength;
            break;
    }

    micBufferReadPos = 0;
}

int EmuInstance::micReadInput(s16* data, int maxlength)
{
    int type = micInputType;
    if ((type == micInputType_External) && (micExtBufferCount == 0))
        return 0;

    bool cmd = hotkeyDown(HK_Mic);

    if ((!micBuffer) ||
        ((type != micInputType_External) && (!cmd)))
    {
        type = micInputType_Silence;
    }

    if (type == micInputType_Silence)
    {
        micBufferReadPos = 0;
        memset(data, 0, maxlength * sizeof(s16));
        return maxlength;
    }

    if (type == micInputType_External)
        SDL_LockMutex(micLock);

    int readlength = 0;
    while (readlength < maxlength)
    {
        int thislen = maxlength - readlength;
        if ((micBufferReadPos + thislen) > micBufferLength)
            thislen = micBufferLength - micBufferReadPos;

        if (type == micInputType_External)
        {
            if (thislen > micExtBufferCount)
                thislen = micExtBufferCount;

            micExtBufferCount -= thislen;
        }

        if (!thislen)
            break;

        memcpy(data, &micBuffer[micBufferReadPos], thislen * sizeof(s16));
        data += thislen;
        micBufferReadPos += thislen;
        if (micBufferReadPos >= micBufferLength)
            micBufferReadPos -= micBufferLength;

        readlength += thislen;
    }

    if (type == micInputType_External)
        SDL_UnlockMutex(micLock);

    return readlength;
}

int EmuInstance::micGetNumSamplesIn(int inlen)
{
    float f_len_out = (inlen * 47743.4659091 * (curFPS/60.0)) / (float)micFreq;
    f_len_out += micSampleFrac;
    int len_out = (int)floor(f_len_out);
    micSampleFrac = f_len_out - len_out;

    return len_out;
}

void EmuInstance::micResample(s16* inbuf, int inlen)
{
    int maxlen = sizeof(micExtBuffer) / sizeof(s16);
    int outlen = micGetNumSamplesIn(inlen);

    // alter output length slightly to keep the buffer happy
    if (micExtBufferCount < (maxlen >> 2))
        outlen += 6;
    else if (micExtBufferCount > (3 * (maxlen >> 2)))
        outlen -= 6;

    float res_incr = inlen / (float)outlen;
    float res_timer = -0.5;
    int res_pos = 0;

    for (int i = 0; i < outlen; i++)
    {
        if (micExtBufferCount >= maxlen)
            break;

        s16 s1 = inbuf[res_pos];
        s16 s2 = inbuf[res_pos + 1];

        float s = (float)s1 + ((s2 - s1) * res_timer);

        micExtBuffer[micExtBufferWritePos] = (s16)round(s);
        micExtBufferWritePos++;
        if (micExtBufferWritePos >= maxlen)
            micExtBufferWritePos = 0;

        micExtBufferCount++;

        res_timer += res_incr;
        while (res_timer >= 1.0)
        {
            res_timer -= 1.0;
            res_pos++;
        }
    }
}

void EmuInstance::micCallback(void* data, Uint8* stream, int len)
{
    EmuInstance* inst = (EmuInstance*)data;
    s16* input = (s16*)stream;
    len /= sizeof(s16);

    SDL_LockMutex(inst->micLock);
    inst->micResample(input, len);
    SDL_UnlockMutex(inst->micLock);
}





void EmuInstance::audioUpdateSettings()
{
    if (micStarted) micClose();

    if (nds != nullptr)
    {
        int audiointerp = globalCfg.GetInt("Audio.Interpolation");
        nds->SPU.SetInterpolation(static_cast<AudioInterpolation>(audiointerp));
    }

    setupMicInputData();
    if (micStarted) micOpen();
}

void EmuInstance::audioEnable()
{
    if (audioDevice) SDL_PauseAudioDevice(audioDevice, 0);
    if (micStarted) micOpen();
}

void EmuInstance::audioDisable()
{
    if (audioDevice) SDL_PauseAudioDevice(audioDevice, 1);
    if (micStarted) micClose();
}
