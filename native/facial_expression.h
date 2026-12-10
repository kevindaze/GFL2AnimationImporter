#pragma once
#include "third_party/nlohmann/json.hpp"
#include "penis_attachment.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>

namespace GflExpr {

using Json = nlohmann::json;

enum class GazeMode : int {
    Normal = 0,
    RollUp = 1,
    CrossEye = 2,
    Ahegao = 3,
    Dazed = 4
};

enum class TriMode : int {
    Off = 0,
    Auto = 1,
    On = 2
};

enum class MouthMode : int {
    Off = 0,
    Breathing = 1,
    Climax = 2
};

enum class BlushMode : int {
    Off = 0,
    Light = 1,
    Deep = 2
};

enum class ClimaxPreset : int {
    None = 0,
    Reluctant = 1,    // 羞憤忍耐
    Playful = 2,      // 嬌羞愉悅
    DazedEcstasy = 3  // 迷離沉淪
};

struct Settings {
    bool autoLink = false;   // Sync with PleasureMeter (pleasure & climax burst)
    int climaxPreset = 0;    // 0=None, 1=Reluctant, 2=Playful, 3=DazedEcstasy
    int presetStage = 3;     // 1..3 static preview when climaxPreset != 0 && !autoLink
    int gazeMode = 0;        // 0=Normal, 1=RollUp, 2=CrossEye, 3=Ahegao, 4=Dazed
    bool pupilShrink = false;
    bool gazeHold = false;
    int tremorMode = 1;      // 0=Off, 1=Auto, 2=On
    int browsMode = 1;       // 0=Off, 1=Auto, 2=On
    int mouthMode = 0;       // 0=Off, 1=Breathing, 2=Climax
    int tongueMode = 1;      // 0=Off, 1=Auto, 2=On
    int blushMode = 0;       // 0=Off, 1=Light, 2=Deep

    void Clamp() {
        climaxPreset = std::clamp(climaxPreset, 0, 3);
        presetStage = std::clamp(presetStage, 1, 3);
        gazeMode = std::clamp(gazeMode, 0, 4);
        tremorMode = std::clamp(tremorMode, 0, 2);
        browsMode = std::clamp(browsMode, 0, 2);
        mouthMode = std::clamp(mouthMode, 0, 2);
        tongueMode = std::clamp(tongueMode, 0, 2);
        blushMode = std::clamp(blushMode, 0, 2);
    }

    bool AnyManualActive() const {
        return gazeMode != 0 || pupilShrink || gazeHold || tremorMode == 2 ||
               browsMode == 2 || mouthMode != 0 || tongueMode == 2 || blushMode != 0 ||
               (climaxPreset != 0 && !autoLink);
    }

    bool AnyEnabled() const {
        return AnyManualActive() || autoLink;
    }

    Json Encode() const {
        return Json{
            {"auto_link", autoLink},
            {"climax_preset", climaxPreset},
            {"preset_stage", presetStage},
            {"gaze_mode", gazeMode},
            {"pupil_shrink", pupilShrink},
            {"gaze_hold", gazeHold},
            {"tremor_mode", tremorMode},
            {"brows_mode", browsMode},
            {"mouth_mode", mouthMode},
            {"tongue_mode", tongueMode},
            {"blush_mode", blushMode}
        };
    }

    void Read(const Json& j) {
        if (!j.is_object()) return;
        autoLink = j.value("auto_link", autoLink);
        climaxPreset = j.value("climax_preset", climaxPreset);
        presetStage = j.value("preset_stage", presetStage);
        gazeMode = j.value("gaze_mode", gazeMode);
        pupilShrink = j.value("pupil_shrink", pupilShrink);
        gazeHold = j.value("gaze_hold", gazeHold);
        tremorMode = j.value("tremor_mode", tremorMode);
        browsMode = j.value("brows_mode", browsMode);
        mouthMode = j.value("mouth_mode", mouthMode);
        tongueMode = j.value("tongue_mode", tongueMode);
        blushMode = j.value("blush_mode", blushMode);
        Clamp();
    }
};

struct MorphWeights {
    float mouthA = 0.f;       // Mouth_HappyA
    float mouthI = 0.f;       // Mouth_SmileI
    float mouthU = 0.f;       // Mouth_MuaU
    float mouthE = 0.f;       // Mouth_SurpriseE
    float mouthO = 0.f;       // Mouth_AngerO
    float mouthUp = 0.f;      // Mouth_Up
    float mouthDown = 0.f;    // Mouth_Down / _Right / _Left
    float eyeClose = 0.f;     // Eyes_Close_Up_Right / _Left
    float eyeCloseDown = 0.f; // Eyes_Close_Down_Right / _Left
    float eyeSmile = 0.f;     // Eyes_Low_Up
    float eyeAttack = 0.f;    // Eyes_In_Down
    float eyeSurprise = 0.f;  // Eyes_Suprise
    float browAngry = 0.f;    // Brow_In_Down_Right / _Left
    float browSad = 0.f;      // Brow_Out_Down_Right / _Left
    float browUp = 0.f;       // Brow_Up_Right / _Left
    float browDown = 0.f;     // Brow_Down_Right / _Left

