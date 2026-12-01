#pragma once

#include "BattleshipTypes.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Battleship
{

class AudioSystem
{
public:
    static constexpr int SFX_VOICE_COUNT = 8;
    static constexpr uint32_t OUTPUT_SAMPLE_RATE = 44100;
    static constexpr size_t SOUND_CUE_COUNT = 8;

    AudioSystem();
    ~AudioSystem();

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    bool Initialize();
    void Shutdown();

    void PlayCue(ESoundCue cue, float volumeScale = 1.0f);
    void StartAmbientLoop(float volumeScale = 0.26f);
    void StopAmbientLoop();

    void SetMasterVolume(float volume);
    float GetMasterVolume() const { return masterVolume_; }

    void SetMuted(bool muted);
    bool IsMuted() const { return muted_; }

    bool IsInitialized() const { return initialized_; }
    bool IsDeviceAvailable() const { return deviceAvailable_; }
    bool WasLoadedFromDisk(ESoundCue cue) const;

private:
    struct SoundBuffer
    {
        std::vector<int16_t> samples;
        bool loadedFromDisk = false;
    };

    struct VoiceSlot;

    void LoadAllCues();
    bool LoadWavFile(const std::string& path, std::vector<int16_t>& outMonoSamples);
    std::string ResolveAudioFilePath(const char* fileName) const;
    std::vector<int16_t> BuildProceduralCue(ESoundCue cue) const;

    bool initialized_ = false;
    bool deviceAvailable_ = false;
    bool muted_ = false;
    bool ambientPlaying_ = false;
    float masterVolume_ = 0.85f;
    uint32_t nextVoiceCursor_ = 0;

    std::array<SoundBuffer, SOUND_CUE_COUNT> cues_{};
    std::array<uint64_t, SOUND_CUE_COUNT> lastCuePlayMs_{};
    std::vector<VoiceSlot*> sfxVoices_;
    VoiceSlot* ambientVoice_ = nullptr;
};

} // namespace Battleship
