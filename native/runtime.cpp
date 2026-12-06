#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "third_party/minhook/include/MinHook.h"
#include "generated/exports.h"
#include "pose_math.h"
#include "bone_settings.h"
#include "animation_clip.h"
#include "paired_presets.h"
#include "free_camera.h"
#include "external_models.h"
#include "character_roster.h"
#include "overlay_panel.h"

namespace fs = std::filesystem;
using Obj = void*;
using Method = void*;

#ifndef GFL2_VERSION
#define GFL2_VERSION "0.0.1"
#endif

namespace {

HMODULE selfModule = nullptr;
fs::path home;
bool shuttingDown = false;
volatile LONG startOnce = 0;
std::atomic_bool bootstrapDone{false};
std::atomic<int> bootstrapStage{0};
std::atomic<ULONGLONG> bootstrapProgress{0};
std::recursive_mutex outputMutex;
std::mutex uiMutex;

struct Api {
#define API(ret, n, ...) using T_##n = ret(*)(__VA_ARGS__); T_##n n = nullptr;
    API(Obj, il2cpp_domain_get)
    API(Obj, il2cpp_get_corlib)
    API(Obj*, il2cpp_domain_get_assemblies, Obj, size_t*)
    API(Obj, il2cpp_assembly_get_image, Obj)
    API(const char*, il2cpp_image_get_name, Obj)
    API(Obj, il2cpp_class_from_name, Obj, const char*, const char*)
    API(Method, il2cpp_class_get_method_from_name, Obj, const char*, int)
    API(Obj, il2cpp_class_get_type, Obj)
    API(Obj, il2cpp_type_get_object, Obj)
    API(Obj, il2cpp_runtime_invoke, Method, Obj, void**, Obj*)
    API(Obj, il2cpp_object_unbox, Obj)
    API(Obj, il2cpp_object_get_class, Obj)
    API(Method, il2cpp_object_get_virtual_method, Obj, Method)
    API(Obj, il2cpp_array_new, Obj, uintptr_t)
    API(Obj, il2cpp_thread_attach, Obj)
    API(void, il2cpp_thread_detach, Obj)
    API(uint32_t, il2cpp_gchandle_new, Obj, bool)
    API(void, il2cpp_gchandle_free, uint32_t)
    API(Obj, il2cpp_gchandle_get_target, uint32_t)
    API(int, il2cpp_string_length, Obj)
    API(const wchar_t*, il2cpp_string_chars, Obj)
    API(Obj, il2cpp_string_new, const char*)
    API(size_t, il2cpp_image_get_class_count, Obj)
    API(Obj, il2cpp_image_get_class, Obj, size_t)
    API(const char*, il2cpp_class_get_name, Obj)
    API(const char*, il2cpp_class_get_namespace, Obj)
    API(Method, il2cpp_class_get_methods, Obj, void**)
    API(const char*, il2cpp_method_get_name, Method)
    API(uint32_t, il2cpp_method_get_param_count, Method)
    API(Obj, il2cpp_method_get_param, Method, uint32_t)
    API(Obj, il2cpp_method_get_return_type, Method)
    API(const char*, il2cpp_type_get_name, Obj)
    API(Obj, il2cpp_class_get_field_from_name, Obj, const char*)
    API(void, il2cpp_field_static_get_value, Obj, void*)
    API(Obj, il2cpp_class_get_fields, Obj, void**)
    API(const char*, il2cpp_field_get_name, Obj)
    API(Obj, il2cpp_field_get_type, Obj)
    API(void, il2cpp_field_get_value, Obj, Obj, void*)
#undef API

    void Init(HMODULE game) {
#define LOAD(n) n = reinterpret_cast<T_##n>(GetProcAddress(game, EXPORT_##n)); if (!n) throw std::runtime_error("Missing API: " #n);
#define TRYLOAD(n) n = reinterpret_cast<T_##n>(GetProcAddress(game, EXPORT_##n));
        LOAD(il2cpp_domain_get) LOAD(il2cpp_get_corlib) LOAD(il2cpp_domain_get_assemblies)
        LOAD(il2cpp_assembly_get_image) LOAD(il2cpp_image_get_name) LOAD(il2cpp_class_from_name)
        LOAD(il2cpp_class_get_method_from_name) LOAD(il2cpp_class_get_type) LOAD(il2cpp_type_get_object)
        LOAD(il2cpp_runtime_invoke) LOAD(il2cpp_object_unbox) LOAD(il2cpp_object_get_class)
        LOAD(il2cpp_object_get_virtual_method) LOAD(il2cpp_array_new) LOAD(il2cpp_thread_attach)
        LOAD(il2cpp_thread_detach) LOAD(il2cpp_gchandle_new) LOAD(il2cpp_gchandle_free)
        LOAD(il2cpp_gchandle_get_target) LOAD(il2cpp_string_length) LOAD(il2cpp_string_chars)
        TRYLOAD(il2cpp_string_new) TRYLOAD(il2cpp_image_get_class_count) TRYLOAD(il2cpp_image_get_class)
        TRYLOAD(il2cpp_class_get_name) TRYLOAD(il2cpp_class_get_namespace) TRYLOAD(il2cpp_class_get_methods)
        TRYLOAD(il2cpp_method_get_name) TRYLOAD(il2cpp_method_get_param_count) TRYLOAD(il2cpp_method_get_param)
        TRYLOAD(il2cpp_method_get_return_type) TRYLOAD(il2cpp_type_get_name)
        TRYLOAD(il2cpp_class_get_field_from_name) TRYLOAD(il2cpp_field_static_get_value)
        TRYLOAD(il2cpp_class_get_fields) TRYLOAD(il2cpp_field_get_name)
        TRYLOAD(il2cpp_field_get_type) TRYLOAD(il2cpp_field_get_value)
#undef TRYLOAD
#undef LOAD
    }

    Obj Class(const char* ns, const char* name) {
        size_t count = 0;
        Obj domain = il2cpp_domain_get();
        if (!domain) return nullptr;
        auto as = il2cpp_domain_get_assemblies(domain, &count);
        if (count > 4096) return nullptr;
        for (size_t i = 0; i < count; i++) {
            if (auto c = il2cpp_class_from_name(il2cpp_assembly_get_image(as[i]), ns, name)) return c;
        }
        return nullptr;
    }

    Method Get(Obj c, const char* n, int count) {
        if (!c) throw std::runtime_error(std::string("Class unavailable for ") + n);
        auto m = il2cpp_class_get_method_from_name(c, n, count);
        if (!m) throw std::runtime_error(std::string("Method unavailable: ") + n);
        return m;
    }

    Method TryGet(Obj c, const char* n, int count) {
        return c ? il2cpp_class_get_method_from_name(c, n, count) : nullptr;
    }

    Method TryGetWithParam0(Obj c, const char* n, uint32_t count, const char* p0Type) {
        if (!c || !il2cpp_class_get_methods || !il2cpp_method_get_name ||
            !il2cpp_method_get_param_count || !il2cpp_method_get_param || !il2cpp_type_get_name) {
            return nullptr;
        }
        void* iter = nullptr;
        while (Method meth = il2cpp_class_get_methods(c, &iter)) {
            const char* mn = il2cpp_method_get_name(meth);
            if (!mn || std::string(mn) != n) continue;
            if (il2cpp_method_get_param_count(meth) != count) continue;
            if (count > 0 && p0Type) {
                Obj pt = il2cpp_method_get_param(meth, 0);
                const char* tn = pt ? il2cpp_type_get_name(pt) : nullptr;
                if (!tn || std::string(tn) != p0Type) continue;
            }
            return meth;
        }
        return nullptr;
    }

    Obj Call(Method m, Obj o = nullptr, void** args = nullptr) {
        Obj ex = nullptr;
        auto result = il2cpp_runtime_invoke(m, o, args, &ex);
        if (ex) {
            std::string detail = "Unity managed invocation failed";
            try {
                auto cls = Class("System", "Exception");
                auto toString = il2cpp_class_get_method_from_name(cls, "ToString", 0);
                Obj nested = nullptr;
                auto text = il2cpp_runtime_invoke(toString, ex, nullptr, &nested);
                if (text && !nested) detail += ": " + String(text);
            } catch (...) {}
            throw std::runtime_error(detail);
        }
        return result;
    }

    template <class T>
    T Value(Method m, Obj o = nullptr, void** args = nullptr) {
        auto box = Call(m, o, args);
        if (!box) throw std::runtime_error("Null boxed result");
        return *static_cast<T*>(il2cpp_object_unbox(box));
    }

    Obj CallVirtual(Method ifaceMethod, Obj o, void** args = nullptr) {
        if (!ifaceMethod || !o) return nullptr;
        Method actual = il2cpp_object_get_virtual_method(o, ifaceMethod);
        return Call(actual ? actual : ifaceMethod, o, args);
    }

    template <class T>
    T ValueVirtual(Method ifaceMethod, Obj o, void** args = nullptr) {
        auto box = CallVirtual(ifaceMethod, o, args);
        if (!box) throw std::runtime_error("Null boxed virtual result");
        return *static_cast<T*>(il2cpp_object_unbox(box));
    }

    std::string String(Obj s) {
        if (!s) return {};
        int n = il2cpp_string_length(s);
        if (n < 0 || n > 32768) return {};
        auto chars = il2cpp_string_chars(s);
        int bytes = WideCharToMultiByte(CP_UTF8, 0, chars, n, nullptr, 0, nullptr, nullptr);
        std::string out(bytes, 0);
        WideCharToMultiByte(CP_UTF8, 0, chars, n, out.data(), bytes, nullptr, nullptr);
        for (char& c : out) if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        return out;
    }
} api;

void Log(const std::string& s) {
    std::lock_guard<std::recursive_mutex> guard(outputMutex);
    std::ofstream f(home / L"runtime.log", std::ios::app);
    f << GetTickCount64() << " " << s << std::endl;
}

void WriteFile(const wchar_t* name, const std::string& text) {
    std::lock_guard<std::recursive_mutex> guard(outputMutex);
    auto path = home / name;
    auto tmp = path;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        f << text;
        if (!f) { Log("Cannot write runtime state"); return; }
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) Log("Cannot publish runtime state");
}

void Progress(int stage, const std::string& text) {
    bootstrapStage = stage;
    bootstrapProgress = GetTickCount64();
    Log("Init stage " + std::to_string(stage) + ": " + text);
    WriteFile(L"status.ini", "state=initializing\nmessage=" + text + "\nstage=" + std::to_string(stage) +
                             "\npid=" + std::to_string(GetCurrentProcessId()) + "\n");
}

DWORD WINAPI WatchBootstrap(void*) {
    while (!bootstrapDone.load()) {
        Sleep(1000);
        if (bootstrapDone.load()) break;
        if (GetTickCount64() - bootstrapProgress.load() > 30000) {
            int stage = bootstrapStage.load();
            Log("Initialization stalled at stage " + std::to_string(stage));
            WriteFile(L"status.ini", "state=error\nmessage=模組初始化超過 30 秒，階段 " + std::to_string(stage) +
                                     "\nstage=" + std::to_string(stage) + "\npid=" + std::to_string(GetCurrentProcessId()) + "\n");
            break;
        }
    }
    return 0;
}

struct Methods {
    Method alive, id, name, active, transform, gameObject, scene, find;
    Method parent, childCount, child;
    Method position, setPosition, rotation, setRotation;
    Method localPos, setLocalPos, localRot, setLocalRot, localScale, setLocalScale;
    Method up, right, forward, human, bone;
    Method frame, unscaledDelta;
    // Optional methods
    Method getCompsInChildren = nullptr;
    Method smrSharedMesh = nullptr, smrBones = nullptr, smrSetUpdateOffscreen = nullptr, meshBindposes = nullptr, meshVertCount = nullptr;
    Method cameraMain = nullptr, camCullingMask = nullptr, camTargetTex = nullptr, camDepth = nullptr;
    Method canvasEnabled = nullptr, canvasSetEnabled = nullptr;
    Method resFindAll = nullptr, objInstantiate = nullptr, objDestroy = nullptr, objDontDestroy = nullptr;
    Method goSetActive = nullptr, goActiveInHierarchy = nullptr, goTransform = nullptr, goGetComponent = nullptr, goGetComponents = nullptr;
    Method goGetLayer = nullptr, goSetLayer = nullptr, tfSetParent = nullptr, animSetCullingMode = nullptr;
    Method rendererSetEnabled = nullptr, rendererGetEnabled = nullptr, rendererSharedMat = nullptr, behSetEnabled = nullptr;
    Method renForceOffGet = nullptr, renForceOffSet = nullptr, renLayerMaskGet = nullptr, renLayerMaskSet = nullptr;
    Method renIsVisible = nullptr, renBounds = nullptr;
    Method matShader = nullptr, matHasProp = nullptr, matGetFloat = nullptr, matGetKeywords = nullptr;
    // Optional: Unity Addressables on-demand prefab loading
    Method ieGetEnumerator = nullptr, itMoveNext = nullptr, itCurrent = nullptr;
    Method colCount = nullptr, colCopyTo = nullptr, listGetItem = nullptr;
    Method addrLocators = nullptr, addrResMgr = nullptr;
    Method locGetKeys = nullptr, locLocate = nullptr;
    Method resProvide = nullptr;
    Method opIsDone = nullptr, opResult = nullptr, opIsValid = nullptr;
    Obj animatorType = nullptr, smrType = nullptr, canvasType = nullptr, cameraType = nullptr, goType = nullptr, compType = nullptr;
    Obj sysObjectClass = nullptr, sysStringClass = nullptr;

    void Init() {
        auto object = api.Class("UnityEngine", "Object");
        auto comp = api.Class("UnityEngine", "Component");
        auto go = api.Class("UnityEngine", "GameObject");
        auto tf = api.Class("UnityEngine", "Transform");
        auto anim = api.Class("UnityEngine", "Animator");
        auto beh = api.Class("UnityEngine", "Behaviour");
        auto timeCls = api.Class("UnityEngine", "Time");

        alive = api.Get(object, "op_Implicit", 1);
        id = api.Get(object, "GetInstanceID", 0);
        name = api.Get(object, "get_name", 0);
        active = api.Get(beh, "get_isActiveAndEnabled", 0);
        transform = api.Get(comp, "get_transform", 0);
        gameObject = api.Get(comp, "get_gameObject", 0);
        scene = api.Get(go, "get_scene", 0);
        find = api.Get(object, "FindObjectsOfType", 1);

        parent = api.Get(tf, "get_parent", 0);
        childCount = api.Get(tf, "get_childCount", 0);
        child = api.Get(tf, "GetChild", 1);
        position = api.Get(tf, "get_position", 0);
        setPosition = api.Get(tf, "set_position", 1);
        rotation = api.Get(tf, "get_rotation", 0);
        setRotation = api.Get(tf, "set_rotation", 1);
        localPos = api.Get(tf, "get_localPosition", 0);
        setLocalPos = api.Get(tf, "set_localPosition", 1);
        localRot = api.Get(tf, "get_localRotation", 0);
        setLocalRot = api.Get(tf, "set_localRotation", 1);
        localScale = api.TryGet(tf, "get_localScale", 0);
        setLocalScale = api.TryGet(tf, "set_localScale", 1);
        up = api.Get(tf, "get_up", 0);
        right = api.Get(tf, "get_right", 0);
        forward = api.Get(tf, "get_forward", 0);

        human = api.Get(anim, "get_isHuman", 0);
        bone = api.Get(anim, "GetBoneTransform", 1);
        frame = api.Get(timeCls, "get_frameCount", 0);
        unscaledDelta = api.TryGet(timeCls, "get_unscaledDeltaTime", 0);
        animatorType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(anim));