    float MouthSum() const {
        return mouthA + mouthI + mouthU + mouthE + mouthO + mouthUp + mouthDown;
    }
    float EyeBrowMax() const {
        return std::max({eyeClose, eyeCloseDown, eyeSmile, eyeAttack, eyeSurprise,
                         browAngry, browSad, browUp, browDown});
    }
};

struct PresetStageSpec {
    float gazeUp = 0.f;
    float gazeCross = 0.f;
    float gazeDown = 0.f;
    float shrink = 0.f;
    float tremor = 0.f;
    float brows = 0.f;
    float browFurrow = 0.f;
    float upperLidClose = 0.f;
    float lowerLid = 0.f;
    float tongue = 0.f;
    float blush = 0.f;
    float moisture = 0.f;
    float breathAmp = 0.14f;
    MorphWeights morph{};
};

inline float SmoothStep(float edge0, float edge1, float x) {
    if (edge1 <= edge0) return x >= edge1 ? 1.f : 0.f;
    float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

inline MorphWeights LerpMorph(const MorphWeights& a, const MorphWeights& b, float t) {
    float u = std::clamp(t, 0.f, 1.f);
    auto mix = [u](float x, float y) { return x + (y - x) * u; };
    return {
        mix(a.mouthA, b.mouthA), mix(a.mouthI, b.mouthI), mix(a.mouthU, b.mouthU),
        mix(a.mouthE, b.mouthE), mix(a.mouthO, b.mouthO), mix(a.mouthUp, b.mouthUp),
        mix(a.mouthDown, b.mouthDown), mix(a.eyeClose, b.eyeClose), mix(a.eyeCloseDown, b.eyeCloseDown),
        mix(a.eyeSmile, b.eyeSmile), mix(a.eyeAttack, b.eyeAttack), mix(a.eyeSurprise, b.eyeSurprise),
        mix(a.browAngry, b.browAngry), mix(a.browSad, b.browSad), mix(a.browUp, b.browUp),
        mix(a.browDown, b.browDown)
    };
}

inline PresetStageSpec LerpStage(const PresetStageSpec& a, const PresetStageSpec& b, float t) {
    float u = std::clamp(t, 0.f, 1.f);
    auto mix = [u](float x, float y) { return x + (y - x) * u; };
    return {
        mix(a.gazeUp, b.gazeUp), mix(a.gazeCross, b.gazeCross), mix(a.gazeDown, b.gazeDown),
        mix(a.shrink, b.shrink), mix(a.tremor, b.tremor), mix(a.brows, b.brows),
        mix(a.browFurrow, b.browFurrow), mix(a.upperLidClose, b.upperLidClose),
        mix(a.lowerLid, b.lowerLid), mix(a.tongue, b.tongue), mix(a.blush, b.blush),
        mix(a.moisture, b.moisture), mix(a.breathAmp, b.breathAmp),
        LerpMorph(a.morph, b.morph, u)
    };
}

inline PresetStageSpec GetDefaultPresetStageSpec(int preset, int stage) {
    int s = std::clamp(stage, 1, 3);
    switch (preset) {
    case static_cast<int>(ClimaxPreset::Reluctant):
        // 羞憤忍耐: furrowed glare -> compact gasp -> clenched endurance
        if (s == 1) {
            return {0.12f, 0.06f, 0.0f, 0.42f, 0.0f, 0.0f, 0.85f, 0.16f, 0.32f, 0.0f, 0.30f, 0.15f, 0.08f,
                    {0.16f, 0.0f, 0.0f, 0.72f, 0.0f, 0.0f, 0.35f, 0.16f, 0.0f, 0.12f, 0.58f, 0.0f, 0.86f, 0.0f, 0.0f, 0.36f}};
        }
        if (s == 2) {
            return {0.18f, 0.08f, 0.0f, 0.28f, 0.20f, 0.0f, 0.94f, 0.14f, 0.28f, 0.0f, 0.42f, 0.35f, 0.12f,
                    {0.0f, 0.0f, 0.68f, 0.0f, 0.32f, 0.0f, 0.22f, 0.14f, 0.10f, 0.08f, 0.68f, 0.0f, 0.95f, 0.0f, 0.0f, 0.46f}};
        }
        return {0.22f, 0.16f, 0.0f, 0.78f, 0.85f, 0.0f, 1.00f, 0.28f, 0.92f, 0.0f, 0.55f, 0.65f, 0.06f,
                {0.0f, 0.96f, 0.0f, 0.0f, 0.0f, 0.0f, 0.40f, 0.28f, 0.35f, 0.32f, 0.90f, 0.0f, 1.00f, 0.22f, 0.0f, 0.50f}};

    case static_cast<int>(ClimaxPreset::Playful):
        // 嬌羞愉悅: half-lidded smile -> cheerful pant -> flustered shy grin
        if (s == 1) {
            return {0.0f, 0.05f, 0.24f, 0.0f, 0.0f, 0.18f, 0.0f, 0.35f, 0.55f, 0.0f, 0.42f, 0.15f, 0.04f,
                    {0.0f, 0.05f, 0.0f, 0.0f, 0.0f, 0.65f, 0.0f, 0.35f, 0.0f, 0.42f, 0.0f, 0.0f, 0.0f, 0.22f, 0.18f, 0.0f}};
        }
        if (s == 2) {
            return {0.14f, 0.10f, 0.0f, 0.0f, 0.18f, 0.48f, 0.0f, 0.10f, 0.55f, 0.12f, 0.74f, 0.40f, 0.12f,
                    {0.82f, 0.0f, 0.0f, 0.18f, 0.0f, 0.45f, 0.0f, 0.10f, 0.10f, 0.54f, 0.0f, 0.0f, 0.0f, 0.48f, 0.22f, 0.0f}};
        }
        return {0.28f, 0.30f, 0.0f, 0.28f, 0.65f, 0.98f, 0.0f, 0.28f, 0.85f, 0.0f, 1.00f, 0.70f, 0.08f,
                {0.0f, 0.90f, 0.0f, 0.10f, 0.0f, 0.35f, 0.0f, 0.28f, 0.28f, 0.58f, 0.0f, 0.0f, 0.0f, 1.00f, 0.0f, 0.16f}};

    case static_cast<int>(ClimaxPreset::DazedEcstasy):
        // 迷離沉淪: dazed half-lid -> narrow O moan -> full roll-up ahegao + tongue
        if (s == 1) {
            return {0.10f, 0.08f, 0.42f, 0.22f, 0.0f, 0.45f, 0.0f, 0.38f, 0.45f, 0.0f, 0.52f, 0.25f, 0.14f,
                    {0.52f, 0.0f, 0.0f, 0.0f, 0.20f, 0.0f, 0.15f, 0.38f, 0.08f, 0.30f, 0.0f, 0.0f, 0.0f, 0.45f, 0.0f, 0.0f}};
        }
        if (s == 2) {
            return {0.48f, 0.42f, 0.12f, 0.46f, 0.36f, 0.78f, 0.0f, 0.28f, 0.72f, 0.28f, 0.82f, 0.55f, 0.18f,
                    {0.26f, 0.0f, 0.20f, 0.0f, 0.64f, 0.0f, 0.18f, 0.28f, 0.18f, 0.42f, 0.0f, 0.0f, 0.0f, 0.78f, 0.0f, 0.0f}};
        }
        return {1.00f, 0.92f, 0.0f, 0.72f, 1.00f, 1.00f, 0.0f, 0.20f, 0.88f, 1.00f, 1.00f, 0.85f, 0.22f,
                {0.88f, 0.0f, 0.0f, 0.0f, 0.22f, 0.0f, 0.25f, 0.20f, 0.25f, 0.46f, 0.0f, 0.0f, 0.0f, 1.00f, 0.0f, 0.0f}};

    default:
        return {};
    }
}

// --- Expression Studio Workbench (9 editable preset stage slots + global eye bone limits) ---
constexpr int StudioSlotCount = 9;

enum class StudioField : int {
    GlobalRollUpDeg = 0,
    GlobalCrossDeg,
    GlobalDownDeg,
    GazeUp,
    GazeCross,
    GazeDown,
    PupilShrink,
    Tremor,
    EyeClose,
    EyeCloseDown,
    EyeSmile,
    EyeAttack,
    EyeSurprise,
    BrowSad,
    BrowAngry,
    BrowUp,
    BrowDown,
    MouthA,
    MouthI,
    MouthU,
    MouthE,
    MouthO,
    MouthUp,
    MouthDown,
    BreathAmp,
    Blush,
    Moisture,
    Tongue
};

struct StudioSlot {
    float gazeUp = 0.f;
    float gazeCross = 0.f;
    float gazeDown = 0.f;
    float shrink = 0.f;
    float tremor = 0.f;
    float eyeClose = 0.f;
    float eyeCloseDown = 0.f;
    float eyeSmile = 0.f;
    float eyeAttack = 0.f;
    float eyeSurprise = 0.f;
    float browSad = 0.f;
    float browAngry = 0.f;
    float browUp = 0.f;
    float browDown = 0.f;
    float mouthA = 0.f;
    float mouthI = 0.f;
    float mouthU = 0.f;
    float mouthE = 0.f;
    float mouthO = 0.f;
    float mouthUp = 0.f;
    float mouthDown = 0.f;
    float breathAmp = 0.14f;
    float blush = 0.f;
    float moisture = 0.f;
    float tongue = 0.f;
    bool modified = false;

    void Clamp() {
        gazeUp = std::clamp(gazeUp, 0.f, 1.5f);
        gazeCross = std::clamp(gazeCross, -0.5f, 1.5f);
        gazeDown = std::clamp(gazeDown, 0.f, 1.5f);
        shrink = std::clamp(shrink, 0.f, 1.2f);
        tremor = std::clamp(tremor, 0.f, 1.5f);
        eyeClose = std::clamp(eyeClose, 0.f, 1.f);
        eyeCloseDown = std::clamp(eyeCloseDown, 0.f, 1.f);
        eyeSmile = std::clamp(eyeSmile, 0.f, 1.f);
        eyeAttack = std::clamp(eyeAttack, 0.f, 1.f);
        eyeSurprise = std::clamp(eyeSurprise, 0.f, 1.f);
        browSad = std::clamp(browSad, 0.f, 1.f);
        browAngry = std::clamp(browAngry, 0.f, 1.f);
        browUp = std::clamp(browUp, 0.f, 1.f);
        browDown = std::clamp(browDown, 0.f, 1.f);
        mouthA = std::clamp(mouthA, 0.f, 1.f);
        mouthI = std::clamp(mouthI, 0.f, 1.f);
        mouthU = std::clamp(mouthU, 0.f, 1.f);
        mouthE = std::clamp(mouthE, 0.f, 1.f);
        mouthO = std::clamp(mouthO, 0.f, 1.f);
        mouthUp = std::clamp(mouthUp, 0.f, 1.f);
        mouthDown = std::clamp(mouthDown, 0.f, 1.f);
        breathAmp = std::clamp(breathAmp, 0.f, 0.5f);
        blush = std::clamp(blush, 0.f, 1.f);
        moisture = std::clamp(moisture, 0.f, 1.f);
        tongue = std::clamp(tongue, 0.f, 1.f);
    }

    PresetStageSpec ToSpec() const {
        PresetStageSpec sp{};
        sp.gazeUp = gazeUp;
        sp.gazeCross = gazeCross;
        sp.gazeDown = gazeDown;
        sp.shrink = shrink;
        sp.tremor = tremor;
        sp.brows = browSad;
        sp.browFurrow = browAngry;
        sp.upperLidClose = eyeClose;
        sp.lowerLid = eyeCloseDown;
        sp.tongue = tongue;
        sp.blush = blush;
        sp.moisture = moisture;
        sp.breathAmp = breathAmp;
        sp.morph = {mouthA, mouthI, mouthU, mouthE, mouthO, mouthUp, mouthDown,
                    eyeClose, eyeCloseDown, eyeSmile, eyeAttack, eyeSurprise,
                    browAngry, browSad, browUp, browDown};
        return sp;
    }

    Json Encode() const {
        return Json{
            {"gaze_up", gazeUp}, {"gaze_cross", gazeCross}, {"gaze_down", gazeDown},
            {"shrink", shrink}, {"tremor", tremor},
            {"eye_close", eyeClose}, {"eye_close_down", eyeCloseDown},
            {"eye_smile", eyeSmile}, {"eye_attack", eyeAttack}, {"eye_surprise", eyeSurprise},
            {"brow_sad", browSad}, {"brow_angry", browAngry}, {"brow_up", browUp}, {"brow_down", browDown},
            {"mouth_a", mouthA}, {"mouth_i", mouthI}, {"mouth_u", mouthU}, {"mouth_e", mouthE}, {"mouth_o", mouthO},
            {"mouth_up", mouthUp}, {"mouth_down", mouthDown}, {"breath_amp", breathAmp},
            {"blush", blush}, {"moisture", moisture}, {"tongue", tongue}, {"modified", modified}
        };
    }

    void Read(const Json& j) {
        if (!j.is_object()) return;
        gazeUp = j.value("gaze_up", gazeUp);
        gazeCross = j.value("gaze_cross", gazeCross);
        gazeDown = j.value("gaze_down", gazeDown);
        shrink = j.value("shrink", shrink);
        tremor = j.value("tremor", tremor);
        eyeClose = j.value("eye_close", eyeClose);
        eyeCloseDown = j.value("eye_close_down", eyeCloseDown);
        eyeSmile = j.value("eye_smile", eyeSmile);
        eyeAttack = j.value("eye_attack", eyeAttack);
        eyeSurprise = j.value("eye_surprise", eyeSurprise);
        browSad = j.value("brow_sad", browSad);
        browAngry = j.value("brow_angry", browAngry);
        browUp = j.value("brow_up", browUp);
        browDown = j.value("brow_down", browDown);
        mouthA = j.value("mouth_a", mouthA);
        mouthI = j.value("mouth_i", mouthI);
        mouthU = j.value("mouth_u", mouthU);
        mouthE = j.value("mouth_e", mouthE);
        mouthO = j.value("mouth_o", mouthO);
        mouthUp = j.value("mouth_up", mouthUp);
        mouthDown = j.value("mouth_down", mouthDown);
        breathAmp = j.value("breath_amp", breathAmp);
        blush = j.value("blush", blush);
        moisture = j.value("moisture", moisture);
        tongue = j.value("tongue", tongue);
        modified = j.value("modified", true);
        Clamp();
    }
};

inline StudioSlot MakeDefaultStudioSlot(int slotIndex) {
    int idx = std::clamp(slotIndex, 0, StudioSlotCount - 1);
    int preset = idx / 3 + 1;
    int stage = idx % 3 + 1;
    auto sp = GetDefaultPresetStageSpec(preset, stage);
    StudioSlot sl{};
    sl.gazeUp = sp.gazeUp;
    sl.gazeCross = sp.gazeCross;
    sl.gazeDown = sp.gazeDown;
    sl.shrink = sp.shrink;
    sl.tremor = sp.tremor;
    sl.eyeClose = sp.morph.eyeClose;
    sl.eyeCloseDown = sp.morph.eyeCloseDown;
    sl.eyeSmile = sp.morph.eyeSmile;
    sl.eyeAttack = sp.morph.eyeAttack;
    sl.eyeSurprise = sp.morph.eyeSurprise;
    sl.browSad = sp.morph.browSad;
    sl.browAngry = sp.morph.browAngry;
    sl.browUp = sp.morph.browUp;
    sl.browDown = sp.morph.browDown;
    sl.mouthA = sp.morph.mouthA;
    sl.mouthI = sp.morph.mouthI;
    sl.mouthU = sp.morph.mouthU;
    sl.mouthE = sp.morph.mouthE;
    sl.mouthO = sp.morph.mouthO;
    sl.mouthUp = sp.morph.mouthUp;
    sl.mouthDown = sp.morph.mouthDown;
    sl.breathAmp = sp.breathAmp;
    sl.blush = sp.blush;
    sl.moisture = sp.moisture;
    sl.tongue = sp.tongue;
    sl.modified = false;
    sl.Clamp();
    return sl;
}

struct StudioState {
    bool previewEnabled = false;
    int activeSlot = 0; // 0..8
    float globalRollUpDeg = 11.5f;
    float globalCrossDeg = 6.5f;
    float globalDownDeg = 8.5f;
    std::array<StudioSlot, StudioSlotCount> slots{};
    bool hasClipboard = false;
    StudioSlot clipboard{};
    std::string savedPath;

    StudioState() { ResetAllDefaults(); }

    void ResetAllDefaults() {
        globalRollUpDeg = 11.5f;
        globalCrossDeg = 6.5f;
        globalDownDeg = 8.5f;
        for (int i = 0; i < StudioSlotCount; ++i) {
            slots[static_cast<size_t>(i)] = MakeDefaultStudioSlot(i);
        }
    }

    void ResetSlot(int idx) {
        int i = std::clamp(idx, 0, StudioSlotCount - 1);
        slots[static_cast<size_t>(i)] = MakeDefaultStudioSlot(i);
    }

    void TuneField(StudioField field, float val) {
        if (!std::isfinite(val)) return;
        int i = std::clamp(activeSlot, 0, StudioSlotCount - 1);
        auto& sl = slots[static_cast<size_t>(i)];
        switch (field) {
        case StudioField::GlobalRollUpDeg: globalRollUpDeg = std::clamp(val, 0.f, 25.f); return;
        case StudioField::GlobalCrossDeg: globalCrossDeg = std::clamp(val, 0.f, 20.f); return;
        case StudioField::GlobalDownDeg: globalDownDeg = std::clamp(val, 0.f, 20.f); return;
        case StudioField::GazeUp: sl.gazeUp = val; break;
        case StudioField::GazeCross: sl.gazeCross = val; break;
        case StudioField::GazeDown: sl.gazeDown = val; break;
        case StudioField::PupilShrink: sl.shrink = val; break;
        case StudioField::Tremor: sl.tremor = val; break;
        case StudioField::EyeClose: sl.eyeClose = val; break;
        case StudioField::EyeCloseDown: sl.eyeCloseDown = val; break;
        case StudioField::EyeSmile: sl.eyeSmile = val; break;
        case StudioField::EyeAttack: sl.eyeAttack = val; break;
        case StudioField::EyeSurprise: sl.eyeSurprise = val; break;
        case StudioField::BrowSad: sl.browSad = val; break;
        case StudioField::BrowAngry: sl.browAngry = val; break;
        case StudioField::BrowUp: sl.browUp = val; break;
        case StudioField::BrowDown: sl.browDown = val; break;
        case StudioField::MouthA: sl.mouthA = val; break;
        case StudioField::MouthI: sl.mouthI = val; break;
        case StudioField::MouthU: sl.mouthU = val; break;
        case StudioField::MouthE: sl.mouthE = val; break;
        case StudioField::MouthO: sl.mouthO = val; break;
        case StudioField::MouthUp: sl.mouthUp = val; break;
        case StudioField::MouthDown: sl.mouthDown = val; break;
        case StudioField::BreathAmp: sl.breathAmp = val; break;
        case StudioField::Blush: sl.blush = val; break;
        case StudioField::Moisture: sl.moisture = val; break;
        case StudioField::Tongue: sl.tongue = val; break;
        }
        sl.modified = true;
        sl.Clamp();
    }

    Json Encode() const {
        Json arr = Json::array();
        for (const auto& sl : slots) arr.push_back(sl.Encode());
        return Json{
            {"version", 1},
            {"global_roll_up_deg", globalRollUpDeg},
            {"global_cross_deg", globalCrossDeg},
            {"global_down_deg", globalDownDeg},
            {"slots", arr}
        };
    }

    void Read(const Json& j) {
        if (!j.is_object()) return;
        globalRollUpDeg = std::clamp(j.value("global_roll_up_deg", globalRollUpDeg), 0.f, 25.f);
        globalCrossDeg = std::clamp(j.value("global_cross_deg", globalCrossDeg), 0.f, 20.f);
        globalDownDeg = std::clamp(j.value("global_down_deg", globalDownDeg), 0.f, 20.f);
        if (j.contains("slots") && j["slots"].is_array()) {
            const auto& arr = j["slots"];
            for (size_t i = 0; i < arr.size() && i < StudioSlotCount; ++i) {
                slots[i].Read(arr[i]);
            }
        }
    }
};

struct Weights {
    float gazeUp = 0.f;
    float gazeCross = 0.f;
    float gazeDown = 0.f;
    float shrink = 0.f;
    float tremor = 0.f;
    float brows = 0.f;
    float browFurrow = 0.f;
    float upperLid = 0.f;
    float lowerLid = 0.f;
    float mouth = 0.f;
    float tongue = 0.f;
    float blush = 0.f;
    float moisture = 0.f;
    float breathAmp = 0.14f;
    MorphWeights morph{};
    float pleasure = 0.f;
    float climax = 0.f;
    float clock = 0.f;

    float EyeMax() const {
        return std::max({gazeUp, std::abs(gazeCross), gazeDown, shrink, tremor, brows, browFurrow,
                         upperLid, lowerLid, morph.EyeBrowMax()});
    }
    bool AnyActive(float eps = 0.001f) const {
        return EyeMax() > eps || mouth > eps || morph.MouthSum() > eps ||
               tongue > eps || blush > eps || moisture > eps;
    }
};

inline int ActiveAutoStage(const Settings& settings, const Weights& w) {
    if (settings.climaxPreset == 0) return 0;
    if (!settings.autoLink) return std::clamp(settings.presetStage, 1, 3);
    if (w.climax > 0.01f) return 3;
    if (w.pleasure >= 0.49f) return 2;
    if (w.pleasure > 0.01f) return 1;
    return 0;
}

inline float BreathingMouthWeight(float baseMouthWeight, float climax, float clockSeconds, float ampOverride = -1.f) {
    if (!std::isfinite(baseMouthWeight) || baseMouthWeight <= 0.001f) return 0.f;
    float c = std::clamp(std::isfinite(climax) ? climax : 0.f, 0.f, 1.f);
    float effClimax = std::max(c, SmoothStep(0.65f, 1.0f, baseMouthWeight));
    float freq = 3.4f + (5.8f - 3.4f) * effClimax;
    float amp = ampOverride >= 0.f ? ampOverride : (0.14f + 0.08f * effClimax);
    float breath = 1.f + amp * std::sin(clockSeconds * freq);
    return std::clamp(baseMouthWeight * breath, 0.f, 1.f);
}

inline Weights Step(
    Weights cur,
    const Settings& rawSettings,
    bool mouthYielded,
    float externalPleasure,
    bool externalClimaxBurst,
    float dt,
    const StudioState* studio = nullptr) {
    Settings settings = rawSettings;
    settings.Clamp();
    float clampedDt = (std::isfinite(dt) && dt > 0.f) ? std::min(dt, 0.1f) : 0.f;
    cur.clock += clampedDt;
    if (cur.clock > 6000.f) cur.clock = std::fmod(cur.clock, 6000.f);

    auto resolveStage = [&](int preset, int stage) -> PresetStageSpec {
        if (studio && preset >= 1 && preset <= 3) {
            int idx = (preset - 1) * 3 + (std::clamp(stage, 1, 3) - 1);
            return studio->slots[static_cast<size_t>(idx)].ToSpec();
        }
        return GetDefaultPresetStageSpec(preset, stage);
    };

    // 1. Manual targets
    float tUp = (settings.gazeMode == 1 || settings.gazeMode == 3) ? 1.f : 0.f;
    float tCross = (settings.gazeMode == 2 || settings.gazeMode == 3) ? 1.f : 0.f;
    float tDown = (settings.gazeMode == 4) ? 1.f : 0.f;
    float tShrink = settings.pupilShrink
        ? 1.f
        : (settings.gazeMode == 3 ? 0.45f : (settings.gazeMode == 4 ? 0.30f : 0.f));
    float tTremor = settings.tremorMode == 2
        ? 1.f
        : (settings.tremorMode == 1 && settings.gazeMode == 3 && settings.mouthMode >= 2 ? 0.45f : 0.f);
    float tBrows = settings.browsMode == 2
        ? 1.f
        : (settings.browsMode == 1 && (settings.gazeMode == 1 || settings.gazeMode == 3 || settings.gazeMode == 4) ? 1.f : 0.f);
    float tFurrow = 0.f;
    float tUpperLid = settings.gazeMode == 4 ? 0.34f : (settings.gazeMode == 3 ? 0.17f : 0.f);
    float tLowerLid = tBrows;
    float tMouth = settings.mouthMode >= 2 ? 1.f : (settings.mouthMode == 1 ? 0.48f : 0.f);
    float tTongue = settings.tongueMode == 2
        ? 1.f
        : (settings.tongueMode == 1 && settings.mouthMode >= 2 ? 1.f : 0.f);
    if (tTongue > 0.01f && tMouth < 0.68f && settings.climaxPreset == 0) tMouth = 0.68f;
    float tBlush = settings.blushMode >= 2 ? 1.f : (settings.blushMode == 1 ? 0.48f : 0.f);
    float tMoisture = settings.blushMode >= 2 ? 0.45f : (settings.blushMode == 1 ? 0.18f : 0.f);
    float tBreathAmp = 0.14f;

    MorphWeights tMorph{};
    tMorph.eyeClose = tUpperLid;
    tMorph.eyeSmile = std::max(settings.gazeMode == 4 ? 0.26f : (settings.gazeMode == 3 ? 0.36f : 0.f), 0.42f * tBrows);
    tMorph.browSad = tBrows;
    if (settings.climaxPreset == 0 && tMouth > 0.001f) {
        tMorph.mouthA = tMouth * 0.90f;
        tMorph.mouthO = tMouth * 0.10f;
    }

    auto applySpec = [&](const PresetStageSpec& sp, float gate) {
        tUp = std::max(tUp, sp.gazeUp * gate);
        tCross = std::abs(sp.gazeCross * gate) > std::abs(tCross) ? (sp.gazeCross * gate) : tCross;
        tDown = std::max(tDown, sp.gazeDown * gate);
        tShrink = std::max(tShrink, sp.shrink * gate);
        tUpperLid = std::max(tUpperLid, sp.upperLidClose * gate);
        tLowerLid = std::max(tLowerLid, sp.lowerLid * gate);
        tMorph.eyeClose = std::max(tMorph.eyeClose, sp.morph.eyeClose * gate);
        tMorph.eyeCloseDown = std::max(tMorph.eyeCloseDown, sp.morph.eyeCloseDown * gate);
        tMorph.eyeSmile = std::max(tMorph.eyeSmile, sp.morph.eyeSmile * gate);
        tMorph.eyeAttack = std::max(tMorph.eyeAttack, sp.morph.eyeAttack * gate);
        tMorph.eyeSurprise = std::max(tMorph.eyeSurprise, sp.morph.eyeSurprise * gate);
        if (settings.tremorMode != 0) tTremor = std::max(tTremor, sp.tremor * gate);
        if (settings.browsMode != 0) {
            tBrows = std::max(tBrows, sp.brows * gate);
            tFurrow = std::max(tFurrow, sp.browFurrow * gate);
            tMorph.browAngry = std::max(tMorph.browAngry, sp.morph.browAngry * gate);
            tMorph.browSad = std::max(tMorph.browSad, sp.morph.browSad * gate);
            tMorph.browUp = std::max(tMorph.browUp, sp.morph.browUp * gate);
            tMorph.browDown = std::max(tMorph.browDown, sp.morph.browDown * gate);
        } else {
            tMorph.browSad = 0.f;
        }
        if (settings.tongueMode != 0) tTongue = std::max(tTongue, sp.tongue * gate);
        tBlush = std::max(tBlush, sp.blush * gate);
        tMoisture = std::max(tMoisture, sp.moisture * gate);
        tBreathAmp = sp.breathAmp;
        tMorph.mouthA = std::max(tMouth * 0.90f, sp.morph.mouthA * gate);
        tMorph.mouthI = std::max(tMorph.mouthI, sp.morph.mouthI * gate);
        tMorph.mouthU = std::max(tMorph.mouthU, sp.morph.mouthU * gate);
        tMorph.mouthE = std::max(tMorph.mouthE, sp.morph.mouthE * gate);
        tMorph.mouthO = std::max(tMouth * 0.10f, sp.morph.mouthO * gate);
        tMorph.mouthUp = std::max(tMorph.mouthUp, sp.morph.mouthUp * gate);
        tMorph.mouthDown = std::max(tMorph.mouthDown, sp.morph.mouthDown * gate);
        tMouth = std::max(tMouth, std::clamp(tMorph.MouthSum(), 0.f, 1.f));
    };

    const bool studioPreview = studio && studio->previewEnabled;
    if (studioPreview) {
        // Direct rapid preview of the selected Studio workbench slot
        cur.pleasure = 0.f;
        cur.climax = 0.f;
        int idx = std::clamp(studio->activeSlot, 0, StudioSlotCount - 1);
        auto sp = studio->slots[static_cast<size_t>(idx)].ToSpec();
        tUp = sp.gazeUp;
        tCross = sp.gazeCross;
        tDown = sp.gazeDown;
        tShrink = sp.shrink;
        tTremor = sp.tremor;
        tBrows = sp.brows;
        tFurrow = sp.browFurrow;
        tUpperLid = sp.upperLidClose;
        tLowerLid = sp.lowerLid;
        tTongue = sp.tongue;
        tBlush = sp.blush;
        tMoisture = sp.moisture;
        tBreathAmp = sp.breathAmp;
        tMorph = sp.morph;
        tMouth = std::clamp(tMorph.MouthSum(), 0.f, 1.f);
    } else if (settings.autoLink) {
        float p = std::clamp(std::isfinite(externalPleasure) ? externalPleasure : 0.f, 0.f, 1.f);
        float c = externalClimaxBurst ? 1.f : 0.f;
        cur.pleasure = externalClimaxBurst ? 1.f : p;
        cur.climax = c;
        if (cur.pleasure > 0.001f || c > 0.001f) {
            if (settings.climaxPreset != 0) {
                auto s1 = resolveStage(settings.climaxPreset, 1);
                auto s2 = resolveStage(settings.climaxPreset, 2);
                auto s3 = resolveStage(settings.climaxPreset, 3);
                PresetStageSpec blended{};
                float gate = 1.f;
                if (c > 0.01f) {
                    blended = s3;
                } else if (cur.pleasure < 0.42f) {
                    gate = SmoothStep(0.01f, 0.14f, cur.pleasure);
                    blended = s1;
                } else if (cur.pleasure < 0.88f) {
                    float t12 = SmoothStep(0.42f, 0.56f, cur.pleasure);
                    blended = LerpStage(s1, s2, t12);
                } else {
                    float t23 = SmoothStep(0.88f, 1.00f, cur.pleasure) * 0.65f;
                    blended = LerpStage(s2, s3, t23);
                }
                applySpec(blended, gate);
            } else {
                tBlush = std::max(tBlush, std::clamp(SmoothStep(0.08f, 0.78f, cur.pleasure) * 0.75f + c * 0.65f, 0.f, 1.f));
                tMoisture = std::max(tMoisture, std::clamp(SmoothStep(0.15f, 0.90f, cur.pleasure) * 0.50f + c * 0.45f, 0.f, 1.f));
                tMouth = std::max(tMouth, std::clamp(SmoothStep(0.16f, 0.90f, cur.pleasure) * 0.54f + c * 0.58f, 0.f, 1.f));
                tUp = std::max(tUp, std::clamp(SmoothStep(0.60f, 1.00f, cur.pleasure) * 0.42f + c * 0.92f, 0.f, 1.f));
                tCross = std::max(tCross, std::clamp(SmoothStep(0.70f, 1.00f, cur.pleasure) * 0.35f + c * 0.85f, 0.f, 1.f));
                tShrink = std::max(tShrink, std::clamp(c * 0.55f, 0.f, 1.f));
                float autoHalfLid = std::clamp(SmoothStep(0.30f, 0.95f, cur.pleasure) * 0.18f + c * 0.06f, 0.f, 0.24f);
                tUpperLid = std::max(tUpperLid, autoHalfLid);
                tMorph.eyeClose = std::max(tMorph.eyeClose, autoHalfLid);
                tMorph.mouthA = std::max(tMorph.mouthA, tMouth * 0.90f);
                tMorph.mouthO = std::max(tMorph.mouthO, tMouth * 0.10f);
                if (settings.tremorMode != 0) tTremor = std::max(tTremor, c);
                if (settings.browsMode != 0) {
                    float bw = std::clamp(SmoothStep(0.35f, 0.95f, cur.pleasure) * 0.7f + c * 0.5f, 0.f, 1.f);
                    tBrows = std::max(tBrows, bw);
                    tLowerLid = std::max(tLowerLid, bw);
                    tMorph.browSad = std::max(tMorph.browSad, bw);
                    tMorph.eyeSmile = std::max(tMorph.eyeSmile, bw * 0.45f);
                }
                if (settings.tongueMode != 0) tTongue = std::max(tTongue, c);
            }
        }
    } else {
        cur.pleasure = 0.f;
        cur.climax = 0.f;
        if (settings.climaxPreset != 0) {
            applySpec(resolveStage(settings.climaxPreset, settings.presetStage), 1.f);
        }
    }

    float riseTau = studioPreview ? 0.035f : 0.18f;
    float fallTau = studioPreview ? 0.035f : 0.55f;
    float kRise = clampedDt > 0.f ? (1.f - std::exp(-clampedDt / riseTau)) : 0.f;
    float kFall = clampedDt > 0.f ? (1.f - std::exp(-clampedDt / fallTau)) : 0.f;
    auto stepRange = [&](float v, float tgt, float lo, float hi) {
        float k = std::abs(tgt) > std::abs(v) ? kRise : kFall;
        float nxt = v + (tgt - v) * k;
        if (std::abs(tgt) <= 1e-4f && std::abs(nxt) < 0.001f) nxt = 0.f;
        if (std::abs(nxt - tgt) < 0.001f) nxt = tgt;
        return std::clamp(nxt, lo, hi);
    };
    auto step01 = [&](float v, float tgt) { return stepRange(v, tgt, 0.f, 1.f); };

    cur.gazeUp = stepRange(cur.gazeUp, tUp, 0.f, 1.5f);
    cur.gazeCross = stepRange(cur.gazeCross, tCross, -0.5f, 1.5f);
    cur.gazeDown = stepRange(cur.gazeDown, tDown, 0.f, 1.5f);
    cur.shrink = stepRange(cur.shrink, tShrink, 0.f, 1.2f);
    cur.tremor = stepRange(cur.tremor, tTremor, 0.f, 1.5f);
    cur.brows = step01(cur.brows, tBrows);
    cur.browFurrow = step01(cur.browFurrow, tFurrow);
    cur.upperLid = step01(cur.upperLid, tUpperLid);
    cur.lowerLid = step01(cur.lowerLid, tLowerLid);
    cur.blush = step01(cur.blush, tBlush);
    cur.moisture = step01(cur.moisture, tMoisture);
    cur.breathAmp = stepRange(cur.breathAmp, tBreathAmp, 0.f, 0.5f);
    cur.morph.eyeClose = step01(cur.morph.eyeClose, tMorph.eyeClose);
    cur.morph.eyeCloseDown = step01(cur.morph.eyeCloseDown, tMorph.eyeCloseDown);
    cur.morph.eyeSmile = step01(cur.morph.eyeSmile, tMorph.eyeSmile);
    cur.morph.eyeAttack = step01(cur.morph.eyeAttack, tMorph.eyeAttack);
    cur.morph.eyeSurprise = step01(cur.morph.eyeSurprise, tMorph.eyeSurprise);
    cur.morph.browAngry = step01(cur.morph.browAngry, tMorph.browAngry);
    cur.morph.browSad = step01(cur.morph.browSad, tMorph.browSad);
    cur.morph.browUp = step01(cur.morph.browUp, tMorph.browUp);
    cur.morph.browDown = step01(cur.morph.browDown, tMorph.browDown);

    if (mouthYielded && !studioPreview) {
        cur.mouth = 0.f;
        cur.tongue = 0.f;
        cur.morph.mouthA = 0.f;
        cur.morph.mouthI = 0.f;
        cur.morph.mouthU = 0.f;
        cur.morph.mouthE = 0.f;
        cur.morph.mouthO = 0.f;
        cur.morph.mouthUp = 0.f;
        cur.morph.mouthDown = 0.f;
    } else {
        cur.mouth = step01(cur.mouth, tMouth);
        cur.tongue = step01(cur.tongue, tTongue);
        cur.morph.mouthA = step01(cur.morph.mouthA, tMorph.mouthA);
        cur.morph.mouthI = step01(cur.morph.mouthI, tMorph.mouthI);
        cur.morph.mouthU = step01(cur.morph.mouthU, tMorph.mouthU);
        cur.morph.mouthE = step01(cur.morph.mouthE, tMorph.mouthE);
        cur.morph.mouthO = step01(cur.morph.mouthO, tMorph.mouthO);
        cur.morph.mouthUp = step01(cur.morph.mouthUp, tMorph.mouthUp);
        cur.morph.mouthDown = step01(cur.morph.mouthDown, tMorph.mouthDown);
    }
    return cur;
}

inline Quat EyeGazeDeltaQuat(
    const Vec& headRight,
    const Vec& headUp,
    bool leftEye,
    float gazeUp,
    float gazeCross,
    float gazeDown,
    float tremor,
    float clockSeconds,
    float maxRollUpDeg = 11.5f,
    float maxCrossDeg = 6.5f,
    float maxDownDeg = 8.5f) {
    float pitchDeg = -gazeUp * maxRollUpDeg + gazeDown * maxDownDeg;
    float yawDeg = (leftEye ? 1.f : -1.f) * gazeCross * maxCrossDeg;
    if (tremor > 0.001f) {
        float t1 = std::sin(clockSeconds * 29.0f + (leftEye ? 0.0f : 0.9f));
        float t2 = std::cos(clockSeconds * 43.0f + (leftEye ? 0.5f : 1.7f));
        pitchDeg += tremor * 1.4f * t1;
        yawDeg += tremor * 1.2f * t2;
    }
    if (std::abs(pitchDeg) < 0.01f && std::abs(yawDeg) < 0.01f) return {0.f, 0.f, 0.f, 1.f};
    constexpr float Deg2Rad = 0.017453292519943295f;
    auto axisAngle = [](Vec axis, float rad) -> Quat {
        float len = GflAttach::Length(axis);
        if (len < 1e-5f) return {0.f, 0.f, 0.f, 1.f};
        float half = rad * 0.5f;
        float s = std::sin(half) / len;
        return {axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
    };
    Quat qPitch = axisAngle(headRight, pitchDeg * Deg2Rad);
    Quat qYaw = axisAngle(headUp, yawDeg * Deg2Rad);
    return Unit(qYaw * qPitch);
}

inline float PupilShrinkScale(float shrink) {
    return std::clamp(1.f - 0.22f * std::clamp(shrink, 0.f, 1.2f), 0.70f, 1.f);
}

enum class ShapeChannel : int {
    None = 0,
    MouthA,
    MouthI,
    MouthU,
    MouthE,
    MouthO,
    MouthUp,
    MouthDown,
    EyeClose,
    EyeCloseDown,
    EyeSmile,
    EyeAttack,
    EyeSurprise,
    BrowAngry,
    BrowSad,
    BrowUp,
    BrowDown,
    Tongue,
    Blush
};

struct ShapeMatch {
    ShapeChannel channel = ShapeChannel::None;
    int priority = 0;
};

inline std::string LowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c == ' ' || c == '-' || c == '.') continue;
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

// Exact GFL2 24-BlendShape classifier + generic Unity/MMD fallback
inline ShapeMatch ClassifyBlendShape(std::string_view rawName) {
    std::string k = LowerAscii(rawName);
    if (k.empty()) return {};
    auto has = [&](std::string_view sub) { return k.find(sub) != std::string::npos; };

    // --- Exact GFL2 Doll Face BlendShape Names (highest priority = 10) ---
    if (k == "mouth_happya") return {ShapeChannel::MouthA, 10};
    if (k == "mouth_smilei") return {ShapeChannel::MouthI, 10};
    if (k == "mouth_muau") return {ShapeChannel::MouthU, 10};
    if (k == "mouth_surprisee") return {ShapeChannel::MouthE, 10};
    if (k == "mouth_angero") return {ShapeChannel::MouthO, 10};
    if (k == "mouth_up") return {ShapeChannel::MouthUp, 10};
    if (k == "mouth_down" || k == "mouth_down_left" || k == "mouth_down_right") return {ShapeChannel::MouthDown, 10};

    if (k == "eyes_close_up_left" || k == "eyes_close_up_right") return {ShapeChannel::EyeClose, 10};
    if (k == "eyes_close_down_left" || k == "eyes_close_down_right") return {ShapeChannel::EyeCloseDown, 10};
    if (k == "eyes_low_up") return {ShapeChannel::EyeSmile, 10};
    if (k == "eyes_in_down") return {ShapeChannel::EyeAttack, 10};
    if (k == "eyes_suprise" || k == "eyes_surprise") return {ShapeChannel::EyeSurprise, 10};

    if (k == "brow_in_down_left" || k == "brow_in_down_right") return {ShapeChannel::BrowAngry, 10};
    if (k == "brow_out_down_left" || k == "brow_out_down_right") return {ShapeChannel::BrowSad, 10};
    if (k == "brow_up_left" || k == "brow_up_right") return {ShapeChannel::BrowUp, 10};
    if (k == "brow_down_left" || k == "brow_down_right") return {ShapeChannel::BrowDown, 10};

    // --- Generic Unity / MMD / ARKit Fallbacks ---
    if (has("blush") || has("cheekred") || has("cheekblush") || has("flush") || has("tere") || has("hoho"))
        return {ShapeChannel::Blush, 4};
    if (has("tongue") || has("bero") || has("shita"))
        return {ShapeChannel::Tongue, 4};

    if (has("brow") || has("eyebrow") || has("mayu")) {
        if (has("sad") || has("worry") || has("trouble") || has("out_down") || has("komari"))
            return {ShapeChannel::BrowSad, 4};
        if (has("angry") || has("anger") || has("in_down") || has("furrow") || has("ikari"))
            return {ShapeChannel::BrowAngry, 4};
        if (has("up") || has("raise")) return {ShapeChannel::BrowUp, 3};
        if (has("down") || has("low")) return {ShapeChannel::BrowDown, 3};
    }

    if (has("eye") || has("blink") || has("lid")) {
        if (has("close_down")) return {ShapeChannel::EyeCloseDown, 4};
        if (has("blink") || has("close") || has("shut")) return {ShapeChannel::EyeClose, 4};
        if (has("smile") || has("happy") || has("low_up")) return {ShapeChannel::EyeSmile, 4};
        if (has("angry") || has("attack") || has("in_down")) return {ShapeChannel::EyeAttack, 4};
        if (has("suprise") || has("surprise") || has("wide")) return {ShapeChannel::EyeSurprise, 4};
    }

    if (k == "a" || k == "aa" || k == "mouth_a" || k == "moutha" || k == "viseme_aa" || k == "jawopen")
        return {ShapeChannel::MouthA, 5};
    if (k == "i" || k == "ii" || k == "mouth_i" || k == "mouthi" || k == "viseme_i")
        return {ShapeChannel::MouthI, 5};
    if (k == "u" || k == "uu" || k == "mouth_u" || k == "mouthu" || k == "viseme_u")
        return {ShapeChannel::MouthU, 5};
    if (k == "e" || k == "ee" || k == "mouth_e" || k == "mouthe" || k == "viseme_e")
        return {ShapeChannel::MouthE, 5};
    if (k == "o" || k == "oo" || k == "mouth_o" || k == "moutho" || k == "viseme_o")
        return {ShapeChannel::MouthO, 5};

    return {};
}

inline int ClassifyBlushShaderProperty(std::string_view propName, int propType) {
    if (propType != 2 && propType != 3) return 0;
    std::string k = LowerAscii(propName);
    if (k.empty()) return 0;
    auto has = [&](std::string_view sub) { return k.find(sub) != std::string::npos; };
    if (has("tex") || has("st") || has("uv") || has("offset") || has("tiling") ||
        has("scale") || has("color") || has("col") || has("normal") || has("bump") ||
        has("shadow") || has("outline") || has("rim") || has("spec") || has("metal") ||
        has("rough") || has("index") || has("id") || has("mode") || has("type")) {
        if (!has("alpha") && !has("intensity") && !has("weight") && !has("blend") && !has("strength"))
            return 0;
    }
    if (k == "_blush" || k == "_blushintensity" || k == "_blushalpha" || k == "_blushweight" ||
        k == "_cheekblush" || k == "_faceblush" || k == "_emotionblend" || k == "_blushstrength")
        return 5;
    if (has("blush")) return 4;
    if (has("cheek") && (has("red") || has("alpha") || has("blend") || has("intensity") || has("weight") || has("strength") || has("flush")))
        return 4;
    if (has("shy") && (has("alpha") || has("blend") || has("intensity") || has("weight")))
        return 3;
    if (has("flush") || has("redness")) return 3;
    return 0;
}

} // namespace GflExpr
