#pragma once
#include "facial_expression.h"
#include <array>
#include <map>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>

namespace GflPanel {

enum class Action {
    ScanActors,
    SelectActor,
    ImportSelectTarget,
    ImportAnimFile,
    ImportAnimJson,
    ImportMasterAnimFile,
    ImportMasterAnimJson,
    DeleteClip,
    SelectMotion,
    ToggleLoop,
    SyncAnimations,
    SetSpeed,
    PlayMotion,
    StopMotion,
    TogglePause,
    SeekTime,
    StepFrame,
    MarkIn,
    MarkOut,
    ToggleRangeLoop,
    ResetRange,
    SaveSlice,
    ExportSlice,
    // Master (Controlled / Ryu) Animation Controls
    MasterSelectMotion,
    MasterToggleLoop,
    MasterSetSpeed,
    MasterPlay,
    MasterStop,
    MasterTogglePause,
    MasterSeekTime,
    MasterStepFrame,
    MasterMarkIn,
    MasterMarkOut,
    MasterToggleRangeLoop,
    MasterResetRange,
    MasterSaveSlice,
    MasterExportSlice,
    ScanBones,
    SetBoneValue,
    ResetBones,
    MasterScanBones,
    MasterSetBoneValue,
    MasterResetBones,
    PairCreate,
    PairUpdateRole,
    PairSelect,
    PairRename,
    PairDelete,
    PairToggleReuse,
    SlotAssign,
    SlotTrigger,
    SavePresets,
    FreeCamToggle,
    FreeCamReset,
    FreeCamHideUi,
    FreeCamHotkey,
    // External Models (DollMI / 3DMigoto)
    ExtScan,
    ExtToggleMod,
    ExtSetControl,
    ExtSaveBridge,
    ExtRemoveBridge,
    ExtReloadF10,
    // Character Spawn & Whitelist
    SpawnScanTemplates,
    SpawnSelect,
    SpawnSelectSkin,
    SpawnCreate,
    SpawnMoveToCamera,
    SpawnRemove,
    SpawnMasterRyu,
    RemoveMasterRyu,
    ModularSelectSlot,
    ModularCycleSlot,
    ModularSetAll,
    ModularReloadMeshes,
    WhitelistToggle,
    WhitelistSave,
    // Penis Attachment (Ryu MMD)
    AttachSetTarget,
    AttachSetOffset,
    AttachResetOffset,
    // Interaction Audio (EAI XAudio2)
    SoundSetVolume,
    SoundSelectVoice,
    SoundToggleAutoClimax,
    SoundSetThreshold,
    // Facial Expression (EAI Expression Panel)
    ExprAutoLink,
    ExprReset,
    ExprClimaxPreset,
    ExprPresetStage,
    ExprGaze,
    ExprPupilShrink,
    ExprGazeHold,
    ExprTremor,
    ExprBrows,
    ExprMouth,
    ExprTongue,
    ExprBlush,
    ExprStudioTogglePreview,
    ExprStudioSave,
    ExprStudioExport,
    ExprStudioReload,
    ExprStudioSlot,
    ExprStudioCopySlot,
    ExprStudioPasteSlot,
    ExprStudioResetSlot,
    ExprStudioTune,
    UiLangSet,
    UiMode
};

struct Command {
    Action action = Action::StopMotion;
    int index = 0;
    float value = 0.f;
    std::string text;
    std::string extraText;
};

struct ActorInfo {
    int id = 0;
    std::string name;
    std::string path;
    bool hasSkinnedMesh = false;
    bool isSpawned = false;
};

struct BoneInfo {
    std::string key;
    std::string name;
    std::string group;
    std::array<float, 9> values{0, 0, 0, 0, 0, 0, 1, 1, 1};
};

struct ClipInfo {
    std::string id;
    std::string name;
    float duration = 0.f;
    int actor = 1; // 0 = master (Ryu), 1 = partner (Doll)
};

struct PairInfo {
    std::string id;
    std::string name;
    bool roleSupported = false;
};

struct SlotInfo {
    bool enabled = false;
    std::string pairId;
    std::string pairName;
};

struct ExtControlInfo {
    int modIndex = 0;
    int controlIndex = 0;
    std::string name;
    float low = 0.f, high = 1.f, value = 0.f;
    bool integer = false;
    bool dirty = false;
};

struct ExtModInfo {
    int index = 0;
    std::string name;
    std::string character;
    bool enabled = true;
    int iniCount = 0;
    std::vector<ExtControlInfo> controls;
};

struct RosterInfo {
    std::string id;
    std::string label;
    bool loadedInMemory = false;
    bool enabled = true;
};

struct ModularPartSlotInfo {
    std::string slotKey;       // e.g. "head", "cloth", "body", "hip"
    std::string label;         // e.g. "頭部 (head)"
    std::vector<int> variants; // available P-numbers, e.g. {1, 2, 3}
    int activeVariant = 1;     // 0 = hidden, 1 = P1, 2 = P2, 3 = P3...
    int loadedVerts = 0;       // vertex count of active variant's SMRs
};

struct Snapshot {
    bool ready = false;
    bool hasConnected = false;
    int uiLang = 0; // 0=zh-TW, 1=English, 2=Japanese
    std::string status = "等待初始化…";

