#include <cassert>
#include <cmath>
#include <iostream>
#include "../native/pose_math.h"
#include "../native/bone_settings.h"
#include "../native/animation_clip.h"
#include "../native/paired_presets.h"
#include "../native/free_camera.h"
#include "../native/external_models.h"
#include "../native/character_roster.h"
#include "../native/pmx_loader.h"
#include "../native/il2cpp_exports.h"
#include "../native/user_paths.h"

int main() {
    // 1. GFL2 bone grouping & 9-DOF settings
    assert(GflBones::Group("@root") == "人物根節點");
    assert(GflBones::Group("Root_M") == "腰／脊椎／骨架根");
    assert(GflBones::Group("Shoulder_L") == "手臂／手腕");
    assert(GflBones::Group("Elbow_R") == "手臂／手腕");
    assert(GflBones::Group("Wrist_L") == "手臂／手腕");
    assert(GflBones::Group("IndexFinger1_L") == "手指");
    assert(GflBones::Group("Hip_L") == "腿／腳");
    assert(GflBones::Group("Knee_R") == "腿／腳");
    assert(GflBones::Group("Ankle_L") == "腿／腳");
    assert(GflBones::Group("Head_M") == "頭／頸／臉");
    assert(GflBones::Group("hair_Jnt1") == "頭髮／服裝／配件");

    GflBones::Settings bs;
    assert(bs.Set("@root", {10.f, -5.f, 20.f, 0.f, 90.f, 0.f, 1.f, 1.f, 1.f}));
    assert(!bs.Set("Shoulder_L", {999.f, 0, 0, 0, 0, 0, 1, 1, 1})); // out of range
    GflBones::Settings bs2;
    assert(bs2.Read(bs.Encode()));
    assert(bs2.Get("@root")[4] == 90.f);

    // 2. Animation clip encode / read / sample / slice
    GflAnim::Clip clip;
    clip.id = "test_clip";
    clip.name = "Test Motion";
    clip.targetCharacter = "GrozaSR01(Clone)";
    clip.duration = 2.0f;
    GflAnim::Track tr;
    tr.bone = "Shoulder_L";
    tr.bonePath = "root/Root_M/Spine1_M/Spine2_M/Chest_M/Scapula_L/Shoulder_L";
    tr.keys.push_back({0.0f, {0, 0, 0, 1}, Vec{0, 0, 0}});
    tr.keys.push_back({1.0f, EulerDegrees(0, 90, 0), Vec{0, 1, 0}});
    tr.keys.push_back({2.0f, {0, 0, 0, 1}, Vec{0, 0, 0}});
    clip.tracks.push_back(tr);

    GflAnim::Clip parsed;
    assert(parsed.Read(clip.Encode()));
    assert(parsed.tracks.size() == 1);
    auto midPos = parsed.tracks[0].SamplePosition(0.5f);
    assert(midPos.has_value() && std::abs(midPos->y - 0.5f) < 1e-4f);

    auto slicedJson = GflAnim::Slice(parsed, 0.5f, 1.5f, "sliced_1", "Sliced");
    GflAnim::Clip sliced;
    assert(sliced.Read(slicedJson));
    assert(std::abs(sliced.duration - 1.0f) < 1e-4f);

    // 3. Paired presets & Numpad 1-9 slots
    GflPresets::Library lib;
    GflPresets::Calibration cal;
    cal.target = "GrozaSR01(Clone)";
    cal.animation = "clip:test_clip";
    cal.bones = bs;
    std::string pid = lib.Create(cal, "Groza Wave");
    assert(!pid.empty());
    assert(lib.Rename(pid, "Groza Wave v2"));
    lib.slots[0] = {true, pid};

    GflPresets::Library lib2;
    assert(lib2.Read(lib.Encode()));
    assert(lib2.pairs.size() == 1 && lib2.pairs[0].name == "Groza Wave v2");
    GflPresets::Calibration resolved;
    assert(lib2.Resolve(pid, "OtherDoll(Clone)", resolved));
    assert(resolved.target == "OtherDoll(Clone)");
    assert(lib2.Delete(pid));
    assert(!lib2.slots[0].enabled);

    // 4. Free camera math
    GflFreeCamera::View cam;
    assert(cam.Capture({0, 1.5f, -3.f}, {0, 0, 0, 1}));
    cam.Step(0.05f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f);
    assert(cam.position.z > -3.f);
    assert(GflFreeCamera::ValidHotkey(VK_F9));
    assert(GflFreeCamera::ValidHotkey('X'));
    assert(!GflFreeCamera::ValidHotkey('W'));

    // 5. Character roster & whitelist (including Leva & Florence)
    assert(GflRoster::CanonicalId("GrozaSR01(Clone)") == "GrozaSR01");
    assert(GflRoster::DisplayName("GrozaSR01(Clone)").find("閃電") != std::string::npos);
    assert(GflRoster::DisplayName("LevaSSR01(Clone)").find("萊婭") != std::string::npos);
    assert(GflRoster::DisplayName("FlorenceSSR01(Clone)").find("芙洛倫") != std::string::npos);
    assert(GflRoster::BaseCharacterKey("LevaSSR0102") == "Leva");
    assert(GflRoster::SkinLabel("LevaSSR01").find("原始") != std::string::npos);
    assert(GflRoster::SkinLabel("LevaSSR0102").find("02") != std::string::npos);
    assert(GflRoster::Md5Utf16DashHex(GflRoster::CharacterPrefabPath("GrozaSR01")) ==
           "A6-21-42-69-60-0F-CC-9E-EF-E8-55-E7-00-11-63-17");
    assert(GflRoster::Md5Utf16DashHex(GflRoster::CharacterPrefabPath("LevaSSR01")) ==
           "15-73-A6-FD-35-E8-3A-F6-C4-29-BE-F5-3A-8A-A4-9B");
    GflRoster::Whitelist wl;
    wl.RegisterDiscovered("CharolicSR01(Clone)");
    wl.RegisterDiscovered("LevaSSR01");
    wl.RegisterDiscovered("LevaSSR0102");
    wl.BindSkin("Leva", "LevaSSR0102");
    assert(wl.ResolveBoundModel("Leva") == "LevaSSR0102");
    assert(wl.Allows("CharolicSR01"));
    wl.Toggle("Charolic");
    assert(!wl.Allows("CharolicSR01"));
    GflRoster::Whitelist wl2;
    assert(wl2.Read(wl.Encode()));
    assert(!wl2.Allows("CharolicSR01"));
    assert(wl2.Allows("GrozaSR01"));
    assert(wl2.ResolveBoundModel("Leva") == "LevaSSR0102");

    // 5b. PMX loader smoke test (if local Ryu PMX exists, verify full parse!)
    {
        namespace fs = std::filesystem;
        fs::path ryu = L"G:\\Project\\GFL2-mod\\gfl2-resource\\model\\[MOD] man Ryu ~ to ~ (naked)\\カスタム少女.pmx";
        if (fs::is_regular_file(ryu)) {
            GflPmx::Model m;
            std::string err;
            assert(GflPmx::LoadPmxFile(ryu, m, err));
            assert(m.vertices.size() > 1000 && m.bones.size() > 10 && !m.materials.empty());
            GflPmx::RgbaImage img;
            assert(GflPmx::LoadBmpRgba(ryu.parent_path() / L"t000.bmp", img));
            assert(img.width == 1024 && img.height == 1024 && img.rgba.size() == 1024u * 1024u * 4u);
        }
    }

    // 6. DollMI / 3DMigoto External Models scanner & bridge
    namespace fs = std::filesystem;
    fs::path tmpMods = fs::temp_directory_path() / L"gfl2_ext_mod_test";
    fs::remove_all(tmpMods);
    fs::create_directories(tmpMods / L"TestOutfit");
    {
        std::ofstream f(tmpMods / L"TestOutfit" / L"mod.ini", std::ios::binary);
        f << "namespace = TestOutfit\n[Constants]\n; Coat toggle\nglobal persist $coat = 1\n[Present]\nif $coat == 0\nendif\n";
    }
    auto scan = GflExternalModels::ScanModsFolder(tmpMods);
    assert(scan.mods.size() == 1);
    assert(scan.mods[0].enabled);
    assert(scan.mods[0].controls.size() == 1);
    assert(scan.mods[0].controls[0].binding == "$coat");
    assert(scan.mods[0].controls[0].low == 0.f && scan.mods[0].controls[0].high == 1.f);
    scan.mods[0].controls[0].value = 0.f;
    scan.mods[0].controls[0].dirty = true;
    std::string bridgeErr;
    assert(GflExternalModels::WriteControlBridge(scan, bridgeErr));
    assert(fs::is_regular_file(tmpMods / GflExternalModels::BridgeFileName));
    assert(GflExternalModels::ToggleModEnabled(scan.mods[0], bridgeErr));
    assert(!scan.mods[0].enabled);
    assert(scan.mods[0].folderName == "DISABLED_TestOutfit");
    fs::remove_all(tmpMods);

    // 7. IL2CPP cross-region export resolution (Sunborn & Haoplay)
    assert(GflIl2CppExports::ParseIndexedExportName("i00owif0bqg15k86pzss2in1") == 0);
    assert(GflIl2CppExports::ParseIndexedExportName("i4bdqcjonyg6bay40") == GflIl2CppExports::Idx_domain_get);
    assert(GflIl2CppExports::ParseIndexedExportName("ie468slxjqst3ldv") == 228);
    assert(GflIl2CppExports::ParseIndexedExportName("il2cpp_domain_get") == -1);
    assert(GflIl2CppExports::ParseIndexedExportName("CloseZStream") == -1);
    for (const wchar_t* asmFile : {
             L"G:\\GF2Exilium\\GF2 Game\\GameAssembly.dll",
             L"G:\\Project\\GFL2-mod\\gameversion\\haoplay\\GameAssembly.dll"}) {
        if (!fs::is_regular_file(asmFile)) continue;
        std::string mode, err;
        assert(GflIl2CppExports::InspectGameAssemblyFile(asmFile, mode, err));
        HMODULE mod = LoadLibraryExW(asmFile, nullptr, DONT_RESOLVE_DLL_REFERENCES);
        assert(mod != nullptr);
        std::array<const char*, GflIl2CppExports::kExportCount> byIdx{};
        int cnt = GflIl2CppExports::CollectLoadedModuleObfuscatedExports(mod, byIdx);
        assert(cnt == 229);
        assert(byIdx[GflIl2CppExports::Idx_domain_get] != nullptr);
        assert(GetProcAddress(mod, byIdx[GflIl2CppExports::Idx_domain_get]) != nullptr);
        assert(GetProcAddress(mod, byIdx[GflIl2CppExports::Idx_runtime_invoke]) != nullptr);
        assert(GetProcAddress(mod, byIdx[GflIl2CppExports::Idx_class_from_type]) != nullptr);
        FreeLibrary(mod);
    }

    // 8. %LOCALAPPDATA%\AnimationImporter\GFL2 user data paths & legacy migration
    {
        fs::path tmpApp = fs::temp_directory_path() / L"gfl2_app_home_test";
        fs::path tmpLocalApp = fs::temp_directory_path() / L"gfl2_local_appdata_test";
        fs::remove_all(tmpApp);
        fs::remove_all(tmpLocalApp);
        fs::create_directories(tmpApp / L"data" / L"clips");
        fs::create_directories(tmpApp / L"data" / L"backups");
        { std::ofstream f(tmpApp / L"launcher_path.txt"); f << "D:\\GF2\\GF2_Exilium.exe"; }
        { std::ofstream f(tmpApp / L"data" / L"presets.json"); f << "{}"; }
        { std::ofstream f(tmpApp / L"data" / L"whitelist.json"); f << "{}"; }
        { std::ofstream f(tmpApp / L"data" / L"clips" / L"clip_1.json"); f << "{}"; }
        { std::ofstream f(tmpApp / L"data" / L"backups" / L"globalgamemanagers.orig"); f << "bak"; }

        wchar_t prevLocalApp[32768]{};
        DWORD prevLen = GetEnvironmentVariableW(L"LOCALAPPDATA", prevLocalApp, 32768);
        SetEnvironmentVariableW(L"LOCALAPPDATA", tmpLocalApp.c_str());

        fs::path expected = tmpLocalApp / L"AnimationImporter" / L"GFL2";
        assert(GflUserPaths::UserDataDir(tmpApp) == expected);
        assert(GflUserPaths::ClipsDir(tmpApp) == expected / L"clips");
        assert(GflUserPaths::PresetsFile(tmpApp) == expected / L"presets.json");
        assert(GflUserPaths::WhitelistFile(tmpApp) == expected / L"whitelist.json");
        assert(GflUserPaths::LauncherPathFile(tmpApp) == expected / L"launcher_path.txt");
        assert(GflUserPaths::BackupsDir(tmpApp) == expected / L"backups");

        auto found = GflUserPaths::FindLegacyUserData(tmpApp);
        assert(found.size() == 5);
        auto mres = GflUserPaths::MoveLegacyUserData(tmpApp);
        assert(mres.moved == 5 && mres.failed == 0);
        assert(fs::is_regular_file(expected / L"launcher_path.txt"));
        assert(fs::is_regular_file(expected / L"presets.json"));
        assert(fs::is_regular_file(expected / L"whitelist.json"));
        assert(fs::is_regular_file(expected / L"clips" / L"clip_1.json"));
        assert(fs::is_regular_file(expected / L"backups" / L"globalgamemanagers.orig"));
        // Verify source files were moved out and empty legacy dirs cleaned up
        assert(!fs::exists(tmpApp / L"launcher_path.txt"));
        assert(!fs::exists(tmpApp / L"data"));
        assert(GflUserPaths::FindLegacyUserData(tmpApp).empty());

        // Verify persistent UI language (0=zh, 1=en, 2=ja)
        assert(GflUserPaths::LoadUiLang(tmpApp) == 0);
        GflUserPaths::SaveUiLang(tmpApp, 2);
        assert(GflUserPaths::LoadUiLang(tmpApp) == 2);
        GflUserPaths::SaveUiLang(tmpApp, 1);
        assert(GflUserPaths::LoadUiLang(tmpApp) == 1);

        SetEnvironmentVariableW(L"LOCALAPPDATA", prevLen > 0 ? prevLocalApp : nullptr);
        fs::remove_all(tmpApp);
        fs::remove_all(tmpLocalApp);
    }

    std::cout << "PASS: GFL2 feature tests (bones, clip/slice, paired presets/slots, freecam, roster/whitelist, external models)\n";
    return 0;
}
