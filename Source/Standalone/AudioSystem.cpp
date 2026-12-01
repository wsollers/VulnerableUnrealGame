#include "AudioSystem.h"

#include <windows.h>
#include <mmsystem.h>

#ifdef PlaySound
#undef PlaySound
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace Battleship
{

namespace
{
constexpr float PI_F = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.28318530717958647692f;

const char* GetCueFileName(ESoundCue cue)
{
    switch (cue)
    {
    case ESoundCue::CannonFire:     return "cannon_fire.wav";
    case ESoundCue::WaterSplash:    return "water_splash.wav";
    case ESoundCue::ExplosionHit:   return "explosion_hit.wav";
    case ESoundCue::ShipSinking:    return "ship_sinking.wav";
    case ESoundCue::SonarPing:      return "sonar_ping.wav";
    case ESoundCue::VictoryFanfare: return "victory_fanfare.wav";
    case ESoundCue::DefeatHorn:     return "defeat_horn.wav";
    case ESoundCue::OceanAmbient:   return "ocean_ambient.wav";
    default:                        return "sonar_ping.wav";
    }
}

bool FileExistsReadable(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    return f.good();
}

std::string GetExecutableDir()
{
    char modulePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, modulePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
    {
        return ".";
    }
    std::string full(modulePath, len);
    size_t pos = full.find_last_of("\\/");
    if (pos == std::string::npos)
    {
        return ".";
    }
    return full.substr(0, pos);
}

int16_t FloatToPcm16(float v)
{
    float clamped = std::max(-1.0f, std::min(1.0f, v));
    int32_t scaled = static_cast<int32_t>(clamped * 32767.0f);
    if (scaled > 32767) scaled = 32767;
    if (scaled < -32768) scaled = -32768;
    return static_cast<int16_t>(scaled);
}

uint32_t NextLcg(uint32_t& state)
{
    state = state * 1664525u + 1013904223u;
    return state;
}

float NextWhiteNoise(uint32_t& state)
{
    uint32_t r = (NextLcg(state) >> 8) & 0xFFFFu;
    return (static_cast<float>(r) / 32767.5f) - 1.0f;
}
} // namespace

struct AudioSystem::VoiceSlot
{
    HWAVEOUT handle = nullptr;
    WAVEHDR header{};
    std::vector<int16_t> activeSamples;
    bool prepared = false;
};

AudioSystem::AudioSystem() = default;

AudioSystem::~AudioSystem()
{
    Shutdown();
}

bool AudioSystem::Initialize()
{
    if (initialized_)
    {
        return true;
    }

    LoadAllCues();

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = OUTPUT_SAMPLE_RATE;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = static_cast<WORD>((wfx.nChannels * wfx.wBitsPerSample) / 8);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
    wfx.cbSize = 0;

    deviceAvailable_ = true;
    sfxVoices_.reserve(SFX_VOICE_COUNT);

    for (int i = 0; i < SFX_VOICE_COUNT; ++i)
    {
        auto* slot = new VoiceSlot();
        MMRESULT res = waveOutOpen(&slot->handle, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
        if (res != MMSYSERR_NOERROR)
        {
            delete slot;
            deviceAvailable_ = false;
            break;
        }
        sfxVoices_.push_back(slot);
    }

    if (deviceAvailable_)
    {
        ambientVoice_ = new VoiceSlot();
        MMRESULT res = waveOutOpen(&ambientVoice_->handle, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
        if (res != MMSYSERR_NOERROR)
        {
            delete ambientVoice_;
            ambientVoice_ = nullptr;
        }
    }
    else
    {
        for (VoiceSlot* v : sfxVoices_)
        {
            if (v->handle)
            {
                waveOutClose(v->handle);
            }
            delete v;
        }
        sfxVoices_.clear();
    }

    initialized_ = true;
    return true;
}

void AudioSystem::Shutdown()
{
    StopAmbientLoop();

    if (ambientVoice_)
    {
        if (ambientVoice_->handle)
        {
            waveOutReset(ambientVoice_->handle);
            if (ambientVoice_->prepared)
            {
                waveOutUnprepareHeader(ambientVoice_->handle, &ambientVoice_->header, sizeof(WAVEHDR));
                ambientVoice_->prepared = false;
            }
            waveOutClose(ambientVoice_->handle);
            ambientVoice_->handle = nullptr;
        }
        delete ambientVoice_;
        ambientVoice_ = nullptr;
    }

    for (VoiceSlot* slot : sfxVoices_)
    {
        if (slot)
        {
            if (slot->handle)
            {
                waveOutReset(slot->handle);
                if (slot->prepared)
                {
                    waveOutUnprepareHeader(slot->handle, &slot->header, sizeof(WAVEHDR));
                    slot->prepared = false;
                }
                waveOutClose(slot->handle);
                slot->handle = nullptr;
            }
            delete slot;
        }
    }
    sfxVoices_.clear();

    deviceAvailable_ = false;
    initialized_ = false;
}

void AudioSystem::PlayCue(ESoundCue cue, float volumeScale)
{
    if (!initialized_ || muted_)
    {
        return;
    }

    if (cue == ESoundCue::OceanAmbient)
    {
        StartAmbientLoop(volumeScale);
        return;
    }

    size_t idx = static_cast<size_t>(cue);
    if (idx >= SOUND_CUE_COUNT)
    {
        return;
    }

    uint64_t nowMs = GetTickCount64();
    if (nowMs - lastCuePlayMs_[idx] < 40)
    {
        return;
    }
    lastCuePlayMs_[idx] = nowMs;

    if (!deviceAvailable_ || sfxVoices_.empty())
    {
        return;
    }

    const std::vector<int16_t>& src = cues_[idx].samples;
    if (src.empty())
    {
        return;
    }

    VoiceSlot* chosen = nullptr;
    for (size_t i = 0; i < sfxVoices_.size(); ++i)
    {
        size_t probe = (nextVoiceCursor_ + i) % sfxVoices_.size();
        VoiceSlot* candidate = sfxVoices_[probe];
        if (!candidate->prepared || (candidate->header.dwFlags & WHDR_DONE) != 0)
        {
            chosen = candidate;
            nextVoiceCursor_ = static_cast<uint32_t>((probe + 1) % sfxVoices_.size());
            break;
        }
    }

    if (!chosen)
    {
        chosen = sfxVoices_[nextVoiceCursor_ % sfxVoices_.size()];
        nextVoiceCursor_ = (nextVoiceCursor_ + 1) % static_cast<uint32_t>(sfxVoices_.size());
        waveOutReset(chosen->handle);
    }

    if (chosen->prepared)
    {
        waveOutUnprepareHeader(chosen->handle, &chosen->header, sizeof(WAVEHDR));
        chosen->prepared = false;
    }

    float gain = std::max(0.0f, std::min(1.5f, masterVolume_ * volumeScale));
    chosen->activeSamples.resize(src.size());
    for (size_t i = 0; i < src.size(); ++i)
    {
        int32_t v = static_cast<int32_t>(static_cast<float>(src[i]) * gain);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        chosen->activeSamples[i] = static_cast<int16_t>(v);
    }

    std::memset(&chosen->header, 0, sizeof(WAVEHDR));
    chosen->header.lpData = reinterpret_cast<LPSTR>(chosen->activeSamples.data());
    chosen->header.dwBufferLength = static_cast<DWORD>(chosen->activeSamples.size() * sizeof(int16_t));

    if (waveOutPrepareHeader(chosen->handle, &chosen->header, sizeof(WAVEHDR)) == MMSYSERR_NOERROR)
    {
        chosen->prepared = true;
        if (waveOutWrite(chosen->handle, &chosen->header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
        {
            waveOutUnprepareHeader(chosen->handle, &chosen->header, sizeof(WAVEHDR));
            chosen->prepared = false;
        }
    }
}

void AudioSystem::StartAmbientLoop(float volumeScale)
{
    if (!initialized_ || muted_ || !deviceAvailable_ || !ambientVoice_ || !ambientVoice_->handle)
    {
        return;
    }
    if (ambientPlaying_)
    {
        return;
    }

    const std::vector<int16_t>& src = cues_[static_cast<size_t>(ESoundCue::OceanAmbient)].samples;
    if (src.empty())
    {
        return;
    }

    waveOutReset(ambientVoice_->handle);
    if (ambientVoice_->prepared)
    {
        waveOutUnprepareHeader(ambientVoice_->handle, &ambientVoice_->header, sizeof(WAVEHDR));
        ambientVoice_->prepared = false;
    }

    float gain = std::max(0.0f, std::min(1.0f, masterVolume_ * volumeScale));
    ambientVoice_->activeSamples.resize(src.size());
    for (size_t i = 0; i < src.size(); ++i)
    {
        int32_t v = static_cast<int32_t>(static_cast<float>(src[i]) * gain);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        ambientVoice_->activeSamples[i] = static_cast<int16_t>(v);
    }

    std::memset(&ambientVoice_->header, 0, sizeof(WAVEHDR));
    ambientVoice_->header.lpData = reinterpret_cast<LPSTR>(ambientVoice_->activeSamples.data());
    ambientVoice_->header.dwBufferLength = static_cast<DWORD>(ambientVoice_->activeSamples.size() * sizeof(int16_t));
    ambientVoice_->header.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
    ambientVoice_->header.dwLoops = 0xFFFFFFFFu;

    if (waveOutPrepareHeader(ambientVoice_->handle, &ambientVoice_->header, sizeof(WAVEHDR)) == MMSYSERR_NOERROR)
    {
        ambientVoice_->prepared = true;
        if (waveOutWrite(ambientVoice_->handle, &ambientVoice_->header, sizeof(WAVEHDR)) == MMSYSERR_NOERROR)
        {
            ambientPlaying_ = true;
        }
        else
        {
            waveOutUnprepareHeader(ambientVoice_->handle, &ambientVoice_->header, sizeof(WAVEHDR));
            ambientVoice_->prepared = false;
        }
    }
}

void AudioSystem::StopAmbientLoop()
{
    if (ambientVoice_ && ambientVoice_->handle)
    {
        waveOutReset(ambientVoice_->handle);
        if (ambientVoice_->prepared)
        {
            waveOutUnprepareHeader(ambientVoice_->handle, &ambientVoice_->header, sizeof(WAVEHDR));
            ambientVoice_->prepared = false;
        }
    }
    ambientPlaying_ = false;
}

void AudioSystem::SetMasterVolume(float volume)
{
    masterVolume_ = std::max(0.0f, std::min(1.0f, volume));
}

void AudioSystem::SetMuted(bool muted)
{
    muted_ = muted;
    if (muted_)
    {
        StopAmbientLoop();
        for (VoiceSlot* v : sfxVoices_)
        {
            if (v && v->handle)
            {
                waveOutReset(v->handle);
            }
        }
    }
}

bool AudioSystem::WasLoadedFromDisk(ESoundCue cue) const
{
    size_t idx = static_cast<size_t>(cue);
    return idx < SOUND_CUE_COUNT ? cues_[idx].loadedFromDisk : false;
}

std::string AudioSystem::ResolveAudioFilePath(const char* fileName) const
{
    const char* relPrefixes[] = {
        "Content\\Audio\\",
        "..\\Content\\Audio\\",
        "..\\..\\Content\\Audio\\",
        "..\\..\\..\\Content\\Audio\\"
    };

    for (const char* prefix : relPrefixes)
    {
        std::string candidate = std::string(prefix) + fileName;
        if (FileExistsReadable(candidate))
        {
            return candidate;
        }
    }

    std::string exeDir = GetExecutableDir();
    for (const char* prefix : relPrefixes)
    {
        std::string candidate = exeDir + "\\" + prefix + fileName;
        if (FileExistsReadable(candidate))
        {
            return candidate;
        }
    }

    return {};
}

void AudioSystem::LoadAllCues()
{
    for (size_t i = 0; i < SOUND_CUE_COUNT; ++i)
    {
        ESoundCue cue = static_cast<ESoundCue>(i);
        std::string resolved = ResolveAudioFilePath(GetCueFileName(cue));
        std::vector<int16_t> samples;
        if (!resolved.empty() && LoadWavFile(resolved, samples) && !samples.empty())
        {
            cues_[i].samples = std::move(samples);
            cues_[i].loadedFromDisk = true;
        }
        else
        {
            cues_[i].samples = BuildProceduralCue(cue);
            cues_[i].loadedFromDisk = false;
        }
    }
}

bool AudioSystem::LoadWavFile(const std::string& path, std::vector<int16_t>& outMonoSamples)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        return false;
    }

    std::streamsize totalSize = file.tellg();
    if (totalSize < 44 || totalSize > 32 * 1024 * 1024)
    {
        return false;
    }

    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(totalSize));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), totalSize))
    {
        return false;
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
    {
        return false;
    }

    uint16_t audioFormat = 0;
    uint16_t numChannels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    const uint8_t* pcmData = nullptr;
    uint32_t pcmBytes = 0;

    size_t offset = 12;
    while (offset + 8 <= bytes.size())
    {
        const char* chunkId = reinterpret_cast<const char*>(bytes.data() + offset);
        uint32_t chunkSize = 0;
        std::memcpy(&chunkSize, bytes.data() + offset + 4, sizeof(uint32_t));
        size_t dataOffset = offset + 8;
        if (dataOffset + chunkSize > bytes.size())
        {
            break;
        }

        if (std::memcmp(chunkId, "fmt ", 4) == 0 && chunkSize >= 16)
        {
            std::memcpy(&audioFormat, bytes.data() + dataOffset + 0, sizeof(uint16_t));
            std::memcpy(&numChannels, bytes.data() + dataOffset + 2, sizeof(uint16_t));
            std::memcpy(&sampleRate, bytes.data() + dataOffset + 4, sizeof(uint32_t));
            std::memcpy(&bitsPerSample, bytes.data() + dataOffset + 14, sizeof(uint16_t));
        }
        else if (std::memcmp(chunkId, "data", 4) == 0)
        {
            pcmData = bytes.data() + dataOffset;
            pcmBytes = chunkSize;
        }

        offset = dataOffset + chunkSize + (chunkSize & 1u);
    }

    if (audioFormat != 1 || numChannels == 0 || sampleRate == 0 || !pcmData || pcmBytes == 0)
    {
        return false;
    }
    if (bitsPerSample != 16 && bitsPerSample != 8)
    {
        return false;
    }

    size_t bytesPerFrame = static_cast<size_t>(numChannels) * (bitsPerSample / 8u);
    if (bytesPerFrame == 0)
    {
        return false;
    }
    size_t frameCount = pcmBytes / bytesPerFrame;
    if (frameCount == 0)
    {
        return false;
    }

    std::vector<float> monoFloat(frameCount, 0.0f);
    for (size_t f = 0; f < frameCount; ++f)
    {
        float sum = 0.0f;
        for (uint16_t ch = 0; ch < numChannels; ++ch)
        {
            const uint8_t* samplePtr = pcmData + f * bytesPerFrame + ch * (bitsPerSample / 8u);
            if (bitsPerSample == 16)
            {
                int16_t s16 = 0;
                std::memcpy(&s16, samplePtr, sizeof(int16_t));
                sum += static_cast<float>(s16) / 32768.0f;
            }
            else
            {
                uint8_t u8 = *samplePtr;
                sum += (static_cast<float>(u8) - 128.0f) / 128.0f;
            }
        }
        monoFloat[f] = sum / static_cast<float>(numChannels);
    }

    if (sampleRate == OUTPUT_SAMPLE_RATE)
    {
        outMonoSamples.resize(frameCount);
        for (size_t i = 0; i < frameCount; ++i)
        {
            outMonoSamples[i] = FloatToPcm16(monoFloat[i]);
        }
        return true;
    }

    double ratio = static_cast<double>(sampleRate) / static_cast<double>(OUTPUT_SAMPLE_RATE);
    size_t outCount = static_cast<size_t>(static_cast<double>(frameCount) / ratio);
    if (outCount == 0)
    {
        return false;
    }

    outMonoSamples.resize(outCount);
    for (size_t i = 0; i < outCount; ++i)
    {
        double srcPos = static_cast<double>(i) * ratio;
        size_t idx0 = static_cast<size_t>(srcPos);
        size_t idx1 = std::min(idx0 + 1, frameCount - 1);
        float frac = static_cast<float>(srcPos - static_cast<double>(idx0));
        float interp = monoFloat[idx0] * (1.0f - frac) + monoFloat[idx1] * frac;
        outMonoSamples[i] = FloatToPcm16(interp);
    }
    return true;
}

