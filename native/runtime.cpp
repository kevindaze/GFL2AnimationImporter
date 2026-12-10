#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cwctype>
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
#include "il2cpp_exports.h"
#include "user_paths.h"
#include "pose_math.h"
#include "bone_settings.h"
#include "animation_clip.h"
#include "paired_presets.h"
#include "penis_attachment.h"
#include "interaction_audio.h"
#include "facial_expression.h"
#include "free_camera.h"
#include "external_models.h"
#include "character_roster.h"
#include "pmx_loader.h"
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
    API(Obj, il2cpp_object_new, Obj)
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
    API(void, il2cpp_field_set_value, Obj, Obj, void*)
    API(Obj, il2cpp_class_get_parent, Obj)
    API(Obj, il2cpp_class_from_type, Obj)
#undef API

    void Init(HMODULE game) {
        std::array<const char*, GflIl2CppExports::kExportCount> obfByIdx{};
        int obfCount = GflIl2CppExports::CollectLoadedModuleObfuscatedExports(game, obfByIdx);
        auto resolve = [&](const char* plainName, const char* fallbackObfName, int idx) -> FARPROC {
            if (FARPROC p = GetProcAddress(game, plainName)) return p;
            if (obfCount >= 200 && idx >= 0 && idx < GflIl2CppExports::kExportCount && obfByIdx[idx]) {
                if (FARPROC p = GetProcAddress(game, obfByIdx[idx])) return p;
            }
            return fallbackObfName ? GetProcAddress(game, fallbackObfName) : nullptr;
        };
#define LOAD(n) il2cpp_##n = reinterpret_cast<T_il2cpp_##n>(resolve("il2cpp_" #n, EXPORT_il2cpp_##n, GflIl2CppExports::Idx_##n)); if (!il2cpp_##n) throw std::runtime_error("Missing API: il2cpp_" #n);
#define TRYLOAD(n) il2cpp_##n = reinterpret_cast<T_il2cpp_##n>(resolve("il2cpp_" #n, EXPORT_il2cpp_##n, GflIl2CppExports::Idx_##n));
        LOAD(domain_get) LOAD(get_corlib) LOAD(domain_get_assemblies)
        LOAD(assembly_get_image) LOAD(image_get_name) LOAD(class_from_name)
        LOAD(class_get_method_from_name) LOAD(class_get_type) LOAD(type_get_object)
        LOAD(runtime_invoke) LOAD(object_unbox) LOAD(object_get_class)
        LOAD(object_get_virtual_method) LOAD(array_new) LOAD(thread_attach)
        TRYLOAD(object_new)
        LOAD(thread_detach) LOAD(gchandle_new) LOAD(gchandle_free)
        LOAD(gchandle_get_target) LOAD(string_length) LOAD(string_chars)
        TRYLOAD(string_new) TRYLOAD(image_get_class_count) TRYLOAD(image_get_class)
        TRYLOAD(class_get_name) TRYLOAD(class_get_namespace) TRYLOAD(class_get_methods)
        TRYLOAD(method_get_name) TRYLOAD(method_get_param_count) TRYLOAD(method_get_param)
        TRYLOAD(method_get_return_type) TRYLOAD(type_get_name)
        TRYLOAD(class_get_field_from_name) TRYLOAD(field_static_get_value)
        TRYLOAD(class_get_fields) TRYLOAD(field_get_name)
        TRYLOAD(field_get_type) TRYLOAD(field_get_value)
        TRYLOAD(field_set_value) TRYLOAD(class_get_parent)
        TRYLOAD(class_from_type)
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

fs::path LogsDir() {
    auto dir = home / L"logs";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir;
}

void Log(const std::string& s) {
    std::lock_guard<std::recursive_mutex> guard(outputMutex);
    std::ofstream f(LogsDir() / L"runtime.log", std::ios::app);
    f << GetTickCount64() << " " << s << std::endl;
}

void WriteFile(const wchar_t* name, const std::string& text) {
    std::lock_guard<std::recursive_mutex> guard(outputMutex);
    std::wstring_view nv(name ? name : L"");
    auto path = nv.ends_with(L".txt") ? (LogsDir() / name) : (home / name);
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
    Method smrGetBlendWeight = nullptr, smrSetBlendWeight = nullptr, meshBlendCount = nullptr, meshBlendName = nullptr;
    Method cameraMain = nullptr, camCullingMask = nullptr, camTargetTex = nullptr, camDepth = nullptr, camWorldToViewport = nullptr;
    Method canvasEnabled = nullptr, canvasSetEnabled = nullptr;
    Method resFindAll = nullptr, objInstantiate = nullptr, objDestroy = nullptr, objDontDestroy = nullptr;
    Method goSetActive = nullptr, goActiveInHierarchy = nullptr, goTransform = nullptr, goGetComponent = nullptr, goGetComponents = nullptr;
    Method goGetLayer = nullptr, goSetLayer = nullptr, tfSetParent = nullptr, animSetCullingMode = nullptr;
    Method rendererSetEnabled = nullptr, rendererGetEnabled = nullptr, rendererSharedMat = nullptr, renSharedMats = nullptr, behSetEnabled = nullptr;
    Method renForceOffGet = nullptr, renForceOffSet = nullptr, renLayerMaskGet = nullptr, renLayerMaskSet = nullptr;
    Method renIsVisible = nullptr, renBounds = nullptr;
    Method matShader = nullptr, matHasProp = nullptr, matGetFloat = nullptr, matSetFloat = nullptr, matGetColor = nullptr, matGetKeywords = nullptr;
    Method shaderPropCount = nullptr, shaderPropName = nullptr, shaderPropType = nullptr;
    // Runtime PMX -> Unity Mesh / Texture2D / Material / SkinnedMeshRenderer builders
    Obj goClass = nullptr, tfClass = nullptr, meshClass = nullptr, meshType = nullptr, matClass = nullptr, tex2dClass = nullptr;
    Obj vec3Class = nullptr, vec2Class = nullptr, bwClass = nullptr, mat4Class = nullptr, int32Class = nullptr, byteClass = nullptr;
    Method goCtorName = nullptr, goAddComp = nullptr;
    Method meshCtor = nullptr, meshSetVerts = nullptr, meshSetNormals = nullptr, meshSetUv = nullptr;
    Method meshSetBoneWeights = nullptr, meshSetBindposes = nullptr, meshSetSubMeshCount = nullptr;
    Method meshSetTriangles = nullptr, meshRecalcBounds = nullptr;
    Method tex2dCtor = nullptr, tex2dCtor2 = nullptr, tex2dLoadRaw = nullptr, tex2dApply = nullptr;
    Method shaderFind = nullptr, matCtor = nullptr, matSetTex = nullptr, matSetColor = nullptr;
    Method smrSetSharedMesh = nullptr, smrSetBones = nullptr, smrSetRootBone = nullptr, renSetSharedMats = nullptr;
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
            smrGetBlendWeight = api.TryGet(smr, "GetBlendShapeWeight", 1);
            smrSetBlendWeight = api.TryGet(smr, "SetBlendShapeWeight", 2);
        }
        if (auto mesh = api.Class("UnityEngine", "Mesh")) {
            meshBindposes = api.TryGet(mesh, "get_bindposes", 0);
            meshVertCount = api.TryGet(mesh, "get_vertexCount", 0);
            meshBlendCount = api.TryGet(mesh, "get_blendShapeCount", 0);
            meshBlendName = api.TryGet(mesh, "GetBlendShapeName", 1);
        }
        if (auto cam = api.Class("UnityEngine", "Camera")) {
            cameraMain = api.TryGet(cam, "get_main", 0);
            camCullingMask = api.TryGet(cam, "get_cullingMask", 0);
            camTargetTex = api.TryGet(cam, "get_targetTexture", 0);
            camDepth = api.TryGet(cam, "get_depth", 0);
            camWorldToViewport = api.TryGet(cam, "WorldToViewportPoint", 1);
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
            renSharedMats = api.TryGet(ren, "get_sharedMaterials", 0);
            renForceOffGet = api.TryGet(ren, "get_forceRenderingOff", 0);
            renForceOffSet = api.TryGet(ren, "set_forceRenderingOff", 1);
            renLayerMaskGet = api.TryGet(ren, "get_renderingLayerMask", 0);
            renLayerMaskSet = api.TryGet(ren, "set_renderingLayerMask", 1);
            renIsVisible = api.TryGet(ren, "get_isVisible", 0);
            renBounds = api.TryGet(ren, "get_bounds", 0);
        }
        if (auto mat = api.Class("UnityEngine", "Material")) {
            matClass = mat;
            matShader = api.TryGet(mat, "get_shader", 0);
            matHasProp = api.TryGetWithParam0(mat, "HasProperty", 1, "System.String");
            matGetFloat = api.TryGetWithParam0(mat, "GetFloat", 1, "System.String");
            matSetFloat = api.TryGetWithParam0(mat, "SetFloat", 2, "System.String");
            matGetColor = api.TryGetWithParam0(mat, "GetColor", 1, "System.String");
            matGetKeywords = api.TryGet(mat, "get_shaderKeywords", 0);
            matCtor = api.TryGetWithParam0(mat, ".ctor", 1, "UnityEngine.Shader");
            matSetTex = api.TryGetWithParam0(mat, "SetTexture", 2, "System.String");
            matSetColor = api.TryGetWithParam0(mat, "SetColor", 2, "System.String");
        }
        if (auto shd = api.Class("UnityEngine", "Shader")) {
            shaderPropCount = api.TryGet(shd, "GetPropertyCount", 0);
            shaderPropName = api.TryGet(shd, "GetPropertyName", 1);
            shaderPropType = api.TryGet(shd, "GetPropertyType", 1);
        }
        goClass = go;
        tfClass = tf;
        goCtorName = api.TryGetWithParam0(go, ".ctor", 1, "System.String");
        goAddComp = api.TryGetWithParam0(go, "AddComponent", 1, "System.Type");
        vec3Class = api.Class("UnityEngine", "Vector3");
        vec2Class = api.Class("UnityEngine", "Vector2");
        bwClass = api.Class("UnityEngine", "BoneWeight");
        mat4Class = api.Class("UnityEngine", "Matrix4x4");
        int32Class = api.Class("System", "Int32");
        byteClass = api.Class("System", "Byte");
        if (auto mesh = api.Class("UnityEngine", "Mesh")) {
            meshClass = mesh;
            meshType = api.il2cpp_type_get_object(api.il2cpp_class_get_type(mesh));
            meshCtor = api.TryGet(mesh, ".ctor", 0);
            meshSetVerts = api.TryGet(mesh, "set_vertices", 1);
            meshSetNormals = api.TryGet(mesh, "set_normals", 1);
            meshSetUv = api.TryGet(mesh, "set_uv", 1);
            meshSetBoneWeights = api.TryGet(mesh, "set_boneWeights", 1);
            meshSetBindposes = api.TryGet(mesh, "set_bindposes", 1);
            meshSetSubMeshCount = api.TryGet(mesh, "set_subMeshCount", 1);
            meshSetTriangles = api.TryGetWithParam0(mesh, "SetTriangles", 2, "System.Int32[]");
            meshRecalcBounds = api.TryGet(mesh, "RecalculateBounds", 0);
        }
        if (auto tex = api.Class("UnityEngine", "Texture2D")) {
            tex2dClass = tex;
            // Explicitly match .ctor(Int32, Int32, TextureFormat, Boolean) so we NEVER hit GraphicsFormat/DefaultFormat overload!
            if (api.il2cpp_class_get_methods && api.il2cpp_method_get_name && api.il2cpp_method_get_param_count &&
                api.il2cpp_method_get_param && api.il2cpp_type_get_name) {
                void* iter = nullptr;
                while (Method meth = api.il2cpp_class_get_methods(tex, &iter)) {
                    const char* mn = api.il2cpp_method_get_name(meth);
                    if (!mn || std::string(mn) != ".ctor") continue;
                    uint32_t pc = api.il2cpp_method_get_param_count(meth);
                    if (pc == 2) {
                        Obj p0 = api.il2cpp_method_get_param(meth, 0);
                        Obj p1 = api.il2cpp_method_get_param(meth, 1);
                        const char* t0 = p0 ? api.il2cpp_type_get_name(p0) : "";
                        const char* t1 = p1 ? api.il2cpp_type_get_name(p1) : "";
                        if (std::string(t0) == "System.Int32" && std::string(t1) == "System.Int32") tex2dCtor2 = meth;
                    } else if (pc == 4) {
                        Obj p2 = api.il2cpp_method_get_param(meth, 2);
                        Obj p3 = api.il2cpp_method_get_param(meth, 3);
                        const char* t2 = p2 ? api.il2cpp_type_get_name(p2) : "";
                        const char* t3 = p3 ? api.il2cpp_type_get_name(p3) : "";
                        if (std::string(t2) == "UnityEngine.TextureFormat" && std::string(t3) == "System.Boolean") {
                            tex2dCtor = meth;
                        }
                    }
                }
            }
            tex2dLoadRaw = api.TryGetWithParam0(tex, "LoadRawTextureData", 1, "System.Byte[]");
            tex2dApply = api.TryGet(tex, "Apply", 0);
        }
        if (auto shd = api.Class("UnityEngine", "Shader")) {
            shaderFind = api.TryGetWithParam0(shd, "Find", 1, "System.String");
        }
        if (auto smr = api.Class("UnityEngine", "SkinnedMeshRenderer")) {
            smrSetSharedMesh = api.TryGet(smr, "set_sharedMesh", 1);
            smrSetBones = api.TryGet(smr, "set_bones", 1);
            smrSetRootBone = api.TryGet(smr, "set_rootBone", 1);
        }
        if (auto ren = api.Class("UnityEngine", "Renderer")) {
            renSetSharedMats = api.TryGet(ren, "set_sharedMaterials", 1);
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

struct SpringBoneState {
    bool init = false;
    Vec prevParentPos{};
    Vec prevParentVel{};
    Vec disp{};
    Vec vel{};
};

std::vector<BoneNode> scannedBones;
std::unordered_map<std::string, size_t> boneByPath;
std::unordered_map<std::string, size_t> boneByNameLower;
std::unordered_map<std::string, SpringBoneState> springStates;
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

// Master (Controlled / Ryu MMD) independent skeleton & playback state
std::vector<BoneNode> masterBones;
std::unordered_map<std::string, size_t> masterBoneByPath;
std::unordered_map<std::string, size_t> masterBoneByNameLower;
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

// Shared playback anchor (references Master Ryu when spawned, or camera front otherwise)
bool playAnchorActive = false;
Vec playAnchorPos{};
Quat playAnchorRot{0.f, 0.f, 0.f, 1.f};
GflBones::Settings masterBoneSettings;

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
std::map<std::string, uint32_t> tableModelConfigIds; // modelName -> numeric ModelConfigId (PartsTypeId = id + 1000000)
std::map<uint32_t, std::vector<uint32_t>> tablePartsTypeGroups; // PartsTypeId -> list of PartsGroupIds (from PartsTypeListData.bytes)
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
struct PendingMeshLoad {
    Handle boxedHandle;
    Handle smrHandle;
    std::string smrName;
    ULONGLONG startedAt = 0;
};
std::vector<PendingMeshLoad> pendingMeshLoads;

std::string spawnSelected;
Handle spawnedGo, spawnedAnim;
std::string spawnedIdentity;
int spawnCheckCountdown = 0;
std::string spawnStatus = "尚未生成角色";
std::vector<GflPanel::ModularPartSlotInfo> spawnedModularSlots;
std::string importTargetId;
Handle masterGo, masterAnim;
std::vector<Handle> masterKeepObjs;
std::string masterStatus = "未生成主控角色 (Ryu MMD)";

// Penis Attachment (Ryu MMD bone-driven)
struct PenisAttachRuntime {
    GflAttach::Target target = GflAttach::Target::Off;
    GflAttach::Offsets offsets{};
    std::string status = "吸附未啟用";
    bool following = false;
    bool insertedDuringPlayback = false;
    bool rootTouching = false;
    Quat followRotation{};
    GflAttach::LipOpening lips{};

    size_t ryuBaseIdx = size_t(-1);
    size_t ryuTipIdx = size_t(-1);

    struct FaceShape {
        Handle renderer;
        Handle mesh;
        int index = -1;
        float base = 0.f;
        float written = 0.f;
        bool changed = false;
    };
    std::vector<FaceShape> faceShapes;
    int boundActorId = 0;
    bool shapesBound = false;

    Handle jawTf;
    Quat jawBaseRot{};
    Quat jawWrittenRot{};
    bool jawWrote = false;

    ULONGLONG markerExpires = 0;
    bool markerVisible = false;
    float markerVpX = 0.f;
    float markerVpY = 0.f;
} penisAttach;

GflAudio::Settings soundSettings;
GflAudio::PleasureMeter pleasureMeter;
GflAudio::Engine interactionAudio;

struct FacialExprRuntime {
    struct BoundShape {
        Handle renderer;
        Handle mesh;
        int index = -1;
        GflExpr::ShapeChannel channel = GflExpr::ShapeChannel::None;
        float base = 0.f;
        float written = 0.f;
        bool changed = false;
    };
    struct BoundBlushMat {
        Handle material;
        std::string propName;
        float base = 0.f;
        float written = 0.f;
        bool changed = false;
    };
    struct BoundFaceSkinMat {
        Handle material;
        struct Color4 { float r, g, b, a; };
        Color4 baseColor{1.f, 1.f, 1.f, 1.f};
        Color4 writtenColor{1.f, 1.f, 1.f, 1.f};
        bool colorChanged = false;
        bool hasBaseColor = false;
        bool hasMoisture = false;
        float baseMoisture = 0.f;
        float writtenMoisture = 0.f;
        bool moistureChanged = false;
    };

    GflExpr::Settings settings;
    GflExpr::StudioState studio;
    GflExpr::Weights weights;
    int boundActorId = 0;
    bool bound = false;
    Handle headTf;
    Handle leftEyeTf;
    Handle rightEyeTf;
    Quat leftEyeBaseRot{}, rightEyeBaseRot{};
    Quat leftEyeWrittenRot{}, rightEyeWrittenRot{};
    Vec leftEyeBaseScale{1.f, 1.f, 1.f}, rightEyeBaseScale{1.f, 1.f, 1.f};
    Vec leftEyeWrittenScale{1.f, 1.f, 1.f}, rightEyeWrittenScale{1.f, 1.f, 1.f};
    bool leftEyeWroteRot = false, rightEyeWroteRot = false;
    bool leftEyeWroteScale = false, rightEyeWroteScale = false;
    std::vector<BoundShape> shapes;
    std::vector<BoundBlushMat> blushMats;
    std::vector<BoundFaceSkinMat> faceSkinMats;
    std::string status = "表情系統待命";
} exprRuntime;

// Freecam state
GflFreeCamera::View freeCamView;
GflFreeCamera::RawInputGate freeCamInput;
Handle freeCamCamera, freeCamTransform;
Vec freeCamSavedPos{}, freeCamWrittenPos{};
Quat freeCamSavedRot{}, freeCamWrittenRot{};
bool freeCamEnabled = false, freeCamWrote = false, freeCamHideUi = true;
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
int uiLang = 0; // 0=zh-TW, 1=English, 2=Japanese

// UI bridge state
GflPanel::Snapshot uiSnapshot;
std::deque<GflPanel::Command> pendingCommands;

fs::path DataDir() { return GflUserPaths::UserDataDir(home); }
fs::path ClipsDir() { return GflUserPaths::ClipsDir(home); }
fs::path PresetsFile() { return GflUserPaths::PresetsFile(home); }
fs::path WhitelistFile() { return GflUserPaths::WhitelistFile(home); }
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
        uiLang = GflUserPaths::LoadUiLang(home);
        interactionAudio.SetAudioRoot(home / L"audio");
        {
            fs::path sf = GflUserPaths::UserDataDir(home) / L"sound_settings.json";
            if (fs::is_regular_file(sf)) {
                try {
                    std::ifstream in(sf, std::ios::binary);
                    nlohmann::json sj;
                    in >> sj;
                    soundSettings.Read(sj);
                } catch (...) {}
            }
        }
        {
            fs::path ef = GflUserPaths::UserDataDir(home) / L"expression_settings.json";
            if (fs::is_regular_file(ef)) {
                try {
                    std::ifstream in(ef, std::ios::binary);
                    nlohmann::json ej;
                    in >> ej;
                    exprRuntime.settings.Read(ej);
                } catch (...) {}
            }
            fs::path stf = GflUserPaths::UserDataDir(home) / L"expression_studio.json";
            { auto u8 = stf.u8string(); exprRuntime.studio.savedPath.assign(reinterpret_cast<const char*>(u8.data()), u8.size()); }
            if (fs::is_regular_file(stf)) {
                try {
                    std::ifstream in(stf, std::ios::binary);
                    nlohmann::json stj;
                    in >> stj;
                    exprRuntime.studio.Read(stj);
                } catch (...) {}
            }
        }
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
    springStates.clear();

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
                aname.find("Visual_Mesh") != std::string::npos ||
                GflRoster::IsNonCharacterModel(aname)) continue;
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
bool ExportSkeletonReferenceFor(Obj anim, const std::string& charName, const fs::path& outPath) {
    if (!Alive(anim)) return false;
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
        {"character", charName},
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

bool SpawnRyuMaster(bool selectAsTarget);

void StartAsyncVmdFbxImport(const std::string& sourceUtf8, bool forMaster = false) {
    if (importInProgress.exchange(true)) return;
    Obj targetAnim = nullptr;
    std::string targetChar;
    if (forMaster) {
        if (!Alive(masterAnim.Get())) SpawnRyuMaster(false);
        targetAnim = masterAnim.Get();
        targetChar = "Ryu";
    } else {
        targetAnim = FindSelectedAnimator();
        targetChar = selectedActorName;
    }

    fs::path refPath = DataDir() / (forMaster ? L"skeleton_ref_master.json" : L"skeleton_ref.json");
    if (!ExportSkeletonReferenceFor(targetAnim, targetChar, refPath)) {
        importInProgress = false;
        statusMessage = forMaster ? "無法匯出主控 (Ryu) 骨架，請先生成主控角色" : "無法匯出角色骨架，請先掃描並選擇角色";
        return;
    }

    statusMessage = forMaster ? "正在轉換主控 VMD / FBX 動畫…" : "正在轉換配角 VMD / FBX 動畫…";
    std::thread([sourceUtf8, refPath, forMaster]() {
        try {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, sourceUtf8.c_str(), int(sourceUtf8.size()), nullptr, 0);
            std::wstring srcW(wlen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, sourceUtf8.c_str(), int(sourceUtf8.size()), srcW.data(), wlen);
            fs::path srcPath(srcW);
            std::string clipId = (forMaster ? "mclip_" : "clip_") + std::to_string(GetTickCount64());
            fs::path outPath = ClipsDir() / (std::wstring(clipId.begin(), clipId.end()) + L".json");
            fs::path exePath = home / L"GFL2.AnimationImport.exe";

            std::wstring cmd = L"\"" + exePath.wstring() + L"\" --source \"" + srcPath.wstring() +
                               L"\" --reference \"" + refPath.wstring() + L"\" --output \"" + outPath.wstring() +
                               L"\" --id \"" + std::wstring(clipId.begin(), clipId.end()) +
                               L"\" --actor " + (forMaster ? L"0" : L"1");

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
            pendingCommands.push_back({forMaster ? GflPanel::Action::ImportMasterAnimJson : GflPanel::Action::ImportAnimJson,
                                       1, 0.f, std::string(outUtf8.begin(), outUtf8.end())});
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
    GflPanel::Show(true);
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
    GflPanel::Show(false);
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

    const bool acceptInput = focused && !panelOpen;
    freeCamInput.blocked = acceptInput;
    int dx = freeCamInput.mouseX.exchange(0);
    int dy = freeCamInput.mouseY.exchange(0);
    if (!focused) {
        freeCamInput.rmbDown = false;
    }

    if (acceptInput) {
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
        // Keep the playing character locked to the camera-front playAnchor (prevents Dorm/Lobby Timeline from yanking her away!)
        if (playAnchorActive) {
            Obj rootTf = api.Call(m.transform, anim);
            if (Alive(rootTf)) {
                void* pArgs[]{&playAnchorPos};
                void* rArgs[]{&playAnchorRot};
                api.Call(m.setPosition, rootTf, pArgs);
                api.Call(m.setRotation, rootTf, rArgs);
                if (!scannedBones.empty() && scannedBones[0].key == "@root") {
                    scannedBones[0].basePos = api.Value<Vec>(m.localPos, rootTf);
                    scannedBones[0].baseRot = api.Value<Quat>(m.localRot, rootTf);
                    scannedBones[0].lastPos = scannedBones[0].basePos;
                    scannedBones[0].lastRot = scannedBones[0].baseRot;
                    scannedBones[0].wrotePos = true;
                    scannedBones[0].wroteRot = true;
                }
            }
        }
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
    } else {
        springStates.clear();
    }

    // 2.5 Native secondary spring-bone physics for Chest/Breasts & Hair/Bangs/Skirt chains during playback!
    if (playing && m.parent) {
        float sdt = std::clamp(dt, 0.001f, 0.033f);
        for (auto& b : scannedBones) {
            if (b.wroteRot || b.key == "@root") continue;
            std::string low = GflRoster::Lower(b.name);
            int kind = 0; // 1 = breast, 2 = hair/skirt/cloth, 3 = bangs (subtle)
            if (low == "chest_l" || low == "chest_r" ||
                low.find("breast") != std::string::npos || low.find("boob") != std::string::npos) {
                kind = 1;
            } else if (low.starts_with("bangs_") || low.starts_with("skirt_")) {
                kind = 3;
            } else if (low.starts_with("hair_") ||
                       low.starts_with("ribbon") || low.starts_with("tape_") || low.starts_with("earring") ||
                       low.find("piaodai") != std::string::npos || low.find("ponytail") != std::string::npos) {
                kind = 2;
            }
            if (kind == 0) continue;

            Obj tf = b.transform.Get();
            if (!Alive(tf)) continue;
            Obj par = api.Call(m.parent, tf);
            if (!Alive(par)) continue;

            Vec pPos = api.Value<Vec>(m.position, par);
            Quat pRot = api.Value<Quat>(m.rotation, par);
            if (!Finite(pPos) || !Valid(pRot)) continue;

            auto& st = springStates[b.key];
            if (!st.init) {
                st.init = true;
                st.prevParentPos = pPos;
                st.prevParentVel = {};
                st.disp = {};
                st.vel = {};
                continue;
            }

            Vec dp = pPos - st.prevParentPos;
            float dpLen = std::sqrt(Dot(dp, dp));
            Vec pVel = (dpLen > 0.35f) ? Vec{} : (dp * (1.f / sdt));
            Vec pAcc = (dpLen > 0.35f) ? Vec{} : ((pVel - st.prevParentVel) * (1.f / sdt));
            float accLen = std::sqrt(Dot(pAcc, pAcc));
            if (accLen > 30.f) pAcc = pAcc * (30.f / accLen);
            st.prevParentPos = pPos;
            st.prevParentVel = pVel;

            // Slight natural L/R asymmetry on breasts; stronger, softer bounce on breasts; smoother flow on hair
            float k = (kind == 1) ? ((low == "chest_l") ? 132.f : 142.f) : (kind == 3 ? 110.f : 58.f);
            float damp = (kind == 1) ? 5.2f : (kind == 3 ? 9.5f : 6.2f);
            float inertia = (kind == 1) ? 1.45f : (kind == 3 ? 0.35f : 0.65f);
            float grav = (kind == 1) ? 0.14f : (kind == 3 ? 0.04f : 0.16f);

            Vec worldForce = pAcc * (-inertia) + Vec{0.f, -9.8f * grav, 0.f};
            Quat invPRot{-pRot.x, -pRot.y, -pRot.z, pRot.w};
            Vec localForce = Rotate(invPRot, worldForce);

            Vec springAcc = localForce - st.disp * k - st.vel * damp;
            st.vel = st.vel + springAcc * sdt;
            st.disp = st.disp + st.vel * sdt;
            float dLen = std::sqrt(Dot(st.disp, st.disp));
            float maxD = (kind == 1) ? 0.14f : (kind == 3 ? 0.06f : 0.16f);
            if (dLen > maxD) st.disp = st.disp * (maxD / dLen);

            if (kind == 1) {
                float pitchDeg = std::clamp(st.disp.y * 230.f + st.disp.z * 60.f, -22.f, 22.f);
                float rollDeg = std::clamp(-st.disp.x * 165.f, -14.f, 14.f);
                Quat finalRot = Unit(b.baseRot * EulerDegrees(pitchDeg, 0.f, rollDeg));
                void* rArgs[]{&finalRot};
                api.Call(m.setLocalRot, tf, rArgs);
                b.lastRot = finalRot;
                b.wroteRot = true;

                Vec posOff{
                    std::clamp(st.disp.x * 0.06f, -0.005f, 0.005f),
                    std::clamp(st.disp.y * 0.09f, -0.008f, 0.008f),
                    std::clamp(st.disp.z * 0.04f, -0.004f, 0.004f)
                };
                Vec finalPos = b.basePos + posOff;
                void* pArgs[]{&finalPos};
                api.Call(m.setLocalPos, tf, pArgs);
                b.lastPos = finalPos;
                b.wrotePos = true;
            } else {
                float lim = (kind == 3) ? 8.f : 16.f;
                float gain = (kind == 3) ? 55.f : 75.f;
                float pitchDeg = std::clamp(st.disp.z * gain + st.disp.y * (gain * 0.55f), -lim, lim);
                float rollDeg = std::clamp(-st.disp.x * gain, -lim, lim);
                Quat finalRot = Unit(b.baseRot * EulerDegrees(pitchDeg, 0.f, rollDeg));
                void* rArgs[]{&finalRot};
                api.Call(m.setLocalRot, tf, rArgs);
                b.lastRot = finalRot;
                b.wroteRot = true;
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

        if (key == "@root") {
            // Apply @root position & rotation in anchor-local (character-facing) world space
            // so moving/rotating the camera or anchor NEVER drifts Partner relative to Master!
            Vec baseWPos = playAnchorActive ? playAnchorPos : api.Value<Vec>(m.position, tf);
            Quat baseWRot = playAnchorActive ? playAnchorRot : api.Value<Quat>(m.rotation, tf);
            if (vals[0] != 0.f || vals[1] != 0.f || vals[2] != 0.f) {
                Vec localDelta{vals[0] * 0.01f, vals[1] * 0.01f, vals[2] * 0.01f};
                Vec nextW = baseWPos + Rotate(baseWRot, localDelta);
                void* args[]{&nextW};
                api.Call(m.setPosition, tf, args);
                b.lastPos = api.Value<Vec>(m.localPos, tf);
                b.wrotePos = true;
            }
            if (vals[3] != 0.f || vals[4] != 0.f || vals[5] != 0.f) {
                Quat nextW = Unit(baseWRot * EulerDegrees(vals[3], vals[4], vals[5]));
                void* args[]{&nextW};
                api.Call(m.setRotation, tf, args);
                b.lastRot = api.Value<Quat>(m.localRot, tf);
                b.wroteRot = true;
            }
        } else {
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

void ScanMasterBones() {
    masterBones.clear();
    masterBoneByPath.clear();
    masterBoneByNameLower.clear();
    Obj anim = masterAnim.Get();
    if (!Alive(anim)) return;
    Obj root = api.Call(m.transform, anim);
    if (!Alive(root)) return;
    std::vector<std::pair<Obj, std::string>> nodes;
    GatherTransforms(root, "", nodes);
    for (size_t i = 0; i < nodes.size(); ++i) {
        Obj tf = nodes[i].first;
        if (!Alive(tf)) continue;
        bool isRoot = (i == 0);
        std::string name = isRoot ? "@root" : api.String(api.Call(m.name, tf));
        std::string key = isRoot ? "@root" : nodes[i].second;
        BoneNode node;
        node.key = key;
        node.name = name;
        node.group = GflBones::Group(name);
        node.transform = Handle(tf);
        node.basePos = node.lastPos = api.Value<Vec>(m.localPos, tf);
        node.baseRot = node.lastRot = api.Value<Quat>(m.localRot, tf);
        if (m.localScale) node.baseScale = node.lastScale = api.Value<Vec>(m.localScale, tf);
        size_t idx = masterBones.size();
        masterBoneByPath[key] = idx;
        if (!isRoot) {
            std::string low = Normalize(name);
            if (!low.empty() && !masterBoneByNameLower.contains(low)) masterBoneByNameLower[low] = idx;
            if (!masterBoneByNameLower.contains(name)) masterBoneByNameLower[name] = idx;
        }
        masterBones.push_back(std::move(node));
    }
    Log("ScanMasterBones: " + std::to_string(masterBones.size()) + " bones for Ryu");
}

void ApplyMasterPose(float dt) {
    Obj anim = masterAnim.Get();
    if (!Alive(anim) || masterBones.empty()) return;
    // Avoid double-writing if the user currently selected Ryu in the main actor dropdown AND is playing via partner channel
    if (api.Value<int>(m.id, anim) == selectedActorId && playing) return;

    for (auto& b : masterBones) {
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

    if (masterPlaying && !masterMotion.empty() && masterMotion != "none") {
        if (const auto* clip = FindClip(masterMotion)) {
            // Lock Master (Ryu) to the EXACT same shared anchor origin as Partner!
            if (playAnchorActive) {
                Obj mRootTf = api.Call(m.transform, anim);
                if (Alive(mRootTf)) {
                    void* pArgs[]{&playAnchorPos};
                    void* rArgs[]{&playAnchorRot};
                    api.Call(m.setPosition, mRootTf, pArgs);
                    api.Call(m.setRotation, mRootTf, rArgs);
                    if (!masterBones.empty() && masterBones[0].key == "@root") {
                        masterBones[0].basePos = api.Value<Vec>(m.localPos, mRootTf);
                        masterBones[0].baseRot = api.Value<Quat>(m.localRot, mRootTf);
                        masterBones[0].lastPos = masterBones[0].basePos;
                        masterBones[0].lastRot = masterBones[0].baseRot;
                        masterBones[0].wrotePos = true;
                        masterBones[0].wroteRot = true;
                    }
                }
            }

            masterDuration = clip->duration;
            float lo = masterRangeLoop ? std::clamp(masterRangeStart, 0.f, clip->duration) : 0.f;
            float hi = masterRangeLoop ? std::clamp(masterRangeEnd > lo + 0.1f ? masterRangeEnd : clip->duration, lo + 0.1f, clip->duration) : clip->duration;
            if (!masterPaused) {
                masterTime += dt * masterSpeed;
                if (masterTime > hi) {
                    if (masterLoop || masterRangeLoop) masterTime = lo + std::fmod(masterTime - lo, std::max(0.05f, hi - lo));
                    else { masterTime = hi; masterPaused = true; }
                }
            }
            masterTime = std::clamp(masterTime, lo, hi);

            for (const auto& track : clip->tracks) {
                BoneNode* node = nullptr;
                if (!track.bonePath.empty()) {
                    auto it = masterBoneByPath.find(track.bonePath);
                    if (it != masterBoneByPath.end()) node = &masterBones[it->second];
                }
                if (!node) {
                    auto it = masterBoneByNameLower.find(track.bone);
                    if (it == masterBoneByNameLower.end()) it = masterBoneByNameLower.find(Normalize(track.bone));
                    if (it != masterBoneByNameLower.end()) node = &masterBones[it->second];
                }
                if (!node) continue;
                Obj tf = node->transform.Get();
                if (!Alive(tf)) continue;

                Quat r = track.SampleRotation(masterTime);
                if (Valid(r)) {
                    Quat finalR = clip->absolute ? r : Unit(node->baseRot * r);
                    void* args[]{&finalR};
                    api.Call(m.setLocalRot, tf, args);
                    node->lastRot = finalR;
                    node->wroteRot = true;
                }
                if (auto p = track.SamplePosition(masterTime); p && Finite(*p)) {
                    // Guard: never apply Pelvis translation to child bone 下半身/腰 (prevents stretched waist on legacy clips!)
                    if (track.bone != "下半身" && track.bone != "腰") {
                        Vec finalP = clip->absolute ? *p : (node->basePos + *p);
                        void* args[]{&finalP};
                        api.Call(m.setLocalPos, tf, args);
                        node->lastPos = finalP;
                        node->wrotePos = true;
                    }
                }
            }
        }
    }

    // 3. Apply per-bone 9-DOF user adjustments for Master (Ryu)
    for (const auto& [key, vals] : masterBoneSettings.offsets) {
        auto it = masterBoneByPath.find(key);
        if (it == masterBoneByPath.end()) continue;
        auto& b = masterBones[it->second];
        Obj tf = b.transform.Get();
        if (!Alive(tf)) continue;

        if (key == "@root") {
            Vec baseWPos = playAnchorActive ? playAnchorPos : api.Value<Vec>(m.position, tf);
            Quat baseWRot = playAnchorActive ? playAnchorRot : api.Value<Quat>(m.rotation, tf);
            if (vals[0] != 0.f || vals[1] != 0.f || vals[2] != 0.f) {
                Vec localDelta{vals[0] * 0.01f, vals[1] * 0.01f, vals[2] * 0.01f};
                Vec nextW = baseWPos + Rotate(baseWRot, localDelta);
                void* args[]{&nextW};
                api.Call(m.setPosition, tf, args);
                b.lastPos = api.Value<Vec>(m.localPos, tf);
                b.wrotePos = true;
            }
            if (vals[3] != 0.f || vals[4] != 0.f || vals[5] != 0.f) {
                Quat nextW = Unit(baseWRot * EulerDegrees(vals[3], vals[4], vals[5]));
                void* args[]{&nextW};
                api.Call(m.setRotation, tf, args);
                b.lastRot = api.Value<Quat>(m.localRot, tf);
                b.wroteRot = true;
            }
        } else {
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

void ReleaseMouthFaceLayer() {
    for (auto& shape : penisAttach.faceShapes) {
        if (!shape.changed) continue;
        shape.changed = false;
        Obj ren = shape.renderer.Get();
        Obj mesh = shape.mesh.Get();
        if (!Alive(ren) || !Alive(mesh) || !m.smrSharedMesh || !m.smrGetBlendWeight || !m.smrSetBlendWeight) continue;
        if (api.Call(m.smrSharedMesh, ren) != mesh) continue;
        void* getArgs[]{&shape.index};
        float cur = api.Value<float>(m.smrGetBlendWeight, ren, getArgs);
        if (std::isfinite(cur) && std::abs(cur - shape.written) < 0.05f) {
            void* setArgs[]{&shape.index, &shape.base};
            api.Call(m.smrSetBlendWeight, ren, setArgs);
        }
    }
    if (penisAttach.jawWrote) {
        Obj jtf = penisAttach.jawTf.Get();
        if (Alive(jtf)) {
            Quat cur = api.Value<Quat>(m.localRot, jtf);
            if (Valid(cur) && Same(cur, penisAttach.jawWrittenRot)) {
                void* args[]{&penisAttach.jawBaseRot};
                api.Call(m.setLocalRot, jtf, args);
            }
        }
        penisAttach.jawWrote = false;
    }
}

void ResetPenisAttachmentBinding() {
    ReleaseMouthFaceLayer();
    penisAttach.following = false;
    penisAttach.insertedDuringPlayback = false;
    penisAttach.rootTouching = false;
    penisAttach.followRotation = {};
    penisAttach.lips = {};
    penisAttach.ryuBaseIdx = size_t(-1);
    penisAttach.ryuTipIdx = size_t(-1);
    penisAttach.faceShapes.clear();
    penisAttach.boundActorId = 0;
    penisAttach.shapesBound = false;
    penisAttach.jawTf = Handle();
}

void BindDollMouthShapes(Obj partnerAnim) {
    penisAttach.faceShapes.clear();
    penisAttach.boundActorId = selectedActorId;
    penisAttach.shapesBound = true;
    if (!Alive(partnerAnim) || !m.getCompsInChildren || !m.smrType || !m.smrSharedMesh ||
        !m.meshBlendCount || !m.meshBlendName || !m.smrGetBlendWeight || !m.smrSetBlendWeight)
        return;
    bool includeInactive = true;
    void* args[]{m.smrType, &includeInactive};
    Obj arr = api.Call(m.getCompsInChildren, partnerAnim, args);
    if (!arr) return;
    size_t n = static_cast<size_t>(*reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24));
    if (n == 0 || n > 4096) return;
    auto** elems = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
    for (size_t i = 0; i < n && i < 256; ++i) {
        Obj ren = elems[i];
        if (!Alive(ren)) continue;
        Obj mesh = api.Call(m.smrSharedMesh, ren);
        if (!Alive(mesh)) continue;
        int count = api.Value<int>(m.meshBlendCount, mesh);
        if (count < 1 || count > 512) continue;
        int best = -1, priority = 0;
        for (int j = 0; j < count; ++j) {
            void* ia[]{&j};
            std::string name = api.String(api.Call(m.meshBlendName, mesh, ia));
            std::string key = Normalize(name);
            int rank = 0;
            if (key == "jawopen" || key == "facsjawopen") rank = 4;
            else if (key == "mouthopen" || key == "moutha" || key == "lipopen" || key == "mouth_a") rank = 3;
            else if (key == "visemeaa" || key == "visemea" || key == "a" || key == "aa") rank = 2;
            else if (key.find("mouthopen") != std::string::npos || key.find("jawopen") != std::string::npos) rank = 1;
            if (rank > priority) { best = j; priority = rank; }
        }
        if (best >= 0) {
            PenisAttachRuntime::FaceShape fs{};
            fs.renderer = Handle(ren);
            fs.mesh = Handle(mesh);
            fs.index = best;
            penisAttach.faceShapes.push_back(std::move(fs));
        }
    }
}

Obj FindDollBoneForAttach(Obj partnerAnim, std::initializer_list<const char*> names, int humanBoneId = -1) {
    for (const char* n : names) {
        auto it = boneByNameLower.find(n);
        if (it == boneByNameLower.end()) it = boneByNameLower.find(Normalize(n));
        if (it != boneByNameLower.end()) {
            Obj tf = scannedBones[it->second].transform.Get();
            if (Alive(tf)) return tf;
        }
    }
    if (humanBoneId >= 0 && Alive(partnerAnim) && api.Value<bool>(m.human, partnerAnim)) {
        void* ba[]{&humanBoneId};
        Obj tf = api.Call(m.bone, partnerAnim, ba);
        if (Alive(tf)) return tf;
    }
    return nullptr;
}

bool ResolveRyuShaftBones() {
    auto findMaster = [&](std::initializer_list<const char*> names) -> size_t {
        for (const char* n : names) {
            auto it = masterBoneByNameLower.find(n);
            if (it == masterBoneByNameLower.end()) it = masterBoneByNameLower.find(Normalize(n));
            if (it != masterBoneByNameLower.end()) {
                if (Alive(masterBones[it->second].transform.Get())) return it->second;
            }
        }
        return size_t(-1);
    };
    if (penisAttach.ryuBaseIdx >= masterBones.size() || !Alive(masterBones[penisAttach.ryuBaseIdx].transform.Get())) {
        penisAttach.ryuBaseIdx = findMaster({"左ス前１", "右ス前１"});
    }
    if (penisAttach.ryuTipIdx >= masterBones.size() || !Alive(masterBones[penisAttach.ryuTipIdx].transform.Get())) {
        penisAttach.ryuTipIdx = findMaster({"左ス前先", "右ス前先", "左ス前３", "右ス前３"});
    }
    return penisAttach.ryuBaseIdx < masterBones.size() && penisAttach.ryuTipIdx < masterBones.size();
}

void ProjectAttachmentMarker(Vec worldAnchor) {
    if (!GflAttach::MarkerVisible(GetTickCount64(), penisAttach.markerExpires) || !Finite(worldAnchor) || !m.camWorldToViewport)
        return;
    Obj cam = Alive(freeCamCamera.Get()) ? freeCamCamera.Get() : (m.cameraMain ? api.Call(m.cameraMain) : nullptr);
    if (!Alive(cam)) return;
    void* vpArgs[]{&worldAnchor};
    Vec vp = api.Value<Vec>(m.camWorldToViewport, cam, vpArgs);
    if (Finite(vp) && vp.z > 0.f && vp.x >= 0.f && vp.x <= 1.f && vp.y >= 0.f && vp.y <= 1.f) {
        penisAttach.markerVisible = true;
        penisAttach.markerVpX = vp.x;
        penisAttach.markerVpY = vp.y;
    }
}

void SaveSoundSettings() {
    try {
        fs::path dir = GflUserPaths::UserDataDir(home);
        fs::create_directories(dir);
        std::ofstream out(dir / L"sound_settings.json", std::ios::binary | std::ios::trunc);
        out << soundSettings.Encode().dump(2);
    } catch (const std::exception& ex) {
        Log(std::string("SaveSoundSettings failed: ") + ex.what());
    }
}

void PumpPenisAttachment(float dt) {
    using namespace GflAttach;
    penisAttach.insertedDuringPlayback = false;
    penisAttach.markerVisible = false;
    const bool audioPlaying = (playing && !paused) || (masterPlaying && !masterPaused);
    if (penisAttach.target == Target::Off) {
        interactionAudio.UpdateMouthAudio(false, soundSettings);
        if (penisAttach.following || penisAttach.jawWrote || !penisAttach.faceShapes.empty()) {
            ResetPenisAttachmentBinding();
        }
        penisAttach.status = "吸附未啟用";
        return;
    }
    Obj mAnim = masterAnim.Get();
    if (!Alive(mAnim)) {
        penisAttach.following = false;
        penisAttach.followRotation = {};
        penisAttach.status = "等待生成主控角色 (Ryu MMD)";
        return;
    }
    if (masterBones.empty()) ScanMasterBones();
    if (!ResolveRyuShaftBones()) {
        penisAttach.following = false;
        penisAttach.followRotation = {};
        penisAttach.status = "找不到 Ryu 陰莖骨架 (左ス前１ / 左ス前先)";
        return;
    }
    Obj partnerAnim = FindSelectedAnimator();
    if (!Alive(partnerAnim) || partnerAnim == mAnim) {
        penisAttach.following = false;
        penisAttach.followRotation = {};
        penisAttach.status = "請在頂部選擇目標角色（不可為主控 Ryu）";
        return;
    }
    if (scannedBones.empty()) ScanBonesForSelected();
    Obj partnerRootTf = api.Call(m.transform, partnerAnim);
    if (!Alive(partnerRootTf)) {
        penisAttach.following = false;
        penisAttach.status = "目標角色姿勢已失效";
        return;
    }

    Obj baseTf = masterBones[penisAttach.ryuBaseIdx].transform.Get();
    Obj tipTf = masterBones[penisAttach.ryuTipIdx].transform.Get();
    Obj parentTf = api.Call(m.parent, baseTf);
    if (!Alive(baseTf) || !Alive(tipTf) || !Alive(parentTf)) {
        penisAttach.following = false;
        penisAttach.status = "Ryu 骨架姿勢已失效";
        return;
    }

    const Probe probe{api.Value<Vec>(m.position, baseTf), api.Value<Vec>(m.position, tipTf)};
    const Quat parentWorldRot = Unit(api.Value<Quat>(m.rotation, parentTf));
    const Quat baseWorldRot = Unit(api.Value<Quat>(m.rotation, baseTf));
    if (!Finite(probe.base) || !Finite(probe.tip) || !Valid(parentWorldRot) || !Valid(baseWorldRot)) {
        penisAttach.following = false;
        penisAttach.status = "Ryu 座標計算無效";
        return;
    }

    const float step = (std::isfinite(dt) && dt > 0.f) ? (1.f - std::exp(-24.f * std::min(dt, 0.05f))) : 0.f;
    const Offset& offset = penisAttach.offsets[static_cast<size_t>(penisAttach.target) - 1];
    const Quat bodyRot = Unit(api.Value<Quat>(m.rotation, partnerRootTf));
    const Vec bodyForward = Valid(bodyRot) ? Rotate(bodyRot, {0.f, 0.f, 1.f}) : Vec{0.f, 0.f, 1.f};

    auto applyFollowRotation = [&]() {
        const Quat& r = penisAttach.followRotation;
        if (r.x * r.x + r.y * r.y + r.z * r.z > 1e-7f) {
            Quat newLocal = ComputeBoneLocalRotation(parentWorldRot, baseWorldRot, r);
            if (Valid(newLocal)) {
                void* args[]{&newLocal};
                api.Call(m.setLocalRot, baseTf, args);
                masterBones[penisAttach.ryuBaseIdx].lastRot = newLocal;
                masterBones[penisAttach.ryuBaseIdx].wroteRot = true;
            }
        }
    };

    if (penisAttach.target != Target::Mouth) {
        interactionAudio.UpdateMouthAudio(false, soundSettings);
        penisAttach.lips = {};
        Vec anchor{}, audioAnchor{};
        bool valid = false;
        const bool pelvic = (penisAttach.target == Target::Pelvis);
        if (pelvic) {
            Obj lThigh = FindDollBoneForAttach(partnerAnim, {"bip001_l_thigh", "hip_l", "thigh_l", "l_thigh", "leftupleg"}, 1);
            Obj rThigh = FindDollBoneForAttach(partnerAnim, {"bip001_r_thigh", "hip_r", "thigh_r", "r_thigh", "rightupleg"}, 2);
            Obj spine = FindDollBoneForAttach(partnerAnim, {"bip001_spine", "spine_m", "spine1_m", "spine"}, 7);
            if (Alive(lThigh) && Alive(rThigh) && Alive(spine)) {
                Axes axes{};
                if (PelvicAnchor(api.Value<Vec>(m.position, lThigh), api.Value<Vec>(m.position, rThigh),
                                 api.Value<Vec>(m.position, spine), bodyForward, audioAnchor, &axes)) {
                    anchor = OffsetAnchor(audioAnchor, axes, offset);
                    valid = Finite(anchor);
                }
            }
            if (!valid) {
                penisAttach.following = false;
                penisAttach.followRotation = {};
                penisAttach.status = "目標角色缺少骨盆定位骨架";
                return;
            }
        } else {
            const bool isLeft = (penisAttach.target == Target::LeftHand);
            Obj hand = isLeft
                ? FindDollBoneForAttach(partnerAnim, {"bip001_l_hand", "wrist_l", "hand_l", "l_hand", "lefthand"}, 17)
                : FindDollBoneForAttach(partnerAnim, {"bip001_r_hand", "wrist_r", "hand_r", "r_hand", "righthand"}, 18);
            Obj middle = isLeft
                ? FindDollBoneForAttach(partnerAnim, {"bip001_l_finger2", "middlefinger1_l", "middle1_l", "finger_middle_l"}, 30)
                : FindDollBoneForAttach(partnerAnim, {"bip001_r_finger2", "middlefinger1_r", "middle1_r", "finger_middle_r"}, 45);
            Obj indexF = isLeft
                ? FindDollBoneForAttach(partnerAnim, {"bip001_l_finger1", "indexfinger1_l", "index1_l", "finger_index_l"}, 27)
                : FindDollBoneForAttach(partnerAnim, {"bip001_r_finger1", "indexfinger1_r", "index1_r", "finger_index_r"}, 42);
            Obj littleF = isLeft
                ? FindDollBoneForAttach(partnerAnim, {"bip001_l_finger4", "pinkyfinger1_l", "pinky1_l", "little1_l", "finger_pinky_l"}, 36)
                : FindDollBoneForAttach(partnerAnim, {"bip001_r_finger4", "pinkyfinger1_r", "pinky1_r", "little1_r", "finger_pinky_r"}, 51);
            if (Alive(hand) && Alive(middle)) {
                Vec wp = api.Value<Vec>(m.position, hand);
                Vec mp = api.Value<Vec>(m.position, middle);
                anchor = PalmAnchor(wp, mp);
                Axes axes{};
                if (!Alive(indexF) || !Alive(littleF) ||
                    !PalmAxes(wp, mp, api.Value<Vec>(m.position, indexF), api.Value<Vec>(m.position, littleF), isLeft, axes)) {
                    Quat hr = Unit(api.Value<Quat>(m.rotation, hand));
                    axes = {Rotate(hr, {1.f, 0.f, 0.f}), Rotate(hr, {0.f, 1.f, 0.f}), Rotate(hr, {0.f, 0.f, 1.f})};
                }
                anchor = OffsetAnchor(anchor, axes, offset);
                valid = Finite(anchor);
            }
            if (!valid) {
                penisAttach.following = false;
                penisAttach.followRotation = {};
                penisAttach.status = isLeft ? "目標角色缺少左手掌骨架" : "目標角色缺少右手掌骨架";
                return;
            }
        }

        const PelvicApproach approach = pelvic ? FollowPelvis(probe, anchor) : PelvicApproach{};
        ProjectAttachmentMarker(anchor);
        const FollowGate gate = pelvic ? approach.gate : FollowPoint(probe, anchor, penisAttach.following);
        penisAttach.following = (gate == FollowGate::Accepted);
        if (pelvic && penisAttach.following) {
            penisAttach.followRotation = approach.rotation;
        } else {
            const Quat targetRot = penisAttach.following ? AimRotation(probe.tip - probe.base, anchor - probe.base) : Quat{};
            penisAttach.followRotation = Blend(penisAttach.followRotation, targetRot, step);
        }
        applyFollowRotation();

        const Vec aimedTip = RotateAround(probe.base, penisAttach.followRotation, probe.tip);
        if (pelvic) {
            penisAttach.insertedDuringPlayback = audioPlaying && CrossesPelvicAnchor({probe.base, aimedTip}, anchor);
            float rootGap = RootSurfaceDistance({probe.base, aimedTip}, audioAnchor);
            if (EnterRootContact(rootGap, penisAttach.rootTouching) && audioPlaying) {
                interactionAudio.PlayPelvicImpact(soundSettings);
            }
        } else {
            penisAttach.rootTouching = false;
        }

        if (pelvic && penisAttach.following && approach.reach > approach.length + 0.01f)
            penisAttach.status = "定位點超出模型長度，請微調站位或偏移";
        else if (penisAttach.following)
            penisAttach.status = pelvic ? "Ryu 軸線已對準骨盆定位點" : "Ryu 末端已追蹤手掌接觸點";
        else
            penisAttach.status = "等待 Ryu 靠近吸附點";
        return;
    }

    // Mouth mode
    penisAttach.rootTouching = false;
    Obj headTf = FindDollBoneForAttach(partnerAnim, {"bip001_head", "head_m", "head"}, 10);
    Obj neckTf = FindDollBoneForAttach(partnerAnim, {"bip001_neck", "neck_m", "neck"}, 9);
    if (!Alive(headTf) || !Alive(neckTf)) {
        penisAttach.following = false;
        penisAttach.followRotation = {};
        penisAttach.status = "目標角色缺少頭部／頸部骨架";
        return;
    }
    const Vec headPos = api.Value<Vec>(m.position, headTf);
    const Vec neckPos = api.Value<Vec>(m.position, neckTf);
    Vec up = headPos - neckPos;
    if (!GflAttach::Normalize(up)) {
        penisAttach.following = false;
        penisAttach.status = "嘴部方向無效";
        return;
    }
    const Quat headRot = Unit(api.Value<Quat>(m.rotation, headTf));
    Vec outward = bodyForward - up * Dot(bodyForward, up);
    if (!GflAttach::Normalize(outward)) outward = Rotate(headRot, {0.f, 0.f, 1.f});
    if (!GflAttach::Normalize(outward)) return;
    Vec right = Cross(up, outward);
    if (!GflAttach::Normalize(right)) return;

    Entrance entrance{};
    entrance.center = headPos + outward * 0.09f - up * 0.045f;
    entrance.right = right;
    entrance.up = up;
    entrance.outward = outward;

    // Refine with lip/eye bones if the GFL2 doll rig provides them
    Obj lipUp = FindDollBoneForAttach(partnerAnim, {"lipmupjoint", "lip_m_up", "upperlip_m"});
    Obj lipDown = FindDollBoneForAttach(partnerAnim, {"lipmdnjoint", "lip_m_dn", "lowerlip_m"});
    if (Alive(lipUp) && Alive(lipDown)) {
        Vec uPos = api.Value<Vec>(m.position, lipUp);
        Vec dPos = api.Value<Vec>(m.position, lipDown);
        Vec mid = Lerp(uPos, dPos, 0.5f);
        if (Finite(mid) && Length(mid - headPos) <= 0.25f) {
            entrance.center = mid;
            entrance.gap = std::max(0.f, Dot(uPos - dPos, entrance.up));
            Obj eyeL = FindDollBoneForAttach(partnerAnim, {"eyelfjoint", "eye_l", "bip001_l_eye"}, 21);
            Obj eyeR = FindDollBoneForAttach(partnerAnim, {"eyertjoint", "eye_r", "bip001_r_eye"}, 22);
            if (Alive(eyeL) && Alive(eyeR)) {
                Vec eL = api.Value<Vec>(m.position, eyeL);
                Vec eR = api.Value<Vec>(m.position, eyeR);
                Vec lat = eR - eL;
                Vec eUp = Lerp(eL, eR, 0.5f) - mid;
                if (GflAttach::Normalize(lat)) {
                    eUp = eUp - lat * Dot(eUp, lat);
                    if (GflAttach::Normalize(eUp)) {
                        Vec out = Cross(lat, eUp);
                        if (GflAttach::Normalize(out)) {
                            if (Dot(out, mid - headPos) < 0.f) { out = out * -1.f; lat = lat * -1.f; }
                            entrance.right = lat;
                            entrance.up = eUp;
                            entrance.outward = out;
                            entrance.gap = std::max(0.f, Dot(uPos - dPos, eUp));
                        }
                    }
                }
            }
        }
    }

    entrance.center = OffsetAnchor(entrance.center, {entrance.right, entrance.up, entrance.outward}, offset);
    ProjectAttachmentMarker(entrance.center);
    Vec desired{};
    const FollowGate gate = FollowTarget(entrance, probe, penisAttach.following, desired, true);
    penisAttach.following = (gate == FollowGate::Accepted);
    const Quat targetRot = penisAttach.following ? AimRotation(probe.tip - probe.base, (probe.tip - probe.base) + desired) : Quat{};
    penisAttach.followRotation = Blend(penisAttach.followRotation, targetRot, step);
    applyFollowRotation();

    const Vec aimedTip = RotateAround(probe.base, penisAttach.followRotation, probe.tip);
    const MouthContactSample sample = SampleMouthContact(entrance, {probe.base, aimedTip});
    penisAttach.insertedDuringPlayback = audioPlaying && sample.inserted;
    penisAttach.lips.Step(sample.touching, sample.inserted, sample.thickness, dt);
    interactionAudio.UpdateMouthAudio(audioPlaying && penisAttach.lips.touching, soundSettings);

    if (penisAttach.following)
        penisAttach.status = penisAttach.lips.touching ? "Ryu 末端追蹤嘴部（接觸中）" : "Ryu 末端追蹤嘴部";
    else
        penisAttach.status = penisAttach.lips.touching ? "嘴部接觸中" : "等待 Ryu 靠近嘴部正面";

    if (penisAttach.lips.opening < 0.002f) return;

    if (!penisAttach.shapesBound || penisAttach.boundActorId != selectedActorId) {
        BindDollMouthShapes(partnerAnim);
    }
    bool appliedShape = false;
    for (auto& shape : penisAttach.faceShapes) {
        Obj ren = shape.renderer.Get();
        Obj mesh = shape.mesh.Get();
        if (!Alive(ren) || !Alive(mesh) || api.Call(m.smrSharedMesh, ren) != mesh) continue;
        void* getArgs[]{&shape.index};
        float baseW = api.Value<float>(m.smrGetBlendWeight, ren, getArgs);
        if (!std::isfinite(baseW)) continue;
        shape.base = baseW;
        shape.written = std::max(baseW, std::clamp(penisAttach.lips.opening / 0.065f, 0.f, 1.f) * 100.f);
        if (shape.written == baseW) { appliedShape = true; continue; }
        void* setArgs[]{&shape.index, &shape.written};
        api.Call(m.smrSetBlendWeight, ren, setArgs);
        shape.changed = true;
        appliedShape = true;
    }
    if (appliedShape) return;

    // Fallback: rotate Jaw bone if no mouth-open BlendShape exists
    Obj jawTf = FindDollBoneForAttach(partnerAnim, {"jawjoint", "jaw_m", "bip001_jaw", "jaw", "mandible", "lowerjaw"}, 23);
    if (!Alive(jawTf)) return;
    Quat jawWorldRot = Unit(api.Value<Quat>(m.rotation, jawTf));
    Quat jawLocalBase = Unit(api.Value<Quat>(m.localRot, jawTf));
    Vec jawPivot = api.Value<Vec>(m.position, jawTf);
    if (!Valid(jawWorldRot) || !Valid(jawLocalBase) || !Finite(jawPivot)) return;
    const float lever = std::abs(Dot(entrance.center - jawPivot, entrance.outward));
    const float halfAngle = JawAngle(penisAttach.lips.opening, entrance.gap, lever) * 0.5f;
    if (halfAngle < 0.001f) return;
    Vec localAxis = Rotate(Inverse(jawWorldRot), entrance.right);
    if (!GflAttach::Normalize(localAxis)) return;
    Quat delta = Unit({localAxis.x * std::sin(halfAngle), localAxis.y * std::sin(halfAngle),
                       localAxis.z * std::sin(halfAngle), std::cos(halfAngle)});
    penisAttach.jawTf = Handle(jawTf);
    penisAttach.jawBaseRot = jawLocalBase;
    penisAttach.jawWrittenRot = Unit(jawLocalBase * delta);
    void* jArgs[]{&penisAttach.jawWrittenRot};
    api.Call(m.setLocalRot, jawTf, jArgs);
    penisAttach.jawWrote = true;
}

void PumpInteractionAudio(float dt) {
    const bool audioPlaying = (playing && !paused) || (masterPlaying && !masterPaused);
    const bool interactionActive = audioPlaying && (penisAttach.insertedDuringPlayback || soundSettings.autoClimaxNoInsert);
    const float activeSpeed = (playing && !paused) ? playbackSpeed : masterSpeed;
    pleasureMeter.Step(interactionActive, dt, activeSpeed, soundSettings.threshold);
    interactionAudio.UpdateInteractionVoice(audioPlaying, pleasureMeter.InBurst(), penisAttach.target,
                                            penisAttach.insertedDuringPlayback, soundSettings, GetTickCount64());
}

void SaveExpressionSettings() {
    try {
        fs::path dir = GflUserPaths::UserDataDir(home);
        fs::create_directories(dir);
        std::ofstream out(dir / L"expression_settings.json", std::ios::binary | std::ios::trunc);
        out << exprRuntime.settings.Encode().dump(2);
    } catch (const std::exception& ex) {
        Log(std::string("SaveExpressionSettings failed: ") + ex.what());
    }
}

void SaveExpressionStudio(const fs::path& customPath = {}) {
    try {
        fs::path target = customPath;
        if (target.empty()) {
            fs::path dir = GflUserPaths::UserDataDir(home);
            fs::create_directories(dir);
            target = dir / L"expression_studio.json";
        } else {
            fs::create_directories(target.parent_path());
        }
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        out << exprRuntime.studio.Encode().dump(2);
        { auto u8 = target.u8string(); exprRuntime.studio.savedPath.assign(reinterpret_cast<const char*>(u8.data()), u8.size()); }
        for (auto& sl : exprRuntime.studio.slots) sl.modified = false;
        exprRuntime.status = "已儲存工作台 JSON";
    } catch (const std::exception& ex) {
        Log(std::string("SaveExpressionStudio failed: ") + ex.what());
        exprRuntime.status = "儲存工作台 JSON 失敗";
    }
}

void LoadExpressionStudio(const fs::path& customPath = {}) {
    try {
        fs::path target = customPath.empty() ? (GflUserPaths::UserDataDir(home) / L"expression_studio.json") : customPath;
        if (!fs::is_regular_file(target)) {
            exprRuntime.status = "找不到工作台 JSON，維持目前設定";
            return;
        }
        std::ifstream in(target, std::ios::binary);
        nlohmann::json stj;
        in >> stj;
        exprRuntime.studio.Read(stj);
        { auto u8 = target.u8string(); exprRuntime.studio.savedPath.assign(reinterpret_cast<const char*>(u8.data()), u8.size()); }
        for (auto& sl : exprRuntime.studio.slots) sl.modified = false;
        exprRuntime.status = "已重新載入工作台 JSON";
    } catch (const std::exception& ex) {
        Log(std::string("LoadExpressionStudio failed: ") + ex.what());
        exprRuntime.status = "載入工作台 JSON 失敗";
    }
}

void ReleaseExpressionLayer() {
    auto restoreEye = [](Handle& h, bool& wroteRot, const Quat& baseRot, const Quat& writtenRot,
                         bool& wroteScale, const Vec& baseScale, const Vec& writtenScale) {
        Obj tf = h.Get();
        if (wroteRot) {
            wroteRot = false;
            if (Alive(tf)) {
                Quat cur = api.Value<Quat>(m.localRot, tf);
                if (Valid(cur) && Same(cur, writtenRot)) {
                    void* args[]{const_cast<Quat*>(&baseRot)};
                    api.Call(m.setLocalRot, tf, args);
                }
            }
        }
        if (wroteScale) {
            wroteScale = false;
            if (Alive(tf)) {
                Vec cur = api.Value<Vec>(m.localScale, tf);
                if (Finite(cur) && GflAttach::Length(cur - writtenScale) < 1e-3f) {
                    void* args[]{const_cast<Vec*>(&baseScale)};
                    api.Call(m.setLocalScale, tf, args);
                }
            }
        }
    };
    restoreEye(exprRuntime.leftEyeTf, exprRuntime.leftEyeWroteRot, exprRuntime.leftEyeBaseRot, exprRuntime.leftEyeWrittenRot,
               exprRuntime.leftEyeWroteScale, exprRuntime.leftEyeBaseScale, exprRuntime.leftEyeWrittenScale);
    restoreEye(exprRuntime.rightEyeTf, exprRuntime.rightEyeWroteRot, exprRuntime.rightEyeBaseRot, exprRuntime.rightEyeWrittenRot,
               exprRuntime.rightEyeWroteScale, exprRuntime.rightEyeBaseScale, exprRuntime.rightEyeWrittenScale);

    for (auto& s : exprRuntime.shapes) {
        if (!s.changed) continue;
        s.changed = false;
        Obj ren = s.renderer.Get();
        Obj mesh = s.mesh.Get();
        if (!Alive(ren) || !Alive(mesh) || !m.smrSharedMesh || !m.smrGetBlendWeight || !m.smrSetBlendWeight) continue;
        if (api.Call(m.smrSharedMesh, ren) != mesh) continue;
        void* ga[]{&s.index};
        float cur = api.Value<float>(m.smrGetBlendWeight, ren, ga);
        if (std::isfinite(cur) && std::abs(cur - s.written) < 0.05f) {
            void* sa[]{&s.index, &s.base};
            api.Call(m.smrSetBlendWeight, ren, sa);
        }
    }

    if (m.matGetFloat && m.matSetFloat && api.il2cpp_string_new) {
        for (auto& bm : exprRuntime.blushMats) {
            if (!bm.changed) continue;
            bm.changed = false;
            Obj mat = bm.material.Get();
            if (!Alive(mat)) continue;
            Obj ps = api.il2cpp_string_new(bm.propName.c_str());
            if (!ps) continue;
            void* ga[]{ps};
            try {
                float cur = api.Value<float>(m.matGetFloat, mat, ga);
                if (std::isfinite(cur) && std::abs(cur - bm.written) < 0.02f) {
                    void* sa[]{ps, &bm.base};
                    api.Call(m.matSetFloat, mat, sa);
                }
            } catch (...) {}
        }
        for (auto& fm : exprRuntime.faceSkinMats) {
            Obj mat = fm.material.Get();
            if (fm.moistureChanged) {
                fm.moistureChanged = false;
                if (Alive(mat)) {
                    Obj ps = api.il2cpp_string_new("_Moisture");
                    if (ps) {
                        void* ga[]{ps};
                        try {
                            float cur = api.Value<float>(m.matGetFloat, mat, ga);
                            if (std::isfinite(cur) && std::abs(cur - fm.writtenMoisture) < 0.02f) {
                                void* sa[]{ps, &fm.baseMoisture};
                                api.Call(m.matSetFloat, mat, sa);
                            }
                        } catch (...) {}
                    }
                }
            }
            if (fm.colorChanged) {
                fm.colorChanged = false;
                if (Alive(mat) && m.matGetColor && m.matSetColor) {
                    Obj ps = api.il2cpp_string_new("_BaseColor");
                    if (ps) {
                        void* ga[]{ps};
                        try {
                            auto cur = api.Value<FacialExprRuntime::BoundFaceSkinMat::Color4>(m.matGetColor, mat, ga);
                            if (std::abs(cur.r - fm.writtenColor.r) < 0.02f &&
                                std::abs(cur.g - fm.writtenColor.g) < 0.02f &&
                                std::abs(cur.b - fm.writtenColor.b) < 0.02f) {
                                void* sa[]{ps, &fm.baseColor};
                                api.Call(m.matSetColor, mat, sa);
                            }
                        } catch (...) {}
                    }
                }
            }
        }
    }
}

void ResetExpressionBinding() {
    ReleaseExpressionLayer();
    exprRuntime.boundActorId = 0;
    exprRuntime.bound = false;
    exprRuntime.headTf = Handle();
    exprRuntime.leftEyeTf = Handle();
    exprRuntime.rightEyeTf = Handle();
    exprRuntime.shapes.clear();
    exprRuntime.blushMats.clear();
    exprRuntime.faceSkinMats.clear();
    exprRuntime.status = "表情系統待命";
}

void BindExpressionTarget(Obj partnerAnim) {
    ResetExpressionBinding();
    exprRuntime.boundActorId = selectedActorId;
    exprRuntime.bound = true;
    if (!Alive(partnerAnim)) return;

    // 1. Bind Head and 3D Eye Bones (GFL2 dolls: Head_M, Face_Eye_L / Face_Eye_R)
    Obj head = FindDollBoneForAttach(partnerAnim, {"head_m", "bip001_head", "head"}, 10);
    Obj leftEye = FindDollBoneForAttach(partnerAnim, {"face_eye_l", "face_base_eye_l", "eye_l", "lefteye", "eye_left"}, 21);
    Obj rightEye = FindDollBoneForAttach(partnerAnim, {"face_eye_r", "face_base_eye_r", "eye_r", "righteye", "eye_right"}, 22);
    if (Alive(head)) exprRuntime.headTf = Handle(head);
    if (Alive(leftEye)) exprRuntime.leftEyeTf = Handle(leftEye);
    if (Alive(rightEye)) exprRuntime.rightEyeTf = Handle(rightEye);

    std::ostringstream dbg;
    dbg << "=== GFL2 Face Expression Bind: " << selectedActorName << " (id=" << selectedActorId << ") ===\n";
    dbg << "Bones: head=" << (Alive(head) ? api.String(api.Call(m.name, head)) : "NONE")
        << " leftEye=" << (Alive(leftEye) ? api.String(api.Call(m.name, leftEye)) : "NONE")
        << " rightEye=" << (Alive(rightEye) ? api.String(api.Call(m.name, rightEye)) : "NONE") << "\n";

    // 2. Scan SkinnedMeshRenderers for face BlendShapes & face material blush properties
    if (m.getCompsInChildren && m.smrType) {
        bool includeInactive = true;
        void* args[]{m.smrType, &includeInactive};
        Obj arr = api.Call(m.getCompsInChildren, partnerAnim, args);
        if (arr) {
            size_t n = static_cast<size_t>(*reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24));
            auto** elems = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
            std::vector<Obj> seenMats;
            for (size_t i = 0; i < n && i < 256; ++i) {
                Obj ren = elems[i];
                if (!Alive(ren)) continue;
                std::string renName = api.String(api.Call(m.name, ren));
                std::string renLow = GflExpr::LowerAscii(renName);
                bool isFaceRen = renLow.find("face") != std::string::npos ||
                                 renLow.find("head") != std::string::npos ||
                                 renLow.find("eye") != std::string::npos ||
                                 renLow.find("cheek") != std::string::npos;

                // 2a. BlendShapes (bind ALL matching L+R shapes at highest priority tier per channel!)
                if (m.smrSharedMesh && m.meshBlendCount && m.meshBlendName && m.smrGetBlendWeight && m.smrSetBlendWeight) {
                    Obj mesh = api.Call(m.smrSharedMesh, ren);
                    if (Alive(mesh)) {
                        int count = api.Value<int>(m.meshBlendCount, mesh);
                        if (count > 0 && count <= 512) {
                            dbg << "SMR BlendShapes [" << renName << "] count=" << count << ":\n";
                            std::array<int, 24> bestPri{};
                            std::vector<std::tuple<int, GflExpr::ShapeChannel, int>> candidates;
                            for (int j = 0; j < count; ++j) {
                                void* ia[]{&j};
                                std::string bname = api.String(api.Call(m.meshBlendName, mesh, ia));
                                auto match = GflExpr::ClassifyBlendShape(bname);
                                dbg << "  [" << j << "] " << bname;
                                if (match.channel != GflExpr::ShapeChannel::None) {
                                    dbg << " -> ch=" << static_cast<int>(match.channel) << " pri=" << match.priority;
                                    size_t ci = static_cast<size_t>(match.channel);
                                    if (ci < bestPri.size()) {
                                        if (match.priority > bestPri[ci]) bestPri[ci] = match.priority;
                                        candidates.emplace_back(j, match.channel, match.priority);
                                    }
                                }
                                dbg << "\n";
                            }
                            for (const auto& [idx, ch, pri] : candidates) {
                                size_t ci = static_cast<size_t>(ch);
                                if (ci < bestPri.size() && pri == bestPri[ci]) {
                                    FacialExprRuntime::BoundShape bs{};
                                    bs.renderer = Handle(ren);
                                    bs.mesh = Handle(mesh);
                                    bs.index = idx;
                                    bs.channel = ch;
                                    exprRuntime.shapes.push_back(std::move(bs));
                                }
                            }
                        }
                    }
                }

                // 2b. Face material blush shader properties
                if (isFaceRen && m.matHasProp && m.matGetFloat && m.matSetFloat && api.il2cpp_string_new) {
                    std::vector<Obj> mats;
                    if (m.renSharedMats) {
                        Obj marr = api.Call(m.renSharedMats, ren);
                        if (marr) {
                            size_t mn = static_cast<size_t>(*reinterpret_cast<uintptr_t*>(static_cast<char*>(marr) + 24));
                            auto** mp = reinterpret_cast<Obj*>(static_cast<char*>(marr) + 32);
                            for (size_t mi = 0; mi < mn && mi < 16; ++mi) {
                                if (Alive(mp[mi])) mats.push_back(mp[mi]);
                            }
                        }
                    }
                    if (mats.empty() && m.rendererSharedMat) {
                        Obj mat = api.Call(m.rendererSharedMat, ren);
                        if (Alive(mat)) mats.push_back(mat);
                    }
                    for (Obj mat : mats) {
                        if (std::find(seenMats.begin(), seenMats.end(), mat) != seenMats.end()) continue;
                        seenMats.push_back(mat);
                        std::string matName = api.String(api.Call(m.name, mat));
                        std::string shdName;
                        Obj shd = m.matShader ? api.Call(m.matShader, mat) : nullptr;
                        if (Alive(shd)) shdName = api.String(api.Call(m.name, shd));
                        dbg << "FaceMat [" << renName << "] mat=" << matName << " shader=" << shdName << ":\n";

                        std::vector<std::string> matchedProps;
                        // Method A: Enumerate all Unity Shader properties (Unity 2019.3+)
                        if (Alive(shd) && m.shaderPropCount && m.shaderPropName && m.shaderPropType) {
                            try {
                                int pc = api.Value<int>(m.shaderPropCount, shd);
                                for (int pi = 0; pi < pc && pi < 512; ++pi) {
                                    void* pa[]{&pi};
                                    std::string pn = api.String(api.Call(m.shaderPropName, shd, pa));
                                    int pt = api.Value<int>(m.shaderPropType, shd, pa);
                                    int pri = GflExpr::ClassifyBlushShaderProperty(pn, pt);
                                    if (pt == 2 || pt == 3) {
                                        Obj ps = api.il2cpp_string_new(pn.c_str());
                                        float fv = 0.f;
                                        if (ps) {
                                            void* ga[]{ps};
                                            try { fv = api.Value<float>(m.matGetFloat, mat, ga); } catch (...) {}
                                        }
                                        dbg << "  prop[" << pi << "] " << pn << " type=" << pt << " val=" << fv;
                                        if (pri > 0) {
                                            dbg << " [BLUSH pri=" << pri << "]";
                                            matchedProps.push_back(pn);
                                        }
                                        dbg << "\n";
                                    } else {
                                        dbg << "  prop[" << pi << "] " << pn << " type=" << pt << "\n";
                                    }
                                }
                            } catch (...) {}
                        }
                        // Method B: Fallback probe of common anime/Unity blush float names
                        if (matchedProps.empty()) {
                            for (const char* pn : {
                                     "_Blush", "_BlushIntensity", "_BlushAlpha", "_BlushWeight", "_BlushStrength",
                                     "_CheekBlush", "_FaceBlush", "_EmotionBlend", "_ShyIntensity", "_ShyAlpha",
                                     "_Flush", "_CheekRed", "_Redness", "_FaceRed", "_BlushValue", "_BlushFactor",
                                     "_BlushScale", "_CheekAlpha", "_BlushBlend"}) {
                                Obj ps = api.il2cpp_string_new(pn);
                                if (!ps) continue;
                                void* pa[]{ps};
                                try {
                                    if (api.Value<bool>(m.matHasProp, mat, pa)) {
                                        float fv = api.Value<float>(m.matGetFloat, mat, pa);
                                        dbg << "  probed " << pn << "=" << fv << " [BLUSH]\n";
                                        matchedProps.emplace_back(pn);
                                    }
                                } catch (...) {}
                            }
                        }
                        for (const auto& pn : matchedProps) {
                            FacialExprRuntime::BoundBlushMat bm{};
                            bm.material = Handle(mat);
                            bm.propName = pn;
                            exprRuntime.blushMats.push_back(std::move(bm));
                        }
                        // Bind GFL2 face skin material (faceuber only, excluding eyelash/eye) for _Moisture & _BaseColor blush tint
                        std::string matLow = GflExpr::LowerAscii(matName);
                        if (matLow.find("face") != std::string::npos && matLow.find("eyelash") == std::string::npos &&
                            matLow.find("eye") == std::string::npos) {
                            FacialExprRuntime::BoundFaceSkinMat fm{};
                            fm.material = Handle(mat);
                            if (Obj psM = api.il2cpp_string_new("_Moisture")) {
                                void* pa[]{psM};
                                try { fm.hasMoisture = api.Value<bool>(m.matHasProp, mat, pa); } catch (...) {}
                            }
                            if (Obj psC = api.il2cpp_string_new("_BaseColor")) {
                                void* pa[]{psC};
                                try { fm.hasBaseColor = api.Value<bool>(m.matHasProp, mat, pa); } catch (...) {}
                            }
                            if (fm.hasMoisture || fm.hasBaseColor) {
                                exprRuntime.faceSkinMats.push_back(std::move(fm));
                            }
                        }
                    }
                }
            }
        }
    }

    WriteFile(L"face_expression_debug.txt", dbg.str());

    int eyeCount = (Alive(exprRuntime.leftEyeTf.Get()) ? 1 : 0) + (Alive(exprRuntime.rightEyeTf.Get()) ? 1 : 0);
    int blushShapeCount = 0;
    for (const auto& s : exprRuntime.shapes) {
        if (s.channel == GflExpr::ShapeChannel::Blush) ++blushShapeCount;
    }
    int blushTotal = static_cast<int>(exprRuntime.blushMats.size()) + blushShapeCount +
                     static_cast<int>(exprRuntime.faceSkinMats.size());
    exprRuntime.status = "已綁定 · 眼骨 " + std::to_string(eyeCount) +
                         " · 臉部形變 " + std::to_string(exprRuntime.shapes.size()) +
                         " · 臉部材質 " + std::to_string(blushTotal);
}

void PumpFacialExpression(float dt) {
    const bool mouthYielded = penisAttach.lips.opening >= 0.002f;
    exprRuntime.weights = GflExpr::Step(
        exprRuntime.weights, exprRuntime.settings, mouthYielded,
        pleasureMeter.pleasure, pleasureMeter.InBurst(), dt, &exprRuntime.studio);

    if (!exprRuntime.weights.AnyActive() && !exprRuntime.settings.gazeHold) return;

    Obj partnerAnim = FindSelectedAnimator();
    if (!Alive(partnerAnim)) return;
    if (scannedBones.empty()) ScanBonesForSelected();
    if (!exprRuntime.bound || exprRuntime.boundActorId != selectedActorId) {
        BindExpressionTarget(partnerAnim);
    }

    const auto& w = exprRuntime.weights;

    // 1. Apply 3D Eye Bones (Gaze roll-up, cross-eye, dazed down, tremor, pupil shrink)
    auto applyEye = [&](Handle& h, bool leftEye, bool& wroteRot, Quat& baseRot, Quat& writtenRot,
                        bool& wroteScale, Vec& baseScale, Vec& writtenScale) {
        Obj tf = h.Get();
        if (!Alive(tf)) return;
        Quat curRot = api.Value<Quat>(m.localRot, tf);
        if (Valid(curRot) && (w.gazeUp > 0.001f || std::abs(w.gazeCross) > 0.001f || w.gazeDown > 0.001f ||
                              w.tremor > 0.001f || exprRuntime.settings.gazeHold)) {
            baseRot = curRot;
            Quat delta = GflExpr::EyeGazeDeltaQuat(
                {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, leftEye,
                w.gazeUp, w.gazeCross, w.gazeDown, w.tremor, w.clock,
                exprRuntime.studio.globalRollUpDeg,
                exprRuntime.studio.globalCrossDeg,
                exprRuntime.studio.globalDownDeg);
            Quat target = exprRuntime.settings.gazeHold
                ? delta
                : Unit(baseRot * delta);
            if (Valid(target)) {
                void* args[]{&target};
                api.Call(m.setLocalRot, tf, args);
                writtenRot = target;
                wroteRot = true;
            }
        }
        if (w.shrink > 0.001f) {
            Vec curScale = api.Value<Vec>(m.localScale, tf);
            if (Finite(curScale)) {
                baseScale = curScale;
                float sf = GflExpr::PupilShrinkScale(w.shrink);
                Vec target{curScale.x * sf, curScale.y * sf, curScale.z * sf};
                void* args[]{&target};
                api.Call(m.setLocalScale, tf, args);
                writtenScale = target;
                wroteScale = true;
            }
        }
    };
    applyEye(exprRuntime.leftEyeTf, true, exprRuntime.leftEyeWroteRot, exprRuntime.leftEyeBaseRot, exprRuntime.leftEyeWrittenRot,
             exprRuntime.leftEyeWroteScale, exprRuntime.leftEyeBaseScale, exprRuntime.leftEyeWrittenScale);
    applyEye(exprRuntime.rightEyeTf, false, exprRuntime.rightEyeWroteRot, exprRuntime.rightEyeBaseRot, exprRuntime.rightEyeWrittenRot,
             exprRuntime.rightEyeWroteScale, exprRuntime.rightEyeBaseScale, exprRuntime.rightEyeWrittenScale);

    // 2. Apply BlendShapes (all 24 GFL2 face shapes + breathing wave)
    if (m.smrSharedMesh && m.smrGetBlendWeight && m.smrSetBlendWeight) {
        auto channelWeight = [&](GflExpr::ShapeChannel ch) -> float {
            using C = GflExpr::ShapeChannel;
            switch (ch) {
            case C::MouthA: return GflExpr::BreathingMouthWeight(w.morph.mouthA, w.climax, w.clock, w.breathAmp);
            case C::MouthI: return w.morph.mouthI;
            case C::MouthU: return GflExpr::BreathingMouthWeight(w.morph.mouthU, w.climax, w.clock, w.breathAmp);
            case C::MouthE: return w.morph.mouthE;
            case C::MouthO: return GflExpr::BreathingMouthWeight(w.morph.mouthO, w.climax, w.clock, w.breathAmp);
            case C::MouthUp: return w.morph.mouthUp;
            case C::MouthDown: return w.morph.mouthDown;
            case C::EyeClose: return std::max(w.upperLid, w.morph.eyeClose);
            case C::EyeCloseDown: return w.morph.eyeCloseDown;
            case C::EyeSmile: return w.morph.eyeSmile;
            case C::EyeAttack: return w.morph.eyeAttack;
            case C::EyeSurprise: return w.morph.eyeSurprise;
            case C::BrowAngry: return std::max(w.browFurrow, w.morph.browAngry);
            case C::BrowSad: return std::max(w.brows, w.morph.browSad);
            case C::BrowUp: return w.morph.browUp;
            case C::BrowDown: return w.morph.browDown;
            case C::Tongue: return w.tongue;
            case C::Blush: return w.blush;
            default: return 0.f;
            }
        };
        for (auto& s : exprRuntime.shapes) {
            float weight01 = std::clamp(channelWeight(s.channel), 0.f, 1.f);
            if (weight01 <= 0.001f) continue;
            Obj ren = s.renderer.Get();
            Obj mesh = s.mesh.Get();
            if (!Alive(ren) || !Alive(mesh) || api.Call(m.smrSharedMesh, ren) != mesh) continue;
            void* ga[]{&s.index};
            float base = api.Value<float>(m.smrGetBlendWeight, ren, ga);
            if (!std::isfinite(base)) base = 0.f;
            float target = std::clamp(std::max(base, weight01 * 100.f), 0.f, 100.f);
            s.base = base;
            s.written = target;
            void* sa[]{&s.index, &target};
            api.Call(m.smrSetBlendWeight, ren, sa);
            s.changed = true;
        }
    }

    // 3. Apply Face Material Blush & Moisture (_Moisture + rosy _BaseColor tint on faceuber)
    if (m.matGetFloat && m.matSetFloat && api.il2cpp_string_new) {
        if (w.blush > 0.001f) {
            for (auto& bm : exprRuntime.blushMats) {
                Obj mat = bm.material.Get();
                if (!Alive(mat)) continue;
                Obj ps = api.il2cpp_string_new(bm.propName.c_str());
                if (!ps) continue;
                void* ga[]{ps};
                try {
                    float base = api.Value<float>(m.matGetFloat, mat, ga);
                    if (!std::isfinite(base)) base = 0.f;
                    float target = std::clamp(std::max(base, w.blush), 0.f, 1.f);
                    bm.base = base;
                    bm.written = target;
                    void* sa[]{ps, &target};
                    api.Call(m.matSetFloat, mat, sa);
                    bm.changed = true;
                } catch (...) {}
            }
        }
        for (auto& fm : exprRuntime.faceSkinMats) {
            Obj mat = fm.material.Get();
            if (!Alive(mat)) continue;
            if (fm.hasMoisture && w.moisture > 0.001f) {
                if (Obj ps = api.il2cpp_string_new("_Moisture")) {
                    void* ga[]{ps};
                    try {
                        float base = api.Value<float>(m.matGetFloat, mat, ga);
                        if (!std::isfinite(base)) base = 0.f;
                        float target = std::clamp(std::max(base, w.moisture), 0.f, 1.f);
                        fm.baseMoisture = base;
                        fm.writtenMoisture = target;
                        void* sa[]{ps, &target};
                        api.Call(m.matSetFloat, mat, sa);
                        fm.moistureChanged = true;
                    } catch (...) {}
                }
            }
            if (fm.hasBaseColor && exprRuntime.blushMats.empty() && w.blush > 0.001f && m.matGetColor && m.matSetColor) {
                if (Obj ps = api.il2cpp_string_new("_BaseColor")) {
                    void* ga[]{ps};
                    try {
                        auto base = api.Value<FacialExprRuntime::BoundFaceSkinMat::Color4>(m.matGetColor, mat, ga);
                        if (std::isfinite(base.r) && std::isfinite(base.g) && std::isfinite(base.b)) {
                            auto target = base;
                            target.g = std::clamp(base.g * (1.f - 0.14f * w.blush), 0.f, 1.f);
                            target.b = std::clamp(base.b * (1.f - 0.16f * w.blush), 0.f, 1.f);
                            fm.baseColor = base;
                            fm.writtenColor = target;
                            void* sa[]{ps, &target};
                            api.Call(m.matSetColor, mat, sa);
                            fm.colorChanged = true;
                        }
                    } catch (...) {}
                }
            }
        }
    }
}

void AcquirePlayAnchor(bool forceCameraFront = false);

GflPresets::Calibration CaptureCurrentCalibration() {
    GflPresets::Calibration c;
    c.target = selectedActorName;
    c.animation = selectedMotion;
    c.masterAnimation = masterMotion;
    c.loop = loopEnabled;
    c.masterLoop = masterLoop;
    c.speed = playbackSpeed;
    c.rangeStart = rangeStart;
    c.rangeEnd = rangeEnd;
    c.rangeLoop = rangeLoop;
    c.bones = boneSettings;
    c.masterBones = masterBoneSettings;
    c.attachmentTarget = penisAttach.target;
    c.attachmentOffsets = penisAttach.offsets;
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
    masterBoneSettings = cal.masterBones;
    penisAttach.target = cal.attachmentTarget;
    penisAttach.offsets = cal.attachmentOffsets;
    penisAttach.following = false;
    penisAttach.followRotation = {};
    playbackTime = cal.rangeLoop ? cal.rangeStart : 0.f;
    if (const auto* clip = FindClip(selectedMotion)) playbackDuration = clip->duration;
    else playbackDuration = 0.f;
    playing = startPlaying;
    paused = false;
    if (!cal.masterAnimation.empty() && cal.masterAnimation != "none") {
        masterMotion = cal.masterAnimation;
        masterLoop = cal.masterLoop;
        masterTime = 0.f;
        if (const auto* mclip = FindClip(masterMotion)) masterDuration = mclip->duration;
        else masterDuration = 0.f;
        if (startPlaying) {
            if (!Alive(masterAnim.Get())) SpawnRyuMaster(false);
            if (masterBones.empty() && Alive(masterAnim.Get())) ScanMasterBones();
            masterPlaying = true;
            masterPaused = false;
        }
    }
    if (startPlaying) AcquirePlayAnchor(false);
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
    tableModelConfigIds.clear();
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

    // 1. Parse protobuf records (header: uint32 hdrLen + index; body: repeated length-delimited records with f1=id, f2=name)
    //    This gives exact ModelConfigId -> PartsTypeId (= ModelConfigId + 1,000,000) for all 38+ modular ReplaceableModel skins!
    if (data.size() > 8) {
        auto readVarint = [&](size_t& p, size_t end) -> uint64_t {
            uint64_t val = 0;
            int sh = 0;
            while (p < end && sh < 64) {
                uint8_t b = static_cast<uint8_t>(data[p++]);
                val |= uint64_t(b & 0x7F) << sh;
                if ((b & 0x80) == 0) break;
                sh += 7;
            }
            return val;
        };
        uint32_t hdrLen = 0;
        std::memcpy(&hdrLen, data.data(), 4);
        size_t p = 4 + size_t(hdrLen);
        while (p < data.size()) {
            uint64_t tag = readVarint(p, data.size());
            if ((tag & 7) != 2) break;
            uint64_t len = readVarint(p, data.size());
            size_t end = std::min(data.size(), p + size_t(len));
            size_t sp = p;
            uint32_t recId = 0;
            std::string recName;
            while (sp < end) {
                uint64_t st = readVarint(sp, end);
                uint32_t fn = uint32_t(st >> 3);
                uint32_t wt = uint32_t(st & 7);
                if (wt == 0) {
                    uint64_t v = readVarint(sp, end);
                    if (fn == 1) recId = uint32_t(v);
                } else if (wt == 2) {
                    uint64_t sl = readVarint(sp, end);
                    if (fn == 2 && sp + size_t(sl) <= end) {
                        recName.assign(data.data() + sp, size_t(sl));
                    }
                    sp = std::min(end, sp + size_t(sl));
                } else if (wt == 5) { sp = std::min(end, sp + 4); }
                else if (wt == 1) { sp = std::min(end, sp + 8); }
                else break;
            }
            if (recId > 0 && !recName.empty()) {
                tableModelConfigIds[recName] = recId;
            }
            p = end;
        }
    }

    // 2. Register playable character model IDs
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
    Log("ScanModelConfigTable: found " + std::to_string(tableModelIds.size()) +
        " character model IDs (" + std::to_string(tableModelConfigIds.size()) + " numeric IDs)");

    // 3. Parse PartsTypeListData.bytes: PartsTypeId -> list of PartsGroupIds (for universal ReplaceableModel equipping!)
    tablePartsTypeGroups.clear();
    fs::path ptPath = fs::path(exeBuf).parent_path() /
                      L"GF2_Exilium_Data" / L"LocalCache" / L"Data" / L"Table" / L"PartsTypeListData.bytes";
    std::ifstream ptIn(ptPath, std::ios::binary);
    if (ptIn) {
        std::string ptData((std::istreambuf_iterator<char>(ptIn)), std::istreambuf_iterator<char>());
        if (ptData.size() > 8) {
            auto rv = [&](size_t& p, size_t end) -> uint64_t {
                uint64_t val = 0; int sh = 0;
                while (p < end && sh < 64) {
                    uint8_t b = static_cast<uint8_t>(ptData[p++]);
                    val |= uint64_t(b & 0x7F) << sh;
                    if ((b & 0x80) == 0) break;
                    sh += 7;
                }
                return val;
            };
            uint32_t hdrLen = 0;
            std::memcpy(&hdrLen, ptData.data(), 4);
            size_t p = 4 + size_t(hdrLen);
            while (p < ptData.size()) {
                uint64_t tag = rv(p, ptData.size());
                if ((tag & 7) != 2) break;
                uint64_t len = rv(p, ptData.size());
                size_t me = std::min(ptData.size(), p + size_t(len));
                size_t mp = p;
                uint32_t ptId = 0;
                std::vector<uint32_t> groups;
                while (mp < me) {
                    uint64_t mt = rv(mp, me);
                    uint32_t mfn = uint32_t(mt >> 3), mwt = uint32_t(mt & 7);
                    if (mwt == 0) {
                        uint64_t v = rv(mp, me);
                        if (mfn == 1) ptId = uint32_t(v);
                        else if (mfn == 2) groups.push_back(uint32_t(v));
                    } else if (mwt == 2) {
                        uint64_t pl = rv(mp, me);
                        size_t pe = std::min(me, mp + size_t(pl));
                        if (mfn == 2) {
                            while (mp < pe) groups.push_back(uint32_t(rv(mp, pe)));
                        }
                        mp = pe;
                    } else break;
                }
                if (ptId > 0 && !groups.empty()) tablePartsTypeGroups[ptId] = std::move(groups);
                p = me;
            }
            Log("ScanPartsTypeList: parsed " + std::to_string(tablePartsTypeGroups.size()) + " modular skins");
        }
    }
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
                    aname.find("Visual_Mesh") != std::string::npos ||
                    GflRoster::IsNonCharacterModel(aname)) continue;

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

bool ComputeCameraFrontPos(Obj ignoreTf, Vec& outPos, Vec& outCamPos, Vec& outCamFwd) {
    outCamPos = {};
    outCamFwd = {0.f, 0.f, 1.f};
    bool usedFreeCam = false;
    if (freeCamEnabled) {
        outCamPos = freeCamView.position;
        outCamFwd = Unit(Rotate(freeCamView.Rotation(), {0.f, 0.f, 1.f}));
        usedFreeCam = true;
    } else {
        Obj cam = FindActiveCamera();
        Obj camTf = Alive(cam) ? api.Call(m.transform, cam) : nullptr;
        if (!Alive(camTf)) return false;
        outCamPos = api.Value<Vec>(m.position, camTf);
        outCamFwd = Unit(api.Value<Vec>(m.forward, camTf));
    }
    if (Dot(outCamFwd, outCamFwd) < 0.01f) outCamFwd = {0.f, 0.f, 1.f};

    // Place character's chest/waist (root + 0.90m Y) dead-center along the 3D camera ray at 2.1m!
    outPos = outCamPos + outCamFwd * 2.1f - Vec{0.f, 0.90f, 0.f};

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
                    if (!Alive(ago) || ago == spawnedGo.Get() || ago == masterGo.Get()) continue;
                    Obj atf = api.Call(m.transform, a);
                    if (!Alive(atf) || atf == ignoreTf) continue;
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
    return true;
}

bool PlaceInFrontOfCamera(Obj tf, Vec& outPos) {
    if (!Alive(tf)) return false;
    Vec camPos{}, camFwd{};
    if (!ComputeCameraFrontPos(tf, outPos, camPos, camFwd)) return false;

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

void AcquirePlayAnchor(bool /*forceCameraFront*/) {
    // Move Master (and Partner using Master's XYZ) to 2.1m in front of the current camera,
    // using a FIXED neutral rotation (identity) so camera rotation NEVER causes Partner to drift!
    Obj anim = FindSelectedAnimator();
    Obj mAnim = masterAnim.Get();
    Obj refTf = Alive(mAnim) ? api.Call(m.transform, mAnim)
              : (Alive(anim) ? api.Call(m.transform, anim) : nullptr);

    Vec p{}, camPos{}, camFwd{};
    if (!ComputeCameraFrontPos(refTf, p, camPos, camFwd)) return;

    playAnchorPos = p;
    playAnchorRot = Quat{0.f, 0.f, 0.f, 1.f};
    playAnchorActive = true;

    if (Alive(mAnim)) {
        Obj mTf = api.Call(m.transform, mAnim);
        if (Alive(mTf)) {
            void* pa[]{&playAnchorPos};
            void* ra[]{&playAnchorRot};
            api.Call(m.setPosition, mTf, pa);
            api.Call(m.setRotation, mTf, ra);
        }
    }
    if (Alive(anim)) {
        Obj rootTf = api.Call(m.transform, anim);
        if (Alive(rootTf)) {
            void* pa[]{&playAnchorPos};
            void* ra[]{&playAnchorRot};
            api.Call(m.setPosition, rootTf, pa);
            api.Call(m.setRotation, rootTf, ra);
        }
    }
    Log("Locked playback anchor (XYZ only, fixed rot) at camera front pos=(" +
        std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ")");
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
            if (m.getCompsInChildren && m.compType && api.il2cpp_class_get_name) {
                bool inc = true;
                void* ca[]{m.compType, &inc};
                Obj carr = api.Call(m.getCompsInChildren, anim, ca);
                if (carr) {
                    auto cn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(carr) + 24);
                    auto cp = reinterpret_cast<Obj*>(static_cast<char*>(carr) + 32);
                    std::map<std::string, std::pair<int, int>> allCounts; // clsName -> (total, enabled)
                    for (size_t k = 0; k < std::min<size_t>(cn, 2048); ++k) {
                        if (!cp[k]) continue;
                        const char* clsn = api.il2cpp_class_get_name(api.il2cpp_object_get_class(cp[k]));
                        if (!clsn) continue;
                        std::string s(clsn);
                        if (s == "Transform" || s == "SkinnedMeshRenderer" || s == "MeshFilter" || s == "MeshRenderer") continue;
                        auto& p = allCounts[s];
                        p.first++;
                        bool en = true;
                        if (m.active) { try { en = api.Value<bool>(m.active, cp[k]); } catch (...) {} }
                        if (en) p.second++;
                    }
                    if (!allCounts.empty()) {
                        out << "  ChildComponents:";
                        for (const auto& [k, v] : allCounts) out << " " << k << "(" << v.second << "/" << v.first << ")";
                        out << "\n";
                    }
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
    actors.erase(std::remove_if(actors.begin(), actors.end(), [](const Actor& a) { return a.isSpawned && a.name.find("[主控]") == std::string::npos; }), actors.end());
    spawnedGo = Handle();
    spawnedAnim = Handle();
    spawnedIdentity.clear();
    spawnedModularSlots.clear();
    pendingMeshLoads.clear();
    spawnStatus = "已移除生成角色";
}

void RemoveRyuMaster() {
    Obj mAnim = masterAnim.Get();
    if (Alive(mAnim) && api.Value<int>(m.id, mAnim) == selectedActorId) {
        ReleaseBoneWrites();
        playing = false;
        activeSlot = -1;
    }
    Obj go = masterGo.Get();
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
    actors.erase(std::remove_if(actors.begin(), actors.end(), [](const Actor& a) { return a.name.find("[主控]") != std::string::npos; }), actors.end());
    masterGo = Handle();
    masterAnim = Handle();
    masterBones.clear();
    masterBoneByPath.clear();
    masterBoneByNameLower.clear();
    masterPlaying = false;
    masterPaused = false;
    masterKeepObjs.clear();
    masterStatus = "已移除主控角色 (Ryu MMD)";
}

fs::path FindRyuPmxPath() {
    const std::vector<fs::path> dirs{
        DataDir() / L"models" / L"ryu",
        home / L"models" / L"ryu",
        fs::path(L"G:\\Project\\GFL2-mod\\gfl2-resource\\model\\[MOD] man Ryu ~ to ~ (naked)")
    };
    for (const auto& dir : dirs) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) continue;
        fs::path preferred = dir / L"カスタム少女.pmx";
        if (fs::is_regular_file(preferred, ec)) return preferred;
        for (const auto& ent : fs::directory_iterator(dir, ec)) {
            if (!ent.is_regular_file(ec)) continue;
            auto ext = ent.path().extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
            if (ext == L".pmx") return ent.path();
        }
    }
    return {};
}

bool SpawnRyuMaster(bool selectAsTarget) {
    if (!api.il2cpp_object_new || !api.il2cpp_string_new || !m.goClass || !m.goCtorName || !m.goAddComp ||
        !m.meshClass || !m.meshCtor || !m.meshSetVerts || !m.meshSetNormals || !m.meshSetUv ||
        !m.meshSetBoneWeights || !m.meshSetBindposes || !m.meshSetSubMeshCount || !m.meshSetTriangles ||
        !m.vec3Class || !m.vec2Class || !m.bwClass || !m.mat4Class || !m.int32Class ||
        !m.smrType || !m.smrSetSharedMesh || !m.smrSetBones || !m.smrSetRootBone || !m.renSetSharedMats ||
        !m.matClass || !m.matCtor) {
        masterStatus = "Unity 動態建立網格 API 不完整";
        Log("SpawnRyuMaster: missing Unity mesh builder APIs");
        return false;
    }

    fs::path pmxPath = FindRyuPmxPath();
    if (pmxPath.empty()) {
        masterStatus = "找不到 Ryu PMX 模型檔（請放置於 models\\ryu\\）";
        Log("SpawnRyuMaster: PMX file not found");
        return false;
    }

    GflPmx::Model pmx;
    std::string pmxErr;
    if (!GflPmx::LoadPmxFile(pmxPath, pmx, pmxErr, 0.08f)) {
        masterStatus = "PMX 解析失敗：" + pmxErr;
        Log("SpawnRyuMaster: " + pmxErr);
        return false;
    }

    RemoveRyuMaster();

    try {
        // Find opaque & alpha-blended shaders that work cleanly in GFL2 URP
        Obj shader = nullptr;
        Obj alphaShader = nullptr;
        if (m.shaderFind) {
            for (const char* sn : {"Universal Render Pipeline/Lit", "Universal Render Pipeline/Simple Lit",
                                   "Universal Render Pipeline/Unlit", "Unlit/Texture", "Standard", "Sprites/Default"}) {
                Obj s = api.il2cpp_string_new(sn);
                if (!s) continue;
                void* a[]{s};
                try {
                    Obj cand = api.Call(m.shaderFind, nullptr, a);
                    if (Alive(cand)) { shader = cand; Log(std::string("Ryu shader: ") + sn); break; }
                } catch (...) {}
            }
            for (const char* sn : {"Unlit/Transparent", "Sprites/Default", "UI/Default",
                                   "Unlit/Transparent Cutout", "Legacy Shaders/Transparent/Diffuse"}) {
                Obj s = api.il2cpp_string_new(sn);
                if (!s) continue;
                void* a[]{s};
                try {
                    Obj cand = api.Call(m.shaderFind, nullptr, a);
                    if (Alive(cand)) { alphaShader = cand; Log(std::string("Ryu alphaShader: ") + sn); break; }
                } catch (...) {}
            }
        }
        // Fallback: borrow shader from an existing visible scene character
        if (!Alive(shader) && m.find && m.animatorType && m.getCompsInChildren && m.smrType && m.rendererSharedMat && m.matShader) {
            void* fa[]{m.animatorType};
            Obj arr = api.Call(m.find, nullptr, fa);
            if (arr) {
                auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
                auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
                for (size_t i = 0; i < std::min<size_t>(n, 64) && !Alive(shader); ++i) {
                    if (!Alive(ptr[i]) || !api.Value<bool>(m.active, ptr[i])) continue;
                    bool inc = false;
                    void* sa[]{m.smrType, &inc};
                    Obj sarr = api.Call(m.getCompsInChildren, ptr[i], sa);
                    if (!sarr) continue;
                    auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
                    auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
                    for (size_t k = 0; k < std::min<size_t>(sn, 8); ++k) {
                        if (!Alive(sp[k])) continue;
                        Obj mat = api.Call(m.rendererSharedMat, sp[k]);
                        if (!Alive(mat)) continue;
                        Obj shd = api.Call(m.matShader, mat);
                        if (Alive(shd)) { shader = shd; break; }
                    }
                }
            }
        }
        if (!Alive(shader)) {
            masterStatus = "找不到可用的 URP Shader";
            return false;
        }

        // Create root GameObject("Ryu_MMD")
        Obj rootGo = api.il2cpp_object_new(m.goClass);
        Obj rootName = api.il2cpp_string_new("Ryu_MMD");
        void* ctorArgs[]{rootName};
        api.Call(m.goCtorName, rootGo, ctorArgs);
        Obj rootTf = api.Call(m.goTransform, rootGo);

        // Attach Animator so Ryu integrates seamlessly with Actor dropdown, Skeleton editor, & Animation playback!
        void* animAddArgs[]{m.animatorType};
        Obj animComp = api.Call(m.goAddComp, rootGo, animAddArgs);

        // Build full bone Transform hierarchy
        std::vector<Obj> boneTfs(pmx.bones.size(), nullptr);
        for (size_t i = 0; i < pmx.bones.size(); ++i) {
            Obj bGo = api.il2cpp_object_new(m.goClass);
            std::string bn = pmx.bones[i].name.empty() ? ("bone_" + std::to_string(i)) : pmx.bones[i].name;
            Obj bName = api.il2cpp_string_new(bn.c_str());
            void* ba[]{bName};
            api.Call(m.goCtorName, bGo, ba);
            boneTfs[i] = api.Call(m.goTransform, bGo);
        }
        for (size_t i = 0; i < pmx.bones.size(); ++i) {
            int p = pmx.bones[i].parent;
            Obj parentTf = (p >= 0 && size_t(p) < boneTfs.size()) ? boneTfs[size_t(p)] : rootTf;
            bool worldStays = false;
            void* spArgs[]{parentTf, &worldStays};
            api.Call(m.tfSetParent, boneTfs[i], spArgs);
            Vec lp{pmx.bones[i].localPos.x, pmx.bones[i].localPos.y, pmx.bones[i].localPos.z};
            void* lpArgs[]{&lp};
            api.Call(m.setLocalPos, boneTfs[i], lpArgs);
        }

        // Build UnityEngine.Mesh
        Obj mesh = api.il2cpp_object_new(m.meshClass);
        api.Call(m.meshCtor, mesh);
        masterKeepObjs.emplace_back(mesh);

        // Set vertices, normals, UVs, boneWeights
        const size_t vc = pmx.vertices.size();
        Obj vArr = api.il2cpp_array_new(m.vec3Class, vc);
        Obj nArr = api.il2cpp_array_new(m.vec3Class, vc);
        Obj uArr = api.il2cpp_array_new(m.vec2Class, vc);
        Obj bwArr = api.il2cpp_array_new(m.bwClass, vc);
        std::memcpy(static_cast<char*>(vArr) + 32, pmx.vertices.data(), vc * sizeof(GflPmx::Vec3));
        std::memcpy(static_cast<char*>(nArr) + 32, pmx.normals.data(), vc * sizeof(GflPmx::Vec3));
        std::memcpy(static_cast<char*>(uArr) + 32, pmx.uvs.data(), vc * sizeof(GflPmx::Vec2));
        std::memcpy(static_cast<char*>(bwArr) + 32, pmx.weights.data(), vc * sizeof(GflPmx::UnityBoneWeight));
        { void* a[]{vArr}; api.Call(m.meshSetVerts, mesh, a); }
        { void* a[]{nArr}; api.Call(m.meshSetNormals, mesh, a); }
        { void* a[]{uArr}; api.Call(m.meshSetUv, mesh, a); }
        { void* a[]{bwArr}; api.Call(m.meshSetBoneWeights, mesh, a); }

        // Build inverse bindpose matrices (column-major identity with -worldPos in column 3)
        const size_t bc = pmx.bones.size();
        Obj bpArr = api.il2cpp_array_new(m.mat4Class, bc);
        auto* bpPtr = reinterpret_cast<Mat4*>(static_cast<char*>(bpArr) + 32);
        for (size_t i = 0; i < bc; ++i) {
            Mat4 inv{};
            inv.m[0] = 1.f; inv.m[5] = 1.f; inv.m[10] = 1.f; inv.m[15] = 1.f;
            inv.m[12] = -pmx.bones[i].worldPos.x;
            inv.m[13] = -pmx.bones[i].worldPos.y;
            inv.m[14] = -pmx.bones[i].worldPos.z;
            bpPtr[i] = inv;
        }
        { void* a[]{bpArr}; api.Call(m.meshSetBindposes, mesh, a); }

        // Load BMP textures into Unity Texture2D (first so we know which materials need alpha blending!)
        fs::path modelDir = pmxPath.parent_path();
        std::vector<Obj> texObjs(pmx.textures.size(), nullptr);
        std::vector<bool> texHasAlpha(pmx.textures.size(), false);
        if (m.tex2dClass && (m.tex2dCtor || m.tex2dCtor2) && m.tex2dLoadRaw && m.tex2dApply && m.byteClass) {
            for (size_t ti = 0; ti < pmx.textures.size(); ++ti) {
                if (pmx.textures[ti].empty()) continue;
                try {
                    int wlen = MultiByteToWideChar(CP_UTF8, 0, pmx.textures[ti].c_str(), int(pmx.textures[ti].size()), nullptr, 0);
                    std::wstring relW(wlen, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, pmx.textures[ti].c_str(), int(pmx.textures[ti].size()), relW.data(), wlen);
                    GflPmx::RgbaImage img;
                    if (!GflPmx::LoadBmpRgba(modelDir / relW, img)) continue;
                    texHasAlpha[ti] = img.hasAlpha;
                    Obj t2d = api.il2cpp_object_new(m.tex2dClass);
                    if (m.tex2dCtor) {
                        int fmtRgba32 = 4; // UnityEngine.TextureFormat.RGBA32
                        bool mipChain = false;
                        void* ta[]{&img.width, &img.height, &fmtRgba32, &mipChain};
                        api.Call(m.tex2dCtor, t2d, ta);
                    } else {
                        void* ta[]{&img.width, &img.height};
                        api.Call(m.tex2dCtor2, t2d, ta);
                    }
                    Obj byteArr = api.il2cpp_array_new(m.byteClass, img.rgba.size());
                    std::memcpy(static_cast<char*>(byteArr) + 32, img.rgba.data(), img.rgba.size());
                    void* la[]{byteArr};
                    api.Call(m.tex2dLoadRaw, t2d, la);
                    api.Call(m.tex2dApply, t2d);
                    texObjs[ti] = t2d;
                    masterKeepObjs.emplace_back(t2d);
                } catch (const std::exception& ex) {
                    Log("Ryu texture skip [" + pmx.textures[ti] + "]: " + ex.what());
                }
            }
        }

        // Build submeshes (one per PMX material)
        int subCount = std::max(1, int(pmx.materials.size()));
        { void* a[]{&subCount}; api.Call(m.meshSetSubMeshCount, mesh, a); }
        for (int mi = 0; mi < int(pmx.materials.size()); ++mi) {
            const auto& mat = pmx.materials[size_t(mi)];
            bool needsAlpha = (mat.textureIndex >= 0 && size_t(mat.textureIndex) < texHasAlpha.size() &&
                               texHasAlpha[size_t(mat.textureIndex)]);
            int off = std::clamp(mat.indexOffset, 0, int(pmx.indices.size()));
            int cnt = (needsAlpha && !Alive(alphaShader)) ? 0 : std::clamp(mat.indexCount, 0, int(pmx.indices.size()) - off);
            Obj idxArr = api.il2cpp_array_new(m.int32Class, size_t(cnt));
            if (cnt > 0) std::memcpy(static_cast<char*>(idxArr) + 32, pmx.indices.data() + off, size_t(cnt) * sizeof(int));
            void* a[]{idxArr, &mi};
            api.Call(m.meshSetTriangles, mesh, a);
        }
        if (m.meshRecalcBounds) api.Call(m.meshRecalcBounds, mesh);

        // Create Unity Materials (using alphaShader for transparent overlays like pubic hair t007/t008!)
        Obj matArr = api.il2cpp_array_new(m.matClass, size_t(subCount));
        auto* matPtr = reinterpret_cast<Obj*>(static_cast<char*>(matArr) + 32);
        struct UnityColor { float r, g, b, a; };
        for (int mi = 0; mi < subCount; ++mi) {
            bool needsAlpha = (mi < int(pmx.materials.size()) &&
                               pmx.materials[size_t(mi)].textureIndex >= 0 &&
                               size_t(pmx.materials[size_t(mi)].textureIndex) < texHasAlpha.size() &&
                               texHasAlpha[size_t(pmx.materials[size_t(mi)].textureIndex)]);
            Obj useShader = (needsAlpha && Alive(alphaShader)) ? alphaShader : shader;
            Obj uMat = api.il2cpp_object_new(m.matClass);
            void* ma[]{useShader};
            api.Call(m.matCtor, uMat, ma);
            if (mi < int(pmx.materials.size())) {
                const auto& pm = pmx.materials[size_t(mi)];
                if (m.matSetColor) {
                    UnityColor col{pm.diffuse[0], pm.diffuse[1], pm.diffuse[2], pm.diffuse[3]};
                    for (const char* prop : {"_BaseColor", "_Color"}) {
                        Obj ps = api.il2cpp_string_new(prop);
                        void* ca[]{ps, &col};
                        try { api.Call(m.matSetColor, uMat, ca); } catch (...) {}
                    }
                }
                if (m.matSetTex && pm.textureIndex >= 0 && size_t(pm.textureIndex) < texObjs.size() && texObjs[size_t(pm.textureIndex)]) {
                    for (const char* prop : {"_BaseMap", "_MainTex"}) {
                        Obj ps = api.il2cpp_string_new(prop);
                        void* ta[]{ps, texObjs[size_t(pm.textureIndex)]};
                        try { api.Call(m.matSetTex, uMat, ta); } catch (...) {}
                    }
                }
            }
            matPtr[mi] = uMat;
            masterKeepObjs.emplace_back(uMat);
        }

        // Attach SkinnedMeshRenderer on rootGo
        void* smrAddArgs[]{m.smrType};
        Obj smr = api.Call(m.goAddComp, rootGo, smrAddArgs);
        { void* a[]{mesh}; api.Call(m.smrSetSharedMesh, smr, a); }
        Obj bonesArr = api.il2cpp_array_new(m.tfClass, bc);
        auto* bPtr = reinterpret_cast<Obj*>(static_cast<char*>(bonesArr) + 32);
        for (size_t i = 0; i < bc; ++i) bPtr[i] = boneTfs[i];
        { void* a[]{bonesArr}; api.Call(m.smrSetBones, smr, a); }
        if (!boneTfs.empty()) { void* a[]{boneTfs[0]}; api.Call(m.smrSetRootBone, smr, a); }
        { void* a[]{matArr}; api.Call(m.renSetSharedMats, smr, a); }
        bool on = true;
        void* onArgs[]{&on};
        if (m.smrSetUpdateOffscreen) { try { api.Call(m.smrSetUpdateOffscreen, smr, onArgs); } catch (...) {} }

        // Place on Layer 13 (GFL2 character layer) directly in front of camera (offset +0.55m right if a Doll is already spawned!)
        int lyr13 = 13;
        if (m.goSetLayer) {
            void* la[]{&lyr13};
            try { api.Call(m.goSetLayer, rootGo, la); } catch (...) {}
            for (Obj btf : boneTfs) {
                Obj bgo = api.Call(m.gameObject, btf);
                if (Alive(bgo)) { try { api.Call(m.goSetLayer, bgo, la); } catch (...) {} }
            }
        }
        Vec pos{};
        PlaceInFrontOfCamera(rootTf, pos);
        if (Alive(spawnedGo.Get())) {
            // Stand side-by-side next to the spawned Doll so they don't overlap!
            Obj spTf = api.Call(m.goTransform, spawnedGo.Get());
            if (Alive(spTf)) {
                Vec spPos = api.Value<Vec>(m.position, spTf);
                Vec spRight = api.Value<Vec>(m.right, spTf);
                pos = spPos + spRight * 0.55f;
                void* pa[]{&pos};
                api.Call(m.setPosition, rootTf, pa);
            }
        }

        int mId = api.Value<int>(m.id, animComp);
        masterGo = Handle(rootGo);
        masterAnim = Handle(animComp);
        ScanMasterBones();
        actors.push_back({mId, Handle(animComp), "Ryu [主控]", PathOf(rootTf), true, true});
        if (selectAsTarget) {
            selectedActorId = mId;
            selectedActorName = "Ryu [主控]";
            ScanBonesForSelected();
        }
        masterStatus = "已生成主控角色：Ryu (" + std::to_string(pmx.vertices.size()) + " 頂點 / " + std::to_string(bc) + " 骨骼)";
        statusMessage = masterStatus;
        Log("SpawnRyuMaster: ok verts=" + std::to_string(pmx.vertices.size()) + " bones=" + std::to_string(bc) +
            " mats=" + std::to_string(subCount) + " pos=(" + std::to_string(pos.x) + "," + std::to_string(pos.y) + "," + std::to_string(pos.z) + ")");
        return true;
    } catch (const std::exception& ex) {
        masterStatus = std::string("Ryu 生成失敗：") + ex.what();
        statusMessage = masterStatus;
        Log("SpawnRyuMaster error: " + std::string(ex.what()));
        return false;
    }
}

std::vector<std::string> GetDictStringKeys(Obj dictObj) {
    std::vector<std::string> keys;
    if (!dictObj || !api.il2cpp_array_new || !m.sysStringClass) return keys;
    try {
        Obj dCls = api.il2cpp_object_get_class(dictObj);
        Method mCount = dCls ? api.TryGet(dCls, "get_Count", 0) : nullptr;
        Method mKeys = dCls ? api.TryGet(dCls, "get_Keys", 0) : nullptr;
        if (!mCount || !mKeys) return keys;
        int cnt = api.Value<int>(mCount, dictObj);
        if (cnt <= 0 || cnt > 4096) return keys;
        Obj keysObj = api.Call(mKeys, dictObj);
        if (!keysObj) return keys;
        Obj kCls = api.il2cpp_object_get_class(keysObj);
        Method mCopyTo = kCls ? api.TryGet(kCls, "CopyTo", 2) : nullptr;
        if (!mCopyTo) return keys;
        Obj arr = api.il2cpp_array_new(m.sysStringClass, size_t(cnt));
        if (!arr) return keys;
        int zero = 0;
        void* ca[]{arr, &zero};
        api.Call(mCopyTo, keysObj, ca);
        auto n = *reinterpret_cast<uintptr_t*>(static_cast<char*>(arr) + 24);
        auto ptr = reinterpret_cast<Obj*>(static_cast<char*>(arr) + 32);
        keys.reserve(std::min<size_t>(n, size_t(cnt)));
        for (size_t i = 0; i < std::min<size_t>(n, size_t(cnt)); ++i) {
            if (ptr[i]) keys.push_back(api.String(ptr[i]));
        }
    } catch (...) {}
    return keys;
}

std::string GetRelativeTransformPath(Obj rootTf, Obj childTf) {
    if (!Alive(rootTf) || !Alive(childTf)) return {};
    if (childTf == rootTf) return {};
    std::vector<std::string> parts;
    Obj cur = childTf;
    for (int depth = 0; depth < 32 && Alive(cur) && cur != rootTf; ++depth) {
        parts.push_back(api.String(api.Call(m.name, cur)));
        cur = api.Call(m.parent, cur);
    }
    std::reverse(parts.begin(), parts.end());
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out += "/";
        out += parts[i];
    }
    return out;
}

bool ParseModularSmrName(const std::string& rawName, int& outVariant, std::string& outSlotKey) {
    std::string low = GflRoster::Lower(rawName);
    if (low.find("_lod1") != std::string::npos || low.find("_lod2") != std::string::npos ||
        low.find("_lod3") != std::string::npos || low.find("_lodm0") != std::string::npos ||
        low.find("_dorm") != std::string::npos || low.find("_fight") != std::string::npos) {
        return false;
    }
    // Look for "_p<digit>_" pattern (e.g., c_LevaSSR0102_slg_P1_body_lod0, c_LoreleySSR0101_slg_P2_cloth3_trans_lod0)
    for (size_t i = 0; i + 4 < low.size(); ++i) {
        if (low[i] == '_' && low[i + 1] == 'p' && low[i + 2] >= '1' && low[i + 2] <= '9' && low[i + 3] == '_') {
            outVariant = low[i + 2] - '0';
            size_t start = i + 4;
            size_t end = low.find("_lod", start);
            if (end == std::string::npos) end = low.size();
            if (end <= start) return false;
            std::string slot = low.substr(start, end - start);
            // Strip "_trans" and trailing digits so "body1", "body2", "body_trans" group into "body"
            auto trPos = slot.find("_trans");
            if (trPos != std::string::npos) slot = slot.substr(0, trPos);
            while (!slot.empty() && std::isdigit(static_cast<unsigned char>(slot.back()))) slot.pop_back();
            while (!slot.empty() && slot.back() == '_') slot.pop_back();
            if (slot.empty()) return false;
            outSlotKey = slot;
            return true;
        }
    }
    return false;
}

std::string ModularSlotLabel(const std::string& slotKey) {
    if (slotKey == "head") return "頭部 (head)";
    if (slotKey == "hair") return "髮型 (hair)";
    if (slotKey == "cloth") return "服裝 (cloth)";
    if (slotKey == "body") return "身體 (body)";
    if (slotKey == "hip") return "下裝 (hip)";
    if (slotKey == "acc") return "飾品 (acc)";
    if (slotKey == "leg") return "腿部 (leg)";
    if (slotKey == "shoe" || slotKey == "shoes") return "鞋襪 (" + slotKey + ")";
    return slotKey;
}

void CollectMeshResListKeys(Obj rmrComp, std::vector<std::string>& outGroupKeys, std::ostringstream* debugOut) {
    outGroupKeys.clear();
    if (!Alive(rmrComp) || !api.il2cpp_class_get_field_from_name || !api.il2cpp_field_get_value) return;
    try {
        Obj rmrCls = api.il2cpp_object_get_class(rmrComp);
        Obj parentCls = (rmrCls && api.il2cpp_class_get_parent) ? api.il2cpp_class_get_parent(rmrCls) : nullptr;
        Obj fList = parentCls ? api.il2cpp_class_get_field_from_name(parentCls, "MeshResList") : nullptr;
        if (!fList && rmrCls) fList = api.il2cpp_class_get_field_from_name(rmrCls, "MeshResList");
        if (!fList) return;
        Obj listObj = nullptr;
        api.il2cpp_field_get_value(rmrComp, fList, &listObj);
        if (!listObj) return;
        Obj lCls = api.il2cpp_object_get_class(listObj);
        Method mCount = lCls ? api.TryGet(lCls, "get_Count", 0) : nullptr;
        Method mGetItem = lCls ? api.TryGet(lCls, "get_Item", 1) : nullptr;
        if (!mCount || !mGetItem) return;
        int cnt = api.Value<int>(mCount, listObj);
        if (cnt <= 0 || cnt > 2048) return;

        // First pass: inspect string fields on MeshResItem and detect which field holds the group/LOD key ("lod0"/"lod1"/"Pearl")
        std::vector<Obj> items;
        items.reserve(size_t(cnt));
        for (int i = 0; i < cnt; ++i) {
            void* a[]{&i};
            Obj it = nullptr;
            try { it = api.Call(mGetItem, listObj, a); } catch (...) {}
            if (it) items.push_back(it);
        }
        if (items.empty()) return;

        Obj itemCls = api.il2cpp_object_get_class(items[0]);
        std::vector<std::pair<std::string, Obj>> strFields;
        if (itemCls && api.il2cpp_class_get_fields) {
            void* fi = nullptr;
            while (Obj fld = api.il2cpp_class_get_fields(itemCls, &fi)) {
                const char* fn = api.il2cpp_field_get_name ? api.il2cpp_field_get_name(fld) : "?";
                Obj ft = api.il2cpp_field_get_type ? api.il2cpp_field_get_type(fld) : nullptr;
                const char* ftn = (ft && api.il2cpp_type_get_name) ? api.il2cpp_type_get_name(ft) : "?";
                if (ftn && std::string(ftn) == "System.String") {
                    strFields.push_back({fn ? fn : "?", fld});
                }
            }
        }

        Obj groupKeyField = nullptr;
        std::string groupKeyFieldName;
        for (const auto& [fn, fld] : strFields) {
            for (Obj it : items) {
                Obj sv = nullptr;
                api.il2cpp_field_get_value(it, fld, &sv);
                if (!sv) continue;
                std::string s = api.String(sv);
                if (s == "lod0" || s == "lod1" || s == "Pearl") {
                    groupKeyField = fld;
                    groupKeyFieldName = fn;
                    break;
                }
            }
            if (groupKeyField) break;
        }

        std::set<std::string> seenKeys;
        for (Obj it : items) {
            if (groupKeyField) {
                Obj sv = nullptr;
                api.il2cpp_field_get_value(it, groupKeyField, &sv);
                if (sv) {
                    std::string s = api.String(sv);
                    std::string low = GflRoster::Lower(s);
                    bool skip = s.empty() || low == "lod1" || low == "lod2" || low == "lod3" || low == "lodm0" ||
                                low.find("_lod1") != std::string::npos || low.find("_lod2") != std::string::npos ||
                                low.find("_lod3") != std::string::npos || low.find("_lodm0") != std::string::npos ||
                                low.find("_dorm") != std::string::npos;
                    if (!skip && seenKeys.insert(s).second) {
                        outGroupKeys.push_back(s);
                    }
                }
            }
        }

        if (debugOut) {
            *debugOut << "\n=== MeshResList (count=" << items.size() << ", groupKeyField=" << groupKeyFieldName
                      << ", matchedKeys=" << outGroupKeys.size() << ") ===\n";
            *debugOut << "  Distinct target keys:";
            for (const auto& k : outGroupKeys) *debugOut << " \"" << k << "\"";
            *debugOut << "\n";
            for (size_t i = 0; i < std::min<size_t>(items.size(), 25); ++i) {
                *debugOut << "  item[" << i << "]:";
                for (const auto& [fn, fld] : strFields) {
                    Obj sv = nullptr;
                    api.il2cpp_field_get_value(items[i], fld, &sv);
                    *debugOut << " " << fn << "=\"" << (sv ? api.String(sv) : "") << "\"";
                }
                *debugOut << "\n";
            }
        }
    } catch (...) {}
}

int TryRegisterAndBindModularMeshes(Obj cloneGo, Obj cloneTf, Obj cloneAnim, Obj rmrComp, Obj repComp,
                                    bool registerBeforeLod, bool bindFromLoaded, bool writeDebug) {
    int boundCount = 0;
    if (!Alive(cloneGo) || !Alive(cloneTf) || !Alive(cloneAnim)) return 0;

    std::ostringstream mo;
    if (writeDebug) {
        mo << "=== MODULAR MESH STATE (" << spawnedIdentity << ") ===\n";
    }

    // Collect all SMRs on cloneGo
    std::vector<Obj> allSmrs;
    if (m.getCompsInChildren && m.smrType) {
        try {
            bool inc = true;
            void* sa[]{m.smrType, &inc};
            Obj sarr = api.Call(m.getCompsInChildren, cloneAnim, sa);
            if (sarr) {
                auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
                auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
                for (size_t i = 0; i < std::min<size_t>(sn, 256); ++i) {
                    if (Alive(sp[i])) allSmrs.push_back(sp[i]);
                }
            }
        } catch (...) {}
    }

    if (Alive(rmrComp) && api.il2cpp_class_get_field_from_name && api.il2cpp_field_get_value) {
        Obj rmrCls = api.il2cpp_object_get_class(rmrComp);
        Obj fPath2Smr = api.il2cpp_class_get_field_from_name(rmrCls, "TransformPath2SkinMeshRenderer");
        Obj fLoadedDict = api.il2cpp_class_get_field_from_name(rmrCls, "LoadedMeshDict");

        // 1. Register missing _P* SMRs into RoleMeshRes.TransformPath2SkinMeshRenderer using its exact key format
        if (fPath2Smr) {
            Obj dictObj = nullptr;
            api.il2cpp_field_get_value(rmrComp, fPath2Smr, &dictObj);
            auto existingKeys = GetDictStringKeys(dictObj);
            if (registerBeforeLod && dictObj && api.il2cpp_string_new) {
                bool usesSlash = false;
                for (const auto& k : existingKeys) {
                    if (k.find('/') != std::string::npos) { usesSlash = true; break; }
                }
                Obj dCls = api.il2cpp_object_get_class(dictObj);
                Method mSetItem = dCls ? api.TryGet(dCls, "set_Item", 2) : nullptr;
                if (mSetItem) {
                    std::set<std::string> keySet(existingKeys.begin(), existingKeys.end());
                    int added = 0;
                    for (Obj smr : allSmrs) {
                        std::string rawR = api.String(api.Call(m.name, smr));
                        std::string lowR = GflRoster::Lower(rawR);
                        if (lowR.find("_p1_") == std::string::npos &&
                            lowR.find("_p2_") == std::string::npos &&
                            lowR.find("_p3_") == std::string::npos) continue;
                        if (lowR.find("_lodm0") != std::string::npos || lowR.find("_dorm") != std::string::npos) continue;
                        std::string key = usesSlash ? GetRelativeTransformPath(cloneTf, api.Call(m.transform, smr)) : rawR;
                        if (key.empty() || keySet.contains(key)) continue;
                        Obj ks = api.il2cpp_string_new(key.c_str());
                        if (ks) {
                            void* a[]{ks, smr};
                            try { api.Call(mSetItem, dictObj, a); keySet.insert(key); ++added; } catch (...) {}
                        }
                    }
                    if (added > 0) {
                        Log("Registered " + std::to_string(added) + " modular SMRs into RoleMeshRes.TransformPath2SkinMeshRenderer (usesSlash=" + std::to_string(usesSlash ? 1 : 0) + ")");
                    }
                }
            }
            if (writeDebug) {
                mo << "RoleMeshRes.TransformPath2SkinMeshRenderer: count=" << existingKeys.size() << "\n";
                for (size_t i = 0; i < std::min<size_t>(existingKeys.size(), 30); ++i) {
                    mo << "    tp2smr[" << i << "]=" << existingKeys[i] << "\n";
                }
            }
        }

        // 2. Inspect RoleMeshRes.LoadedMeshDict and bind any matching Mesh directly to modular SMRs with null sharedMesh
        if (fLoadedDict) {
            Obj outerDict = nullptr;
            api.il2cpp_field_get_value(rmrComp, fLoadedDict, &outerDict);
            auto outerKeys = GetDictStringKeys(outerDict);
            if (writeDebug) {
                mo << "RoleMeshRes.LoadedMeshDict: outerCount=" << outerKeys.size() << "\n";
            }
            std::unordered_map<std::string, Obj> loadedMeshesByLower;
            Obj oCls = outerDict ? api.il2cpp_object_get_class(outerDict) : nullptr;
            Method oGetItem = oCls ? api.TryGet(oCls, "get_Item", 1) : nullptr;
            for (const auto& ok : outerKeys) {
                Obj innerDict = nullptr;
                if (oGetItem && api.il2cpp_string_new) {
                    Obj oks = api.il2cpp_string_new(ok.c_str());
                    if (oks) {
                        void* a[]{oks};
                        try { innerDict = api.Call(oGetItem, outerDict, a); } catch (...) {}
                    }
                }
                auto innerKeys = GetDictStringKeys(innerDict);
                if (writeDebug) {
                    mo << "  LoadedMeshDict[\"" << ok << "\"]: count=" << innerKeys.size() << "\n";
                }
                Obj iCls = innerDict ? api.il2cpp_object_get_class(innerDict) : nullptr;
                Method iGetItem = iCls ? api.TryGet(iCls, "get_Item", 1) : nullptr;
                for (size_t ii = 0; ii < innerKeys.size(); ++ii) {
                    const auto& ik = innerKeys[ii];
                    Obj meshObj = nullptr;
                    if (iGetItem && api.il2cpp_string_new) {
                        Obj iks = api.il2cpp_string_new(ik.c_str());
                        if (iks) {
                            void* a[]{iks};
                            try { meshObj = api.Call(iGetItem, innerDict, a); } catch (...) {}
                        }
                    }
                    if (Alive(meshObj)) {
                        loadedMeshesByLower[GflRoster::Lower(ik)] = meshObj;
                        std::string mname = api.String(api.Call(m.name, meshObj));
                        if (!mname.empty()) loadedMeshesByLower[GflRoster::Lower(mname)] = meshObj;
                        // Also index basename after last '/'
                        auto sl = ik.rfind('/');
                        if (sl != std::string::npos && sl + 1 < ik.size()) {
                            loadedMeshesByLower[GflRoster::Lower(ik.substr(sl + 1))] = meshObj;
                        }
                        if (writeDebug && ii < 40) {
                            int vc = m.meshVertCount ? api.Value<int>(m.meshVertCount, meshObj) : -1;
                            mo << "    mesh[" << ii << "]: key=\"" << ik << "\" name=\"" << mname << "\" verts=" << vc << "\n";
                        }
                    }
                }
            }

            if (bindFromLoaded && !loadedMeshesByLower.empty() && m.smrSharedMesh && m.smrSetSharedMesh) {
                for (Obj smr : allSmrs) {
                    Obj curMesh = nullptr;
                    try { curMesh = api.Call(m.smrSharedMesh, smr); } catch (...) {}
                    if (Alive(curMesh)) continue;
                    std::string rawR = api.String(api.Call(m.name, smr));
                    std::string lowR = GflRoster::Lower(rawR);
                    std::string relP = GflRoster::Lower(GetRelativeTransformPath(cloneTf, api.Call(m.transform, smr)));
                    Obj found = nullptr;
                    auto it = loadedMeshesByLower.find(relP);
                    if (it != loadedMeshesByLower.end()) found = it->second;
                    if (!found) {
                        it = loadedMeshesByLower.find(lowR);
                        if (it != loadedMeshesByLower.end()) found = it->second;
                    }
                    if (Alive(found)) {
                        void* a[]{found};
                        try {
                            api.Call(m.smrSetSharedMesh, smr, a);
                            ++boundCount;
                        } catch (...) {}
                    }
                }
                if (boundCount > 0) {
                    Log("Directly bound " + std::to_string(boundCount) + " modular SMR meshes from RoleMeshRes.LoadedMeshDict!");
                }
            }
        }

        // 3. Dump MeshResBase (parent class of RoleMeshRes) & MeshResList items
        if (writeDebug) {
            std::vector<std::string> dbgKeys;
            CollectMeshResListKeys(rmrComp, dbgKeys, &mo);
        }
        if (writeDebug && api.il2cpp_class_get_parent && api.il2cpp_class_get_fields) {
            Obj parentCls = api.il2cpp_class_get_parent(rmrCls);
            if (parentCls) {
                const char* pcn = api.il2cpp_class_get_name ? api.il2cpp_class_get_name(parentCls) : "?";
                mo << "\n=== BASE CLASS " << (pcn ? pcn : "?") << " ===\n";
                void* fi = nullptr;
                while (Obj fld = api.il2cpp_class_get_fields(parentCls, &fi)) {
                    const char* fn = api.il2cpp_field_get_name ? api.il2cpp_field_get_name(fld) : "?";
                    Obj ft = api.il2cpp_field_get_type ? api.il2cpp_field_get_type(fld) : nullptr;
                    const char* ftn = (ft && api.il2cpp_type_get_name) ? api.il2cpp_type_get_name(ft) : "?";
                    mo << "  FIELD " << (ftn ? ftn : "?") << " " << (fn ? fn : "?");
                    try {
                        std::string ftns(ftn ? ftn : "");
                        if (ftns == "System.String") {
                            Obj sv = nullptr;
                            api.il2cpp_field_get_value(rmrComp, fld, &sv);
                            mo << " = \"" << (sv ? api.String(sv) : "") << "\"";
                        } else if (ftns.find("List<") != std::string::npos || ftns.find("Dictionary<") != std::string::npos || ftns.find("HashSet<") != std::string::npos) {
                            Obj cv = nullptr;
                            api.il2cpp_field_get_value(rmrComp, fld, &cv);
                            if (cv) {
                                Obj cc = api.il2cpp_object_get_class(cv);
                                Method mc = cc ? api.TryGet(cc, "get_Count", 0) : nullptr;
                                if (mc) mo << " count=" << api.Value<int>(mc, cv);
                            }
                        }
                    } catch (...) {}
                    mo << "\n";
                }
                if (api.il2cpp_class_get_methods && api.il2cpp_method_get_name) {
                    void* mi = nullptr;
                    while (Method meth = api.il2cpp_class_get_methods(parentCls, &mi)) {
                        const char* mn = api.il2cpp_method_get_name(meth);
                        Obj rt = api.il2cpp_method_get_return_type(meth);
                        const char* rn = rt ? api.il2cpp_type_get_name(rt) : "?";
                        uint32_t pc = api.il2cpp_method_get_param_count(meth);
                        mo << "  METHOD " << (rn ? rn : "?") << " " << (mn ? mn : "?") << "(";
                        for (uint32_t pi = 0; pi < pc; ++pi) {
                            Obj pt = api.il2cpp_method_get_param(meth, pi);
                            const char* pn = pt ? api.il2cpp_type_get_name(pt) : "?";
                            if (pi > 0) mo << ", ";
                            mo << (pn ? pn : "?");
                        }
                        mo << ")\n";
                    }
                }
            }
        }
    }

    if (writeDebug && Alive(repComp) && api.il2cpp_class_get_fields && api.il2cpp_field_get_value) {
        mo << "\n=== ReplaceableModel FIELDS ===\n";
        Obj repCls = api.il2cpp_object_get_class(repComp);
        void* rf = nullptr;
        while (Obj fld = api.il2cpp_class_get_fields(repCls, &rf)) {
            const char* fn = api.il2cpp_field_get_name ? api.il2cpp_field_get_name(fld) : "?";
            if (!fn) continue;
            std::string fns(fn);
            if (fns == "LodStringList" || fns == "allReplaceableMeshList" || fns == "_lodLevel" ||
                fns == "IPENMNKAKJI" || fns == "EIIOPINIOAG" || fns == "JFHGELJCDNH" || fns == "DLLIEKHBELC") {
                mo << "ReplaceableModel." << fns << ":";
                try {
                    Obj val = nullptr;
                    api.il2cpp_field_get_value(repComp, fld, &val);
                    if (!val) { mo << " null\n"; continue; }
                    if (fns == "_lodLevel") { mo << " \"" << api.String(val) << "\"\n"; continue; }
                    Obj vCls = api.il2cpp_object_get_class(val);
                    Method mCount = vCls ? api.TryGet(vCls, "get_Count", 0) : nullptr;
                    int cnt = mCount ? api.Value<int>(mCount, val) : -1;
                    mo << " count=" << cnt << "\n";
                    if ((fns == "IPENMNKAKJI" || fns == "JFHGELJCDNH") && cnt > 0) {
                        auto ks = GetDictStringKeys(val);
                        for (size_t i = 0; i < std::min<size_t>(ks.size(), 12); ++i) {
                            mo << "    key[" << i << "]=" << ks[i] << "\n";
                        }
                    }
                } catch (...) { mo << " <err>\n"; }
            }
        }
    }

    if (writeDebug) {
        WriteFile(L"modular_mesh_debug.txt", mo.str());
    }
    return boundCount;
}

void RefreshSpawnedModularSlots() {
    spawnedModularSlots.clear();
    Obj go = spawnedGo.Get();
    Obj anim = spawnedAnim.Get();
    if (!Alive(go) || !Alive(anim) || !m.getCompsInChildren || !m.smrType) return;

    struct SlotAccum {
        std::set<int> variants;
        std::map<int, bool> variantActive;
        std::map<int, int> variantVerts;
    };
    std::map<std::string, SlotAccum> slots;

    try {
        bool inc = true;
        void* sa[]{m.smrType, &inc};
        Obj sarr = api.Call(m.getCompsInChildren, anim, sa);
        if (!sarr) return;
        auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
        auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
        for (size_t i = 0; i < std::min<size_t>(sn, 256); ++i) {
            if (!Alive(sp[i])) continue;
            std::string rawR = api.String(api.Call(m.name, sp[i]));
            int var = 0;
            std::string slotKey;
            if (!ParseModularSmrName(rawR, var, slotKey)) continue;
            auto& acc = slots[slotKey];
            acc.variants.insert(var);
            Obj rgo = api.Call(m.gameObject, sp[i]);
            bool act = (Alive(rgo) && m.goActiveInHierarchy) ? api.Value<bool>(m.goActiveInHierarchy, rgo) : false;
            bool en = m.rendererGetEnabled ? api.Value<bool>(m.rendererGetEnabled, sp[i]) : true;
            if (act && en) acc.variantActive[var] = true;
            if (m.smrSharedMesh && m.meshVertCount) {
                try {
                    Obj mesh = api.Call(m.smrSharedMesh, sp[i]);
                    if (Alive(mesh)) acc.variantVerts[var] += api.Value<int>(m.meshVertCount, mesh);
                } catch (...) {}
            }
        }
    } catch (...) {}

    for (const auto& [sk, acc] : slots) {
        GflPanel::ModularPartSlotInfo info;
        info.slotKey = sk;
        info.label = ModularSlotLabel(sk);
        for (int v : acc.variants) info.variants.push_back(v);
        info.activeVariant = 0;
        for (int v : info.variants) {
            if (acc.variantActive.contains(v) && acc.variantActive.at(v)) {
                info.activeVariant = v;
                info.loadedVerts = acc.variantVerts.contains(v) ? acc.variantVerts.at(v) : 0;
                break;
            }
        }
        spawnedModularSlots.push_back(std::move(info));
    }
}

void ApplyModularSlotVariant(const std::string& targetSlot, int targetVariant, bool persist = true) {
    Obj go = spawnedGo.Get();
    Obj anim = spawnedAnim.Get();
    if (!Alive(go) || !Alive(anim) || !m.getCompsInChildren || !m.smrType || !m.goSetActive) return;
    Obj rootTf = api.Call(m.goTransform, go);
    bool on = true, off = false;
    void* onArgs[]{&on};
    void* offArgs[]{&off};
    int activated = 0, hidden = 0;
    try {
        bool inc = true;
        void* sa[]{m.smrType, &inc};
        Obj sarr = api.Call(m.getCompsInChildren, anim, sa);
        if (!sarr) return;
        auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
        auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
        for (size_t i = 0; i < std::min<size_t>(sn, 256); ++i) {
            if (!Alive(sp[i])) continue;
            std::string rawR = api.String(api.Call(m.name, sp[i]));
            int var = 0;
            std::string slotKey;
            if (!ParseModularSmrName(rawR, var, slotKey)) continue;
            if (!targetSlot.empty() && slotKey != targetSlot) continue;
            Obj rgo = api.Call(m.gameObject, sp[i]);
            if (!Alive(rgo)) continue;
            if (targetVariant > 0 && var == targetVariant) {
                // Ensure parent chain up to rootTf is active
                Obj curTf = api.Call(m.transform, sp[i]);
                for (int d = 0; d < 16 && Alive(curTf); ++d) {
                    Obj cgo = api.Call(m.gameObject, curTf);
                    if (Alive(cgo)) api.Call(m.goSetActive, cgo, onArgs);
                    if (curTf == rootTf) break;
                    curTf = api.Call(m.parent, curTf);
                }
                if (m.rendererSetEnabled) api.Call(m.rendererSetEnabled, sp[i], onArgs);
                ++activated;
            } else {
                api.Call(m.goSetActive, rgo, offArgs);
                if (m.rendererSetEnabled) api.Call(m.rendererSetEnabled, sp[i], offArgs);
                ++hidden;
            }
        }
    } catch (...) {}

    // Try binding any loaded meshes from RoleMeshRes immediately
    if (m.goGetComponents && m.compType && api.il2cpp_class_get_name) {
        try {
            void* ca[]{m.compType};
            Obj carr = api.Call(m.goGetComponents, go, ca);
            if (carr) {
                auto cn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(carr) + 24);
                auto cp = reinterpret_cast<Obj*>(static_cast<char*>(carr) + 32);
                Obj rmr = nullptr, rep = nullptr;
                for (size_t k = 0; k < std::min<size_t>(cn, 48); ++k) {
                    if (!Alive(cp[k])) continue;
                    const char* clsn = api.il2cpp_class_get_name(api.il2cpp_object_get_class(cp[k]));
                    if (!clsn) continue;
                    if (std::string(clsn) == "RoleMeshRes") rmr = cp[k];
                    else if (std::string(clsn) == "ReplaceableModel") rep = cp[k];
                }
                TryRegisterAndBindModularMeshes(go, rootTf, anim, rmr, rep, false, true, false);
            }
        } catch (...) {}
    }

    RefreshSpawnedModularSlots();
    if (persist && !spawnedIdentity.empty()) {
        std::map<std::string, int> parts;
        for (const auto& sl : spawnedModularSlots) {
            parts[sl.slotKey] = sl.activeVariant;
        }
        if (!targetSlot.empty()) {
            parts[targetSlot] = std::max(0, targetVariant);
        }
        rosterWhitelist.SetModularParts(spawnedIdentity, parts);
        SaveWhitelistToDisk();
    }
    if (persist) {
        std::string vLabel = (targetVariant <= 0) ? "隱藏" : ("P" + std::to_string(targetVariant));
        spawnStatus = "已切換部件 " + (targetSlot.empty() ? "全部" : ModularSlotLabel(targetSlot)) + " → " + vLabel +
                      " (啟用 " + std::to_string(activated) + " / 隱藏 " + std::to_string(hidden) + ")";
        statusMessage = spawnStatus;
    }
}

void ApplySavedModularPartsForSpawned() {
    if (spawnedIdentity.empty()) return;
    const auto* saved = rosterWhitelist.GetModularParts(spawnedIdentity);
    if (!saved || saved->empty()) return;
    for (const auto& [slotKey, variant] : *saved) {
        ApplyModularSlotVariant(slotKey, variant, false);
    }
    Log("Restored " + std::to_string(saved->size()) + " saved modular parts for " + spawnedIdentity);
}

int StreamModularMeshesViaAddressables(Obj cloneGo, Obj cloneAnim, Obj rmrComp) {
    if (!Alive(cloneGo) || !Alive(cloneAnim) || !Alive(rmrComp) || !AddressablesAvailable() ||
        !m.meshType || !m.smrSharedMesh || !m.smrSetSharedMesh || !api.il2cpp_string_new ||
        !api.il2cpp_class_get_field_from_name || !api.il2cpp_field_get_value) {
        return 0;
    }

    // 1. Index all SkinnedMeshRenderers on cloneGo by lowercase name
    std::unordered_map<std::string, Obj> smrByLower;
    if (m.getCompsInChildren && m.smrType) {
        try {
            bool inc = true;
            void* sa[]{m.smrType, &inc};
            Obj sarr = api.Call(m.getCompsInChildren, cloneAnim, sa);
            if (sarr) {
                auto sn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(sarr) + 24);
                auto sp = reinterpret_cast<Obj*>(static_cast<char*>(sarr) + 32);
                for (size_t i = 0; i < std::min<size_t>(sn, 256); ++i) {
                    if (!Alive(sp[i])) continue;
                    std::string rn = api.String(api.Call(m.name, sp[i]));
                    if (!rn.empty()) smrByLower[GflRoster::Lower(rn)] = sp[i];
                }
            }
        } catch (...) {}
    }
    if (smrByLower.empty()) return 0;

    // 2. Collect (TransfromPath, MeshResPath) from MeshResBase.MeshResList for modular lod0 SMRs with null sharedMesh
    std::vector<std::pair<Obj, std::pair<std::string, std::string>>> targets;
    try {
        Obj rmrCls = api.il2cpp_object_get_class(rmrComp);
        Obj parentCls = (rmrCls && api.il2cpp_class_get_parent) ? api.il2cpp_class_get_parent(rmrCls) : nullptr;
        Obj fList = parentCls ? api.il2cpp_class_get_field_from_name(parentCls, "MeshResList") : nullptr;
        if (!fList && rmrCls) fList = api.il2cpp_class_get_field_from_name(rmrCls, "MeshResList");
        Obj listObj = nullptr;
        if (fList) api.il2cpp_field_get_value(rmrComp, fList, &listObj);
        if (!listObj) return 0;

        Obj lCls = api.il2cpp_object_get_class(listObj);
        Method mCount = lCls ? api.TryGet(lCls, "get_Count", 0) : nullptr;
        Method mGetItem = lCls ? api.TryGet(lCls, "get_Item", 1) : nullptr;
        if (!mCount || !mGetItem) return 0;
        int cnt = api.Value<int>(mCount, listObj);
        if (cnt <= 0 || cnt > 2048) return 0;

        Obj fTfPath = nullptr, fMeshPath = nullptr, fLodTag = nullptr;
        for (int i = 0; i < cnt; ++i) {
            void* a[]{&i};
            Obj it = nullptr;
            try { it = api.Call(mGetItem, listObj, a); } catch (...) {}
            if (!it) continue;
            if (!fTfPath) {
                Obj ic = api.il2cpp_object_get_class(it);
                fTfPath = api.il2cpp_class_get_field_from_name(ic, "TransfromPath");
                if (!fTfPath) fTfPath = api.il2cpp_class_get_field_from_name(ic, "TransformPath");
                fMeshPath = api.il2cpp_class_get_field_from_name(ic, "MeshResPath");
                fLodTag = api.il2cpp_class_get_field_from_name(ic, "lodTag");
                if (!fTfPath || !fMeshPath) break;
            }
            Obj svTf = nullptr, svMesh = nullptr, svTag = nullptr;
            api.il2cpp_field_get_value(it, fTfPath, &svTf);
            api.il2cpp_field_get_value(it, fMeshPath, &svMesh);
            if (fLodTag) api.il2cpp_field_get_value(it, fLodTag, &svTag);
            if (!svTf || !svMesh) continue;
            std::string tfPath = api.String(svTf);
            std::string meshPath = api.String(svMesh);
            std::string lodTag = svTag ? GflRoster::Lower(api.String(svTag)) : "";
            if (tfPath.empty() || meshPath.empty()) continue;

            // Skip low-LOD / lodm0 / dorm meshes
            std::string lowTf = GflRoster::Lower(tfPath);
            if (lodTag == "lod1" || lodTag == "lod2" || lodTag == "lod3" || lodTag == "lodm0") continue;
            if (lowTf.find("_lod1") != std::string::npos || lowTf.find("_lod2") != std::string::npos ||
                lowTf.find("_lod3") != std::string::npos || lowTf.find("_lodm0") != std::string::npos ||
                lowTf.find("_dorm") != std::string::npos) continue;

            // Match SMR by exact name (or basename after '/')
            std::string lookup = lowTf;
            auto sl = lookup.rfind('/');
            if (sl != std::string::npos && sl + 1 < lookup.size()) lookup = lookup.substr(sl + 1);
            auto smrIt = smrByLower.find(lookup);
            if (smrIt == smrByLower.end() || !Alive(smrIt->second)) continue;

            // Skip SMRs that already have a valid mesh
            Obj curMesh = nullptr;
            try { curMesh = api.Call(m.smrSharedMesh, smrIt->second); } catch (...) {}
            if (Alive(curMesh)) continue;

            targets.push_back({smrIt->second, {tfPath, meshPath}});
        }
    } catch (...) {}

    if (targets.empty()) return 0;

    // 3. Locate & start async Addressables ProvideResource for each missing Mesh!
    int queued = 0;
    try {
        Obj locatorsObj = api.Call(m.addrLocators);
        Obj resMgr = api.Call(m.addrResMgr);
        if (!locatorsObj || !resMgr) return 0;

        std::vector<Obj> locatorList;
        ForEachEnumerable(locatorsObj, [&](Obj loc) { locatorList.push_back(loc); });
        if (locatorList.empty()) return 0;

        for (const auto& [smr, paths] : targets) {
            const std::string& tfPath = paths.first;
            const std::string& meshPath = paths.second;
            std::string hashKey = GflRoster::Md5Utf16DashHex(meshPath);

            Obj foundLoc = nullptr;
            for (const std::string& candidateKey : {hashKey, meshPath}) {
                Obj kObj = api.il2cpp_string_new(candidateKey.c_str());
                if (!kObj) continue;
                for (Obj locator : locatorList) {
                    Obj outList = nullptr;
                    void* locArgs[]{kObj, m.meshType, &outList};
                    bool found = false;
                    try { found = api.ValueVirtual<bool>(m.locLocate, locator, locArgs); } catch (...) {}
                    if (!found || !outList) {
                        outList = nullptr;
                        void* anyArgs[]{kObj, nullptr, &outList};
                        try { found = api.ValueVirtual<bool>(m.locLocate, locator, anyArgs); } catch (...) {}
                    }
                    if (!found || !outList) continue;
                    if (m.listGetItem) {
                        int idx0 = 0;
                        void* ia[]{&idx0};
                        try { foundLoc = api.CallVirtual(m.listGetItem, outList, ia); } catch (...) {}
                    }
                    if (foundLoc) break;
                }
                if (foundLoc) break;
            }
            if (!foundLoc) continue;

            bool releaseOnFail = true;
            void* pArgs[]{foundLoc, m.meshType, &releaseOnFail};
            Obj boxedOp = nullptr;
            try { boxedOp = api.Call(m.resProvide, resMgr, pArgs); } catch (...) {}
            if (!boxedOp) continue;

            pendingMeshLoads.push_back({Handle(boxedOp), Handle(smr), tfPath, GetTickCount64()});
            ++queued;
        }
    } catch (const std::exception& ex) {
        Log(std::string("StreamModularMeshesViaAddressables error: ") + ex.what());
    }

    Log("StreamModularMeshesViaAddressables: queued " + std::to_string(queued) + "/" +
        std::to_string(targets.size()) + " missing meshes");
    return queued;
}

void PumpPendingMeshLoads() {
    if (pendingMeshLoads.empty()) return;
    bool anyBound = false;
    ULONGLONG now = GetTickCount64();

    for (auto it = pendingMeshLoads.begin(); it != pendingMeshLoads.end(); ) {
        Obj boxed = it->boxedHandle.Get();
        Obj smr = it->smrHandle.Get();
        if (!boxed || !Alive(smr) || (now - it->startedAt > 20000)) {
            it = pendingMeshLoads.erase(it);
            continue;
        }
        try {
            void* unboxed = api.il2cpp_object_unbox(boxed);
            if (!api.Value<bool>(m.opIsDone, unboxed)) {
                ++it;
                continue;
            }
            Obj meshObj = api.Call(m.opResult, unboxed);
            if (Alive(meshObj) && m.smrSetSharedMesh) {
                void* a[]{meshObj};
                api.Call(m.smrSetSharedMesh, smr, a);
                int vc = m.meshVertCount ? api.Value<int>(m.meshVertCount, meshObj) : -1;
                loadedAddrOps.push_back(std::move(it->boxedHandle));
                Log("Addressables mesh bound: " + it->smrName + " verts=" + std::to_string(vc));
                anyBound = true;
            } else {
                Log("Addressables mesh load done but null: " + it->smrName);
            }
            it = pendingMeshLoads.erase(it);
        } catch (const std::exception& ex) {
            Log("PumpPendingMeshLoads err (" + it->smrName + "): " + std::string(ex.what()).substr(0, 100));
            it = pendingMeshLoads.erase(it);
        }
    }

    if (anyBound) {
        RefreshSpawnedModularSlots();
    }
}

void ReloadModularMeshesForSpawned() {
    Obj go = spawnedGo.Get();
    Obj anim = spawnedAnim.Get();
    if (!Alive(go) || !Alive(anim) || !m.goGetComponents || !m.compType) return;
    Obj rmr = nullptr;
    try {
        void* ca[]{m.compType};
        Obj carr = api.Call(m.goGetComponents, go, ca);
        if (carr) {
            auto cn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(carr) + 24);
            auto cp = reinterpret_cast<Obj*>(static_cast<char*>(carr) + 32);
            for (size_t k = 0; k < std::min<size_t>(cn, 48); ++k) {
                if (!Alive(cp[k])) continue;
                const char* clsn = api.il2cpp_class_get_name(api.il2cpp_object_get_class(cp[k]));
                if (clsn && std::string(clsn) == "RoleMeshRes") { rmr = cp[k]; break; }
            }
        }
    } catch (...) {}
    int queued = StreamModularMeshesViaAddressables(go, anim, rmr);
    RefreshSpawnedModularSlots();
    spawnStatus = "已向磁碟請求載入 " + std::to_string(queued) + " 個可替換部件網格…";
    statusMessage = spawnStatus;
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
    Obj rmrComp = nullptr;
    Obj repModelComp = nullptr;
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
                        rmrComp = cp[k];
                        try { api.Call(m.behSetEnabled, cp[k], actArgs); } catch (...) {}
                    } else if (cnStr == "ReplaceableModel") {
                        repModelComp = cp[k];
                        try { api.Call(m.behSetEnabled, cp[k], actArgs); } catch (...) {}
                        // Step 1: BindGo(cloneGo) + HPBMDIJIDPN() (populates IPENMNKAKJI with all modular SMRs!)
                        // Step 2: InitParts(0, 0, ModelConfigId + 1,000,000)
                        if (api.il2cpp_class_get_methods && api.il2cpp_method_get_param_count &&
                            api.il2cpp_method_get_param && api.il2cpp_method_get_return_type && api.il2cpp_type_get_name &&
                            api.il2cpp_class_get_field_from_name && api.il2cpp_field_get_value) {
                            Obj rCls = api.il2cpp_object_get_class(cp[k]);
                            Obj fIpen = api.il2cpp_class_get_field_from_name(rCls, "IPENMNKAKJI");
                            Obj fEiio = api.il2cpp_class_get_field_from_name(rCls, "EIIOPINIOAG");
                            auto dictCount = [&](Obj fld) -> int {
                                if (!fld) return -1;
                                Obj val = nullptr;
                                api.il2cpp_field_get_value(cp[k], fld, &val);
                                if (!val) return -1;
                                Obj vc = api.il2cpp_object_get_class(val);
                                Method mc = vc ? api.TryGet(vc, "get_Count", 0) : nullptr;
                                return mc ? api.Value<int>(mc, val) : -1;
                            };

                            Method mBindGo = nullptr, mInitParts = nullptr, mInitDict = nullptr;
                            void* miter = nullptr;
                            while (Method meth = api.il2cpp_class_get_methods(rCls, &miter)) {
                                const char* mn = api.il2cpp_method_get_name ? api.il2cpp_method_get_name(meth) : "";
                                std::string mns(mn ? mn : "");
                                Obj rt = api.il2cpp_method_get_return_type(meth);
                                const char* rn = rt ? api.il2cpp_type_get_name(rt) : nullptr;
                                if (!rn || std::string(rn) != "System.Void") continue;
                                uint32_t pc = api.il2cpp_method_get_param_count(meth);
                                if (pc == 0 && mns == "HPBMDIJIDPN") mInitDict = meth;
                                else if (pc == 1) {
                                    Obj p0 = api.il2cpp_method_get_param(meth, 0);
                                    const char* p0n = p0 ? api.il2cpp_type_get_name(p0) : nullptr;
                                    if (p0n && std::string(p0n) == "UnityEngine.GameObject") mBindGo = meth;
                                } else if (pc == 3) {
                                    Obj p2 = api.il2cpp_method_get_param(meth, 2);
                                    const char* p2n = p2 ? api.il2cpp_type_get_name(p2) : nullptr;
                                    if (p2n && std::string(p2n) == "System.UInt32") mInitParts = meth;
                                }
                            }

                            if (mBindGo) {
                                void* ba[]{cloneGo};
                                try { api.Call(mBindGo, cp[k], ba); } catch (...) {}
                            }
                            if (mInitDict) {
                                try { api.Call(mInitDict, cp[k]); } catch (...) {}
                            }
                            // Set ReplaceableModel._lodLevel = "lod0" (was empty string "" by default!)
                            if (api.il2cpp_field_set_value && api.il2cpp_string_new) {
                                Obj fLodLvl = api.il2cpp_class_get_field_from_name(rCls, "_lodLevel");
                                if (fLodLvl) {
                                    Obj lod0Str = api.il2cpp_string_new("lod0");
                                    if (lod0Str) api.il2cpp_field_set_value(cp[k], fLodLvl, lod0Str);
                                }
                            }
                            auto idIt = tableModelConfigIds.find(matchedCid);
                            uint32_t partsTypeId = (idIt != tableModelConfigIds.end() && idIt->second > 0) ? (idIt->second + 1000000u) : 0;
                            if (mInitParts && partsTypeId > 0) {
                                int e0 = 0, e1 = 0;
                                void* ra[]{&e0, &e1, &partsTypeId};
                                try { api.Call(mInitParts, cp[k], ra); } catch (...) {}
                            }
                            Log("ReplaceableModel Init: ipen=" + std::to_string(dictCount(fIpen)) +
                                " eiio=" + std::to_string(dictCount(fEiio)) +
                                " partsTypeId=" + std::to_string(partsTypeId));
                        }
                    } else if (cnStr == "BoneShakeCtrl" || cnStr == "RagdollManagerGen" || cnStr == "RagdollMonitor") {
                        // Keep native hair/chest/cloth physics components enabled!
                        try { api.Call(m.behSetEnabled, cp[k], actArgs); } catch (...) {}
                        if (cnStr == "BoneShakeCtrl") {
                            static bool dumpedShake = false;
                            if (!dumpedShake && api.il2cpp_class_get_methods && api.il2cpp_class_get_fields) {
                                dumpedShake = true;
                                std::ostringstream out;
                                Obj bCls = api.il2cpp_object_get_class(cp[k]);
                                out << "=== CLASS BoneShakeCtrl ===\n";
                                void* fiter = nullptr;
                                while (Obj fld = api.il2cpp_class_get_fields(bCls, &fiter)) {
                                    const char* fn = api.il2cpp_field_get_name ? api.il2cpp_field_get_name(fld) : "?";
                                    Obj ft = api.il2cpp_field_get_type ? api.il2cpp_field_get_type(fld) : nullptr;
                                    const char* ftn = (ft && api.il2cpp_type_get_name) ? api.il2cpp_type_get_name(ft) : "?";
                                    out << "  FIELD " << (ftn ? ftn : "?") << " " << (fn ? fn : "?") << "\n";
                                }
                                void* miter = nullptr;
                                while (Method meth = api.il2cpp_class_get_methods(bCls, &miter)) {
                                    const char* mn = api.il2cpp_method_get_name ? api.il2cpp_method_get_name(meth) : "?";
                                    Obj rt = api.il2cpp_method_get_return_type ? api.il2cpp_method_get_return_type(meth) : nullptr;
                                    const char* rn = (rt && api.il2cpp_type_get_name) ? api.il2cpp_type_get_name(rt) : "?";
                                    uint32_t pc = api.il2cpp_method_get_param_count ? api.il2cpp_method_get_param_count(meth) : 0;
                                    out << "  METHOD " << (rn ? rn : "?") << " " << (mn ? mn : "?") << "(";
                                    for (uint32_t pi = 0; pi < pc; ++pi) {
                                        Obj pt = api.il2cpp_method_get_param ? api.il2cpp_method_get_param(meth, pi) : nullptr;
                                        const char* pn = (pt && api.il2cpp_type_get_name) ? api.il2cpp_type_get_name(pt) : "?";
                                        if (pi > 0) out << ", ";
                                        out << (pn ? pn : "?");
                                    }
                                    out << ")\n";
                                }
                                WriteFile(L"boneshake_api.txt", out.str());
                            }
                        }
                    } else if (cnStr == "RoleSpawnAnimtionCtrl" || cnStr == "GFAimIK" || cnStr == "LookAtIK" ||
                               cnStr == "MorphController") {
                        try {
                            api.Call(m.behSetEnabled, cp[k], offArgs);
                            ++disabledScripts;
                        } catch (...) {}
                    }
                }
            }
        } catch (...) {}
    }

    // For modular ReplaceableModel skins (e.g. LevaSSR0102 / LoreleySSR0101 with _P1_/_P2_/_P3_ parts),
    // extract short PartsResourceData keys (e.g. "P1_body1", "P1_cloth1") and pass them to ReplaceableModel!
    std::vector<std::string> p1Names;
    std::vector<std::string> p1ShortKeys;
    if (m.getCompsInChildren && m.smrType && m.goSetActive) {
        try {
            bool includeInactive = true;
            void* smrArgs[]{m.smrType, &includeInactive};
            Obj smrArr = api.Call(m.getCompsInChildren, cloneAnim, smrArgs);
            if (smrArr) {
                auto smrCount = *reinterpret_cast<uintptr_t*>(static_cast<char*>(smrArr) + 24);
                auto smrs = reinterpret_cast<Obj*>(static_cast<char*>(smrArr) + 32);
                bool hasP1 = false, anyModularActive = false;
                for (size_t i = 0; i < std::min<size_t>(smrCount, 128); ++i) {
                    if (!Alive(smrs[i])) continue;
                    std::string lowR = GflRoster::Lower(api.String(api.Call(m.name, smrs[i])));
                    bool isMod = (lowR.find("_p1_") != std::string::npos ||
                                  lowR.find("_p2_") != std::string::npos ||
                                  lowR.find("_p3_") != std::string::npos);
                    if (!isMod) continue;
                    if (lowR.find("_p1_") != std::string::npos) hasP1 = true;
                    Obj sgo = api.Call(m.gameObject, smrs[i]);
                    if (Alive(sgo) && m.goActiveInHierarchy && api.Value<bool>(m.goActiveInHierarchy, sgo)) {
                        anyModularActive = true;
                    }
                }
                if (hasP1 && !anyModularActive) {
                    std::set<std::string> shortSet;
                    for (size_t i = 0; i < std::min<size_t>(smrCount, 128); ++i) {
                        if (!Alive(smrs[i])) continue;
                        std::string rawR = api.String(api.Call(m.name, smrs[i]));
                        std::string lowR = GflRoster::Lower(rawR);
                        if (lowR.find("_p1_") == std::string::npos || lowR.find("_lod0") == std::string::npos) continue;
                        if (lowR.find("_dorm") != std::string::npos || lowR.find("_lodm0") != std::string::npos) continue;
                        Obj curTf = api.Call(m.transform, smrs[i]);
                        for (int depth = 0; depth < 16 && Alive(curTf); ++depth) {
                            Obj curGo = api.Call(m.gameObject, curTf);
                            if (Alive(curGo)) api.Call(m.goSetActive, curGo, actArgs);
                            if (curTf == cloneTf) break;
                            curTf = api.Call(m.parent, curTf);
                        }
                        if (m.rendererSetEnabled) api.Call(m.rendererSetEnabled, smrs[i], actArgs);
                        p1Names.push_back(rawR);
                        // Extract short part key matching PartsResourceData.bytes:
                        // "c_LoreleySSR0101_slg_P1_body1_lod0" -> "P1_body1"
                        auto p1Pos = lowR.find("_p1_");
                        auto lodPos = lowR.find("_lod", p1Pos + 1);
                        if (p1Pos != std::string::npos && lodPos != std::string::npos && lodPos > p1Pos + 1) {
                            std::string sk = rawR.substr(p1Pos + 1, lodPos - (p1Pos + 1));
                            if (shortSet.insert(sk).second) p1ShortKeys.push_back(sk);
                        }
                    }
                    std::string skLog;
                    for (const auto& s : p1ShortKeys) skLog += (skLog.empty() ? "" : ",") + s;
                    Log("Activated default _P1_ modular parts (" + std::to_string(p1Names.size()) + " smrs, keys=" + skLog + ") for " + matchedCid);
                }
            }
        } catch (...) {}
    }

    // Register ALL _P1_/_P2_/_P3_ SMRs into RoleMeshRes.TransformPath2SkinMeshRenderer BEFORE LODCustomGroup streams!
    if (Alive(rmrComp) && Alive(repModelComp)) {
        TryRegisterAndBindModularMeshes(cloneGo, cloneTf, cloneAnim, rmrComp, repModelComp, true, false, false);
    }

    // Trigger GFL2 LODCustomGroup -> RoleMeshRes to stream LOD 0 meshes from Addressables!
    std::string lodTriggerLog = "none";
    if (Alive(lodGroupComp) && api.il2cpp_class_get_methods && api.il2cpp_method_get_param_count &&
        api.il2cpp_method_get_param && api.il2cpp_method_get_return_type && api.il2cpp_type_get_name) {
        Obj lodCls = api.il2cpp_object_get_class(lodGroupComp);
        Method mSetCam = nullptr, mSetLod2 = nullptr, mSetLod4 = nullptr, mLoadExtraSet = nullptr;
        Obj extraSetType = nullptr;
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
            else if (pc == 2 && ptype(0) == "System.Collections.Generic.HashSet<System.String>" &&
                     ptype(1) == "System.Action") {
                mLoadExtraSet = meth;
                extraSetType = api.il2cpp_method_get_param(meth, 0);
            }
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
            try { api.Call(mSetLod4, lodGroupComp, a); lodTriggerLog += "SetLod4(0,1,1)=ok "; }
            catch (const std::exception& ex) { lodTriggerLog += std::string("SetLod4=err(") + ex.what() + ") "; }
        }
        Log("LODCustomGroup trigger for " + matchedCid + ": " + lodTriggerLog);

        // Universal direct Addressables Mesh streaming for ALL missing modular (_P1_/_P2_/_P3_) meshes via MeshResBase.MeshResList!
        if (Alive(rmrComp)) {
            StreamModularMeshesViaAddressables(cloneGo, cloneAnim, rmrComp);
        }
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
                    // When LODCustomGroup is present, do NOT force-activate intentionally inactive modular outfit parts (act=0)!
                    if (!Alive(lodGroupComp)) {
                        Obj curTf = api.Call(m.transform, smr);
                        for (int depth = 0; depth < 16 && Alive(curTf); ++depth) {
                            Obj curGo = api.Call(m.gameObject, curTf);
                            if (Alive(curGo)) api.Call(m.goSetActive, curGo, actArgs);
                            if (curTf == cloneTf) break;
                            curTf = api.Call(m.parent, curTf);
                        }
                        if (m.rendererSetEnabled) api.Call(m.rendererSetEnabled, smr, actArgs);
                    }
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
    RefreshSpawnedModularSlots();
    ApplySavedModularPartsForSpawned();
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
                std::ostringstream postOut;
                postOut << "=== POST SPAWN (+30f) " << spawnedIdentity << " ===\n";
                for (size_t k = 0; k < std::min<size_t>(sn, 128); ++k) {
                    if (!Alive(sp[k])) continue;
                    std::string rName = api.String(api.Call(m.name, sp[k]));
                    std::string lowR = GflRoster::Lower(rName);
                    if (lowR.find("hpmesh") != std::string::npos) continue;
                    ++smrTot;
                    Obj sgo = api.Call(m.gameObject, sp[k]);
                    bool act = (Alive(sgo) && m.goActiveInHierarchy) ? api.Value<bool>(m.goActiveInHierarchy, sgo) : true;
                    bool en = !m.rendererGetEnabled || api.Value<bool>(m.rendererGetEnabled, sp[k]);
                    int vc = -1;
                    if (m.smrSharedMesh && m.meshVertCount) {
                        try {
                            Obj mesh = api.Call(m.smrSharedMesh, sp[k]);
                            if (Alive(mesh)) vc = api.Value<int>(m.meshVertCount, mesh);
                        } catch (...) {}
                    }
                    if (en) {
                        ++smrEn;
                        if (vc > 0) totalVerts += vc;
                    }
                    bool vis = (m.renIsVisible && api.Value<bool>(m.renIsVisible, sp[k]));
                    if (vis) ++smrVis;
                    if (m.renForceOffGet && api.Value<bool>(m.renForceOffGet, sp[k])) ++smrForceOff;
                    if (act || vc > 0 || lowR.find("_lod0") != std::string::npos) {
                        postOut << "  " << rName << " act=" << act << " en=" << en << " vis=" << vis << " verts=" << vc << "\n";
                    }
                }
                WriteFile(L"spawn_post_debug.txt", postOut.str());
                if (!spawnedIdentity.empty()) {
                    std::wstring perChar = L"spawn_post_" + std::wstring(spawnedIdentity.begin(), spawnedIdentity.end()) + L".txt";
                    WriteFile(perChar.c_str(), postOut.str());
                }
                // Bind any async-loaded modular meshes from RoleMeshRes.LoadedMeshDict and dump full crash-free diagnostics
                try {
                    if (m.goGetComponents && m.compType && api.il2cpp_class_get_name) {
                        void* ca[]{m.compType};
                        Obj carr = api.Call(m.goGetComponents, go, ca);
                        if (carr) {
                            auto cn = *reinterpret_cast<uintptr_t*>(static_cast<char*>(carr) + 24);
                            auto cp = reinterpret_cast<Obj*>(static_cast<char*>(carr) + 32);
                            Obj rmr = nullptr, rep = nullptr;
                            for (size_t k = 0; k < std::min<size_t>(cn, 48); ++k) {
                                if (!Alive(cp[k])) continue;
                                const char* clsn = api.il2cpp_class_get_name(api.il2cpp_object_get_class(cp[k]));
                                if (!clsn) continue;
                                if (std::string(clsn) == "RoleMeshRes") rmr = cp[k];
                                else if (std::string(clsn) == "ReplaceableModel") rep = cp[k];
                            }
                            if (Alive(rep) && Alive(rmr)) {
                                Obj rootTf = api.Call(m.goTransform, go);
                                TryRegisterAndBindModularMeshes(go, rootTf, anim, rmr, rep, false, true, true);
                            }
                        }
                    }
                    RefreshSpawnedModularSlots();
                    ApplySavedModularPartsForSpawned();
                } catch (...) {}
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
    std::string cid = rosterWhitelist.ResolveBoundModel(requestedId);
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
    std::string wantCid = rosterWhitelist.ResolveBoundModel(targetName);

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
        StartAsyncVmdFbxImport(cmd.text, false);
        break;
    case A::ImportMasterAnimFile:
        StartAsyncVmdFbxImport(cmd.text, true);
        break;
    case A::ImportAnimJson:
    case A::ImportMasterAnimJson: {
        bool isMaster = (cmd.action == A::ImportMasterAnimJson);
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
            if (isMaster) clip.actor = 0;
            fs::create_directories(ClipsDir());
            fs::path dest = ClipsDir() / (std::wstring(clip.id.begin(), clip.id.end()) + L".json");
            if (cmd.index == 0) {
                std::ofstream out(dest, std::ios::binary);
                out << clip.Encode().dump(2);
            }
            clips.erase(std::remove_if(clips.begin(), clips.end(), [&](const GflAnim::Clip& c) { return c.id == clip.id; }), clips.end());
            clips.push_back(clip);
            if (clip.actor == 0) {
                masterMotion = "clip:" + clip.id;
                masterDuration = clip.duration;
                masterRangeStart = 0.f;
                masterRangeEnd = clip.duration;
                masterTime = 0.f;
                statusMessage = "已匯入主控動畫：" + clip.name;
            } else {
                selectedMotion = "clip:" + clip.id;
                playbackDuration = clip.duration;
                rangeStart = 0.f;
                rangeEnd = clip.duration;
                playbackTime = 0.f;
                statusMessage = "已匯入配角動畫：" + clip.name;
            }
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
    case A::SyncAnimations: syncAnimations = !syncAnimations; break;
    case A::SetSpeed: playbackSpeed = std::clamp(cmd.value, 0.2f, 2.0f); break;
    case A::PlayMotion:
        if (!FindSelectedAnimator() && !spawnSelected.empty() && rosterWhitelist.Allows(spawnSelected)) {
            SpawnCharacterById(spawnSelected, true);
        }
        if (scannedBones.empty() && selectedActorId != 0) ScanBonesForSelected();
        if (syncAnimations && masterMotion != "none" && !masterMotion.empty()) {
            if (!Alive(masterAnim.Get())) SpawnRyuMaster(false);
            if (masterBones.empty() && Alive(masterAnim.Get())) ScanMasterBones();
            masterPlaying = true;
            masterPaused = false;
        }
        AcquirePlayAnchor(false);
        playing = true;
        paused = false;
        statusMessage = Alive(masterAnim.Get()) ? "正在播放動畫（以主控為參考點對齊）" : "正在播放動畫（已移至鏡頭前）";
        break;
    case A::StopMotion:
        playing = false;
        paused = false;
        activeSlot = -1;
        if (syncAnimations) { masterPlaying = false; masterPaused = false; }
        if (!playing && !masterPlaying) playAnchorActive = false;
        statusMessage = "已停止動畫";
        break;
    case A::TogglePause:
        paused = !paused;
        if (syncAnimations && masterPlaying) masterPaused = paused;
        break;
    case A::SeekTime:
        playbackTime = std::clamp(cmd.value, 0.f, std::max(0.f, playbackDuration));
        paused = true;
        playing = true;
        if (syncAnimations && masterDuration > 0.f) {
            masterTime = std::clamp(cmd.value, 0.f, masterDuration);
            masterPaused = true;
            masterPlaying = true;
        }
        break;
    case A::StepFrame:
        playbackTime = std::clamp(playbackTime + cmd.index * (1.f / 30.f), 0.f, std::max(0.f, playbackDuration));
        paused = true;
        playing = true;
        if (syncAnimations && masterDuration > 0.f) {
            masterTime = std::clamp(masterTime + cmd.index * (1.f / 30.f), 0.f, masterDuration);
            masterPaused = true;
            masterPlaying = true;
        }
        break;
    case A::MasterSelectMotion:
        masterMotion = cmd.text;
        masterTime = 0.f;
        if (const auto* clip = FindClip(masterMotion)) {
            masterDuration = clip->duration;
            masterRangeStart = 0.f;
            masterRangeEnd = clip->duration;
        } else {
            masterDuration = 0.f;
        }
        break;
    case A::MasterToggleLoop: masterLoop = !masterLoop; break;
    case A::MasterSetSpeed: masterSpeed = std::clamp(cmd.value, 0.2f, 2.0f); break;
    case A::MasterPlay:
        if (!Alive(masterAnim.Get())) SpawnRyuMaster(false);
        if (masterBones.empty() && Alive(masterAnim.Get())) ScanMasterBones();
        if (syncAnimations) {
            if (!FindSelectedAnimator() && !spawnSelected.empty() && rosterWhitelist.Allows(spawnSelected)) {
                SpawnCharacterById(spawnSelected, true);
            }
            if (scannedBones.empty() && selectedActorId != 0) ScanBonesForSelected();
            playing = true;
            paused = false;
        }
        AcquirePlayAnchor(false);
        masterPlaying = true;
        masterPaused = false;
        statusMessage = "正在播放主控 (Ryu) 動畫（以主控為參考點）";
        break;
    case A::MasterStop:
        masterPlaying = false;
        masterPaused = false;
        if (syncAnimations) { playing = false; paused = false; activeSlot = -1; }
        if (!playing && !masterPlaying) playAnchorActive = false;
        statusMessage = "已停止主控動畫";
        break;
    case A::MasterTogglePause:
        masterPaused = !masterPaused;
        if (syncAnimations && playing) paused = masterPaused;
        break;
    case A::MasterSeekTime:
        masterTime = std::clamp(cmd.value, 0.f, std::max(0.f, masterDuration));
        masterPaused = true;
        masterPlaying = true;
        if (syncAnimations && playbackDuration > 0.f) {
            playbackTime = std::clamp(cmd.value, 0.f, playbackDuration);
            paused = true;
            playing = true;
        }
        break;
    case A::MasterStepFrame:
        masterTime = std::clamp(masterTime + cmd.index * (1.f / 30.f), 0.f, std::max(0.f, masterDuration));
        masterPaused = true;
        masterPlaying = true;
        if (syncAnimations && playbackDuration > 0.f) {
            playbackTime = std::clamp(playbackTime + cmd.index * (1.f / 30.f), 0.f, playbackDuration);
            paused = true;
            playing = true;
        }
        break;
    case A::MasterMarkIn: masterRangeStart = std::clamp(masterTime, 0.f, std::max(0.f, masterRangeEnd - 0.2f)); break;
    case A::MasterMarkOut: masterRangeEnd = std::clamp(masterTime, std::min(masterDuration, masterRangeStart + 0.2f), masterDuration); break;
    case A::MasterToggleRangeLoop: masterRangeLoop = !masterRangeLoop; break;
    case A::MasterResetRange: masterRangeStart = 0.f; masterRangeEnd = masterDuration; masterRangeLoop = false; break;
    case A::MasterSaveSlice:
    case A::MasterExportSlice: {
        if (const auto* clip = FindClip(masterMotion)) {
            try {
                float s = masterRangeStart;
                float e = (masterRangeEnd > s + 0.2f) ? masterRangeEnd : clip->duration;
                std::string newId = "mslice_" + std::to_string(GetTickCount64());
                std::string newName = cmd.text.empty() ? (clip->name + " (片段)") : cmd.text;
                auto j = GflAnim::Slice(*clip, s, e, newId, newName);
                j["actor"] = 0;
                if (cmd.action == A::MasterSaveSlice) {
                    fs::create_directories(ClipsDir());
                    std::ofstream out(ClipsDir() / (std::wstring(newId.begin(), newId.end()) + L".json"), std::ios::binary);
                    out << j.dump(2);
                    GflAnim::Clip nc;
                    if (nc.Read(j)) {
                        clips.push_back(nc);
                        masterMotion = "clip:" + nc.id;
                        masterDuration = nc.duration;
                        masterRangeStart = 0.f;
                        masterRangeEnd = nc.duration;
                        masterTime = 0.f;
                    }
                    statusMessage = "已保存主控動畫片段：" + newName;
                } else {
                    int wlen = MultiByteToWideChar(CP_UTF8, 0, cmd.text.c_str(), int(cmd.text.size()), nullptr, 0);
                    std::wstring pW(wlen, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, cmd.text.c_str(), int(cmd.text.size()), pW.data(), wlen);
                    std::ofstream out(fs::path(pW), std::ios::binary);
                    out << j.dump(2);
                    statusMessage = "已另存主控動畫片段 JSON";
                }
            } catch (const std::exception& ex) {
                statusMessage = std::string("主控裁剪失敗：") + ex.what();
            }
        }
        break;
    }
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
        statusMessage = "已還原配角全部骨架預設值";
        break;
    case A::MasterScanBones:
        if (!Alive(masterAnim.Get())) SpawnRyuMaster(false);
        ScanMasterBones();
        statusMessage = masterBones.empty() ? "尚未生成主控角色 (Ryu)" : ("已掃描主控骨架：" + std::to_string(masterBones.size()) + " 節點");
        break;
    case A::MasterSetBoneValue: {
        auto vals = masterBoneSettings.Get(cmd.text);
        if (cmd.index >= 0 && cmd.index < 9) {
            vals[cmd.index] = cmd.value;
            masterBoneSettings.Set(cmd.text, vals);
        }
        break;
    }
    case A::MasterResetBones:
        masterBoneSettings.Reset();
        statusMessage = "已還原主控 (Ryu) 全部骨架預設值";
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
        if (!hasConnected) {
            spawnStatus = "請連接遊戲接口";
            statusMessage = spawnStatus;
            break;
        }
        addressablesScanned = false;
        ScanSpawnTemplates();
        break;
    case A::SpawnSelect:
        spawnSelected = rosterWhitelist.ResolveBoundModel(cmd.text);
        break;
    case A::SpawnSelectSkin: {
        std::string bk = GflRoster::BaseCharacterKey(cmd.text);
        rosterWhitelist.BindSkin(bk, cmd.text);
        spawnSelected = cmd.text;
        SaveWhitelistToDisk();
        spawnStatus = "已綁定時裝：" + GflRoster::BaseCharacterLabel(bk) + " → " + GflRoster::SkinLabel(cmd.text);
        statusMessage = spawnStatus;
        break;
    }
    case A::SpawnCreate:
        if (!hasConnected) {
            spawnStatus = "請連接遊戲接口";
            statusMessage = spawnStatus;
            break;
        }
        SpawnCharacterById(spawnSelected, true);
        break;
    case A::SpawnMasterRyu:
        if (!hasConnected) {
            masterStatus = "請連接遊戲接口";
            statusMessage = masterStatus;
            break;
        }
        SpawnRyuMaster(true);
        break;
    case A::RemoveMasterRyu:
        RemoveRyuMaster();
        break;
    case A::SpawnMoveToCamera: {
        bool moved = false;
        if (playAnchorActive) {
            AcquirePlayAnchor(true);
            moved = true;
        } else {
            Vec p{};
            Obj mAnim = masterAnim.Get();
            Obj mTf = Alive(mAnim) ? api.Call(m.transform, mAnim) : nullptr;
            if (Alive(mTf) && PlaceInFrontOfCamera(mTf, p)) {
                Quat r = api.Value<Quat>(m.rotation, mTf);
                moved = true;
                Obj go = spawnedGo.Get();
                Obj tf = Alive(go) && m.goTransform ? api.Call(m.goTransform, go) : nullptr;
                if (Alive(tf)) {
                    void* pa[]{&p};
                    void* ra[]{&r};
                    api.Call(m.setPosition, tf, pa);
                    api.Call(m.setRotation, tf, ra);
                }
            } else {
                Obj go = spawnedGo.Get();
                Obj tf = Alive(go) && m.goTransform ? api.Call(m.goTransform, go) : nullptr;
                if (Alive(tf) && PlaceInFrontOfCamera(tf, p)) moved = true;
            }
        }
        if (moved) {
            spawnStatus = "已將互動角色移至鏡頭正前方";
            statusMessage = spawnStatus;
        } else {
            spawnStatus = "無法取得目前相機或已生成角色";
        }
        break;
    }
    case A::SpawnRemove:
        RemoveSpawnedCharacter();
        break;
    case A::ModularSelectSlot:
        ApplyModularSlotVariant(cmd.text, cmd.index);
        break;
    case A::ModularCycleSlot: {
        if (cmd.index >= 0 && size_t(cmd.index) < spawnedModularSlots.size()) {
            const auto& sl = spawnedModularSlots[size_t(cmd.index)];
            int nextVar = 0;
            if (sl.activeVariant <= 0 && !sl.variants.empty()) {
                nextVar = sl.variants.front();
            } else {
                bool found = false;
                for (size_t i = 0; i < sl.variants.size(); ++i) {
                    if (sl.variants[i] == sl.activeVariant) {
                        nextVar = (i + 1 < sl.variants.size()) ? sl.variants[i + 1] : 0;
                        found = true;
                        break;
                    }
                }
                if (!found && !sl.variants.empty()) nextVar = sl.variants.front();
            }
            ApplyModularSlotVariant(sl.slotKey, nextVar);
        }
        break;
    }
    case A::ModularSetAll:
        ApplyModularSlotVariant("", cmd.index);
        break;
    case A::ModularReloadMeshes:
        ReloadModularMeshesForSpawned();
        break;
    case A::WhitelistToggle:
        rosterWhitelist.Toggle(cmd.text);
        break;
    case A::WhitelistSave:
        SaveWhitelistToDisk();
        spawnStatus = "已儲存角色白名單設定";
        break;
    case A::AttachSetTarget: {
        int t = std::clamp(cmd.index, 0, int(GflAttach::TargetCount));
        if (penisAttach.target != static_cast<GflAttach::Target>(t)) {
            ReleaseMouthFaceLayer();
            penisAttach.target = static_cast<GflAttach::Target>(t);
            penisAttach.following = false;
            penisAttach.followRotation = {};
            penisAttach.lips = {};
            if (penisAttach.target == GflAttach::Target::Off) {
                penisAttach.status = "吸附未啟用";
                penisAttach.markerExpires = 0;
            } else {
                penisAttach.markerExpires = GetTickCount64() + GflAttach::MarkerDurationMs;
            }
        }
        break;
    }
    case A::AttachSetOffset: {
        if (penisAttach.target != GflAttach::Target::Off && cmd.index >= 0 && cmd.index < 3) {
            size_t ti = static_cast<size_t>(penisAttach.target) - 1;
            penisAttach.offsets[ti][size_t(cmd.index)] = cmd.value;
            penisAttach.offsets[ti] = GflAttach::ClampOffset(penisAttach.offsets[ti]);
            penisAttach.markerExpires = GetTickCount64() + GflAttach::MarkerDurationMs;
        }
        break;
    }
    case A::AttachResetOffset: {
        if (penisAttach.target != GflAttach::Target::Off) {
            size_t ti = static_cast<size_t>(penisAttach.target) - 1;
            penisAttach.offsets[ti] = {0.f, 0.f, 0.f};
            penisAttach.markerExpires = GetTickCount64() + GflAttach::MarkerDurationMs;
        }
        break;
    }
    case A::SoundSetVolume: {
        int v = std::clamp(int(std::lround(cmd.value)), 0, 100);
        if (cmd.index == 0) soundSettings.impact = v;
        else if (cmd.index == 1) soundSettings.wet = v;
        else if (cmd.index == 2) soundSettings.climax = v;
        else if (cmd.index == 3) soundSettings.voiceVolume = v;
        SaveSoundSettings();
        break;
    }
    case A::SoundSelectVoice:
        soundSettings.voice = std::clamp(cmd.index, 0, 2);
        SaveSoundSettings();
        break;
    case A::SoundToggleAutoClimax:
        soundSettings.autoClimaxNoInsert = !soundSettings.autoClimaxNoInsert;
        SaveSoundSettings();
        break;
    case A::SoundSetThreshold:
        soundSettings.threshold = std::clamp(cmd.value, 0.5f, 2.0f);
        SaveSoundSettings();
        break;
    case A::ExprAutoLink:
        exprRuntime.settings.autoLink = !exprRuntime.settings.autoLink;
        SaveExpressionSettings();
        break;
    case A::ExprReset:
        exprRuntime.settings = {};
        exprRuntime.weights = {};
        ReleaseExpressionLayer();
        SaveExpressionSettings();
        break;
    case A::ExprClimaxPreset:
        exprRuntime.settings.climaxPreset = std::clamp(cmd.index, 0, 3);
        SaveExpressionSettings();
        break;
    case A::ExprPresetStage:
        exprRuntime.settings.presetStage = std::clamp(cmd.index, 1, 3);
        SaveExpressionSettings();
        break;
    case A::ExprGaze:
        exprRuntime.settings.gazeMode = std::clamp(cmd.index, 0, 4);
        SaveExpressionSettings();
        break;
    case A::ExprPupilShrink:
        exprRuntime.settings.pupilShrink = !exprRuntime.settings.pupilShrink;
        SaveExpressionSettings();
        break;
    case A::ExprGazeHold:
        exprRuntime.settings.gazeHold = !exprRuntime.settings.gazeHold;
        SaveExpressionSettings();
        break;
    case A::ExprTremor:
        exprRuntime.settings.tremorMode = std::clamp(cmd.index, 0, 2);
        SaveExpressionSettings();
        break;
    case A::ExprBrows:
        exprRuntime.settings.browsMode = std::clamp(cmd.index, 0, 2);
        SaveExpressionSettings();
        break;
    case A::ExprMouth:
        exprRuntime.settings.mouthMode = std::clamp(cmd.index, 0, 2);
        SaveExpressionSettings();
        break;
    case A::ExprTongue:
        exprRuntime.settings.tongueMode = std::clamp(cmd.index, 0, 2);
        SaveExpressionSettings();
        break;
    case A::ExprBlush:
        exprRuntime.settings.blushMode = std::clamp(cmd.index, 0, 2);
        SaveExpressionSettings();
        break;
    case A::ExprStudioTogglePreview:
        exprRuntime.studio.previewEnabled = !exprRuntime.studio.previewEnabled;
        if (!exprRuntime.studio.previewEnabled) {
            exprRuntime.weights = {};
            ReleaseExpressionLayer();
        }
        break;
    case A::ExprStudioSave:
        SaveExpressionStudio();
        break;
    case A::ExprStudioExport:
        if (!cmd.text.empty()) {
            std::u8string u8(reinterpret_cast<const char8_t*>(cmd.text.data()), cmd.text.size());
            SaveExpressionStudio(fs::path(u8));
        } else {
            SaveExpressionStudio();
        }
        break;
    case A::ExprStudioReload:
        LoadExpressionStudio();
        break;
    case A::ExprStudioSlot:
        exprRuntime.studio.activeSlot = std::clamp(cmd.index, 0, GflExpr::StudioSlotCount - 1);
        break;
    case A::ExprStudioCopySlot: {
        int idx = std::clamp(exprRuntime.studio.activeSlot, 0, GflExpr::StudioSlotCount - 1);
        exprRuntime.studio.clipboard = exprRuntime.studio.slots[static_cast<size_t>(idx)];
        exprRuntime.studio.hasClipboard = true;
        break;
    }
    case A::ExprStudioPasteSlot:
        if (exprRuntime.studio.hasClipboard) {
            int idx = std::clamp(exprRuntime.studio.activeSlot, 0, GflExpr::StudioSlotCount - 1);
            exprRuntime.studio.slots[static_cast<size_t>(idx)] = exprRuntime.studio.clipboard;
            exprRuntime.studio.slots[static_cast<size_t>(idx)].modified = true;
        }
        break;
    case A::ExprStudioResetSlot:
        exprRuntime.studio.ResetSlot(exprRuntime.studio.activeSlot);
        break;
    case A::ExprStudioTune:
        exprRuntime.studio.TuneField(static_cast<GflExpr::StudioField>(cmd.index), cmd.value);
        break;
    case A::UiLangSet:
        uiLang = (cmd.index >= 0 && cmd.index <= 2) ? cmd.index : 0;
        GflUserPaths::SaveUiLang(home, uiLang);
        break;
    case A::UiMode: break;
    }
}

void PublishSnapshot() {
    GflPanel::Snapshot s;
    s.ready = true;
    s.hasConnected = hasConnected;
    s.uiLang = uiLang;
    s.status = statusMessage;
    s.selectedActorId = selectedActorId;
    s.selectedActorName = selectedActorName;
    for (const auto& a : actors) s.actors.push_back({a.id, a.name, a.path, a.hasSkinnedMesh, a.isSpawned});
    for (const auto& c : clips) s.clips.push_back({c.id, c.name, c.duration, c.actor});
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
    s.masterMotion = masterMotion;
    s.masterPlaying = masterPlaying;
    s.masterPaused = masterPaused;
    s.masterLoop = masterLoop;
    s.syncAnimations = syncAnimations;
    s.masterSpeed = masterSpeed;
    s.masterTime = masterTime;
    s.masterDuration = masterDuration;
    s.masterRangeStart = masterRangeStart;
    s.masterRangeEnd = masterRangeEnd;
    s.masterRangeLoop = masterRangeLoop;

    for (const auto& b : scannedBones) {
        s.bones.push_back({b.key, b.name, b.group, boneSettings.Get(b.key)});
    }
    for (const auto& b : masterBones) {
        s.masterBones.push_back({b.key, b.name, b.group, masterBoneSettings.Get(b.key)});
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
    s.skinBindings = rosterWhitelist.skinBindings;
    s.masterSpawned = Alive(masterGo.Get());
    s.masterStatus = masterStatus;
    s.modularSlots = spawnedModularSlots;
    s.attachTarget = static_cast<int>(penisAttach.target);
    s.attachOffsets = penisAttach.offsets;
    s.attachStatus = penisAttach.status;
    s.attachFollowing = penisAttach.following;
    s.attachMarkerVisible = penisAttach.markerVisible;
    s.attachMarkerX = penisAttach.markerVpX;
    s.attachMarkerY = penisAttach.markerVpY;
    s.soundImpact = soundSettings.impact;
    s.soundWet = soundSettings.wet;
    s.soundClimax = soundSettings.climax;
    s.soundVoiceVol = soundSettings.voiceVolume;
    s.soundVoice = soundSettings.voice;
    s.soundThreshold = soundSettings.threshold;
    s.soundAutoClimax = soundSettings.autoClimaxNoInsert;
    s.pleasureProgress = pleasureMeter.pleasure;
    s.pleasureInBurst = pleasureMeter.InBurst();

    s.exprAutoLink = exprRuntime.settings.autoLink;
    s.exprClimaxPreset = exprRuntime.settings.climaxPreset;
    s.exprPresetStage = exprRuntime.settings.presetStage;
    s.exprGaze = exprRuntime.settings.gazeMode;
    s.exprPupilShrink = exprRuntime.settings.pupilShrink;
    s.exprGazeHold = exprRuntime.settings.gazeHold;
    s.exprTremor = exprRuntime.settings.tremorMode;
    s.exprBrows = exprRuntime.settings.browsMode;
    s.exprMouth = exprRuntime.settings.mouthMode;
    s.exprTongue = exprRuntime.settings.tongueMode;
    s.exprBlush = exprRuntime.settings.blushMode;
    s.exprActiveStage = GflExpr::ActiveAutoStage(exprRuntime.settings, exprRuntime.weights);
    s.exprEyeBones = (Alive(exprRuntime.leftEyeTf.Get()) ? 1 : 0) + (Alive(exprRuntime.rightEyeTf.Get()) ? 1 : 0);
    s.exprMorphCount = static_cast<int>(exprRuntime.shapes.size());
    {
        int bc = static_cast<int>(exprRuntime.blushMats.size()) + static_cast<int>(exprRuntime.faceSkinMats.size());
        for (const auto& sh : exprRuntime.shapes) {
            if (sh.channel == GflExpr::ShapeChannel::Blush) ++bc;
        }
        s.exprBlushChannels = bc;
    }
    s.exprStatus = exprRuntime.status;
    s.exprStudio = exprRuntime.studio;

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
        PumpPendingMeshLoads();
        PumpSpawnCheck();
        PumpNumpadHotkeys();
        ReleaseMouthFaceLayer();
        ReleaseExpressionLayer();
        ApplyPoseAndBones(dt);
        ApplyMasterPose(dt);
        PumpPenisAttachment(dt);
        PumpInteractionAudio(dt);
        PumpFacialExpression(dt);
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
        try { interactionAudio.StopAll(); ReleaseExpressionLayer(); ReleaseMouthFaceLayer(); ReleaseBoneWrites(); StopFreeCamera(); } catch (...) {}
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
