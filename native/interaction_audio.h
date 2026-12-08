#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xaudio2.h>
#include "third_party/nlohmann/json.hpp"
#include "penis_attachment.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GflAudio {

using Json = nlohmann::json;

struct Settings {
    int impact = 100;       // 0..100 (papaAudio.wav)
    int wet = 100;          // 0..100 (mouthAudio.wav)
    int climax = 100;       // 0..100 (climaxBubble.wav)
    int voiceVolume = 100;  // 0..100 (oral/moan/climax.wav)
    int voice = 1;          // 0=Off, 1=Light, 2=Deep
    float threshold = 1.0f; // 0.5..2.0 (climax build-up threshold multiplier)
    bool autoClimaxNoInsert = false;

    Json Encode() const {
        return Json{
            {"impact", impact},
            {"wet", wet},
            {"climax", climax},
            {"voice_volume", voiceVolume},
            {"voice", voice},
            {"threshold", threshold},
            {"auto_climax_no_insert", autoClimaxNoInsert}
        };
    }

    void Read(const Json& j) {
        if (!j.is_object()) return;
        impact = std::clamp(j.value("impact", impact), 0, 100);
        wet = std::clamp(j.value("wet", wet), 0, 100);
        climax = std::clamp(j.value("climax", climax), 0, 100);
        voiceVolume = std::clamp(j.value("voice_volume", voiceVolume), 0, 100);
        voice = std::clamp(j.value("voice", voice), 0, 2);
        threshold = std::clamp(j.value("threshold", threshold), 0.5f, 2.0f);
        autoClimaxNoInsert = j.value("auto_climax_no_insert", autoClimaxNoInsert);
    }
};

struct PleasureMeter {
    float pleasure = 0.f;  // 0..1
    float idle = 0.f;      // seconds without active interaction
    float burstLeft = 0.f; // >0 during 8.0s climax burst

    bool InBurst() const { return burstLeft > 0.f; }

    void Reset() {
        pleasure = 0.f;
        idle = 0.f;
        burstLeft = 0.f;
    }

    void Step(bool interactionActive, float dt, float speed, float threshold) {
        const float clampedDt = (std::isfinite(dt) && dt > 0.f) ? std::min(dt, 0.1f) : 0.f;
        const float scale = std::clamp(speed / std::max(0.5f, threshold), 0.1f, 6.0f);
        if (burstLeft > 0.f) {
            burstLeft = std::max(0.f, burstLeft - clampedDt);
            pleasure = 1.f;
            idle = 0.f;
            if (burstLeft <= 0.f) pleasure = 0.f;
        } else if (interactionActive) {
            idle = 0.f;
            pleasure = std::min(1.f, pleasure + clampedDt * 0.08f * scale);
            if (pleasure >= 1.f) {
                pleasure = 1.f;
                burstLeft = 8.0f;
            }
        } else {
            idle += clampedDt;
            if (idle > 3.5f) {
                pleasure = std::max(0.f, pleasure - clampedDt * 0.08f);
            }
        }
    }
};

struct MoanContactGrace {
    unsigned long long until = 0;
    bool Active(bool eligible, bool contact, unsigned long long now) {
        if (!eligible) until = 0;
        else if (contact) until = now + 500;
        return now < until;
    }
};

struct ParsedWav {
    WAVEFORMATEX format{};
    size_t dataOffset = 0;
    uint32_t dataSize = 0;
    bool valid = false;
};

inline ParsedWav ParsePcmWav(const std::vector<uint8_t>& wave) {
    ParsedWav out{};
    if (wave.size() < 44 || std::memcmp(wave.data(), "RIFF", 4) != 0 ||
        std::memcmp(wave.data() + 8, "WAVE", 4) != 0)
        return out;
    bool hasFmt = false;
    bool hasData = false;
    size_t pos = 12;
    while (pos + 8 <= wave.size()) {
        uint32_t size = 0;
        std::memcpy(&size, wave.data() + pos + 4, 4);
        size_t payload = pos + 8;
        if (size > wave.size() - payload) break;
        if (std::memcmp(wave.data() + pos, "fmt ", 4) == 0 && size >= 16) {
            std::memcpy(&out.format, wave.data() + payload, 16);
            out.format.cbSize = 0;
            hasFmt = (out.format.wFormatTag == WAVE_FORMAT_PCM && out.format.nChannels >= 1 &&
                      out.format.nSamplesPerSec >= 8000 && out.format.wBitsPerSample == 16);
        } else if (std::memcmp(wave.data() + pos, "data", 4) == 0 && size > 0) {
            out.dataOffset = payload;
            out.dataSize = size;
            hasData = true;
        }
        pos = payload + size + (size & 1u);
    }
    out.valid = hasFmt && hasData;
    return out;
}

inline std::filesystem::path VoiceClipPath(int voice, const wchar_t* name) {
    return std::filesystem::path(voice == 2 ? L"deep" : L"light") / name;
}

class Engine {
    struct EffectLane {
        IXAudio2SourceVoice* voice = nullptr;
        std::vector<uint8_t> wave;
        XAUDIO2_BUFFER buffer{};
        bool started = false;
        int level = -1;
        std::filesystem::path file;