        // Optional: SkinnedMeshRenderer & bindposes
        getCompsInChildren = api.TryGet(comp, "GetComponentsInChildren", 2);
        if (auto smr = api.Class("UnityEngine", "SkinnedMeshRenderer")) {
            smrType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(smr));
            smrSharedMesh = api.TryGet(smr, "get_sharedMesh", 0);
            smrBones = api.TryGet(smr, "get_bones", 0);
            smrSetUpdateOffscreen = api.TryGet(smr, "set_updateWhenOffscreen", 1);
        }
        if (auto mesh = api.Class("UnityEngine", "Mesh")) {
            meshBindposes = api.TryGet(mesh, "get_bindposes", 0);
            meshVertCount = api.TryGet(mesh, "get_vertexCount", 0);
        }
        if (auto cam = api.Class("UnityEngine", "Camera")) {
            cameraMain = api.TryGet(cam, "get_main", 0);
            camCullingMask = api.TryGet(cam, "get_cullingMask", 0);
            camTargetTex = api.TryGet(cam, "get_targetTexture", 0);
            camDepth = api.TryGet(cam, "get_depth", 0);
            cameraType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(cam));
        }
        if (auto canvas = api.Class("UnityEngine", "Canvas")) {
            canvasType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(canvas));
            canvasEnabled = api.TryGet(beh, "get_enabled", 0);
            canvasSetEnabled = api.TryGet(beh, "set_enabled", 1);
        }
        if (auto res = api.Class("UnityEngine", "Resources")) {
            resFindAll = api.TryGet(res, "FindObjectsOfTypeAll", 1);
        }
        objInstantiate = api.TryGet(object, "Instantiate", 1);
        objDestroy = api.TryGet(object, "Destroy", 1);
        objDontDestroy = api.TryGet(object, "DontDestroyOnLoad", 1);
        goSetActive = api.TryGet(go, "SetActive", 1);
        goActiveInHierarchy = api.TryGet(go, "get_activeInHierarchy", 0);
        goTransform = api.TryGet(go, "get_transform", 0);
        goGetComponent = api.TryGet(go, "GetComponent", 1);
        goGetComponents = api.TryGet(go, "GetComponents", 1);
        goGetLayer = api.TryGet(go, "get_layer", 0);
        goSetLayer = api.TryGet(go, "set_layer", 1);
        tfSetParent = api.TryGet(tf, "SetParent", 2);
        animSetCullingMode = api.TryGet(anim, "set_cullingMode", 1);
        behSetEnabled = api.TryGet(beh, "set_enabled", 1);
        if (auto ren = api.Class("UnityEngine", "Renderer")) {
            rendererSetEnabled = api.TryGet(ren, "set_enabled", 1);
            rendererGetEnabled = api.TryGet(ren, "get_enabled", 0);
            rendererSharedMat = api.TryGet(ren, "get_sharedMaterial", 0);
            renForceOffGet = api.TryGet(ren, "get_forceRenderingOff", 0);
            renForceOffSet = api.TryGet(ren, "set_forceRenderingOff", 1);
            renLayerMaskGet = api.TryGet(ren, "get_renderingLayerMask", 0);
            renLayerMaskSet = api.TryGet(ren, "set_renderingLayerMask", 1);
            renIsVisible = api.TryGet(ren, "get_isVisible", 0);
            renBounds = api.TryGet(ren, "get_bounds", 0);
        }
        if (auto mat = api.Class("UnityEngine", "Material")) {
            matShader = api.TryGet(mat, "get_shader", 0);
            matHasProp = api.TryGetWithParam0(mat, "HasProperty", 1, "System.String");
            matGetFloat = api.TryGetWithParam0(mat, "GetFloat", 1, "System.String");
            matGetKeywords = api.TryGet(mat, "get_shaderKeywords", 0);
        }
        goType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(go));
        compType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(comp));

        // Optional: Unity Addressables & ResourceManager (unobfuscated!)
        sysObjectClass = api.Class("System", "Object");
        sysStringClass = api.Class("System", "String");
        if (auto ie = api.Class("System.Collections", "IEnumerable")) ieGetEnumerator = api.TryGet(ie, "GetEnumerator", 0);
        if (auto it = api.Class("System.Collections", "IEnumerator")) {
            itMoveNext = api.TryGet(it, "MoveNext", 0);
            itCurrent = api.TryGet(it, "get_Current", 0);
        }
        if (auto col = api.Class("System.Collections", "ICollection")) {
            colCount = api.TryGet(col, "get_Count", 0);
            colCopyTo = api.TryGet(col, "CopyTo", 2);
        }
        if (auto lst = api.Class("System.Collections", "IList")) {
            listGetItem = api.TryGet(lst, "get_Item", 1);
        }
        if (auto addr = api.Class("UnityEngine.AddressableAssets", "Addressables")) {
            addrLocators = api.TryGet(addr, "get_ResourceLocators", 0);
            addrResMgr = api.TryGet(addr, "get_ResourceManager", 0);
        }
        if (auto iloc = api.Class("UnityEngine.AddressableAssets.ResourceLocators", "IResourceLocator")) {
            locGetKeys = api.TryGet(iloc, "get_Keys", 0);
            locLocate = api.TryGet(iloc, "Locate", 3);
        }
        if (auto rm = api.Class("UnityEngine.ResourceManagement", "ResourceManager")) {
            resProvide = api.TryGet(rm, "ProvideResource", 3);
        }
        if (auto aoh = api.Class("UnityEngine.ResourceManagement.AsyncOperations", "AsyncOperationHandle")) {
            opIsDone = api.TryGet(aoh, "get_IsDone", 0);
            opResult = api.TryGet(aoh, "get_Result", 0);
            opIsValid = api.TryGet(aoh, "IsValid", 0);
        }
    }
} m;

bool Alive(Obj o) {
    if (!o) return false;
    void* args[]{o};
    return api.Value<bool>(m.alive, nullptr, args);
}

struct Handle {
    uint32_t h = 0;
    Handle() = default;
    explicit Handle(Obj o) { if (o) h = api.il2cpp_gchandle_new(o, false); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& o) noexcept : h(o.h) { o.h = 0; }
    Handle& operator=(Handle&& o) noexcept {
        if (h && !shuttingDown) api.il2cpp_gchandle_free(h);
        h = o.h; o.h = 0;
        return *this;
    }
    ~Handle() { if (h && !shuttingDown) api.il2cpp_gchandle_free(h); }
    Obj Get() const { return h ? api.il2cpp_gchandle_get_target(h) : nullptr; }
};

struct Actor {
    int id = 0;
    Handle animator;
    std::string name, path;
    bool hasSkinnedMesh = false;
    bool isSpawned = false;
};

struct BoneNode {
    std::string key;       // "@root" or relative path from animator root
    std::string name;      // "@root" or transform name
    std::string group;
    Handle transform;
    Vec basePos{}, lastPos{};
    Quat baseRot{}, lastRot{};
    Vec baseScale{1, 1, 1}, lastScale{1, 1, 1};
    bool wrotePos = false, wroteRot = false, wroteScale = false;
};

struct HiddenCanvas {
    Handle canvas;
    bool prevEnabled = true;
};

// Runtime state (accessed on Unity main thread; synced to uiSnapshot under uiMutex)
std::vector<Actor> actors;
int selectedActorId = 0;
std::string selectedActorName;

std::vector<BoneNode> scannedBones;
std::unordered_map<std::string, size_t> boneByPath;
std::unordered_map<std::string, size_t> boneByNameLower;
GflBones::Settings boneSettings;

std::vector<GflAnim::Clip> clips;
std::string selectedMotion = "builtin:raise_both";
bool playing = false;
bool paused = false;
bool loopEnabled = true;
float playbackSpeed = 1.0f;
float playbackTime = 0.f;
float playbackDuration = 0.f;
float rangeStart = 0.f;
float rangeEnd = 0.f;
bool rangeLoop = false;

GflPresets::Library presetLib;
std::string selectedPairId;
int activeSlot = -1;

// External Models (DollMI / 3DMigoto)
GflExternalModels::ScanResult extScan;
std::string extStatus = "尚未掃描 Mods 資料夾";

// Character Spawn & Whitelist
GflRoster::Whitelist rosterWhitelist;
std::map<std::string, Handle> spawnTemplates; // canonicalId -> template GameObject
struct AddressableEntry {
    Handle location;
    std::string primaryKey;
    int score = 0;
};
std::map<std::string, AddressableEntry> addressableLocations; // canonicalId -> best IResourceLocation
std::set<std::string> tableModelIds; // Exact character model IDs from ModelConfigData.bytes
struct GameResApi {
    bool discovered = false;
    Obj resSysClass = nullptr;
    Method resSysGetInst = nullptr;
    Obj resSysInstField = nullptr;
    std::vector<std::pair<std::string, Method>> syncLoaders;  // (name, Method(string)->Obj)
    std::vector<std::pair<std::string, Method>> keyHashers;   // (name, Method(string)->string)
    bool isStatic = false;
} gameResApi;
bool addressablesScanned = false;
bool hasConnected = false;
struct PendingAddressableLoad {
    bool active = false;
    Handle boxedHandle;
    std::string canonicalId;
    bool selectAsTarget = true;
    ULONGLONG startedAt = 0;
} pendingAddrLoad;
std::vector<Handle> loadedAddrOps; // Keep completed handles pinned so bundles stay loaded

std::string spawnSelected;
Handle spawnedGo, spawnedAnim;
std::string spawnedIdentity;
int spawnCheckCountdown = 0;
std::string spawnStatus = "尚未生成角色";
std::string importTargetId;

// Freecam state
GflFreeCamera::View freeCamView;
GflFreeCamera::RawInputGate freeCamInput;
Handle freeCamCamera, freeCamTransform;
Vec freeCamSavedPos{}, freeCamWrittenPos{};
Quat freeCamSavedRot{}, freeCamWrittenRot{};
bool freeCamEnabled = false, freeCamWrote = false, freeCamHideUi = false;
int freeCamHotkey = 'X';
bool prevFreeCamKey = false, prevEscKey = false;
std::array<bool, 9> prevNumpadKeys{};
std::vector<HiddenCanvas> hiddenCanvases;
std::string freeCamStatus = "自由相機已關閉";

std::atomic_bool importInProgress{false};
std::string statusMessage = "就緒：請按 Num0 開啟面板並掃描角色";
int lastFrame = -1;
ULONGLONG lastStatusWrite = 0;
bool faulted = false;

// UI bridge state
GflPanel::Snapshot uiSnapshot;
std::deque<GflPanel::Command> pendingCommands;

fs::path DataDir() { return home / L"data"; }
fs::path ClipsDir() { return DataDir() / L"clips"; }
fs::path PresetsFile() { return DataDir() / L"presets.json"; }
fs::path WhitelistFile() { return DataDir() / L"whitelist.json"; }
fs::path ModsDir() { return home / L"Mods"; }

std::string PathOf(Obj t) {
    std::string result;
    for (int i = 0; t && i < 48; i++) {
        auto n = api.String(api.Call(m.name, t));
        result = n + (result.empty() ? "" : "/" + result);
        t = api.Call(m.parent, t);
    }
    return result;
}

std::string Normalize(std::string_view s) {
    std::string r;
    r.reserve(s.size());
    for (unsigned char c : s) if (std::isalnum(c)) r += char(std::tolower(c));
    return r;
}

bool GameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

void SavePresetsToDisk() {
    try {
        fs::create_directories(DataDir());
        std::ofstream out(PresetsFile(), std::ios::binary);
        out << presetLib.Encode().dump(2);
    } catch (const std::exception& ex) {
        Log(std::string("SavePresets failed: ") + ex.what());
    }
}

void LoadClipsAndPresets() {
    try {
        fs::create_directories(ClipsDir());
        clips.clear();
        for (const auto& entry : fs::directory_iterator(ClipsDir())) {
            if (!entry.is_regular_file() || entry.path().extension() != L".json") continue;
            try {
                std::ifstream in(entry.path(), std::ios::binary);
                nlohmann::json j;
                in >> j;
                GflAnim::Clip c;
                if (c.Read(j)) clips.push_back(std::move(c));
            } catch (...) {}
        }
        if (fs::is_regular_file(PresetsFile())) {
            std::ifstream in(PresetsFile(), std::ios::binary);
            nlohmann::json j;
            in >> j;
            presetLib.Read(j);
        }
        if (fs::is_regular_file(WhitelistFile())) {
            std::ifstream in(WhitelistFile(), std::ios::binary);
            nlohmann::json j;
            in >> j;
            rosterWhitelist.Read(j);
        }
        extScan = GflExternalModels::ScanModsFolder(ModsDir());
        extStatus = "已掃描 " + std::to_string(extScan.mods.size()) + " 個外部模型";
        Log("Loaded " + std::to_string(clips.size()) + " clips, " + std::to_string(presetLib.pairs.size()) +
            " pairs, " + std::to_string(extScan.mods.size()) + " external mods");
    } catch (const std::exception& ex) {
        Log(std::string("LoadClipsAndPresets: ") + ex.what());
    }
}

const GflAnim::Clip* FindClip(const std::string& motionKey) {
    std::string id = motionKey.starts_with("clip:") ? motionKey.substr(5) : motionKey;
    for (const auto& c : clips) if (c.id == id) return &c;
    return nullptr;
}

void ReleaseBoneWrites() {
    for (auto& b : scannedBones) {
        Obj tf = b.transform.Get();
        if (!Alive(tf)) continue;
        if (b.wrotePos) {
            Vec cur = api.Value<Vec>(m.localPos, tf);
            if (Finite(cur) && SameVec(cur, b.lastPos)) {
                void* args[]{&b.basePos};
                api.Call(m.setLocalPos, tf, args);
            }
            b.wrotePos = false;
        }
        if (b.wroteRot) {
            Quat cur = api.Value<Quat>(m.localRot, tf);
            if (Valid(cur) && Same(cur, b.lastRot)) {
                void* args[]{&b.baseRot};
                api.Call(m.setLocalRot, tf, args);
            }
            b.wroteRot = false;
        }
        if (b.wroteScale && m.localScale && m.setLocalScale) {
            Vec cur = api.Value<Vec>(m.localScale, tf);
            if (Finite(cur) && SameVec(cur, b.lastScale)) {
                void* args[]{&b.baseScale};
                api.Call(m.setLocalScale, tf, args);
            }
            b.wroteScale = false;
        }
    }
}

Obj FindSelectedAnimator() {
    for (const auto& a : actors) {
        if (a.id == selectedActorId) {
            Obj obj = a.animator.Get();
            if (Alive(obj) && api.Value<bool>(m.active, obj)) return obj;
        }
    }
    return nullptr;
}

void GatherTransforms(Obj t, const std::string& relPath, std::vector<std::pair<Obj, std::string>>& out, int depth = 0) {
    if (!t || depth > 64 || out.size() >= 4096) return;
    out.push_back({t, relPath});
    int n = api.Value<int>(m.childCount, t);
    if (n < 0 || n > 4096) return;
    for (int i = 0; i < n; i++) {
        void* args[]{&i};
        Obj child = api.Call(m.child, t, args);
        if (!Alive(child)) continue;
        std::string cname = api.String(api.Call(m.name, child));
        std::string childPath = relPath.empty() ? cname : (relPath + "/" + cname);
        GatherTransforms(child, childPath, out, depth + 1);
    }
}

void ScanBonesForSelected() {
    ReleaseBoneWrites();
    scannedBones.clear();
    boneByPath.clear();
    boneByNameLower.clear();

    Obj anim = FindSelectedAnimator();
    if (!anim) {
        statusMessage = "找不到目標角色，請先重新掃描角色";
        return;
    }

    Obj root = api.Call(m.transform, anim);
    std::vector<std::pair<Obj, std::string>> nodes;
    GatherTransforms(root, "", nodes);

    std::ostringstream dump;
    for (size_t i = 0; i < nodes.size(); ++i) {
        Obj tf = nodes[i].first;
        const std::string& relPath = nodes[i].second;
        bool isRoot = (i == 0);
        std::string name = isRoot ? "@root" : api.String(api.Call(m.name, tf));
        std::string key = isRoot ? "@root" : relPath;

        BoneNode node;
        node.key = key;
        node.name = name;
        node.group = GflBones::Group(name);
        node.transform = Handle(tf);
        node.basePos = node.lastPos = api.Value<Vec>(m.localPos, tf);
        node.baseRot = node.lastRot = api.Value<Quat>(m.localRot, tf);
        if (m.localScale) node.baseScale = node.lastScale = api.Value<Vec>(m.localScale, tf);

        size_t idx = scannedBones.size();
        boneByPath[key] = idx;
        if (!isRoot) {
            std::string low = Normalize(name);
            if (!boneByNameLower.contains(low)) boneByNameLower[low] = idx;
        }
        scannedBones.push_back(std::move(node));
        dump << PathOf(tf) << '\n';
    }

    // Sort display order by group for UI (keep internal lookup maps updated!)
    std::vector<size_t> order(scannedBones.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [](size_t a, size_t b) {
        return GflBones::GroupOrder(scannedBones[a].group) < GflBones::GroupOrder(scannedBones[b].group);
    });
    std::vector<BoneNode> sorted;
    sorted.reserve(scannedBones.size());
    for (size_t idx : order) sorted.push_back(std::move(scannedBones[idx]));
    scannedBones = std::move(sorted);

    boneByPath.clear();
    boneByNameLower.clear();
    for (size_t i = 0; i < scannedBones.size(); ++i) {
        boneByPath[scannedBones[i].key] = i;
        if (scannedBones[i].key != "@root") {
            std::string low = Normalize(scannedBones[i].name);
            if (!boneByNameLower.contains(low)) boneByNameLower[low] = i;
        }
    }

    WriteFile(L"bones.txt", dump.str());
    statusMessage = "已掃描 " + std::to_string(scannedBones.size()) + " 個骨架節點";
    Log("Scanned " + std::to_string(scannedBones.size()) + " bones for " + selectedActorName);
}

void ScanActors() {
    ReleaseBoneWrites();
    scannedBones.clear();
    actors.clear();

    void* args[]{m.animatorType};
    Obj arr = api.Call(m.find, nullptr, args);
    std::ostringstream rows;
    if (arr) {
        auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
        if (n > 10000) n = 10000;
        auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
        for (size_t i = 0; i < n; i++) {
            Obj a = ptr[i];
            if (!Alive(a) || !api.Value<bool>(m.active, a)) continue;
            bool hasSmr = false;
            if (m.getCompsInChildren && m.smrType) {
                try {
                    bool includeInactive = false;
                    void* smrArgs[]{m.smrType, &includeInactive};
                    Obj smrArr = api.Call(m.getCompsInChildren, a, smrArgs);
                    if (smrArr) {
                        auto smrCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(smrArr) + 24);
                        hasSmr = (smrCount > 0 && smrCount < 4096);
                    }
                } catch (...) {}
            }
            if (m.getCompsInChildren && m.smrType && !hasSmr) continue;
            int aid = api.Value<int>(m.id, a);
            std::string aname = api.String(api.Call(m.name, a));
            std::string apath = PathOf(api.Call(m.transform, a));
            // Filter out UI / camera / effect animators; keep only 3D character models.
            if (apath.find("UICanvasRoot") != std::string::npos ||
                apath.find("/Canvas/") != std::string::npos ||
                apath.find("CameraAnim") != std::string::npos ||
                aname.starts_with("Btn_") ||
                aname.find("Visual_Mesh") != std::string::npos) continue;
            actors.push_back({aid, Handle(a), aname, apath, hasSmr, false});
            rosterWhitelist.RegisterDiscovered(aname);
        }
    }

    // Preserve currently spawned character in the actors list if still alive
    Obj spAnim = spawnedAnim.Get();
    if (Alive(spAnim) && api.Value<bool>(m.active, spAnim)) {
        int spId = api.Value<int>(m.id, spAnim);
        bool exists = false;
        for (const auto& a : actors) if (a.id == spId) { exists = true; break; }
        if (!exists) {
            std::string spName = api.String(api.Call(m.name, spAnim));
            std::string spPath = PathOf(api.Call(m.transform, spAnim));
            actors.push_back({spId, Handle(spAnim), spName, spPath, true, true});
        }
    }

    for (const auto& a : actors) {
        rows << a.id << '\t' << a.name << '\t' << a.path << '\n';
    }
    WriteFile(L"actors.tsv", rows.str());

    bool foundSelected = false;
    for (const auto& a : actors) {
        if (a.id == selectedActorId) { foundSelected = true; selectedActorName = a.name; break; }
    }
    if (!foundSelected) {
        if (!actors.empty()) {
            selectedActorId = actors[0].id;
            selectedActorName = actors[0].name;
        } else {
            selectedActorId = 0;
            selectedActorName.clear();
        }
    }

    statusMessage = actors.empty()
        ? "未偵測到人物模型，請進入整備室／休息室後重掃"
        : ("已掃描到 " + std::to_string(actors.size()) + " 個人物模型");
    Log(statusMessage);

    if (selectedActorId != 0) ScanBonesForSelected();
}