std::vector<int16_t> AudioSystem::BuildProceduralCue(ESoundCue cue) const
{
    uint32_t rng = 0x5A17BEEFu + static_cast<uint32_t>(cue) * 977u;
    const float sr = static_cast<float>(OUTPUT_SAMPLE_RATE);

    switch (cue)
    {
    case ESoundCue::CannonFire:
    {
        size_t count = static_cast<size_t>(sr * 0.58f);
        std::vector<int16_t> pcm(count);
        float lowPass = 0.0f;
        float phase = 0.0f;
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float env = std::exp(-t * 8.5f);
            float crack = std::exp(-t * 55.0f) * NextWhiteNoise(rng) * 0.9f;
            float freq = 38.0f + 115.0f * std::exp(-t * 14.0f);
            phase += TWO_PI_F * freq / sr;
            float boom = std::sin(phase) * env * 0.75f;
            float rawNoise = NextWhiteNoise(rng);
            lowPass += 0.14f * (rawNoise - lowPass);
            float rumble = lowPass * std::exp(-t * 5.2f) * 0.65f;
            pcm[i] = FloatToPcm16((crack + boom + rumble) * 0.85f);
        }
        return pcm;
    }

    case ESoundCue::WaterSplash:
    {
        size_t count = static_cast<size_t>(sr * 0.78f);
        std::vector<int16_t> pcm(count);
        float lp1 = 0.0f;
        float lp2 = 0.0f;
        float plopPhase = 0.0f;
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float freq = 110.0f + 220.0f * std::sin(std::min(1.0f, t * 8.0f) * PI_F * 0.5f);
            plopPhase += TWO_PI_F * freq / sr;
            float plop = std::sin(plopPhase) * std::exp(-t * 18.0f) * 0.45f;

            float n = NextWhiteNoise(rng);
            lp1 += 0.28f * (n - lp1);
            lp2 += 0.06f * (n - lp2);
            float band = lp1 - lp2;
            float sprayEnv = std::sin(std::min(1.0f, t / 0.12f) * PI_F * 0.5f) * std::exp(-t * 4.4f);
            float shimmer = 0.75f + 0.25f * std::sin(TWO_PI_F * 19.0f * t);
            pcm[i] = FloatToPcm16(plop + band * sprayEnv * shimmer * 1.15f);
        }
        return pcm;
    }

    case ESoundCue::ExplosionHit:
    {
        size_t count = static_cast<size_t>(sr * 1.05f);
        std::vector<int16_t> pcm(count);
        float subPhase = 0.0f;
        float lp = 0.0f;
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float subFreq = 28.0f + 85.0f * std::exp(-t * 9.0f);
            subPhase += TWO_PI_F * subFreq / sr;
            float sub = std::sin(subPhase) * std::exp(-t * 4.2f) * 0.85f;
            float n = NextWhiteNoise(rng);
            lp += 0.18f * (n - lp);
            float blast = std::tanh((sub + lp * std::exp(-t * 3.4f) * 1.2f) * 1.6f);
            pcm[i] = FloatToPcm16(blast * 0.88f);
        }
        return pcm;
    }

    case ESoundCue::ShipSinking:
    {
        size_t count = static_cast<size_t>(sr * 1.85f);
        std::vector<int16_t> pcm(count);
        float hullPhase1 = 0.0f;
        float hullPhase2 = 0.0f;
        float lp = 0.0f;
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float env = std::sin(std::min(1.0f, t / 0.2f) * PI_F * 0.5f) * std::exp(-t * 1.35f);
            float creakFreq = 58.0f - 14.0f * (t / 1.85f) + 4.0f * std::sin(TWO_PI_F * 3.2f * t);
            hullPhase1 += TWO_PI_F * creakFreq / sr;
            hullPhase2 += TWO_PI_F * (creakFreq * 1.49f) / sr;
            float groan = (std::sin(hullPhase1) * 0.5f + std::sin(hullPhase2) * 0.3f) * env;

            float bubbleGate = std::max(0.0f, std::sin(TWO_PI_F * 9.5f * t));
            float bubble = std::sin(TWO_PI_F * (360.0f + 140.0f * bubbleGate) * t) * bubbleGate * 0.18f * env;

            float n = NextWhiteNoise(rng);
            lp += 0.11f * (n - lp);
            pcm[i] = FloatToPcm16(groan + bubble + lp * env * 0.45f);
        }
        return pcm;
    }

    case ESoundCue::SonarPing:
    {
        size_t count = static_cast<size_t>(sr * 0.65f);
        std::vector<int16_t> pcm(count);
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float attack = std::min(1.0f, t / 0.008f);
            float decay = std::exp(-t * 6.2f);
            float s = std::sin(TWO_PI_F * 1320.0f * t) * 0.72f + std::sin(TWO_PI_F * 2640.0f * t) * 0.16f;
            pcm[i] = FloatToPcm16(s * attack * decay * 0.75f);
        }
        return pcm;
    }

    case ESoundCue::VictoryFanfare:
    {
        const float notes[4] = {523.25f, 659.25f, 783.99f, 1046.50f};
        const float starts[4] = {0.0f, 0.22f, 0.44f, 0.68f};
        const float durs[4] = {0.24f, 0.24f, 0.26f, 0.82f};
        size_t count = static_cast<size_t>(sr * 1.55f);
        std::vector<int16_t> pcm(count, 0);
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float mix = 0.0f;
            for (int n = 0; n < 4; ++n)
            {
                if (t >= starts[n] && t <= starts[n] + durs[n])
                {
                    float nt = t - starts[n];
                    float env = std::min(1.0f, nt / 0.015f) * std::exp(-nt * 2.4f);
                    float f = notes[n];
                    float tone = std::sin(TWO_PI_F * f * nt) * 0.55f
                               + std::sin(TWO_PI_F * f * 2.0f * nt) * 0.25f
                               + std::sin(TWO_PI_F * f * 3.0f * nt) * 0.12f;
                    mix += tone * env;
                }
            }
            pcm[i] = FloatToPcm16(mix * 0.72f);
        }
        return pcm;
    }

    case ESoundCue::DefeatHorn:
    {
        const float notes[3] = {196.00f, 155.56f, 130.81f};
        const float starts[3] = {0.0f, 0.42f, 0.84f};
        const float durs[3] = {0.45f, 0.45f, 0.80f};
        size_t count = static_cast<size_t>(sr * 1.68f);
        std::vector<int16_t> pcm(count, 0);
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float mix = 0.0f;
            for (int n = 0; n < 3; ++n)
            {
                if (t >= starts[n] && t <= starts[n] + durs[n])
                {
                    float nt = t - starts[n];
                    float env = std::min(1.0f, nt / 0.04f) * std::exp(-nt * 1.6f);
                    float f = notes[n];
                    float horn = std::sin(TWO_PI_F * f * nt) * 0.55f
                               + std::sin(TWO_PI_F * f * 2.0f * nt) * 0.28f
                               + std::sin(TWO_PI_F * f * 3.0f * nt) * 0.14f;
                    mix += horn * env;
                }
            }
            pcm[i] = FloatToPcm16(mix * 0.70f);
        }
        return pcm;
    }

    case ESoundCue::OceanAmbient:
    default:
    {
        const float duration = 4.0f;
        size_t count = static_cast<size_t>(sr * duration);
        std::vector<float> raw(count, 0.0f);
        float brown = 0.0f;
        float lp = 0.0f;
        for (size_t i = 0; i < count; ++i)
        {
            float t = static_cast<float>(i) / sr;
            float n = NextWhiteNoise(rng);
            brown = (brown + 0.025f * n) * 0.985f;
            lp += 0.045f * (n - lp);
            float swell = 0.55f + 0.45f * std::sin(TWO_PI_F * (t / duration));
            raw[i] = (brown * 1.8f + lp * 0.45f) * swell;
        }

        size_t crossfade = static_cast<size_t>(sr * 0.25f);
        std::vector<int16_t> pcm(count);
        for (size_t i = 0; i < count; ++i)
        {
            float s = raw[i];
            if (i < crossfade)
            {
                float alpha = static_cast<float>(i) / static_cast<float>(crossfade);
                s = raw[i] * alpha + raw[count - crossfade + i] * (1.0f - alpha);
            }
            pcm[i] = FloatToPcm16(s * 0.42f);
        }
        return pcm;
    }
    }
}

} // namespace Battleship