    // Actors
    std::vector<ActorInfo> actors;
    int selectedActorId = 0;
    std::string selectedActorName;

    // Animation library & playback
    std::vector<ClipInfo> clips;
    std::string selectedMotion = "builtin:raise_both";
    bool playing = false;
    bool paused = false;
    bool loop = true;
    float speed = 1.0f;
    float time = 0.f;
    float duration = 0.f;
    float rangeStart = 0.f;
    float rangeEnd = 0.f;
    bool rangeLoop = false;
    bool importing = false;

    // Master (Controlled / Ryu) animation playback
    std::string masterMotion = "none";
    bool masterPlaying = false;
    bool masterPaused = false;
    bool masterLoop = true;
    bool syncAnimations = true;
    float masterSpeed = 1.0f;
    float masterTime = 0.f;
    float masterDuration = 0.f;
    float masterRangeStart = 0.f;
    float masterRangeEnd = 0.f;
    bool masterRangeLoop = false;

    // Skeleton
    std::vector<BoneInfo> bones;
    std::vector<BoneInfo> masterBones;

    // Paired presets & Numpad 1-9 slots
    std::vector<PairInfo> pairs;
    std::string selectedPairId;
    bool selectedPairHasRole = false;
    bool allowReuse = true;
    std::array<SlotInfo, 9> slots{};
    int activeSlot = -1;

    // Free camera
    bool freeCamEnabled = false;
    bool freeCamHideUi = true;
    int freeCamHotkey = 'X'; // Default X
    std::string freeCamStatus = "自由相機已關閉";

    // External Models (DollMI / 3DMigoto)
    std::vector<ExtModInfo> extMods;
    std::string extStatus = "尚未掃描 Mods 資料夾";
    bool extBridgePresent = false;

    // Character Spawn & Whitelist
    std::vector<RosterInfo> roster;
    std::vector<std::string> spawnChoices;
    std::map<std::string, std::string> skinBindings;
    std::string spawnSelected;
    std::string spawnedIdentity;
    std::string spawnStatus = "尚未生成角色";
    std::string importTargetId;
    bool masterSpawned = false;
    std::string masterStatus = "未生成主控角色 (Ryu MMD)";
    std::vector<ModularPartSlotInfo> modularSlots;

    // Penis Attachment (Ryu MMD)
    int attachTarget = 0; // 0=Off, 1=Mouth, 2=Pelvis, 3=LeftHand, 4=RightHand
    std::array<std::array<float, 3>, 4> attachOffsets{}; // cm: [Mouth, Pelvis, LeftHand, RightHand][X,Y,Z]
    std::string attachStatus = "吸附未啟用";
    bool attachFollowing = false;
    bool attachMarkerVisible = false;
    float attachMarkerX = 0.f; // viewport 0..1 (left -> right)
    float attachMarkerY = 0.f; // viewport 0..1 (bottom -> top)

    // Interaction Audio (EAI XAudio2)
    int soundImpact = 100;
    int soundWet = 100;
    int soundClimax = 100;
    int soundVoiceVol = 100;
    int soundVoice = 1; // 0=Off, 1=Light, 2=Deep
    float soundThreshold = 1.0f;
    bool soundAutoClimax = false;
    float pleasureProgress = 0.f;
    bool pleasureInBurst = false;

    // Facial Expression (EAI Expression Panel)
    bool exprAutoLink = false;
    int exprClimaxPreset = 0; // 0=None, 1=Reluctant, 2=Playful, 3=DazedEcstasy
    int exprPresetStage = 3;  // 1..3
    int exprGaze = 0;         // 0=Normal, 1=RollUp, 2=CrossEye, 3=Ahegao, 4=Dazed
    bool exprPupilShrink = false;
    bool exprGazeHold = false;
    int exprTremor = 1;       // 0=Off, 1=Auto, 2=On
    int exprBrows = 1;        // 0=Off, 1=Auto, 2=On
    int exprMouth = 0;        // 0=Off, 1=Breathing, 2=Climax
    int exprTongue = 1;       // 0=Off, 1=Auto, 2=On
    int exprBlush = 0;        // 0=Off, 1=Light, 2=Deep
    int exprActiveStage = 0;  // 0..3
    int exprEyeBones = 0;
    int exprMorphCount = 0;
    int exprBlushChannels = 0;
    std::string exprStatus = "表情系統待命";
    GflExpr::StudioState exprStudio;
};

using ReadFn = Snapshot(*)();
using ExecFn = void(*)(Command);

bool Start(ReadFn read, ExecFn exec);
void Stop();
void Show(bool visible);
bool Editing();
bool MouseOver();

}