// Export live GFL2 skeleton reference JSON for GFL2.AnimationImport.exe
bool ExportSkeletonReference(const fs::path& outPath) {
    Obj anim = FindSelectedAnimator();
    if (!anim) return false;
    Obj root = api.Call(m.transform, anim);
    Vec rootPos = api.Value<Vec>(m.position, root);
    Quat rootRot = api.Value<Quat>(m.rotation, root);

    std::vector<std::pair<Obj, std::string>> nodes;
    GatherTransforms(root, "", nodes);

    std::unordered_map<Obj, std::string> objToPath;
    nlohmann::json boneArr = nlohmann::json::array();
    for (size_t i = 1; i < nodes.size(); ++i) {
        Obj tf = nodes[i].first;
        const std::string& path = nodes[i].second;
        objToPath[tf] = path;
        std::string name = api.String(api.Call(m.name, tf));
        auto slash = path.rfind('/');
        std::string parentPath = (slash == std::string::npos) ? "" : path.substr(0, slash);
        Vec wp = api.Value<Vec>(m.position, tf);
        Quat wr = api.Value<Quat>(m.rotation, tf);
        boneArr.push_back({
            {"name", name},
            {"path", path},
            {"parent_path", parentPath},
            {"world_pos", {wp.x, wp.y, wp.z}},
            {"world_rot", {wr.x, wr.y, wr.z, wr.w}}
        });
    }

    nlohmann::json bindposes = nlohmann::json::object();
    if (m.getCompsInChildren && m.smrType && m.smrSharedMesh && m.smrBones && m.meshBindposes) {
        try {
            bool includeInactive = false;
            void* smrArgs[]{m.smrType, &includeInactive};
            Obj smrArr = api.Call(m.getCompsInChildren, anim, smrArgs);
            if (smrArr) {
                auto smrCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(smrArr) + 24);
                auto smrs = reinterpret_cast<Obj*>(static_cast<char*>(smrArr) + 32);
                for (size_t s = 0; s < std::min<size_t>(smrCount, 32); ++s) {
                    Obj smr = smrs[s];
                    if (!Alive(smr)) continue;
                    Obj mesh = api.Call(m.smrSharedMesh, smr);
                    Obj bonesArr = api.Call(m.smrBones, smr);
                    if (!Alive(mesh) || !bonesArr) continue;
                    Obj bpArr = api.Call(m.meshBindposes, mesh);
                    if (!bpArr) continue;
                    auto bCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(bonesArr) + 24);
                    auto bpCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(bpArr) + 24);
                    auto bPtr = reinterpret_cast<Obj*>(static_cast<char*>(bonesArr) + 32);
                    auto bpPtr = reinterpret_cast<Mat4*>(static_cast<char*>(bpArr) + 32);
                    size_t count = std::min<size_t>({bCount, bpCount, 512});
                    for (size_t k = 0; k < count; ++k) {
                        auto it = objToPath.find(bPtr[k]);
                        if (it == objToPath.end() || bindposes.contains(it->second)) continue;
                        nlohmann::json mat = nlohmann::json::array();
                        for (int idx = 0; idx < 16; ++idx) mat.push_back(bpPtr[k].m[idx]);
                        bindposes[it->second] = std::move(mat);
                    }
                }
            }
        } catch (...) {}
    }

    nlohmann::json ref{
        {"format", "gfl2-skeleton-reference"},
        {"version", 1},
        {"character", selectedActorName},
        {"root_world_pos", {rootPos.x, rootPos.y, rootPos.z}},
        {"root_world_rot", {rootRot.x, rootRot.y, rootRot.z, rootRot.w}},
        {"bones", std::move(boneArr)},
        {"bindposes", std::move(bindposes)}
    };
    fs::create_directories(outPath.parent_path());
    std::ofstream out(outPath, std::ios::binary);
    out << ref.dump();
    return bool(out);
}

void StartAsyncVmdFbxImport(const std::string& sourceUtf8) {
    if (importInProgress.exchange(true)) return;
    fs::path refPath = DataDir() / L"skeleton_ref.json";
    if (!ExportSkeletonReference(refPath)) {
        importInProgress = false;
        statusMessage = "無法匯出角色骨架，請先掃描並選擇角色";
        return;
    }

    statusMessage = "正在轉換 VMD / FBX 動畫…";
    std::thread([sourceUtf8, refPath]() {
        try {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, sourceUtf8.c_str(), int(sourceUtf8.size()), nullptr, 0);
            std::wstring srcW(wlen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, sourceUtf8.c_str(), int(sourceUtf8.size()), srcW.data(), wlen);
            fs::path srcPath(srcW);
            std::string clipId = "clip_" + std::to_string(GetTickCount64());
            fs::path outPath = ClipsDir() / (std::wstring(clipId.begin(), clipId.end()) + L".json");
            fs::path exePath = home / L"GFL2.AnimationImport.exe";

            std::wstring cmd = L"\"" + exePath.wstring() + L"\" --source \"" + srcPath.wstring() +
                               L"\" --reference \"" + refPath.wstring() + L"\" --output \"" + outPath.wstring() +
                               L"\" --id \"" + std::wstring(clipId.begin(), clipId.end()) + L"\"";

            STARTUPINFOW si{sizeof(si)};
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, home.c_str(), &si, &pi)) {
                throw std::runtime_error("無法啟動 GFL2.AnimationImport.exe");
            }
            WaitForSingleObject(pi.hProcess, 120000);
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            if (code != 0) throw std::runtime_error("VMD/FBX 轉換失敗 (exit " + std::to_string(code) + ")");

            std::lock_guard<std::mutex> lock(uiMutex);
            auto outUtf8 = outPath.u8string();
            pendingCommands.push_back({GflPanel::Action::ImportAnimJson, 1, 0.f, std::string(outUtf8.begin(), outUtf8.end())});
        } catch (const std::exception& ex) {
            Log(std::string("Import error: ") + ex.what());
            std::lock_guard<std::mutex> lock(uiMutex);
            uiSnapshot.status = ex.what();
        }
        importInProgress = false;
    }).detach();
}

void RestoreFreecamUi() {
    if (!m.canvasSetEnabled) { hiddenCanvases.clear(); return; }
    for (auto& hc : hiddenCanvases) {
        Obj c = hc.canvas.Get();
        if (Alive(c)) {
            bool en = hc.prevEnabled;
            void* args[]{&en};
            api.Call(m.canvasSetEnabled, c, args);
        }
    }
    hiddenCanvases.clear();
}

void PumpFreecamUi() {
    if (!freeCamHideUi) {
        if (!hiddenCanvases.empty()) RestoreFreecamUi();
        return;
    }
    if (!m.canvasType || !m.canvasEnabled || !m.canvasSetEnabled) return;
    void* args[]{m.canvasType};
    Obj arr = api.Call(m.find, nullptr, args);
    if (!arr) return;
    auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
    auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
    for (size_t i = 0; i < std::min<size_t>(n, 512); ++i) {
        Obj c = ptr[i];
        if (!Alive(c)) continue;
        bool already = false;
        for (const auto& hc : hiddenCanvases) if (hc.canvas.Get() == c) { already = true; break; }
        if (!already) {
            bool en = api.Value<bool>(m.canvasEnabled, c);
            hiddenCanvases.push_back({Handle(c), en});
        }
        bool off = false;
        void* setArgs[]{&off};
        api.Call(m.canvasSetEnabled, c, setArgs);
    }
}

void StopFreeCamera(const std::string& reason = "自由相機已關閉") {
    RestoreFreecamUi();
    Obj tf = freeCamTransform.Get();
    if (freeCamEnabled && Alive(tf)) {
        void* pArgs[]{&freeCamSavedPos};
        void* rArgs[]{&freeCamSavedRot};
        api.Call(m.setPosition, tf, pArgs);
        api.Call(m.setRotation, tf, rArgs);
    }
    freeCamEnabled = false;
    freeCamWrote = false;
    freeCamInput.enabled = false;
    freeCamInput.blocked = false;
    freeCamCamera = Handle();
    freeCamTransform = Handle();
    freeCamStatus = reason;
}

Obj FindActiveCamera();

void BeginFreeCamera() {
    freeCamInput.Install();
    Obj cam = FindActiveCamera();
    Obj tf = Alive(cam) ? api.Call(m.transform, cam) : nullptr;
    if (!Alive(cam) || !Alive(tf)) {
        freeCamStatus = "找不到可控制的遊戲相機";
        return;
    }
    Vec p = api.Value<Vec>(m.position, tf);
    Quat q = api.Value<Quat>(m.rotation, tf);
    if (!freeCamView.Capture(p, q)) {
        freeCamStatus = "相機數值無效";
        return;
    }
    freeCamCamera = Handle(cam);
    freeCamTransform = Handle(tf);
    freeCamSavedPos = p;
    freeCamSavedRot = q;
    freeCamWrote = false;
    freeCamEnabled = true;
    freeCamInput.mouseX = 0;
    freeCamInput.mouseY = 0;
    freeCamInput.enabled = true;
    freeCamInput.blocked = true;
    PumpFreecamUi();
    freeCamStatus = "自由相機已啟用 (WASD/EQ + 右鍵轉視角)";
}

void ResetFreeCamera() {
    Obj anim = FindSelectedAnimator();
    if (!anim) { freeCamStatus = "請先選擇角色再重設相機"; return; }
    Obj root = api.Call(m.transform, anim);
    Vec pos = api.Value<Vec>(m.position, root);
    Quat rot = api.Value<Quat>(m.rotation, root);
    Vec offset = Rotate(rot, {0.f, 1.35f, 2.2f});
    Quat lookBack = rot * YawPitch(180.f, 5.f);
    freeCamView.Capture(pos + offset, lookBack);
    freeCamStatus = "已重設相機至角色前方";
}

void PumpFreeCamera(float dt) {
    bool focused = GameFocused();
    bool panelOpen = GflPanel::Editing();

    bool hkDown = focused && !panelOpen && ((GetAsyncKeyState(freeCamHotkey) & 0x8000) != 0);
    if (hkDown && !prevFreeCamKey) {
        if (freeCamEnabled) StopFreeCamera();
        else BeginFreeCamera();
    }
    prevFreeCamKey = hkDown;

    bool escDown = focused && !panelOpen && ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0);
    if (escDown && !prevEscKey && freeCamEnabled) {
        StopFreeCamera("自由相機已關閉 (Esc)");
    }
    prevEscKey = escDown;

    if (!freeCamEnabled) return;
    if (!focused) { StopFreeCamera("自由相機已關閉：失去焦點"); return; }

    Obj tf = freeCamTransform.Get();
    if (!Alive(tf) || !Alive(freeCamCamera.Get()) || !api.Value<bool>(m.active, freeCamCamera.Get())) {
        StopFreeCamera("自由相機已關閉：場景相機變更");
        return;
    }

    // Track game camera updates so restoring returns to live game camera
    Vec curP = api.Value<Vec>(m.position, tf);
    Quat curR = api.Value<Quat>(m.rotation, tf);
    if (!freeCamWrote || !SameVec(curP, freeCamWrittenPos)) freeCamSavedPos = curP;
    if (!freeCamWrote || !Same(curR, freeCamWrittenRot)) freeCamSavedRot = curR;

    PumpFreecamUi();

    freeCamInput.blocked = !panelOpen;
    int dx = freeCamInput.mouseX.exchange(0);
    int dy = freeCamInput.mouseY.exchange(0);

    if (!panelOpen) {
        auto key = [](int vk) -> float { return (GetAsyncKeyState(vk) & 0x8000) ? 1.f : 0.f; };
        float boost = (key(VK_LSHIFT) || key(VK_RSHIFT)) ? 2.5f : 1.0f;
        freeCamView.Step(dt, key('D') - key('A'), key('E') - key('Q'), key('W') - key('S'), float(dx), float(dy), boost);
    }

    Vec targetP = freeCamView.position;
    Quat targetR = freeCamView.Rotation();
    void* pArgs[]{&targetP};
    void* rArgs[]{&targetR};
    api.Call(m.setPosition, tf, pArgs);
    api.Call(m.setRotation, tf, rArgs);
    freeCamWrittenPos = targetP;
    freeCamWrittenRot = targetR;
    freeCamWrote = true;
}

void ApplyBuiltInRaisePose(Obj anim, int sideMode) {
    // sideMode: 0=left, 1=right, 2=both
    Obj root = api.Call(m.transform, anim);
    Vec up = api.Value<Vec>(m.up, root);
    Vec right = api.Value<Vec>(m.right, root);
    Vec forward = api.Value<Vec>(m.forward, root);

    auto findBone = [&](const std::vector<std::string>& aliases) -> BoneNode* {
        for (const auto& a : aliases) {
            auto it = boneByNameLower.find(a);
            if (it != boneByNameLower.end()) return &scannedBones[it->second];
        }
        return nullptr;
    };

    for (int sign : {-1, 1}) {
        if ((sideMode == 0 && sign > 0) || (sideMode == 1 && sign < 0)) continue;
        std::string s = sign < 0 ? "l" : "r";
        auto* upper = findBone({"shoulder" + s, "bip001" + s + "upperarm", "upperarm" + s});
        auto* lower = findBone({"elbow" + s, "bip001" + s + "forearm", "forearm" + s});
        auto* hand = findBone({"wrist" + s, "bip001" + s + "hand", "hand" + s});
        if (!upper || !lower || !hand) continue;

        BoneNode* bs[2]{upper, lower};
        BoneNode* ends[2]{lower, hand};
        Vec dests[2]{up + right * (0.25f * sign), up + forward * 0.2f};
        for (int i = 0; i < 2; ++i) {
            Obj bTf = bs[i]->transform.Get();
            Obj eTf = ends[i]->transform.Get();
            if (!Alive(bTf) || !Alive(eTf)) continue;
            Vec dir = api.Value<Vec>(m.position, eTf) - api.Value<Vec>(m.position, bTf);
            if (Dot(dir, dir) < 1e-8f) continue;
            Quat q = api.Value<Quat>(m.rotation, bTf);
            Quat target = FromTo(dir, dests[i]) * q;
            void* args[]{&target};
            api.Call(m.setRotation, bTf, args);
            bs[i]->lastRot = api.Value<Quat>(m.localRot, bTf);
            bs[i]->wroteRot = true;
        }
    }
}

void ApplyPoseAndBones(float dt) {
    Obj anim = FindSelectedAnimator();
    if (!anim || scannedBones.empty()) return;

    // 1. Safe baseline restoration for every previously written bone
    for (auto& b : scannedBones) {
        Obj tf = b.transform.Get();
        if (!Alive(tf)) return;
        if (b.wrotePos) {
            Vec cur = api.Value<Vec>(m.localPos, tf);
            if (Finite(cur) && SameVec(cur, b.lastPos)) {
                void* args[]{&b.basePos};
                api.Call(m.setLocalPos, tf, args);
            } else if (Finite(cur)) {
                b.basePos = cur;
            }
            b.wrotePos = false;
        } else {
            b.basePos = api.Value<Vec>(m.localPos, tf);
        }

        if (b.wroteRot) {
            Quat cur = api.Value<Quat>(m.localRot, tf);
            if (Valid(cur) && Same(cur, b.lastRot)) {
                void* args[]{&b.baseRot};
                api.Call(m.setLocalRot, tf, args);
            } else if (Valid(cur)) {
                b.baseRot = cur;
            }
            b.wroteRot = false;
        } else {
            b.baseRot = api.Value<Quat>(m.localRot, tf);
        }

        if (m.localScale && m.setLocalScale) {
            if (b.wroteScale) {
                Vec cur = api.Value<Vec>(m.localScale, tf);
                if (Finite(cur) && SameVec(cur, b.lastScale)) {
                    void* args[]{&b.baseScale};
                    api.Call(m.setLocalScale, tf, args);
                } else if (Finite(cur)) {
                    b.baseScale = cur;
                }
                b.wroteScale = false;
            } else {
                b.baseScale = api.Value<Vec>(m.localScale, tf);
            }
        }
    }

    // 2. Apply active animation (built-in or imported VMD/FBX/JSON clip)
    if (playing) {
        if (selectedMotion == "builtin:raise_left") {
            ApplyBuiltInRaisePose(anim, 0);
        } else if (selectedMotion == "builtin:raise_right") {
            ApplyBuiltInRaisePose(anim, 1);
        } else if (selectedMotion == "builtin:raise_both") {
            ApplyBuiltInRaisePose(anim, 2);
        } else if (const auto* clip = FindClip(selectedMotion)) {
            playbackDuration = clip->duration;
            float lo = rangeLoop ? std::clamp(rangeStart, 0.f, clip->duration) : 0.f;
            float hi = rangeLoop ? std::clamp(rangeEnd > lo + 0.1f ? rangeEnd : clip->duration, lo + 0.1f, clip->duration) : clip->duration;
            if (!paused) {
                playbackTime += dt * playbackSpeed;
                if (playbackTime > hi) {
                    if (loopEnabled || rangeLoop) playbackTime = lo + std::fmod(playbackTime - lo, std::max(0.05f, hi - lo));
                    else { playbackTime = hi; paused = true; }
                }
            }
            playbackTime = std::clamp(playbackTime, lo, hi);

            for (const auto& track : clip->tracks) {
                BoneNode* targetBone = nullptr;
                if (!track.bonePath.empty()) {
                    auto it = boneByPath.find(track.bonePath);
                    if (it != boneByPath.end()) targetBone = &scannedBones[it->second];
                }
                if (!targetBone) {
                    auto it = boneByNameLower.find(Normalize(track.bone));
                    if (it != boneByNameLower.end()) targetBone = &scannedBones[it->second];
                }
                if (!targetBone) continue;
                Obj tf = targetBone->transform.Get();
                if (!Alive(tf)) continue;

                Quat q = track.SampleRotation(playbackTime);
                Quat finalRot = clip->absolute ? q : (targetBone->baseRot * q);
                void* rArgs[]{&finalRot};
                api.Call(m.setLocalRot, tf, rArgs);
                targetBone->lastRot = finalRot;
                targetBone->wroteRot = true;

                if (auto p = track.SamplePosition(playbackTime)) {
                    Vec finalPos = *p;
                    void* pArgs[]{&finalPos};
                    api.Call(m.setLocalPos, tf, pArgs);
                    targetBone->lastPos = finalPos;
                    targetBone->wrotePos = true;
                }
            }
        }
    }

    // 3. Apply per-bone 9-DOF user adjustments (pos cm -> m, rot Euler deg, scale)
    for (const auto& [key, vals] : boneSettings.offsets) {
        auto it = boneByPath.find(key);
        if (it == boneByPath.end()) continue;
        auto& b = scannedBones[it->second];
        Obj tf = b.transform.Get();
        if (!Alive(tf)) continue;

        if (vals[0] != 0.f || vals[1] != 0.f || vals[2] != 0.f) {
            Vec cur = b.wrotePos ? b.lastPos : b.basePos;
            Vec next = cur + Vec{vals[0] * 0.01f, vals[1] * 0.01f, vals[2] * 0.01f};
            void* args[]{&next};
            api.Call(m.setLocalPos, tf, args);
            b.lastPos = next;
            b.wrotePos = true;
        }
        if (vals[3] != 0.f || vals[4] != 0.f || vals[5] != 0.f) {
            Quat cur = b.wroteRot ? b.lastRot : b.baseRot;
            Quat next = cur * EulerDegrees(vals[3], vals[4], vals[5]);
            void* args[]{&next};
            api.Call(m.setLocalRot, tf, args);
            b.lastRot = next;
            b.wroteRot = true;
        }
        if (m.setLocalScale && (vals[6] != 1.f || vals[7] != 1.f || vals[8] != 1.f)) {
            Vec cur = b.wroteScale ? b.lastScale : b.baseScale;
            Vec next{cur.x * vals[6], cur.y * vals[7], cur.z * vals[8]};
            void* args[]{&next};
            api.Call(m.setLocalScale, tf, args);
            b.lastScale = next;
            b.wroteScale = true;
        }
    }
}