        void Clear() {
            if (voice) {
                voice->Stop();
                voice->DestroyVoice();
                voice = nullptr;
            }
            wave.clear();
            file.clear();
            buffer = {};
            started = false;
            level = -1;
        }
    };

    IXAudio2* engine = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    std::array<EffectLane, 6> lanes{};
    bool prevBurst = false;
    MoanContactGrace moanGrace{};
    std::filesystem::path audioRoot;

public:
    ~Engine() { Clear(); }

    void SetAudioRoot(std::filesystem::path root) {
        if (audioRoot != root) {
            Clear();
            audioRoot = std::move(root);
        }
    }

    void Stop(int index) {
        if (index < 0 || index >= int(lanes.size())) return;
        auto& lane = lanes[size_t(index)];
        if (lane.voice && lane.started) {
            lane.voice->Stop();
            lane.started = false;
        }
    }

    void StopAll() {
        for (int i = 0; i < int(lanes.size()); ++i) Stop(i);
        prevBurst = false;
        moanGrace = {};
    }

    void Clear() {
        for (auto& lane : lanes) lane.Clear();
        if (master) {
            master->DestroyVoice();
            master = nullptr;
        }
        if (engine) {
            engine->Release();
            engine = nullptr;
        }
        prevBurst = false;
        moanGrace = {};
    }

    bool Play(int index, const std::filesystem::path& relFile, int volume, bool loop) {
        if (index < 0 || index >= int(lanes.size())) return false;
        auto& lane = lanes[size_t(index)];
        if (volume <= 0 || audioRoot.empty()) {
            Stop(index);
            return false;
        }
        if (lane.file != relFile) {
            lane.Clear();
            lane.file = relFile;
            if (!engine && FAILED(XAudio2Create(&engine, 0, XAUDIO2_DEFAULT_PROCESSOR))) return false;
            if (!master && FAILED(engine->CreateMasteringVoice(&master))) return false;
            std::filesystem::path fullPath = audioRoot / relFile;
            std::ifstream in(fullPath, std::ios::binary | std::ios::ate);
            if (!in) return false;
            auto len = in.tellg();
            if (len <= 44 || len > 64ll * 1024 * 1024) return false;
            lane.wave.resize(static_cast<size_t>(len));
            in.seekg(0, std::ios::beg);
            if (!in.read(reinterpret_cast<char*>(lane.wave.data()), len)) {
                lane.wave.clear();
                return false;
            }
            ParsedWav wav = ParsePcmWav(lane.wave);
            if (!wav.valid) {
                lane.wave.clear();
                return false;
            }
            if (FAILED(engine->CreateSourceVoice(&lane.voice, &wav.format))) return false;
            XAUDIO2_BUFFER buf{};
            buf.AudioBytes = wav.dataSize;
            buf.pAudioData = lane.wave.data() + wav.dataOffset;
            buf.Flags = XAUDIO2_END_OF_STREAM;
            buf.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;
            lane.buffer = buf;
        }
        if (!lane.voice) return false;
        if (lane.level != volume) {
            lane.voice->SetVolume(float(std::clamp(volume, 0, 100)) / 100.f);
            lane.level = volume;
        }
        if (loop && lane.started) return true;
        XAUDIO2_VOICE_STATE state{};
        lane.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (!loop || state.BuffersQueued == 0) {
            lane.voice->Stop();
            lane.voice->FlushSourceBuffers();
            if (FAILED(lane.voice->SubmitSourceBuffer(&lane.buffer))) return false;
        }
        lane.started = SUCCEEDED(lane.voice->Start());
        return lane.started;
    }

    bool PlayPelvicImpact(const Settings& s) {
        return Play(0, L"papaAudio.wav", s.impact, false);
    }

    void UpdateMouthAudio(bool touching, const Settings& s) {
        if (touching) {
            Play(1, L"mouthAudio.wav", s.wet, true);
            if (s.voice > 0 && s.voiceVolume > 0)
                Play(2, VoiceClipPath(s.voice, L"oral.wav"), s.voiceVolume, true);
            else
                Stop(2);
        } else {
            Stop(1);
            Stop(2);
        }
    }

    void UpdateInteractionVoice(bool playing, bool burst, GflAttach::Target attachTarget,
                                bool insertedDuringPlayback, const Settings& s, unsigned long long now) {
        const bool voiceOn = s.voice > 0 && s.voiceVolume > 0;
        const bool autoMoan = s.autoClimaxNoInsert && attachTarget != GflAttach::Target::Mouth;
        const bool eligible = playing && voiceOn && !burst &&
                              (attachTarget == GflAttach::Target::Pelvis || autoMoan);
        if (moanGrace.Active(eligible, insertedDuringPlayback || autoMoan, now)) {
            Play(3, VoiceClipPath(s.voice, L"moan.wav"), s.voiceVolume, true);
        } else {
            Stop(3);
        }
        if (playing && burst && !prevBurst) {
            if (voiceOn) Play(4, VoiceClipPath(s.voice, L"climax.wav"), s.voiceVolume, false);
        }
        if (playing && !burst && prevBurst && s.climax > 0) {
            Play(5, L"climaxBubble.wav", s.climax, false);
        }
        if (!playing || !burst || !voiceOn) Stop(4);
        if (!playing || s.climax <= 0) Stop(5);
        prevBurst = playing && burst;
    }
};

} // namespace GflAudio
