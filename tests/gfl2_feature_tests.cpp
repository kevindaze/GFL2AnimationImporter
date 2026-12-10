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
#include "../native/interaction_audio.h"
#include "../native/facial_expression.h"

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

    // 8. Penis attachment math (Ryu MMD bone-driven) & preset serialization
    {
        using namespace GflAttach;
        assert(ParseTarget("off") == Target::Off);
        assert(ParseTarget("mouth") == Target::Mouth);
        assert(ParseTarget("pelvis") == Target::Pelvis);
        assert(ParseTarget("left_hand") == Target::LeftHand);
        assert(ParseTarget("right_hand") == Target::RightHand);
        assert(ParseTarget("unknown") == Target::Off);

        auto clamped = ClampOffset({99.f, -99.f, 4.f});
        assert(clamped[0] == 5.f && clamped[1] == -10.f && clamped[2] == 4.f);
        assert(MarkerDurationMs == 5000);
        assert(MarkerVisible(1000, 1000 + MarkerDurationMs));
        assert(!MarkerVisible(6000, 1000 + MarkerDurationMs));

        // Pelvis anchor & FollowPelvis alignment
        Vec anchor{};
        Axes axes{};
        assert(PelvicAnchor({-0.1f, 0.9f, 0.f}, {0.1f, 0.9f, 0.f}, {0.f, 1.05f, 0.f}, {0.f, 0.f, 1.f}, anchor, &axes));
        assert(Finite(anchor) && anchor.z > 0.f && anchor.y < 0.9f);

        Probe probe{{0.f, 0.92f, 0.f}, {0.f, 0.92f, 0.155f}};
        Vec targetPt{0.05f, 0.94f, 0.14f};
        auto approach = FollowPelvis(probe, targetPt);
        assert(approach.gate == FollowGate::Accepted);
        Vec aimedTip = RotateAround(probe.base, approach.rotation, probe.tip);
        Vec dirAim = Unit(aimedTip - probe.base);
        Vec dirTarget = Unit(targetPt - probe.base);
        assert(Dot(dirAim, dirTarget) > 0.9999f);

        // Out-of-reach (> 1.3x length) rejected
        auto tooFar = FollowPelvis(probe, {0.f, 0.92f, 0.30f});
        assert(tooFar.gate == FollowGate::Reach);

        // Crossing & root surface distance hysteresis
        assert(CrossesPelvicAnchor(probe, {0.f, 0.92f, 0.08f}));
        assert(!CrossesPelvicAnchor(probe, {0.05f, 0.92f, 0.08f}));
        bool rootTouch = false;
        assert(EnterRootContact(RootSurfaceDistance(probe, {0.f, 0.92f, 0.02f}), rootTouch));
        assert(rootTouch);
        assert(!EnterRootContact(0.038f, rootTouch) && rootTouch); // hysteresis holds below 4.2cm
        assert(!EnterRootContact(0.050f, rootTouch) && !rootTouch); // released above 4.2cm

        // Hand palm anchor & FollowPoint hysteresis
        Vec palm = PalmAnchor({0.f, 0.9f, 0.15f}, {0.f, 1.0f, 0.15f});
        assert(std::abs(palm.y - 0.955f) < 1e-4f);
        assert(FollowPoint(probe, {0.01f, 0.92f, 0.15f}, false) == FollowGate::Accepted);
        assert(FollowPoint(probe, {0.07f, 0.92f, 0.15f}, false) == FollowGate::Distance);
        assert(FollowPoint(probe, {0.07f, 0.92f, 0.15f}, true) == FollowGate::Accepted);

        // Mouth FollowTarget, insertion contact, LipOpening & JawAngle
        Entrance mouth{{0.f, 0.92f, 0.17f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}};
        Vec mouthDelta{};
        assert(FollowTarget(mouth, probe, false, mouthDelta, true) == FollowGate::Accepted);
        Probe insertedProbe{{0.f, 0.92f, 0.05f}, {0.f, 0.92f, 0.21f}};
        auto mSample = SampleMouthContact(mouth, insertedProbe);
        assert(mSample.touching && mSample.inserted && mSample.thickness > 0.02f);
        LipOpening lips{};
        for (int i = 0; i < 10; ++i) lips.Step(mSample.touching, mSample.inserted, mSample.thickness, 0.016f);
        assert(lips.touching && lips.HasEntered() && lips.opening > 0.01f);
        assert(JawAngle(lips.opening, 0.f, 0.09f) > 0.05f);

        // Bone local rotation conversion preserves world delta
        Quat parentW = EulerDegrees(15.f, 30.f, -10.f);
        Quat localBase = EulerDegrees(5.f, -12.f, 8.f);
        Quat curW = Unit(parentW * localBase);
        Quat newLocal = ComputeBoneLocalRotation(parentW, curW, approach.rotation);
        Quat checkW = Unit(parentW * newLocal);
        assert(Same(checkW, Unit(approach.rotation * curW)));

        // Calibration JSON round-trip preserves attachment settings
        GflPresets::Calibration attCal;
        attCal.target = "TestDoll";
        attCal.animation = "clip:a";
        attCal.attachmentTarget = Target::Pelvis;
        attCal.attachmentOffsets[1] = {1.2f, -2.4f, 3.6f};
        GflPresets::Calibration attCal2;
        assert(attCal2.Read(attCal.Encode()));
        assert(attCal2.attachmentTarget == Target::Pelvis);
        assert(std::abs(attCal2.attachmentOffsets[1][0] - 1.2f) < 1e-4f);
        assert(std::abs(attCal2.attachmentOffsets[1][1] - (-2.4f)) < 1e-4f);
        assert(std::abs(attCal2.attachmentOffsets[1][2] - 3.6f) < 1e-4f);
    }

    // 9. Interaction audio settings, pleasure/climax meter, moan grace, and WAV parser
    {
        GflAudio::Settings s;
        s.Read(nlohmann::json{{"impact", 150}, {"wet", -10}, {"climax", 65}, {"voice_volume", 80},
                              {"voice", 2}, {"threshold", 0.5f}, {"auto_climax_no_insert", true}});
        assert(s.impact == 100 && s.wet == 0 && s.climax == 65 && s.voiceVolume == 80);
        assert(s.voice == 2 && std::abs(s.threshold - 0.5f) < 1e-4f && s.autoClimaxNoInsert);
        GflAudio::Settings s2;
        s2.Read(s.Encode());
        assert(s2.impact == 100 && s2.climax == 65 && s2.voice == 2 && s2.autoClimaxNoInsert);

        // Pleasure meter builds to 100% -> enters 8s climax burst -> resets to 0 after burst
        GflAudio::PleasureMeter meter;
        for (int i = 0; i < 140; ++i) meter.Step(true, 0.1f, 1.0f, 1.0f);
        assert(meter.InBurst() && meter.pleasure == 1.f);
        for (int i = 0; i < 85; ++i) meter.Step(false, 0.1f, 1.0f, 1.0f);
        assert(!meter.InBurst() && meter.pleasure == 0.f);

        // Moan grace holds for 500 ms after last contact
        GflAudio::MoanContactGrace grace;
        assert(grace.Active(true, true, 1000));
        assert(grace.Active(true, false, 1400));
        assert(!grace.Active(true, false, 1500));

        // Bundled WAV asset parses cleanly as 16-bit PCM
        std::filesystem::path wavPath = std::filesystem::path("audio") / "papaAudio.wav";
        if (std::filesystem::is_regular_file(wavPath)) {
            std::ifstream in(wavPath, std::ios::binary | std::ios::ate);
            auto sz = in.tellg();
            std::vector<uint8_t> bytes(static_cast<size_t>(sz));
            in.seekg(0);
            in.read(reinterpret_cast<char*>(bytes.data()), sz);
            auto wavInfo = GflAudio::ParsePcmWav(bytes);
            assert(wavInfo.valid && wavInfo.format.wBitsPerSample == 16 && wavInfo.dataSize > 0);
        }
    }

    // 10. Modular clothing/accessory bindings persistence per skin in Whitelist
    {
        GflRoster::Whitelist mwl;
        mwl.BindSkin("Leva", "LevaSSR0102");
        mwl.SetModularParts("LevaSSR0102", {{"head", 2}, {"cloth", 0}, {"body", 1}});
        mwl.SetModularPart("ClukaySSR0103", "hip", 3);
        auto enc = mwl.Encode();
        GflRoster::Whitelist mwl2;
        assert(mwl2.Read(enc));
        assert(mwl2.skinBindings["Leva"] == "LevaSSR0102");
        const auto* levaParts = mwl2.GetModularParts("LevaSSR0102");
        assert(levaParts != nullptr && levaParts->size() == 3);
        assert(levaParts->at("head") == 2 && levaParts->at("cloth") == 0 && levaParts->at("body") == 1);
        const auto* clukayParts = mwl2.GetModularParts("ClukaySSR0103");
        assert(clukayParts != nullptr && clukayParts->at("hip") == 3);
        assert(mwl2.GetModularParts("GrozaSR01") == nullptr);
    }

    // 11. Facial expression settings, pleasure/climax auto-link, mouth yield, and blush/morph classifiers
    {
        GflExpr::Settings es;
        es.autoLink = true;
        es.climaxPreset = static_cast<int>(GflExpr::ClimaxPreset::DazedEcstasy);
        es.presetStage = 2;
        es.gazeMode = static_cast<int>(GflExpr::GazeMode::Ahegao);
        es.pupilShrink = true;
        es.blushMode = static_cast<int>(GflExpr::BlushMode::Deep);
        GflExpr::Settings es2;
        es2.Read(es.Encode());
        assert(es2.autoLink && es2.climaxPreset == 3 && es2.presetStage == 2 && es2.gazeMode == 3 && es2.pupilShrink && es2.blushMode == 2);

        // Auto-link with pleasure meter: stage 1 -> stage 2 -> stage 3 climax burst
        GflExpr::Settings autoCfg;
        autoCfg.autoLink = true;
        autoCfg.climaxPreset = static_cast<int>(GflExpr::ClimaxPreset::DazedEcstasy);
        GflExpr::Weights w{};
        for (int i = 0; i < 30; ++i) w = GflExpr::Step(w, autoCfg, false, 0.25f, false, 0.05f);
        assert(GflExpr::ActiveAutoStage(autoCfg, w) == 1 && w.blush > 0.3f);
        for (int i = 0; i < 30; ++i) w = GflExpr::Step(w, autoCfg, false, 0.70f, false, 0.05f);
        assert(GflExpr::ActiveAutoStage(autoCfg, w) == 2 && w.blush > 0.6f);
        for (int i = 0; i < 30; ++i) w = GflExpr::Step(w, autoCfg, false, 1.0f, true, 0.05f);
        assert(GflExpr::ActiveAutoStage(autoCfg, w) == 3 && w.gazeUp > 0.8f && w.tongue > 0.8f && w.blush > 0.9f);

        // Strict priority: oral mouth attachment yields mouth & tongue immediately
        w = GflExpr::Step(w, autoCfg, true, 1.0f, true, 0.05f);
        assert(w.mouth == 0.f && w.tongue == 0.f && w.morph.MouthSum() == 0.f && w.blush > 0.8f);

        // BlendShape & shader blush classifiers (including all exact GFL2 24 face BlendShapes)
        assert(GflExpr::ClassifyBlendShape("Mouth_HappyA").channel == GflExpr::ShapeChannel::MouthA);
        assert(GflExpr::ClassifyBlendShape("Mouth_SmileI").channel == GflExpr::ShapeChannel::MouthI);
        assert(GflExpr::ClassifyBlendShape("Mouth_MuaU").channel == GflExpr::ShapeChannel::MouthU);
        assert(GflExpr::ClassifyBlendShape("Mouth_SurpriseE").channel == GflExpr::ShapeChannel::MouthE);
        assert(GflExpr::ClassifyBlendShape("Mouth_AngerO").channel == GflExpr::ShapeChannel::MouthO);
        assert(GflExpr::ClassifyBlendShape("Mouth_Up").channel == GflExpr::ShapeChannel::MouthUp);
        assert(GflExpr::ClassifyBlendShape("Mouth_Down_Left").channel == GflExpr::ShapeChannel::MouthDown);
        assert(GflExpr::ClassifyBlendShape("Eyes_Close_Up_Left").channel == GflExpr::ShapeChannel::EyeClose);
        assert(GflExpr::ClassifyBlendShape("Eyes_Close_Up_Right").channel == GflExpr::ShapeChannel::EyeClose);
        assert(GflExpr::ClassifyBlendShape("Eyes_Close_Down_Left").channel == GflExpr::ShapeChannel::EyeCloseDown);
        assert(GflExpr::ClassifyBlendShape("Eyes_Low_Up").channel == GflExpr::ShapeChannel::EyeSmile);
        assert(GflExpr::ClassifyBlendShape("Eyes_In_Down").channel == GflExpr::ShapeChannel::EyeAttack);
        assert(GflExpr::ClassifyBlendShape("Eyes_Suprise").channel == GflExpr::ShapeChannel::EyeSurprise);
        assert(GflExpr::ClassifyBlendShape("Brow_Out_Down_Left").channel == GflExpr::ShapeChannel::BrowSad);
        assert(GflExpr::ClassifyBlendShape("Brow_In_Down_Right").channel == GflExpr::ShapeChannel::BrowAngry);
        assert(GflExpr::ClassifyBlendShape("Brow_Up_Left").channel == GflExpr::ShapeChannel::BrowUp);
        assert(GflExpr::ClassifyBlendShape("Brow_Down_Right").channel == GflExpr::ShapeChannel::BrowDown);
        assert(GflExpr::ClassifyBlendShape("Face_Blush").channel == GflExpr::ShapeChannel::Blush);
        assert(GflExpr::ClassifyBlushShaderProperty("_BlushIntensity", 3) >= 4);
        assert(GflExpr::ClassifyBlushShaderProperty("_EmotionBlend", 2) >= 4);
        assert(GflExpr::ClassifyBlushShaderProperty("_BlushTex", 4) == 0);
        assert(GflExpr::ClassifyBlushShaderProperty("_MainTex_ST", 1) == 0);

        // Expression Studio workbench tune, JSON round-trip, and live preview
        GflExpr::StudioState studio;
        studio.activeSlot = 4; // 2-2 Playful Stage 2
        studio.TuneField(GflExpr::StudioField::GlobalRollUpDeg, 16.5f);
        studio.TuneField(GflExpr::StudioField::MouthO, 0.77f);
        studio.TuneField(GflExpr::StudioField::Moisture, 0.62f);
        assert(studio.slots[4].modified);
        GflExpr::StudioState studio2;
        studio2.Read(studio.Encode());
        assert(std::abs(studio2.globalRollUpDeg - 16.5f) < 1e-4f);
        assert(std::abs(studio2.slots[4].mouthO - 0.77f) < 1e-4f);
        assert(std::abs(studio2.slots[4].moisture - 0.62f) < 1e-4f);

        studio2.previewEnabled = true;
        studio2.activeSlot = 4;
        GflExpr::Weights pw{};
        for (int i = 0; i < 12; ++i) pw = GflExpr::Step(pw, {}, false, 0.f, false, 0.03f, &studio2);
        assert(std::abs(pw.morph.mouthO - 0.77f) < 0.02f && std::abs(pw.moisture - 0.62f) < 0.02f);
    }

    std::cout << "PASS: GFL2 feature tests (bones, clip/slice, paired presets/slots, freecam, roster/whitelist/modular, external models, penis attachment, interaction audio, facial expression)\n";
    return 0;
}