GflPresets::Calibration CaptureCurrentCalibration() {
    GflPresets::Calibration c;
    c.target = selectedActorName;
    c.animation = selectedMotion;
    c.loop = loopEnabled;
    c.speed = playbackSpeed;
    c.rangeStart = rangeStart;
    c.rangeEnd = rangeEnd;
    c.rangeLoop = rangeLoop;
    c.bones = boneSettings;
    return c;
}

void ApplyCalibration(const GflPresets::Calibration& cal, bool startPlaying) {
    selectedMotion = cal.animation;
    loopEnabled = cal.loop;
    playbackSpeed = cal.speed;
    rangeStart = cal.rangeStart;
    rangeEnd = cal.rangeEnd;
    rangeLoop = cal.rangeLoop;
    boneSettings = cal.bones;
    playbackTime = cal.rangeLoop ? cal.rangeStart : 0.f;
    if (const auto* clip = FindClip(selectedMotion)) playbackDuration = clip->duration;
    else playbackDuration = 0.f;
    playing = startPlaying;
    paused = false;
}

void SaveWhitelistToDisk() {
    try {
        fs::create_directories(DataDir());
        std::ofstream out(WhitelistFile(), std::ios::binary);
        out << rosterWhitelist.Encode().dump(2);
    } catch (const std::exception& ex) {
        Log(std::string("SaveWhitelist failed: ") + ex.what());
    }
}

void SendReloadF10() {
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_F10;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_F10;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

bool AddressablesAvailable() {
    return m.ieGetEnumerator && m.itMoveNext && m.itCurrent &&
           m.colCount && m.colCopyTo && m.listGetItem &&
           m.addrLocators && m.addrResMgr && m.locGetKeys && m.locLocate &&
           m.resProvide && m.opIsDone && m.opResult && m.goType &&
           m.sysObjectClass && m.sysStringClass;
}

template <class Fn>
void ForEachEnumerable(Obj enumerable, Fn&& visit) {
    if (!enumerable || !m.ieGetEnumerator || !m.itMoveNext || !m.itCurrent) return;
    Obj enumerator = api.CallVirtual(m.ieGetEnumerator, enumerable);
    if (!enumerator) return;
    int guard = 0;
    while (guard++ < 256 && api.ValueVirtual<bool>(m.itMoveNext, enumerator)) {
        Obj item = api.CallVirtual(m.itCurrent, enumerator);
        if (item) visit(item);
    }
}

std::string ExtractFileStem(const std::string& key) {
    auto slash = key.find_last_of("/\\");
    std::string stem = (slash == std::string::npos) ? key : key.substr(slash + 1);
    auto dot = stem.rfind('.');
    if (dot != std::string::npos) stem.erase(dot);
    return stem;
}

int ScoreCharacterPrefabKey(const std::string& fullKey, const std::string& stem) {
    std::string lowKey = GflRoster::Lower(fullKey);
    std::string lowStem = GflRoster::Lower(stem);

    for (const char* bad : {"weapon", "cw_", "bullet", "effect", "vfx", "_fx", "fx_", "ui_", "icon",
                            "camera", "timeline", "cutscene", "audio", "sound", "shadow", "skill",
                            "prop", "scene", "stage", "panel", "btn_", "canvas", "hit", "trail",
                            "muzzle", "clip", "magazine", "silencer", "scope", "optic", "grip",
                            "hair_phys", "ragdoll", "collider", "navmesh", "trigger", "light",
                            ".mat", ".png", ".tga", ".dds", ".wav", ".acb", ".awb", ".anim", ".controller", ".asset"}) {
        if (lowKey.find(bad) != std::string::npos) return -1;
    }

    bool matchesKnownDoll = false;
    for (const auto& [prefix, _] : GflRoster::BuiltInCharacters()) {
        std::string lp = GflRoster::Lower(prefix);
        if (lowStem.starts_with(lp)) { matchesKnownDoll = true; break; }
    }
    bool looksLikeDollCode = (lowStem.find("sr0") != std::string::npos || lowStem.find("ssr0") != std::string::npos);
    if (!matchesKnownDoll && !looksLikeDollCode) return -1;

    int score = 10;
    if (lowKey.ends_with(".prefab")) score += 20;
    if (lowKey.find("barrack") != std::string::npos || lowKey.find("character") != std::string::npos ||
        lowKey.find("dorm") != std::string::npos || lowKey.find("lounge") != std::string::npos) score += 25;
    if (lowStem.find("ssr01") != std::string::npos || lowStem.find("sr01") != std::string::npos) score += 15;
    if (lowKey.find("slg") != std::string::npos || lowKey.find("battle") != std::string::npos) score -= 5;
    if (lowKey.find("lod1") != std::string::npos || lowKey.find("lod2") != std::string::npos) score -= 20;
    return score;
}

void ScanAddressablesCatalog() {
    addressablesScanned = true;
    addressableLocations.clear();
    if (!AddressablesAvailable() || !api.il2cpp_string_new) {
        Log("Addressables API unavailable in this runtime");
        return;
    }
    if (tableModelIds.empty()) return;

    try {
        ULONGLONG t0 = GetTickCount64();
        Obj locatorsObj = api.Call(m.addrLocators);
        if (!locatorsObj) {
            Log("Addressables.ResourceLocators returned null");
            return;
        }

        std::vector<Obj> locatorList;
        ForEachEnumerable(locatorsObj, [&](Obj loc) { locatorList.push_back(loc); });
        if (locatorList.empty()) {
            Log("ScanAddressablesCatalog: 0 locators");
            return;
        }

        std::ostringstream dump;
        std::string firstErr;
        for (const auto& modelId : tableModelIds) {
            std::string prefabPath = GflRoster::CharacterPrefabPath(modelId);
            std::string hashKey = GflRoster::Md5Utf16DashHex(prefabPath);
            Obj kObj = api.il2cpp_string_new(hashKey.c_str());
            if (!kObj) continue;

            Obj foundLoc = nullptr;
            for (Obj locator : locatorList) {
                Obj outList = nullptr;
                void* locArgs[]{kObj, m.goType, &outList};
                bool found = false;
                try {
                    found = api.ValueVirtual<bool>(m.locLocate, locator, locArgs);
                } catch (const std::exception& ex) {
                    if (firstErr.empty()) firstErr = std::string("Locate(goType): ") + ex.what();
                    continue;
                }
                if (!found || !outList) {
                    outList = nullptr;
                    void* anyArgs[]{kObj, nullptr, &outList};
                    try { found = api.ValueVirtual<bool>(m.locLocate, locator, anyArgs); } catch (...) { continue; }
                }
                if (!found || !outList) continue;

                // Extract first IResourceLocation via O(1) IList[0] first, fallback to IEnumerable
                if (m.listGetItem) {
                    int idx0 = 0;
                    void* itemArgs[]{&idx0};
                    try { foundLoc = api.CallVirtual(m.listGetItem, outList, itemArgs); } catch (...) {}
                }
                if (!foundLoc) {
                    try {
                        ForEachEnumerable(outList, [&](Obj item) {
                            if (!foundLoc && item) foundLoc = item;
                        });
                    } catch (const std::exception& ex) {
                        if (firstErr.empty()) firstErr = std::string("Enum(outList): ") + ex.what();
                    }
                }
                if (foundLoc) break;
            }

            if (foundLoc) {
                addressableLocations[modelId] = {Handle(foundLoc), hashKey, 100};
                rosterWhitelist.RegisterDiscovered(modelId);
                dump << modelId << '\t' << hashKey << '\t' << prefabPath << '\n';
            }
        }

        WriteFile(L"addressables_characters.txt", dump.str());
        ULONGLONG elapsed = GetTickCount64() - t0;
        Log("ScanAddressablesCatalog: resolved " + std::to_string(addressableLocations.size()) +
            "/" + std::to_string(tableModelIds.size()) + " character prefabs in " +
            std::to_string(elapsed) + "ms" + (firstErr.empty() ? "" : (" err=" + firstErr)));
    } catch (const std::exception& ex) {
        Log(std::string("ScanAddressablesCatalog error: ") + ex.what());
    }
}

void ScanModelConfigTable() {
    tableModelIds.clear();
    wchar_t exeBuf[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exeBuf, MAX_PATH)) return;
    fs::path tablePath = fs::path(exeBuf).parent_path() /
                         L"GF2_Exilium_Data" / L"LocalCache" / L"Data" / L"Table" / L"ModelConfigData.bytes";
    std::ifstream in(tablePath, std::ios::binary);
    if (!in) {
        Log("ModelConfigData.bytes not found");
        return;
    }
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string tok;
    auto flush = [&]() {
        if (tok.size() >= 6 && tok.size() <= 40) {
            std::string low = GflRoster::Lower(tok);
            bool bad = (low.find("darkzone") != std::string::npos ||
                        low.find("summon") != std::string::npos ||
                        low.find("dorm") != std::string::npos ||
                        low.starts_with("rx_") || low.starts_with("cf_") ||
                        low.starts_with("none_") || low.starts_with("aelg_"));
            if (!bad && (low.find("sr0") != std::string::npos || low.find("ssr0") != std::string::npos)) {
                for (const auto& [prefix, _] : GflRoster::BuiltInCharacters()) {
                    if (low.starts_with(GflRoster::Lower(prefix))) {
                        tableModelIds.insert(tok);
                        rosterWhitelist.RegisterDiscovered(tok);
                        break;
                    }
                }
            }
        }
        tok.clear();
    };
    for (unsigned char c : data) {
        if (std::isalnum(c) || c == '_') tok.push_back(char(c));
        else flush();
    }
    flush();
    Log("ScanModelConfigTable: found " + std::to_string(tableModelIds.size()) + " character model IDs");
}

void DiscoverGameResourceApi() {
    if (gameResApi.discovered) return;
    gameResApi.discovered = true;
    if (!api.il2cpp_image_get_class_count || !api.il2cpp_image_get_class ||
        !api.il2cpp_class_get_name || !api.il2cpp_class_get_methods ||
        !api.il2cpp_method_get_name || !api.il2cpp_method_get_param_count ||
        !api.il2cpp_method_get_param || !api.il2cpp_method_get_return_type ||
        !api.il2cpp_type_get_name) {
        Log("DiscoverGameResourceApi: reflection exports unavailable");
        return;
    }

    size_t asmCount = 0;
    Obj domain = api.il2cpp_domain_get();
    if (!domain) return;
    Obj* asms = api.il2cpp_domain_get_assemblies(domain, &asmCount);
    if (!asms || asmCount > 4096) return;

    std::ostringstream report;
    for (size_t a = 0; a < asmCount; ++a) {
        Obj img = api.il2cpp_assembly_get_image(asms[a]);
        if (!img) continue;
        const char* imgName = api.il2cpp_image_get_name(img);
        if (!imgName) continue;
        std::string iname(imgName);
        if (iname.starts_with("System") || iname.starts_with("mscorlib") ||
            iname.starts_with("UnityEngine") || iname.starts_with("Unity.") ||
            iname.starts_with("Mono.") || iname.starts_with("Newtonsoft")) continue;

        size_t clsCount = api.il2cpp_image_get_class_count(img);
        for (size_t c = 0; c < clsCount; ++c) {
            Obj cls = api.il2cpp_image_get_class(img, c);
            if (!cls) continue;
            const char* cnameRaw = api.il2cpp_class_get_name(cls);
            if (!cnameRaw) continue;
            std::string cname(cnameRaw);
            std::string clow = GflRoster::Lower(cname);

            bool interesting = (cname == "ResSys" ||
                                clow.find("ressys") != std::string::npos ||
                                clow.find("resmanager") != std::string::npos ||
                                clow.find("assetmanager") != std::string::npos ||
                                clow.find("assetsys") != std::string::npos ||
                                clow.find("addressable") != std::string::npos ||
                                clow.find("barrackmodel") != std::string::npos ||
                                clow.find("loungemodel") != std::string::npos ||
                                clow.find("charactermodel") != std::string::npos ||
                                clow.find("modelmanager") != std::string::npos);
            if (!interesting) continue;

            const char* nsRaw = api.il2cpp_class_get_namespace ? api.il2cpp_class_get_namespace(cls) : "";
            report << "[" << iname << "] " << (nsRaw && *nsRaw ? std::string(nsRaw) + "." : "") << cname << "\n";

            bool isResSys = (cname == "ResSys");
            if (isResSys && !gameResApi.resSysClass) {
                gameResApi.resSysClass = cls;
                gameResApi.resSysGetInst = api.TryGet(cls, "get_Instance", 0);
                if (!gameResApi.resSysGetInst && api.il2cpp_class_get_field_from_name) {
                    gameResApi.resSysInstField = api.il2cpp_class_get_field_from_name(cls, "Instance");
                    if (!gameResApi.resSysInstField) gameResApi.resSysInstField = api.il2cpp_class_get_field_from_name(cls, "_instance");
                }
            }

            void* iter = nullptr;
            while (Method meth = api.il2cpp_class_get_methods(cls, &iter)) {
                const char* mnameRaw = api.il2cpp_method_get_name(meth);
                if (!mnameRaw) continue;
                std::string mname(mnameRaw);
                uint32_t pcnt = api.il2cpp_method_get_param_count(meth);
                Obj rtype = api.il2cpp_method_get_return_type(meth);
                const char* rnameRaw = rtype ? api.il2cpp_type_get_name(rtype) : "?";
                std::string rname(rnameRaw ? rnameRaw : "?");

                std::string sig = "  " + rname + " " + mname + "(";
                std::string p0;
                for (uint32_t p = 0; p < pcnt; ++p) {
                    Obj pt = api.il2cpp_method_get_param(meth, p);
                    const char* pnameRaw = pt ? api.il2cpp_type_get_name(pt) : "?";
                    std::string pn(pnameRaw ? pnameRaw : "?");
                    if (p == 0) p0 = pn;
                    if (p > 0) sig += ", ";
                    sig += pn;
                }
                sig += ")\n";
                report << sig;

                if (isResSys && pcnt == 1 && p0 == "System.String") {
                    std::string mlow = GflRoster::Lower(mname);
                    if (rname.find("GameObject") != std::string::npos || rname == "UnityEngine.Object") {
                        if (mlow.find("char") != std::string::npos || mlow.find("model") != std::string::npos ||
                            mlow.find("prefab") != std::string::npos || mlow.find("asset") != std::string::npos ||
                            mlow.find("obj") != std::string::npos || mlow.find("load") != std::string::npos) {
                            gameResApi.syncLoaders.push_back({mname, meth});
                        }
                    } else if (rname == "System.String") {
                        if (mlow.find("key") != std::string::npos || mlow.find("path") != std::string::npos ||
                            mlow.find("hash") != std::string::npos || mlow.find("encrypt") != std::string::npos) {
                            gameResApi.keyHashers.push_back({mname, meth});
                        }
                    }
                }
            }
        }
    }

    WriteFile(L"gfl2_res_api.txt", report.str());
    Log("DiscoverGameResourceApi: resSys=" + std::string(gameResApi.resSysClass ? "found" : "none") +
        " syncLoaders=" + std::to_string(gameResApi.syncLoaders.size()) +
        " keyHashers=" + std::to_string(gameResApi.keyHashers.size()));
}

Obj GetResSysInstance() {
    if (!gameResApi.resSysClass) return nullptr;
    if (gameResApi.resSysGetInst) {
        try { return api.Call(gameResApi.resSysGetInst); } catch (...) {}
    }
    if (gameResApi.resSysInstField && api.il2cpp_field_static_get_value) {
        Obj inst = nullptr;
        api.il2cpp_field_static_get_value(gameResApi.resSysInstField, &inst);
        return inst;
    }
    return nullptr;
}

bool InstantiateCharacterTemplate(Obj templateGo, const std::string& matchedCid, bool selectAsTarget);

bool TryLoadViaResSys(const std::string& cid, bool selectAsTarget) {
    if (!gameResApi.resSysClass || gameResApi.syncLoaders.empty() || !api.il2cpp_string_new) return false;
    Obj inst = GetResSysInstance();
    if (!inst) return false;

    // Resolve exact model IDs from ModelConfigData.bytes if cid is a prefix (e.g. "Leva" -> "LevaSSR01")
    std::vector<std::string> modelIds;
    if (tableModelIds.contains(cid)) modelIds.push_back(cid);
    std::string low = GflRoster::Lower(cid);
    for (const auto& mid : tableModelIds) {
        if (GflRoster::Lower(mid).starts_with(low) && mid != cid) {
            modelIds.push_back(mid);
            if (modelIds.size() >= 3) break;
        }
    }
    if (modelIds.empty()) modelIds.push_back(cid);

    for (const auto& mid : modelIds) {
        std::vector<std::string> candidates{
            mid,
            "Character/" + mid,
            "Character/" + mid + "/" + mid,
            "Assets/ArtsResource/Character/" + mid + "/" + mid + ".prefab"
        };
        for (const auto& [mname, meth] : gameResApi.syncLoaders) {
            for (const auto& cand : candidates) {
                Obj s = api.il2cpp_string_new(cand.c_str());
                if (!s) continue;
                void* args[]{s};
                try {
                    Obj res = api.Call(meth, inst, args);
                    if (Alive(res)) {
                        Log("ResSys::" + mname + "(\"" + cand + "\") succeeded!");
                        spawnTemplates[mid] = Handle(res);
                        rosterWhitelist.RegisterDiscovered(mid);
                        return InstantiateCharacterTemplate(res, mid, selectAsTarget);
                    }
                } catch (...) {}
            }
        }
    }
    return false;
}

void ScanSpawnTemplates() {
    spawnTemplates.clear();
    Method finder = m.resFindAll ? m.resFindAll : m.find;
    if (finder) {
        void* args[]{m.animatorType};
        Obj arr = api.Call(finder, nullptr, args);
        if (arr) {
            auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
            if (n > 10000) n = 10000;
            auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);

            Obj curSpawnGo = spawnedGo.Get();
            for (size_t i = 0; i < n; ++i) {
                Obj a = ptr[i];
                if (!Alive(a)) continue;
                Obj go = api.Call(m.gameObject, a);
                if (!Alive(go) || go == curSpawnGo) continue;

                bool hasSmr = false;
                if (m.getCompsInChildren && m.smrType) {
                    try {
                        bool includeInactive = true;
                        void* smrArgs[]{m.smrType, &includeInactive};
                        Obj smrArr = api.Call(m.getCompsInChildren, a, smrArgs);
                        if (smrArr) {
                            auto smrCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(smrArr) + 24);
                            hasSmr = (smrCount > 0 && smrCount < 4096);
                        }
                    } catch (...) {}
                }
                if (m.getCompsInChildren && m.smrType && !hasSmr) continue;

                std::string aname = api.String(api.Call(m.name, a));
                std::string apath = PathOf(api.Call(m.transform, a));
                if (apath.find("UICanvasRoot") != std::string::npos ||
                    apath.find("/Canvas/") != std::string::npos ||
                    apath.find("CameraAnim") != std::string::npos ||
                    aname.starts_with("Btn_") ||
                    aname.find("Visual_Mesh") != std::string::npos) continue;

                std::string cid = GflRoster::CanonicalId(aname);
                if (cid.empty()) continue;
                rosterWhitelist.RegisterDiscovered(cid);
                if (!spawnTemplates.contains(cid)) {
                    spawnTemplates.emplace(cid, Handle(go));
                }
            }
        }
    }

    if (tableModelIds.empty()) ScanModelConfigTable();
    if (!addressablesScanned) ScanAddressablesCatalog();

    if (spawnSelected.empty() || !rosterWhitelist.Allows(spawnSelected)) {
        spawnSelected.clear();
        for (const auto& [cid, _] : spawnTemplates) {
            if (rosterWhitelist.Allows(cid)) { spawnSelected = cid; break; }
        }
        if (spawnSelected.empty()) {
            for (const auto& [cid, _] : addressableLocations) {
                if (rosterWhitelist.Allows(cid)) { spawnSelected = cid; break; }
            }
        }
    }
    spawnStatus = "記憶體快取 " + std::to_string(spawnTemplates.size()) +
                  " 個 + 磁碟 Addressables " + std::to_string(addressableLocations.size()) + " 個造型";
    Log("ScanSpawnTemplates: ram=" + std::to_string(spawnTemplates.size()) +
        " addr=" + std::to_string(addressableLocations.size()) +
        " table=" + std::to_string(tableModelIds.size()));
}

Obj FindActiveCamera() {
    Obj mainCam = m.cameraMain ? api.Call(m.cameraMain) : nullptr;
    if (Alive(mainCam) && !api.Value<bool>(m.active, mainCam)) mainCam = nullptr;

    Obj bestCam = nullptr;
    int bestScore = -100000;
    Obj fallbackCam = mainCam;

    auto scoreCamera = [&](Obj c) {
        if (!Alive(c) || !api.Value<bool>(m.active, c)) return;
        if (!fallbackCam) fallbackCam = c;

        // Skip offscreen RenderTexture cameras (like UICharacterCamera!)
        if (m.camTargetTex) {
            try {
                Obj rt = api.Call(m.camTargetTex, c);
                if (Alive(rt)) return;
            } catch (...) {}
        }

        std::string cname = GflRoster::Lower(api.String(api.Call(m.name, c)));
        if (cname.find("ui") != std::string::npos ||
            cname.find("shadow") != std::string::npos ||
            cname.find("portrait") != std::string::npos ||
            cname.find("preview") != std::string::npos ||
            cname.find("minimap") != std::string::npos ||
            cname.find("reflect") != std::string::npos) {
            return;
        }

        int score = 0;
        if (c == mainCam) score += 100;
        if (m.camCullingMask) {
            try {
                int mask = api.Value<int>(m.camCullingMask, c);
                if (mask & (1 << 13)) score += 80;
            } catch (...) {}
        }
        if (m.camDepth) {
            try { score += int(api.Value<float>(m.camDepth, c)); } catch (...) {}
        }
        if (cname.find("main") != std::string::npos ||
            cname.find("barrack") != std::string::npos ||
            cname.find("dorm") != std::string::npos ||
            cname.find("lounge") != std::string::npos ||
            cname.find("scene") != std::string::npos) {
            score += 30;
        }
        if (score > bestScore) {
            bestScore = score;
            bestCam = c;
        }
    };

    if (mainCam) scoreCamera(mainCam);
    if (m.cameraType && m.find) {
        void* args[]{m.cameraType};
        Obj arr = api.Call(m.find, nullptr, args);
        if (arr) {
            auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
            auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
            for (size_t i = 0; i < std::min<size_t>(n, 64); ++i) scoreCamera(ptr[i]);
        }
    }
    return bestCam ? bestCam : fallbackCam;
}

bool PlaceInFrontOfCamera(Obj tf, Vec& outPos) {
    if (!Alive(tf)) return false;

    Vec camPos{}, camFwd{0.f, 0.f, 1.f};
    bool usedFreeCam = false;
    if (freeCamEnabled) {
        // Prioritize user's Freecam position & orientation directly!
        camPos = freeCamView.position;
        camFwd = Unit(Rotate(freeCamView.Rotation(), {0.f, 0.f, 1.f}));
        usedFreeCam = true;
    } else {
        Obj cam = FindActiveCamera();
        Obj camTf = Alive(cam) ? api.Call(m.transform, cam) : nullptr;
        if (!Alive(camTf)) return false;
        camPos = api.Value<Vec>(m.position, camTf);
        camFwd = Unit(api.Value<Vec>(m.forward, camTf));
    }
    if (Dot(camFwd, camFwd) < 0.01f) camFwd = {0.f, 0.f, 1.f};

    // Place character's chest/waist (root + 0.90m Y) dead-center along the 3D camera ray at 2.1m!
    outPos = camPos + camFwd * 2.1f - Vec{0.f, 0.90f, 0.f};

    // Snap Y to nearest visible floor character (only when NOT in Freecam, and ONLY real SkinnedMesh characters)
    if (!usedFreeCam && m.find && m.animatorType && m.getCompsInChildren && m.smrType) {
        try {
            void* fArgs[]{m.animatorType};
            Obj arr = api.Call(m.find, nullptr, fArgs);
            if (arr) {
                auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
                auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
                float bestDist2 = 36.f;
                for (size_t i = 0; i < std::min<size_t>(n, 128); ++i) {
                    Obj a = ptr[i];
                    if (!Alive(a) || !api.Value<bool>(m.active, a)) continue;
                    Obj ago = api.Call(m.gameObject, a);
                    if (!Alive(ago) || ago == spawnedGo.Get()) continue;
                    Obj atf = api.Call(m.transform, a);
                    if (!Alive(atf) || atf == tf) continue;
                    std::string apath = GflRoster::Lower(PathOf(atf));
                    if (apath.find("uicanvasroot") != std::string::npos ||
                        apath.find("/canvas/") != std::string::npos ||
                        apath.find("/camera") != std::string::npos ||
                        apath.find("/light") != std::string::npos) continue;
                    bool inc = false;
                    void* sa[]{m.smrType, &inc};
                    Obj sarr = api.Call(m.getCompsInChildren, a, sa);
                    if (!sarr || *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24) == 0) continue;
                    Vec ap = api.Value<Vec>(m.position, atf);
                    Vec d = ap - outPos;
                    float d2 = Dot(d, d);
                    if (d2 < bestDist2 && std::fabs(ap.y - outPos.y) < 1.1f) {
                        bestDist2 = d2;
                        outPos.y = ap.y;
                    }
                }
            }
        } catch (...) {}
    }

    Vec flatToCam = Unit(Vec{camPos.x - outPos.x, 0.f, camPos.z - outPos.z});
    if (Dot(flatToCam, flatToCam) < 0.01f) flatToCam = {-camFwd.x, 0.f, -camFwd.z};
    float faceYaw = std::atan2(flatToCam.x, flatToCam.z) * 57.29577951f;
    Quat faceRot = YawPitch(faceYaw, 0.f);

    void* pArgs[]{&outPos};
    void* rArgs[]{&faceRot};
    api.Call(m.setPosition, tf, pArgs);
    api.Call(m.setRotation, tf, rArgs);
    return true;
}

void WriteSpawnDiagnostics(Obj cloneGo, Obj cloneAnim, Obj chosenCam) {
    try {
        std::ostringstream out;
        out << "=== CAMERAS ===\n";
        if (m.cameraType && m.find) {
            void* args[]{m.cameraType};
            Obj arr = api.Call(m.find, nullptr, args);
            if (arr) {
                auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
                auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
                for (size_t i = 0; i < std::min<size_t>(n, 32); ++i) {
                    Obj c = ptr[i];
                    if (!Alive(c)) continue;
                    std::string cn = api.String(api.Call(m.name, c));
                    bool act = api.Value<bool>(m.active, c);
                    bool hasRt = false;
                    if (m.camTargetTex) { try { hasRt = Alive(api.Call(m.camTargetTex, c)); } catch (...) {} }
                    float dep = 0.f;
                    if (m.camDepth) { try { dep = api.Value<float>(m.camDepth, c); } catch (...) {} }
                    int mask = 0;
                    if (m.camCullingMask) { try { mask = api.Value<int>(m.camCullingMask, c); } catch (...) {} }
                    Obj ctf = api.Call(m.transform, c);
                    Vec cp = Alive(ctf) ? api.Value<Vec>(m.position, ctf) : Vec{};
                    Vec cf = Alive(ctf) ? api.Value<Vec>(m.forward, ctf) : Vec{};
                    out << (c == chosenCam ? "* " : "  ") << cn
                        << " active=" << act << " hasRT=" << hasRt << " depth=" << dep << " mask=" << mask
                        << " pos=(" << cp.x << "," << cp.y << "," << cp.z << ")"
                        << " fwd=(" << cf.x << "," << cf.y << "," << cf.z << ")\n";
                }
            }
        }

        auto dumpActor = [&](const char* tag, Obj go, Obj anim) {
            if (!Alive(go) || !Alive(anim)) return;
            Obj tf = api.Call(m.goTransform, go);
            Vec wp = Alive(tf) ? api.Value<Vec>(m.position, tf) : Vec{};
            Vec ls = (Alive(tf) && m.localScale) ? api.Value<Vec>(m.localScale, tf) : Vec{1, 1, 1};
            int lyr = m.goGetLayer ? api.Value<int>(m.goGetLayer, go) : -1;
            bool aih = m.goActiveInHierarchy ? api.Value<bool>(m.goActiveInHierarchy, go) : true;
            int scHandle = 0;
            if (m.scene) { try { scHandle = api.Value<int>(m.scene, go); } catch (...) {} }
            out << "[" << tag << "] " << PathOf(tf)
                << " scene=" << scHandle << " lyr=" << lyr << " activeInHier=" << aih
                << " pos=(" << wp.x << "," << wp.y << "," << wp.z << ")"
                << " scale=(" << ls.x << "," << ls.y << "," << ls.z << ")\n";
            if (m.goGetComponents && m.compType && api.il2cpp_class_get_name) {
                void* ca[]{m.compType};
                Obj carr = api.Call(m.goGetComponents, go, ca);
                if (carr) {
                    auto cn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(carr) + 24);
                    auto cp = reinterpret_cast<Obj*>(static_cast<char*>(carr) + 32);
                    out << "  RootComponents:";
                    for (size_t k = 0; k < std::min<size_t>(cn, 24); ++k) {
                        if (!cp[k]) continue;
                        const char* clsn = api.il2cpp_class_get_name(api.il2cpp_object_get_class(cp[k]));
                        out << " " << (clsn ? clsn : "?");
                    }
                    out << "\n";
                }
            }
            if (m.getCompsInChildren && m.smrType) {
                struct UnityBounds { Vec center; Vec extents; };
                bool inc = true;
                void* sa[]{m.smrType, &inc};
                Obj sarr = api.Call(m.getCompsInChildren, anim, sa);
                if (sarr) {
                    auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
                    auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
                    bool dumpedMatProps = false;
                    for (size_t k = 0; k < std::min<size_t>(sn, 24); ++k) {
                        Obj smr = sp[k];
                        if (!Alive(smr)) continue;
                        std::string rn = api.String(api.Call(m.name, smr));
                        Obj rgo = api.Call(m.gameObject, smr);
                        int rlyr = (Alive(rgo) && m.goGetLayer) ? api.Value<int>(m.goGetLayer, rgo) : -1;
                        bool ract = (Alive(rgo) && m.goActiveInHierarchy) ? api.Value<bool>(m.goActiveInHierarchy, rgo) : false;
                        bool ren = m.rendererGetEnabled ? api.Value<bool>(m.rendererGetEnabled, smr) : true;
                        bool rvis = false, rfoff = false;
                        uint32_t rlm = 0;
                        int verts = -1;
                        UnityBounds bnd{};
                        if (m.renIsVisible) { try { rvis = api.Value<bool>(m.renIsVisible, smr); } catch (...) {} }
                        if (m.renForceOffGet) { try { rfoff = api.Value<bool>(m.renForceOffGet, smr); } catch (...) {} }
                        if (m.renLayerMaskGet) { try { rlm = api.Value<uint32_t>(m.renLayerMaskGet, smr); } catch (...) {} }
                        if (m.smrSharedMesh && m.meshVertCount) {
                            try {
                                Obj mesh = api.Call(m.smrSharedMesh, smr);
                                if (Alive(mesh)) verts = api.Value<int>(m.meshVertCount, mesh);
                            } catch (...) {}
                        }
                        if (m.renBounds) { try { bnd = api.Value<UnityBounds>(m.renBounds, smr); } catch (...) {} }
                        std::string matName = "none", shdName = "none";
                        Obj mat = m.rendererSharedMat ? api.Call(m.rendererSharedMat, smr) : nullptr;
                        if (Alive(mat)) {
                            matName = api.String(api.Call(m.name, mat));
                            if (m.matShader) {
                                Obj shd = api.Call(m.matShader, mat);
                                if (Alive(shd)) shdName = api.String(api.Call(m.name, shd));
                            }
                        }
                        out << "  SMR: " << rn << " lyr=" << rlyr << " act=" << ract << " en=" << ren
                            << " vis=" << rvis << " forceOff=" << rfoff << " rlm=" << rlm << " verts=" << verts
                            << " bndC=(" << bnd.center.x << "," << bnd.center.y << "," << bnd.center.z << ")"
                            << " bndE=(" << bnd.extents.x << "," << bnd.extents.y << "," << bnd.extents.z << ")"
                            << " mat=" << matName << " shader=" << shdName << "\n";
                        if (!dumpedMatProps && ren && Alive(mat) && api.il2cpp_string_new) {
                            dumpedMatProps = true;
                            if (m.matHasProp && m.matGetFloat) {
                                out << "    MatFloats:";
                                for (const char* pn : {"_DitherAlpha", "_Alpha", "_AlphaScale", "_Cutoff", "_Dissolve",
                                                       "_Transparency", "_Opacity", "_GlobalAlpha", "_FadeAlpha", "_ClipAlpha"}) {
                                    Obj ps = api.il2cpp_string_new(pn);
                                    if (!ps) continue;
                                    void* pa[]{ps};
                                    try {
                                        if (api.Value<bool>(m.matHasProp, mat, pa)) {
                                            float fv = api.Value<float>(m.matGetFloat, mat, pa);
                                            out << " " << pn << "=" << fv;
                                        }
                                    } catch (...) {}
                                }
                                out << "\n";
                            }
                            if (m.matGetKeywords) {
                                try {
                                    Obj kwArr = api.Call(m.matGetKeywords, mat);
                                    if (kwArr) {
                                        auto kn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(kwArr) + 24);
                                        auto kp = reinterpret_cast<Obj*>(static_cast<char*>(kwArr) + 32);
                                        out << "    MatKeywords:";
                                        for (size_t j = 0; j < std::min<size_t>(kn, 32); ++j) {
                                            if (kp[j]) out << " " << api.String(kp[j]);
                                        }
                                        out << "\n";
                                    }
                                } catch (...) {}
                            }
                        }
                    }
                }
            }
        };

        out << "=== ACTIVE SCENE ACTORS ===\n";
        if (m.find && m.animatorType) {
            void* fa[]{m.animatorType};
            Obj arr = api.Call(m.find, nullptr, fa);
            if (arr) {
                auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
                auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
                int dumped = 0;
                for (size_t i = 0; i < std::min<size_t>(n, 64) && dumped < 6; ++i) {
                    Obj a = ptr[i];
                    if (!Alive(a) || !api.Value<bool>(m.active, a)) continue;
                    Obj ago = api.Call(m.gameObject, a);
                    if (!Alive(ago) || ago == cloneGo) continue;
                    std::string p = PathOf(api.Call(m.transform, a));
                    if (p.find("UICanvasRoot") != std::string::npos || p.find("/Canvas/") != std::string::npos) continue;
                    dumpActor("SCENE", ago, a);
                    ++dumped;
                }
            }
        }
        out << "=== SPAWNED CLONE ===\n";
        dumpActor("SPAWN", cloneGo, cloneAnim);
        WriteFile(L"spawn_debug.txt", out.str());
    } catch (...) {}
}

void RemoveSpawnedCharacter() {
    Obj spAnim = spawnedAnim.Get();
    if (Alive(spAnim) && api.Value<int>(m.id, spAnim) == selectedActorId) {
        ReleaseBoneWrites();
        playing = false;
        activeSlot = -1;
    }
    Obj go = spawnedGo.Get();
    if (Alive(go)) {
        if (m.goSetActive) {
            bool off = false;
            void* a[]{&off};
            try { api.Call(m.goSetActive, go, a); } catch (...) {}
        }
        if (m.objDestroy) {
            void* a[]{go};
            try { api.Call(m.objDestroy, nullptr, a); } catch (...) {}
        }
    }
    actors.erase(std::remove_if(actors.begin(), actors.end(), [](const Actor& a) { return a.isSpawned; }), actors.end());
    spawnedGo = Handle();
    spawnedAnim = Handle();
    spawnedIdentity.clear();
    spawnStatus = "已移除生成角色";
}

bool InstantiateCharacterTemplate(Obj templateGo, const std::string& matchedCid, bool selectAsTarget) {
    if (!Alive(templateGo)) return false;

    // 1. Find active character's layer, parent container (same Unity Scene!), and URP renderingLayerMask
    int anchorLayer = -1;
    Obj anchorParentTf = nullptr;
    uint32_t anchorRenderMask = 0;
    auto inspectAnchor = [&](Obj animObj, Obj ago) {
        if (m.goGetLayer && anchorLayer < 0) anchorLayer = api.Value<int>(m.goGetLayer, ago);
        if (!anchorParentTf) {
            Obj atf = api.Call(m.goTransform, ago);
            Obj ptf = Alive(atf) ? api.Call(m.parent, atf) : nullptr;
            if (Alive(ptf)) {
                Obj pgo = api.Call(m.gameObject, ptf);
                if (Alive(pgo) && (!m.goActiveInHierarchy || api.Value<bool>(m.goActiveInHierarchy, pgo))) {
                    anchorParentTf = ptf;
                }
            }
        }
        if (anchorRenderMask == 0 && m.getCompsInChildren && m.smrType && m.renLayerMaskGet) {
            try {
                bool inc = false;
                void* sa[]{m.smrType, &inc};
                Obj sarr = api.Call(m.getCompsInChildren, animObj, sa);
                if (sarr) {
                    auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
                    auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
                    for (size_t j = 0; j < std::min<size_t>(sn, 16); ++j) {
                        if (Alive(sp[j])) {
                            anchorRenderMask = api.Value<uint32_t>(m.renLayerMaskGet, sp[j]);
                            if (anchorRenderMask != 0) break;
                        }
                    }
                }
            } catch (...) {}
        }
    };
    for (const auto& a : actors) {
        if (!a.isSpawned && Alive(a.animator.Get()) && api.Value<bool>(m.active, a.animator.Get())) {
            Obj anchorGo = api.Call(m.gameObject, a.animator.Get());
            if (Alive(anchorGo)) {
                inspectAnchor(a.animator.Get(), anchorGo);
                break;
            }
        }
    }
    if (anchorLayer < 0 && m.find && m.animatorType && m.goGetLayer) {
        try {
            void* fArgs[]{m.animatorType};
            Obj arr = api.Call(m.find, nullptr, fArgs);
            if (arr) {
                auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
                auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
                for (size_t i = 0; i < std::min<size_t>(n, 256); ++i) {
                    Obj a = ptr[i];
                    if (!Alive(a) || !api.Value<bool>(m.active, a)) continue;
                    Obj ago = api.Call(m.gameObject, a);
                    if (!Alive(ago) || ago == spawnedGo.Get()) continue;
                    int lyr = api.Value<int>(m.goGetLayer, ago);
                    if (lyr == 13 || lyr > 0) {
                        inspectAnchor(a, ago);
                        break;
                    }
                }
            }
        } catch (...) {}
    }

    Obj cam = FindActiveCamera();
    std::string camName = Alive(cam) ? api.String(api.Call(m.name, cam)) : "none";
    int camMask = -1;
    if (Alive(cam) && m.camCullingMask) {
        try { camMask = api.Value<int>(m.camCullingMask, cam); } catch (...) {}
    }

    RemoveSpawnedCharacter();

    void* instArgs[]{templateGo};
    Obj cloneGo = api.Call(m.objInstantiate, nullptr, instArgs);
    if (!Alive(cloneGo)) {
        spawnStatus = "角色模型生成失敗";
        return false;
    }

    int nativeLayer = (m.goGetLayer && Alive(cloneGo)) ? api.Value<int>(m.goGetLayer, cloneGo) : 0;
    // Choose a layer guaranteed to be rendered by the active camera
    int targetLayer = anchorLayer;
    if (targetLayer < 0) {
        if (camMask != -1 && (camMask & (1 << 13))) targetLayer = 13;
        else if (camMask != -1 && (camMask & (1 << nativeLayer))) targetLayer = nativeLayer;
        else if (camMask != -1 && (camMask & 1)) targetLayer = 0;
        else targetLayer = nativeLayer;
    } else if (camMask != -1 && (camMask & (1 << targetLayer)) == 0) {
        if (camMask & (1 << 13)) targetLayer = 13;
        else if (camMask & (1 << nativeLayer)) targetLayer = nativeLayer;
        else if (camMask & 1) targetLayer = 0;
    }

    Obj cloneTf = api.Call(m.goTransform, cloneGo);
    Vec spawnPos{0.f, 0.f, 0.f};
    bool placedAtCam = false;
    if (Alive(cloneTf)) {
        if (m.tfSetParent) {
            Obj targetParent = Alive(anchorParentTf) ? anchorParentTf : nullptr;
            bool worldStays = false;
            void* spArgs[]{targetParent, &worldStays};
            try { api.Call(m.tfSetParent, cloneTf, spArgs); } catch (...) {}
        }
        if (m.setLocalScale) {
            Vec one{1.f, 1.f, 1.f};
            void* scArgs[]{&one};
            try { api.Call(m.setLocalScale, cloneTf, scArgs); } catch (...) {}
        }
        placedAtCam = PlaceInFrontOfCamera(cloneTf, spawnPos);
    }

    bool on = true;
    void* actArgs[]{&on};
    api.Call(m.goSetActive, cloneGo, actArgs);

    // Apply targetLayer recursively so camera culling mask renders the clone
    if (targetLayer >= 0 && m.goSetLayer && Alive(cloneTf)) {
        std::vector<std::pair<Obj, std::string>> allNodes;
        GatherTransforms(cloneTf, "", allNodes);
        for (const auto& [tf, _] : allNodes) {
            if (!Alive(tf)) continue;
            Obj nodeGo = api.Call(m.gameObject, tf);
            if (Alive(nodeGo)) {
                void* lArgs[]{&targetLayer};
                try { api.Call(m.goSetLayer, nodeGo, lArgs); } catch (...) {}
            }
        }
    }

    void* compArgs[]{m.animatorType};
    Obj cloneAnim = api.Call(m.goGetComponent, cloneGo, compArgs);
    if (!Alive(cloneAnim)) {
        if (m.objDestroy) { void* d[]{cloneGo}; api.Call(m.objDestroy, nullptr, d); }
        spawnStatus = "生成物件缺少 Animator 元件";
        return false;
    }
    if (m.behSetEnabled) {
        try { api.Call(m.behSetEnabled, cloneAnim, actArgs); } catch (...) {}
    }
    if (m.animSetCullingMode) {
        int alwaysAnimate = 0;
        void* cmArgs[]{&alwaysAnimate};
        try { api.Call(m.animSetCullingMode, cloneAnim, cmArgs); } catch (...) {}
    }

    // Disable only Ragdoll/IK scripts, keep RoleMeshRes & LODCustomGroup enabled, and trigger LOD0 mesh streaming!
    int disabledScripts = 0;
    Obj lodGroupComp = nullptr;
    if (m.goGetComponents && m.compType && m.behSetEnabled && api.il2cpp_class_get_name) {
        try {
            void* ca[]{m.compType};
            Obj carr = api.Call(m.goGetComponents, cloneGo, ca);
            if (carr) {
                auto cn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(carr) + 24);
                auto cp = reinterpret_cast<Obj*>(static_cast<char*>(carr) + 32);
                bool off = false;
                void* offArgs[]{&off};
                for (size_t k = 0; k < std::min<size_t>(cn, 48); ++k) {
                    if (!Alive(cp[k])) continue;
                    const char* clsn = api.il2cpp_class_get_name(api.il2cpp_object_get_class(cp[k]));
                    if (!clsn) continue;
                    std::string cnStr(clsn);
                    if (cnStr == "LODCustomGroup") {
                        lodGroupComp = cp[k];
                        try { api.Call(m.behSetEnabled, cp[k], actArgs); } catch (...) {}
                    } else if (cnStr == "RoleMeshRes") {
                        try { api.Call(m.behSetEnabled, cp[k], actArgs); } catch (...) {}
                    } else if (cnStr == "RagdollManagerGen" || cnStr == "RagdollMonitor" ||
                               cnStr == "RoleSpawnAnimtionCtrl" || cnStr == "GFAimIK" || cnStr == "LookAtIK") {
                        try {
                            api.Call(m.behSetEnabled, cp[k], offArgs);
                            ++disabledScripts;
                        } catch (...) {}
                    }
                }
            }
        } catch (...) {}
    }

    // Trigger GFL2 LODCustomGroup -> RoleMeshRes to stream LOD 0 meshes from Addressables!
    std::string lodTriggerLog = "none";
    if (Alive(lodGroupComp) && api.il2cpp_class_get_methods && api.il2cpp_method_get_param_count &&
        api.il2cpp_method_get_param && api.il2cpp_method_get_return_type && api.il2cpp_type_get_name) {
        Obj lodCls = api.il2cpp_object_get_class(lodGroupComp);
        Method mSetCam = nullptr, mSetLod2 = nullptr, mSetLod4 = nullptr;
        void* miter = nullptr;
        while (Method meth = api.il2cpp_class_get_methods(lodCls, &miter)) {
            Obj rt = api.il2cpp_method_get_return_type(meth);
            const char* rn = rt ? api.il2cpp_type_get_name(rt) : nullptr;
            if (!rn || std::string(rn) != "System.Void") continue;
            uint32_t pc = api.il2cpp_method_get_param_count(meth);
            auto ptype = [&](uint32_t idx) -> std::string {
                Obj pt = api.il2cpp_method_get_param(meth, idx);
                const char* pn = pt ? api.il2cpp_type_get_name(pt) : nullptr;
                return pn ? std::string(pn) : "";
            };
            if (pc == 1 && ptype(0) == "UnityEngine.Camera") mSetCam = meth;
            else if (pc == 2 && ptype(0) == "System.Int32" && ptype(1) == "System.Action") mSetLod2 = meth;
            else if (pc == 4 && ptype(0) == "System.Int32" && ptype(1) == "System.Boolean" &&
                     ptype(2) == "System.Boolean" && ptype(3) == "System.Action") mSetLod4 = meth;
        }
        lodTriggerLog.clear();
        if (mSetCam && Alive(cam)) {
            void* a[]{cam};
            try { api.Call(mSetCam, lodGroupComp, a); lodTriggerLog += "SetCam=ok "; }
            catch (const std::exception& ex) { lodTriggerLog += std::string("SetCam=err(") + ex.what() + ") "; }
        }
        if (mSetLod2) {
            int lod0 = 0;
            Obj nullAct = nullptr;
            void* a[]{&lod0, nullAct};
            try { api.Call(mSetLod2, lodGroupComp, a); lodTriggerLog += "SetLod2(0)=ok "; }
            catch (const std::exception& ex) { lodTriggerLog += std::string("SetLod2=err(") + ex.what() + ") "; }
        }
        if (mSetLod4) {
            int lod0 = 0;
            bool b1 = true, b2 = true;
            Obj nullAct = nullptr;
            void* a[]{&lod0, &b1, &b2, nullAct};
            try { api.Call(mSetLod4, lodGroupComp, a); lodTriggerLog += "SetLod4(0,1,1)=ok"; }
            catch (const std::exception& ex) { lodTriggerLog += std::string("SetLod4=err(") + ex.what() + ")"; }
        }
        Log("LODCustomGroup trigger for " + matchedCid + ": " + lodTriggerLog);
    }

    // Ensure SkinnedMeshRenderers with actual loaded meshes (prefer LOD0, fallback to LOD1 if LOD0 has null mesh!) are enabled
    int enabledRenderers = 0;
    if (m.getCompsInChildren && m.smrType) {
        try {
            bool includeInactive = true;
            void* smrArgs[]{m.smrType, &includeInactive};
            Obj smrArr = api.Call(m.getCompsInChildren, cloneAnim, smrArgs);
            if (smrArr) {
                auto smrCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(smrArr) + 24);
                auto smrs = reinterpret_cast<Obj*>(static_cast<char*>(smrArr) + 32);
                bool off = false;
                void* offArgs[]{&off};

                // Check whether any LOD0 has a non-null mesh; if NOT, allow LOD1 (fixes RAM clones like Dorm Nemesis!)
                bool anyLod0HasMesh = false;
                for (size_t i = 0; i < std::min<size_t>(smrCount, 128); ++i) {
                    if (!Alive(smrs[i])) continue;
                    std::string lowR = GflRoster::Lower(api.String(api.Call(m.name, smrs[i])));
                    if (lowR.find("_lod0") != std::string::npos && m.smrSharedMesh) {
                        Obj mesh = api.Call(m.smrSharedMesh, smrs[i]);
                        if (Alive(mesh)) { anyLod0HasMesh = true; break; }
                    }
                }

                for (size_t i = 0; i < std::min<size_t>(smrCount, 128); ++i) {
                    Obj smr = smrs[i];
                    if (!Alive(smr)) continue;
                    std::string lowR = GflRoster::Lower(api.String(api.Call(m.name, smr)));
                    bool hasMesh = m.smrSharedMesh ? Alive(api.Call(m.smrSharedMesh, smr)) : true;
                    bool isLod1 = (lowR.find("_lod1") != std::string::npos);
                    bool skip = (lowR.find("_lod2") != std::string::npos ||
                                 lowR.find("_lod3") != std::string::npos ||
                                 lowR.find("_lodm0") != std::string::npos ||
                                 lowR.find("hpmesh") != std::string::npos ||
                                 (isLod1 && (anyLod0HasMesh || !hasMesh)));
                    if (skip) {
                        if (m.rendererSetEnabled) api.Call(m.rendererSetEnabled, smr, offArgs);
                        continue;
                    }
                    Obj curTf = api.Call(m.transform, smr);
                    for (int depth = 0; depth < 16 && Alive(curTf); ++depth) {
                        Obj curGo = api.Call(m.gameObject, curTf);
                        if (Alive(curGo)) api.Call(m.goSetActive, curGo, actArgs);
                        if (curTf == cloneTf) break;
                        curTf = api.Call(m.parent, curTf);
                    }
                    if (m.rendererSetEnabled) api.Call(m.rendererSetEnabled, smr, actArgs);
                    if (m.renForceOffSet) {
                        try { api.Call(m.renForceOffSet, smr, offArgs); } catch (...) {}
                    }
                    if (anchorRenderMask != 0 && m.renLayerMaskSet) {
                        void* rlmArgs[]{&anchorRenderMask};
                        try { api.Call(m.renLayerMaskSet, smr, rlmArgs); } catch (...) {}
                    }
                    if (m.smrSetUpdateOffscreen) {
                        try { api.Call(m.smrSetUpdateOffscreen, smr, actArgs); } catch (...) {}
                    }
                    ++enabledRenderers;
                }
            }
        } catch (...) {}
    }

    // Re-apply camera-front position after activation in case Animator/OnEnable shifted root
    if (Alive(cloneTf)) placedAtCam = PlaceInFrontOfCamera(cloneTf, spawnPos) || placedAtCam;

    WriteSpawnDiagnostics(cloneGo, cloneAnim, cam);
    spawnCheckCountdown = 30;

    int cloneId = api.Value<int>(m.id, cloneAnim);
    std::string cloneName = api.String(api.Call(m.name, cloneAnim));
    std::string clonePath = PathOf(api.Call(m.transform, cloneAnim));
    bool actInHier = (m.goActiveInHierarchy && Alive(cloneGo)) ? api.Value<bool>(m.goActiveInHierarchy, cloneGo) : true;

    spawnedGo = Handle(cloneGo);
    spawnedAnim = Handle(cloneAnim);
    spawnedIdentity = matchedCid;
    actors.push_back({cloneId, Handle(cloneAnim), cloneName + " [生成]", clonePath, true, true});

    if (selectAsTarget) {
        selectedActorId = cloneId;
        selectedActorName = matchedCid;
        ScanBonesForSelected();
    }
    spawnStatus = "已生成於鏡頭前並設為目標：" + GflRoster::DisplayName(matchedCid);
    statusMessage = spawnStatus;
    Log("Spawned character: " + matchedCid + " id=" + std::to_string(cloneId) +
        " freecam=" + std::to_string(freeCamEnabled ? 1 : 0) +
        " cam=" + camName + " mask=" + std::to_string(camMask) +
        " lyr=" + std::to_string(targetLayer) + " active=" + std::to_string(actInHier ? 1 : 0) +
        " smr=" + std::to_string(enabledRenderers) + " disScripts=" + std::to_string(disabledScripts) +
        " pos=(" + std::to_string(spawnPos.x) + "," + std::to_string(spawnPos.y) + "," + std::to_string(spawnPos.z) + ")");
    return true;
}

void PumpSpawnCheck() {
    if (spawnCheckCountdown <= 0) return;
    if (--spawnCheckCountdown > 0) return;
    Obj go = spawnedGo.Get();
    Obj anim = spawnedAnim.Get();
    if (!Alive(go) || !Alive(anim)) {
        Log("PostSpawn(+30f): spawnedGo destroyed or null!");
        return;
    }
    try {
        Obj tf = api.Call(m.goTransform, go);
        Vec wp = Alive(tf) ? api.Value<Vec>(m.position, tf) : Vec{};
        Vec ls = (Alive(tf) && m.localScale) ? api.Value<Vec>(m.localScale, tf) : Vec{1, 1, 1};
        bool aih = m.goActiveInHierarchy ? api.Value<bool>(m.goActiveInHierarchy, go) : true;
        int smrEn = 0, smrTot = 0, smrVis = 0, smrForceOff = 0, totalVerts = 0;
        if (m.getCompsInChildren && m.smrType) {
            bool inc = true;
            void* sa[]{m.smrType, &inc};
            Obj sarr = api.Call(m.getCompsInChildren, anim, sa);
            if (sarr) {
                auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
                auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
                for (size_t k = 0; k < std::min<size_t>(sn, 64); ++k) {
                    if (!Alive(sp[k])) continue;
                    std::string lowR = GflRoster::Lower(api.String(api.Call(m.name, sp[k])));
                    if (lowR.find("hpmesh") != std::string::npos) continue;
                    ++smrTot;
                    bool en = !m.rendererGetEnabled || api.Value<bool>(m.rendererGetEnabled, sp[k]);
                    if (en) {
                        ++smrEn;
                        if (m.smrSharedMesh && m.meshVertCount) {
                            try {
                                Obj mesh = api.Call(m.smrSharedMesh, sp[k]);
                                if (Alive(mesh)) totalVerts += api.Value<int>(m.meshVertCount, mesh);
                            } catch (...) {}
                        }
                    }
                    if (m.renIsVisible && api.Value<bool>(m.renIsVisible, sp[k])) ++smrVis;
                    if (m.renForceOffGet && api.Value<bool>(m.renForceOffGet, sp[k])) ++smrForceOff;
                }
            }
        }
        std::string rootInfo = "none";
        auto it = boneByNameLower.find("rootm");
        if (it == boneByNameLower.end()) it = boneByNameLower.find("root");
        if (it != boneByNameLower.end() && it->second < scannedBones.size()) {
            Obj rtf = scannedBones[it->second].transform.Get();
            if (Alive(rtf)) {
                Vec rwp = api.Value<Vec>(m.position, rtf);
                Vec rls = m.localScale ? api.Value<Vec>(m.localScale, rtf) : Vec{1, 1, 1};
                rootInfo = "pos=(" + std::to_string(rwp.x) + "," + std::to_string(rwp.y) + "," + std::to_string(rwp.z) +
                           ") scale=(" + std::to_string(rls.x) + "," + std::to_string(rls.y) + "," + std::to_string(rls.z) + ")";
            }
        }
        Log("PostSpawn(+30f): " + spawnedIdentity + " active=" + std::to_string(aih ? 1 : 0) +
            " smr=" + std::to_string(smrEn) + "/" + std::to_string(smrTot) +
            " verts=" + std::to_string(totalVerts) +
            " vis=" + std::to_string(smrVis) + " forceOff=" + std::to_string(smrForceOff) +
            " goPos=(" + std::to_string(wp.x) + "," + std::to_string(wp.y) + "," + std::to_string(wp.z) + ")" +
            " Root_M=" + rootInfo);
    } catch (...) {}
}

bool RequestAddressableLoad(const std::string& cid, bool selectAsTarget) {
    if (!AddressablesAvailable()) return false;
    if (!addressablesScanned) ScanAddressablesCatalog();

    Obj loc = nullptr;
    std::string matchedCid = cid;
    std::string matchedKey;
    auto it = addressableLocations.find(cid);
    if (it != addressableLocations.end() && it->second.location.Get()) {
        loc = it->second.location.Get();
        matchedKey = it->second.primaryKey;
    } else {
        std::string low = GflRoster::Lower(cid);
        int bestScore = -1;
        for (const auto& [k, entry] : addressableLocations) {
            if (GflRoster::Lower(k).starts_with(low) && entry.location.Get() && entry.score > bestScore) {
                loc = entry.location.Get();
                matchedCid = k;
                matchedKey = entry.primaryKey;
                bestScore = entry.score;
            }
        }
    }
    if (!loc) return false;

    Obj resMgr = api.Call(m.addrResMgr);
    if (!resMgr) return false;

    bool releaseOnFail = true;
    void* args[]{loc, m.goType, &releaseOnFail};
    Obj boxedOp = api.Call(m.resProvide, resMgr, args);
    if (!boxedOp) return false;

    pendingAddrLoad.active = true;
    pendingAddrLoad.boxedHandle = Handle(boxedOp);
    pendingAddrLoad.canonicalId = matchedCid;
    pendingAddrLoad.selectAsTarget = selectAsTarget;
    pendingAddrLoad.startedAt = GetTickCount64();

    spawnStatus = "正在從磁碟載入角色模型：" + GflRoster::DisplayName(matchedCid) + "…";
    statusMessage = spawnStatus;
    Log("Addressables ProvideResource started for " + matchedCid + " key=" + matchedKey);
    return true;
}

void PumpPendingAddressableLoad() {
    if (!pendingAddrLoad.active) return;
    Obj boxed = pendingAddrLoad.boxedHandle.Get();
    if (!boxed) {
        pendingAddrLoad.active = false;
        spawnStatus = "磁碟角色載入控制碼失效";
        return;
    }
    if (GetTickCount64() - pendingAddrLoad.startedAt > 30000) {
        pendingAddrLoad.active = false;
        pendingAddrLoad.boxedHandle = Handle();
        spawnStatus = "磁碟角色載入逾時：" + pendingAddrLoad.canonicalId;
        Log(spawnStatus);
        return;
    }

    try {
        void* unboxed = api.il2cpp_object_unbox(boxed);
        bool done = api.Value<bool>(m.opIsDone, unboxed);
        if (!done) return;

        Obj resultObj = api.Call(m.opResult, unboxed);
        std::string cid = pendingAddrLoad.canonicalId;
        bool sel = pendingAddrLoad.selectAsTarget;
        Handle keepHandle = std::move(pendingAddrLoad.boxedHandle);
        pendingAddrLoad.active = false;

        if (!Alive(resultObj)) {
            spawnStatus = "磁碟角色載入完成但物件為空：" + cid;
            statusMessage = spawnStatus;
            Log(spawnStatus);
            return;
        }

        loadedAddrOps.push_back(std::move(keepHandle));
        spawnTemplates[cid] = Handle(resultObj);
        rosterWhitelist.RegisterDiscovered(cid);
        Log("Addressables loaded prefab for " + cid + "; instantiating now");
        InstantiateCharacterTemplate(resultObj, cid, sel);
    } catch (const std::exception& ex) {
        pendingAddrLoad.active = false;
        pendingAddrLoad.boxedHandle = Handle();
        spawnStatus = std::string("磁碟載入例外：") + ex.what();
        statusMessage = spawnStatus;
        Log(spawnStatus);
    }
}

bool SpawnCharacterById(const std::string& requestedId, bool selectAsTarget) {
    std::string cid = GflRoster::CanonicalId(requestedId);
    if (cid.empty()) {
        spawnStatus = "請先選擇要生成的角色";
        return false;
    }
    if (!rosterWhitelist.Allows(cid)) {
        spawnStatus = "此角色不在角色白名單中：" + cid;
        return false;
    }
    if (!m.objInstantiate || !m.goSetActive || !m.goTransform || !m.goGetComponent) {
        spawnStatus = "Unity 物件生成 API 不可用";
        return false;
    }

    if (spawnTemplates.empty() && !addressablesScanned) ScanSpawnTemplates();

    Obj templateGo = nullptr;
    std::string matchedCid = cid;
    auto it = spawnTemplates.find(cid);
    if (it != spawnTemplates.end() && Alive(it->second.Get())) {
        templateGo = it->second.Get();
    } else {
        std::string low = GflRoster::Lower(cid);
        for (const auto& [k, h] : spawnTemplates) {
            if (GflRoster::Lower(k).starts_with(low) && Alive(h.Get())) {
                templateGo = h.Get();
                matchedCid = k;
                break;
            }
        }
    }
    if (Alive(templateGo)) {
        return InstantiateCharacterTemplate(templateGo, matchedCid, selectAsTarget);
    }

    // Not in RAM -> try GFL2 ResSys first, then Unity Addressables!
    if (TryLoadViaResSys(cid, selectAsTarget)) {
        return true;
    }
    if (RequestAddressableLoad(cid, selectAsTarget)) {
        return true;
    }

    spawnStatus = "尚未綁定此角色載入器（已輸出 gfl2_res_api.txt）：" + cid;
    statusMessage = spawnStatus;
    return false;
}

bool EnsureTargetForPlayback(const std::string& targetName) {
    if (targetName.empty()) return FindSelectedAnimator() != nullptr;
    std::string wantCid = GflRoster::CanonicalId(targetName);

    // Prefer already-spawned matching character, then any active matching character in scene
    for (const auto& a : actors) {
        if (a.isSpawned && GflRoster::CanonicalId(a.name) == wantCid && Alive(a.animator.Get())) {
            if (selectedActorId != a.id) {
                selectedActorId = a.id;
                selectedActorName = wantCid;
                ScanBonesForSelected();
            }
            return true;
        }
    }
    for (const auto& a : actors) {
        if (GflRoster::CanonicalId(a.name) == wantCid && Alive(a.animator.Get())) {
            if (selectedActorId != a.id) {
                selectedActorId = a.id;
                selectedActorName = wantCid;
                ScanBonesForSelected();
            }
            return true;
        }
    }

    // Not currently active -> auto-spawn if allowed by whitelist!
    if (rosterWhitelist.Allows(wantCid)) {
        if (SpawnCharacterById(wantCid, true)) return true;
    }
    return FindSelectedAnimator() != nullptr;
}

void TriggerSlot(int idx) {
    if (idx < 0 || idx >= 9) return;
    if (activeSlot == idx && playing) {
        playing = false;
        activeSlot = -1;
        statusMessage = "已停止快捷鍵插槽 " + std::to_string(idx + 1);
        return;
    }
    const auto& s = presetLib.slots[idx];
    if (!s.enabled || s.pairId.empty()) {
        statusMessage = "插槽 " + std::to_string(idx + 1) + " 尚未指派配對動畫";
        return;
    }
    GflPresets::Calibration cal;
    if (!presetLib.Resolve(s.pairId, selectedActorName, cal)) {
        statusMessage = "此配對不支援目前角色（可開啟角色動畫互用）";
        return;
    }
    EnsureTargetForPlayback(cal.target);
    selectedPairId = s.pairId;
    activeSlot = idx;
    ApplyCalibration(cal, true);
    statusMessage = "正在播放插槽 " + std::to_string(idx + 1);
}

void PumpNumpadHotkeys() {
    if (!GameFocused() || GflPanel::Editing()) {
        prevNumpadKeys.fill(false);
        return;
    }
    bool numLock = (GetKeyState(VK_NUMLOCK) & 1) != 0;
    if (!numLock) return;
    for (int i = 0; i < 9; ++i) {
        bool down = (GetAsyncKeyState(VK_NUMPAD1 + i) & 0x8000) != 0;
        if (down && !prevNumpadKeys[i]) TriggerSlot(i);
        prevNumpadKeys[i] = down;
    }
}

void ProcessCommand(const GflPanel::Command& cmd) {
    using A = GflPanel::Action;
    switch (cmd.action) {
    case A::ScanActors:
        hasConnected = true;
        ScanActors();
        break;
    case A::SelectActor:
        selectedActorId = cmd.index;
        selectedActorName = cmd.text;
        playing = false;
        activeSlot = -1;
        ScanBonesForSelected();
        break;
    case A::ImportSelectTarget:
        importTargetId = cmd.text;
        // Flow: spawn character first (if not on screen) -> select & use her as active target!
        if (!EnsureTargetForPlayback(cmd.text)) {
            statusMessage = "此角色尚未載入快取，請先在圖鑑／整備室點開看過一次：" + cmd.text;
        } else {
            statusMessage = "已生成並切換為匯入目標角色：" + selectedActorName;
        }
        break;
    case A::ImportAnimFile:
        if (!importTargetId.empty() && !FindSelectedAnimator()) {
            EnsureTargetForPlayback(importTargetId);
        }
        StartAsyncVmdFbxImport(cmd.text);
        break;
    case A::ImportAnimJson: {
        try {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, cmd.text.c_str(), int(cmd.text.size()), nullptr, 0);
            std::wstring pW(wlen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, cmd.text.c_str(), int(cmd.text.size()), pW.data(), wlen);
            fs::path src(pW);
            std::ifstream in(src, std::ios::binary);
            nlohmann::json j;
            in >> j;
            GflAnim::Clip clip;
            if (!clip.Read(j)) throw std::runtime_error("無效的動畫 JSON 格式");
            fs::create_directories(ClipsDir());
            fs::path dest = ClipsDir() / (std::wstring(clip.id.begin(), clip.id.end()) + L".json");
            if (cmd.index == 0) {
                std::ofstream out(dest, std::ios::binary);
                out << clip.Encode().dump(2);
            }
            clips.erase(std::remove_if(clips.begin(), clips.end(), [&](const GflAnim::Clip& c) { return c.id == clip.id; }), clips.end());
            clips.push_back(clip);
            selectedMotion = "clip:" + clip.id;
            playbackDuration = clip.duration;
            rangeStart = 0.f;
            rangeEnd = clip.duration;
            playbackTime = 0.f;
            statusMessage = "已匯入動畫：" + clip.name;
        } catch (const std::exception& ex) {
            statusMessage = std::string("匯入失敗：") + ex.what();
        }
        break;
    }
    case A::DeleteClip: {
        clips.erase(std::remove_if(clips.begin(), clips.end(), [&](const GflAnim::Clip& c) { return c.id == cmd.text; }), clips.end());
        std::error_code ec;
        fs::remove(ClipsDir() / (std::wstring(cmd.text.begin(), cmd.text.end()) + L".json"), ec);
        if (selectedMotion == "clip:" + cmd.text) { playing = false; selectedMotion = "builtin:raise_both"; playbackDuration = 0.f; }
        statusMessage = "已刪除動畫";
        break;
    }
    case A::SelectMotion:
        selectedMotion = cmd.text;
        playbackTime = 0.f;
        if (const auto* clip = FindClip(selectedMotion)) {
            playbackDuration = clip->duration;
            rangeStart = 0.f;
            rangeEnd = clip->duration;
        } else {
            playbackDuration = 0.f;
        }
        break;
    case A::ToggleLoop: loopEnabled = !loopEnabled; break;
    case A::SetSpeed: playbackSpeed = std::clamp(cmd.value, 0.2f, 2.0f); break;
    case A::PlayMotion:
        if (!FindSelectedAnimator() && !spawnSelected.empty() && rosterWhitelist.Allows(spawnSelected)) {
            SpawnCharacterById(spawnSelected, true);
        }
        if (scannedBones.empty() && selectedActorId != 0) ScanBonesForSelected();
        playing = true;
        paused = false;
        statusMessage = "正在播放動畫";
        break;
    case A::StopMotion:
        playing = false;
        paused = false;
        activeSlot = -1;
        statusMessage = "已停止動畫";
        break;
    case A::TogglePause: paused = !paused; break;
    case A::SeekTime:
        playbackTime = std::clamp(cmd.value, 0.f, std::max(0.f, playbackDuration));
        paused = true;
        playing = true;
        break;
    case A::StepFrame:
        playbackTime = std::clamp(playbackTime + cmd.index * (1.f / 30.f), 0.f, std::max(0.f, playbackDuration));
        paused = true;
        playing = true;
        break;
    case A::MarkIn: rangeStart = std::clamp(playbackTime, 0.f, std::max(0.f, rangeEnd - 0.2f)); break;
    case A::MarkOut: rangeEnd = std::clamp(playbackTime, std::min(playbackDuration, rangeStart + 0.2f), playbackDuration); break;
    case A::ToggleRangeLoop: rangeLoop = !rangeLoop; break;
    case A::ResetRange: rangeStart = 0.f; rangeEnd = playbackDuration; rangeLoop = false; break;
    case A::SaveSlice:
    case A::ExportSlice: {
        if (const auto* clip = FindClip(selectedMotion)) {
            try {
                float s = rangeStart;
                float e = (rangeEnd > s + 0.2f) ? rangeEnd : clip->duration;
                std::string newId = "slice_" + std::to_string(GetTickCount64());
                std::string sliceName = (cmd.action == A::SaveSlice && !cmd.text.empty()) ? cmd.text : (clip->name + " (clip)");
                auto slicedJson = GflAnim::Slice(*clip, s, e, newId, sliceName);
                if (cmd.action == A::SaveSlice) {
                    fs::create_directories(ClipsDir());
                    std::ofstream out(ClipsDir() / (std::wstring(newId.begin(), newId.end()) + L".json"), std::ios::binary);
                    out << slicedJson.dump(2);
                    GflAnim::Clip nc;
                    if (nc.Read(slicedJson)) clips.push_back(std::move(nc));
                    statusMessage = "已保存動畫片段：" + sliceName;
                } else {
                    int wlen = MultiByteToWideChar(CP_UTF8, 0, cmd.text.c_str(), int(cmd.text.size()), nullptr, 0);
                    std::wstring pW(wlen, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, cmd.text.c_str(), int(cmd.text.size()), pW.data(), wlen);
                    std::ofstream out(fs::path(pW), std::ios::binary);
                    out << slicedJson.dump(2);
                    statusMessage = "已匯出動畫片段 JSON";
                }
            } catch (const std::exception& ex) {
                statusMessage = ex.what();
            }
        }
        break;
    }
    case A::ScanBones: ScanBonesForSelected(); break;
    case A::SetBoneValue: {
        auto vals = boneSettings.Get(cmd.text);
        if (cmd.index >= 0 && cmd.index < 9) {
            vals[cmd.index] = cmd.value;
            boneSettings.Set(cmd.text, vals);
        }
        break;
    }
    case A::ResetBones:
        boneSettings.Reset();
        statusMessage = "已還原全部骨架預設值";
        break;
    case A::PairCreate: {
        std::string name = selectedActorName.empty() ? selectedMotion : (selectedActorName + " · " + selectedMotion);
        if (const auto* clip = FindClip(selectedMotion)) name = clip->name;
        selectedPairId = presetLib.Create(CaptureCurrentCalibration(), name);
        SavePresetsToDisk();
        statusMessage = "已建立配對動畫：" + name;
        break;
    }
    case A::PairUpdateRole:
        if (presetLib.UpsertRole(selectedPairId, CaptureCurrentCalibration())) {
            SavePresetsToDisk();
            statusMessage = "已更新當前角色配對參數";
        }
        break;
    case A::PairSelect: {
        selectedPairId = cmd.text;
        GflPresets::Calibration cal;
        if (presetLib.Resolve(selectedPairId, selectedActorName, cal)) {
            ApplyCalibration(cal, false);
            statusMessage = "已載入配對參數";
        }
        break;
    }
    case A::PairRename:
        if (presetLib.Rename(cmd.text, cmd.extraText)) {
            SavePresetsToDisk();
            statusMessage = "已重新命名配對";
        }
        break;
    case A::PairDelete:
        if (presetLib.Delete(cmd.text)) {
            if (selectedPairId == cmd.text) selectedPairId.clear();
            SavePresetsToDisk();
            statusMessage = "已刪除配對動畫";
        }
        break;
    case A::PairToggleReuse:
        presetLib.allowReuse = !presetLib.allowReuse;
        SavePresetsToDisk();
        break;
    case A::SlotAssign:
        if (cmd.index >= 0 && cmd.index < 9) {
            presetLib.slots[cmd.index].pairId = cmd.text;
            presetLib.slots[cmd.index].enabled = !cmd.text.empty();
            SavePresetsToDisk();
        }
        break;
    case A::SlotTrigger:
        TriggerSlot(cmd.index);
        break;
    case A::SavePresets:
        SavePresetsToDisk();
        statusMessage = "已保存配對與快捷鍵設定";
        break;
    case A::FreeCamToggle:
        if (freeCamEnabled) StopFreeCamera();
        else BeginFreeCamera();
        break;
    case A::FreeCamReset: ResetFreeCamera(); break;
    case A::FreeCamHideUi:
        freeCamHideUi = !freeCamHideUi;
        if (freeCamEnabled) PumpFreecamUi();
        break;
    case A::FreeCamHotkey:
        if (GflFreeCamera::ValidHotkey(cmd.index)) freeCamHotkey = cmd.index;
        break;
    case A::ExtScan:
        extScan = GflExternalModels::ScanModsFolder(ModsDir());
        extStatus = "已掃描 " + std::to_string(extScan.mods.size()) + " 個外部模型";
        break;
    case A::ExtToggleMod:
        if (cmd.index >= 0 && cmd.index < int(extScan.mods.size())) {
            std::string err;
            if (GflExternalModels::ToggleModEnabled(extScan.mods[cmd.index], err)) {
                extScan = GflExternalModels::ScanModsFolder(ModsDir());
                extStatus = "已切換外型開關，請按 F10 重載生效";
            } else {
                extStatus = "切換失敗：" + err;
            }
        }
        break;
    case A::ExtSetControl: {
        int mi = (cmd.index >> 16) & 0xFFFF;
        int ci = cmd.index & 0xFFFF;
        if (mi >= 0 && mi < int(extScan.mods.size()) && ci >= 0 && ci < int(extScan.mods[mi].controls.size())) {
            auto& c = extScan.mods[mi].controls[ci];
            c.value = std::clamp(cmd.value, c.low, c.high);
            if (c.integer) c.value = std::round(c.value);
            c.dirty = true;
        }
        break;
    }
    case A::ExtSaveBridge: {
        std::string err;
        if (GflExternalModels::WriteControlBridge(extScan, err)) {
            extScan.bridgePresent = true;
            extStatus = "已寫入 GAI.ExternalControls.ini，正在送出 F10 重載";
            SendReloadF10();
        } else {
            extStatus = err;
        }
        break;
    }
    case A::ExtRemoveBridge:
        GflExternalModels::RemoveControlBridge(ModsDir());
        extScan.bridgePresent = false;
        extStatus = "已移除參數橋接檔，按 F10 還原";
        break;
    case A::ExtReloadF10:
        SendReloadF10();
        extStatus = "已送出 F10 重載 3DMigoto 外型";
        break;
    case A::SpawnScanTemplates:
        addressablesScanned = false;
        ScanSpawnTemplates();
        break;
    case A::SpawnSelect:
        spawnSelected = cmd.text;
        break;
    case A::SpawnCreate:
        SpawnCharacterById(spawnSelected, true);
        break;
    case A::SpawnMoveToCamera: {
        Obj go = spawnedGo.Get();
        Obj tf = Alive(go) && m.goTransform ? api.Call(m.goTransform, go) : nullptr;
        Vec p{};
        if (Alive(tf) && PlaceInFrontOfCamera(tf, p)) {
            spawnStatus = "已將生成角色移至鏡頭正前方";
            statusMessage = spawnStatus;
        } else {
            spawnStatus = "無法取得目前相機或生成角色";
        }
        break;
    }
    case A::SpawnRemove:
        RemoveSpawnedCharacter();
        break;
    case A::WhitelistToggle:
        rosterWhitelist.Toggle(cmd.text);
        break;
    case A::WhitelistSave:
        SaveWhitelistToDisk();
        spawnStatus = "已儲存角色白名單設定";
        break;
    case A::UiMode: break;
    }
}

void PublishSnapshot() {
    GflPanel::Snapshot s;
    s.ready = true;
    s.hasConnected = hasConnected;
    s.status = statusMessage;
    s.selectedActorId = selectedActorId;
    s.selectedActorName = selectedActorName;
    for (const auto& a : actors) s.actors.push_back({a.id, a.name, a.path, a.hasSkinnedMesh, a.isSpawned});
    for (const auto& c : clips) s.clips.push_back({c.id, c.name, c.duration});
    s.selectedMotion = selectedMotion;
    s.playing = playing;
    s.paused = paused;
    s.loop = loopEnabled;
    s.speed = playbackSpeed;
    s.time = playbackTime;
    s.duration = playbackDuration;
    s.rangeStart = rangeStart;
    s.rangeEnd = rangeEnd;
    s.rangeLoop = rangeLoop;
    s.importing = importInProgress.load();

    for (const auto& b : scannedBones) {
        s.bones.push_back({b.key, b.name, b.group, boneSettings.Get(b.key)});
    }

    for (const auto& p : presetLib.pairs) {
        s.pairs.push_back({p.id, p.name, p.variants.contains(selectedActorName)});
    }
    s.selectedPairId = selectedPairId;
    s.selectedPairHasRole = presetLib.HasRole(selectedPairId, selectedActorName);
    s.allowReuse = presetLib.allowReuse;
    s.activeSlot = activeSlot;
    for (int i = 0; i < 9; ++i) {
        s.slots[i].enabled = presetLib.slots[i].enabled;
        s.slots[i].pairId = presetLib.slots[i].pairId;
        if (const auto* p = presetLib.Find(presetLib.slots[i].pairId)) s.slots[i].pairName = p->name;
    }

    s.freeCamEnabled = freeCamEnabled;
    s.freeCamHideUi = freeCamHideUi;
    s.freeCamHotkey = freeCamHotkey;
    s.freeCamStatus = freeCamStatus;

    // External Models
    s.extStatus = extStatus;
    s.extBridgePresent = extScan.bridgePresent;
    for (int mi = 0; mi < int(extScan.mods.size()); ++mi) {
        const auto& mod = extScan.mods[mi];
        GflPanel::ExtModInfo info;
        info.index = mi;
        info.name = mod.displayName;
        info.character = mod.character;
        info.enabled = mod.enabled;
        info.iniCount = mod.iniCount;
        for (int ci = 0; ci < int(mod.controls.size()); ++ci) {
            const auto& c = mod.controls[ci];
            info.controls.push_back({mi, ci, c.name, c.low, c.high, c.value, c.integer, c.dirty});
        }
        s.extMods.push_back(std::move(info));
    }

    // Character Spawn & Whitelist
    for (const auto& r : rosterWhitelist.BuildRoster()) {
        s.roster.push_back({r.id, r.label, r.loadedInMemory, r.enabled});
    }
    for (const auto& [cid, _] : spawnTemplates) {
        if (rosterWhitelist.Allows(cid)) s.spawnChoices.push_back(cid);
    }
    s.spawnSelected = spawnSelected;
    s.spawnedIdentity = spawnedIdentity;
    s.spawnStatus = spawnStatus;
    s.importTargetId = importTargetId;

    std::lock_guard<std::mutex> lock(uiMutex);
    uiSnapshot = std::move(s);
}

GflPanel::Snapshot ReadSnapshotCb() {
    std::lock_guard<std::mutex> lock(uiMutex);
    return uiSnapshot;
}

void ExecCommandCb(GflPanel::Command cmd) {
    std::lock_guard<std::mutex> lock(uiMutex);
    pendingCommands.push_back(std::move(cmd));
}

void Tick() {
    if (faulted) return;
    try {
        int frame = api.Value<int>(m.frame);
        if (frame == lastFrame) return;
        lastFrame = frame;

        float dt = m.unscaledDelta ? api.Value<float>(m.unscaledDelta) : (1.f / 60.f);
        if (!std::isfinite(dt) || dt <= 0.f || dt > 0.25f) dt = 1.f / 60.f;

        // Drain UI commands on Unity main thread
        std::deque<GflPanel::Command> batch;
        {
            std::lock_guard<std::mutex> lock(uiMutex);
            batch.swap(pendingCommands);
        }
        for (const auto& cmd : batch) ProcessCommand(cmd);

        PumpPendingAddressableLoad();
        PumpSpawnCheck();
        PumpNumpadHotkeys();
        ApplyPoseAndBones(dt);
        PumpFreeCamera(dt);
        PublishSnapshot();

        auto now = GetTickCount64();
        if (now - lastStatusWrite >= 1000) {
            WriteFile(L"status.ini", "state=ready\nmessage=" + statusMessage +
                                     "\npid=" + std::to_string(GetCurrentProcessId()) +
                                     "\nactor=" + std::to_string(selectedActorId) + "\n");
            lastStatusWrite = now;
        }
    } catch (const std::exception& ex) {
        try { ReleaseBoneWrites(); StopFreeCamera(); } catch (...) {}
        faulted = true;
        Log(ex.what());
        WriteFile(L"status.ini", std::string("state=error\nmessage=") + ex.what() +
                                 "\npid=" + std::to_string(GetCurrentProcessId()) + "\n");
    }
}

void NativeFault() {
    faulted = true;
    Log("Native API fault; runtime paused for this process");
    WriteFile(L"status.ini", "state=error\nmessage=Native API fault; inspect runtime.log\npid=" +
                             std::to_string(GetCurrentProcessId()) + "\n");
}

void SafeTick() {
    __try { Tick(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NativeFault(); }
}

using RenderCallback = void(*)(Method);
RenderCallback originalRender = nullptr;
std::atomic_bool renderReady{false};

void RenderEntry(Method method) {
    originalRender(method);
    if (renderReady.load(std::memory_order_acquire)) SafeTick();
}

void StartNativeRender() {
    Progress(6, "準備 Unity 原生渲染回呼與遊戲內面板");
    m.Init();
    LoadClipsAndPresets();
    auto method = api.Get(api.Class("UnityEngine", "Application"), "InvokeOnBeforeRender", 0);
    auto entry = *static_cast<void**>(method);
    if (!entry) throw std::runtime_error("Unity render callback has no native entry");

    auto status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) throw std::runtime_error(MH_StatusToString(status));
    status = MH_CreateHook(entry, reinterpret_cast<void*>(&RenderEntry), reinterpret_cast<void**>(&originalRender));
    if (status != MH_OK) throw std::runtime_error(MH_StatusToString(status));

    GflPanel::Start(&ReadSnapshotCb, &ExecCommandCb);

    WriteFile(L"status.ini", "state=waiting\nmessage=已就緒，進入遊戲後按 Num0 開啟 GAI 面板\npid=" +
                             std::to_string(GetCurrentProcessId()) + "\n");
    renderReady.store(true, std::memory_order_release);
    status = MH_EnableHook(entry);
    if (status != MH_OK) {
        renderReady = false;
        MH_RemoveHook(entry);
        throw std::runtime_error(MH_StatusToString(status));
    }
    Log("Native Unity render callback & GAI in-game overlay panel enabled (" GFL2_VERSION ")");
}

DWORD WINAPI Bootstrap(void*) {
    Obj attached = nullptr;
    try {
        home = [] {
            wchar_t p[32768]{};
            GetModuleFileNameW(selfModule, p, 32768);
            return fs::path(p).parent_path();
        }();
        Log("GFL2 Animation Importer runtime " GFL2_VERSION "; native Unity render callback + overlay panel");
        Progress(1, "確認 GameAssembly 已載入");
        auto watcher = CreateThread(nullptr, 0, WatchBootstrap, nullptr, 0, nullptr);
        if (watcher) CloseHandle(watcher);

        HMODULE game = GetModuleHandleW(L"GameAssembly.dll");
        if (!game) throw std::runtime_error("GameAssembly 尚未載入，請在遊戲主畫面後再連接");
        Progress(2, "解析 IL2CPP 匯出介面");
        api.Init(game);
        Progress(3, "確認 IL2CPP 核心程式庫已就緒");
        if (!api.il2cpp_get_corlib()) throw std::runtime_error("IL2CPP 尚未就緒，請進入主畫面後再連接");
        Progress(4, "取得 IL2CPP domain");
        Obj domain = api.il2cpp_domain_get();
        if (!domain) throw std::runtime_error("IL2CPP startup timeout");
        Progress(5, "連接 IL2CPP 執行緒");
        attached = api.il2cpp_thread_attach(domain);
        if (!attached) throw std::runtime_error("IL2CPP thread attach failed");
        StartNativeRender();
    } catch (const std::exception& ex) {
        Log(ex.what());
        WriteFile(L"status.ini", std::string("state=error\nmessage=") + ex.what() +
                                 "\npid=" + std::to_string(GetCurrentProcessId()) + "\n");
    }
    if (attached) api.il2cpp_thread_detach(attached);
    bootstrapDone = true;
    return 0;
}

LONG CaptureNativeFault(EXCEPTION_POINTERS* exception) {
    bootstrapDone = true;
    auto record = exception->ExceptionRecord;
    auto context = exception->ContextRecord;
    std::ostringstream detail;
    detail << "Native exception code=0x" << std::hex << record->ExceptionCode
           << " at=" << record->ExceptionAddress << " stage=" << std::dec << bootstrapStage.load();
    HMODULE mod = nullptr;
    wchar_t path[32768]{};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(record->ExceptionAddress), &mod) &&
        GetModuleFileNameW(mod, path, 32768)) {
        auto u8 = fs::path(path).filename().u8string();
        detail << " module=" << std::string(u8.begin(), u8.end()) << "+0x" << std::hex
               << (reinterpret_cast<uintptr_t>(record->ExceptionAddress) - reinterpret_cast<uintptr_t>(mod));
    }
    detail << "\nRIP=" << std::hex << context->Rip << " RSP=" << context->Rsp
           << " RCX=" << context->Rcx << " RDX=" << context->Rdx << " R8=" << context->R8 << " R9=" << context->R9;
    Log(detail.str());
    WriteFile(L"native-fault.txt", detail.str());
    auto file = home / L"native-fault.dmp";
    HANDLE output = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), exception, FALSE};
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), output, MiniDumpNormal, &info, nullptr, nullptr);
        CloseHandle(output);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

DWORD WINAPI SafeBootstrap(void* p) {
    __try { return Bootstrap(p); }
    __except (CaptureNativeFault(GetExceptionInformation())) { NativeFault(); return 1; }
}

} // namespace

extern "C" __declspec(dllexport) DWORD WINAPI GF2_Start(void* p) {
    if (InterlockedCompareExchange(&startOnce, 1, 0) != 0) return 2;
    return SafeBootstrap(p);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        selfModule = h;
        DisableThreadLibraryCalls(h);
    } else if (reason == DLL_PROCESS_DETACH) {
        shuttingDown = true;
        GflPanel::Stop();
    }
    return TRUE;
}
