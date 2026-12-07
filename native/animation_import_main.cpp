#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "animation_clip.h"
#include "import/native_fbx.h"
#include "import/native_vmd.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace GflImport {
using namespace AnimationImport;
using Json = nlohmann::json;
namespace fs = std::filesystem;

std::string NormalizeBoneName(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c)) out += char(std::tolower(c));
    }
    return out;
}

// Maps GFL2 (Maya/Unity), MMD Japanese (PMX), and Bip001/Humanoid bone names to canonical semantic names.
std::string ToSemanticBone(const std::string& rawName) {
    // 1. Exact MMD Japanese bone names (for Ryu PMX / custom MMD master models!)
    // IMPORTANT: Only センター maps to Bip001_Pelvis; never map child 下半身/腰 to Pelvis or pelvis translation stretches the torso!
    static const std::unordered_map<std::string, std::string> jpTable{
        {"センター", "Bip001_Pelvis"},
        {"上半身", "Bip001_Spine"}, {"上半身2", "Bip001_Spine2"}, {"上半身２", "Bip001_Spine2"},
        {"首", "Bip001_Neck"}, {"頭", "Bip001_Head"},
        {"左肩", "Bip001_L_Clavicle"}, {"左腕", "Bip001_L_UpperArm"}, {"左ひじ", "Bip001_L_Forearm"}, {"左手首", "Bip001_L_Hand"},
        {"右肩", "Bip001_R_Clavicle"}, {"右腕", "Bip001_R_UpperArm"}, {"右ひじ", "Bip001_R_Forearm"}, {"右手首", "Bip001_R_Hand"},
        {"左足", "Bip001_L_Thigh"}, {"左ひざ", "Bip001_L_Calf"}, {"左足首", "Bip001_L_Foot"}, {"左つま先", "Bip001_L_Toe0"},
        {"右足", "Bip001_R_Thigh"}, {"右ひざ", "Bip001_R_Calf"}, {"右足首", "Bip001_R_Foot"}, {"右つま先", "Bip001_R_Toe0"},
        {"左親指０", "Bip001_L_Finger0"}, {"左親指１", "Bip001_L_Finger01"}, {"左親指２", "Bip001_L_Finger02"},
        {"左人指１", "Bip001_L_Finger1"}, {"左人指２", "Bip001_L_Finger11"}, {"左人指３", "Bip001_L_Finger12"},
        {"左中指１", "Bip001_L_Finger2"}, {"左中指２", "Bip001_L_Finger21"}, {"左中指３", "Bip001_L_Finger22"},
        {"左薬指１", "Bip001_L_Finger3"}, {"左薬指２", "Bip001_L_Finger31"}, {"左薬指３", "Bip001_L_Finger32"},
        {"左小指１", "Bip001_L_Finger4"}, {"左小指２", "Bip001_L_Finger41"}, {"左小指３", "Bip001_L_Finger42"},
        {"右親指０", "Bip001_R_Finger0"}, {"右親指１", "Bip001_R_Finger01"}, {"右親指２", "Bip001_R_Finger02"},
        {"右人指１", "Bip001_R_Finger1"}, {"右人指２", "Bip001_R_Finger11"}, {"右人指３", "Bip001_R_Finger12"},
        {"右中指１", "Bip001_R_Finger2"}, {"右中指２", "Bip001_R_Finger21"}, {"右中指３", "Bip001_R_Finger22"},
        {"右薬指１", "Bip001_R_Finger3"}, {"右薬指２", "Bip001_R_Finger31"}, {"右薬指３", "Bip001_R_Finger32"},
        {"右小指１", "Bip001_R_Finger4"}, {"右小指２", "Bip001_R_Finger41"}, {"右小指３", "Bip001_R_Finger42"},
    };
    if (auto jit = jpTable.find(rawName); jit != jpTable.end()) return jit->second;

    const auto n = NormalizeBoneName(rawName);
    static const std::unordered_map<std::string, std::string> table{
        // Spine & Head (GFL2 + Bip001 + Humanoid)
        {"rootm", "Bip001_Pelvis"}, {"bip001pelvis", "Bip001_Pelvis"}, {"hips", "Bip001_Pelvis"}, {"pelvis", "Bip001_Pelvis"},
        {"spine1m", "Bip001_Spine"}, {"bip001spine", "Bip001_Spine"}, {"spine", "Bip001_Spine"},
        {"spine2m", "Bip001_Spine1"}, {"bip001spine1", "Bip001_Spine1"}, {"spine1", "Bip001_Spine1"},
        {"chestm", "Bip001_Spine2"}, {"bip001spine2", "Bip001_Spine2"}, {"spine2", "Bip001_Spine2"}, {"chest", "Bip001_Spine2"},
        {"neckm", "Bip001_Neck"}, {"bip001neck", "Bip001_Neck"}, {"neck", "Bip001_Neck"},
        {"headm", "Bip001_Head"}, {"bip001head", "Bip001_Head"}, {"head", "Bip001_Head"},
        // Left Arm (GFL2: Scapula_L, Shoulder_L, Elbow_L, Wrist_L)
        {"scapulal", "Bip001_L_Clavicle"}, {"bip001lclavicle", "Bip001_L_Clavicle"}, {"leftshoulder", "Bip001_L_Clavicle"},
        {"shoulderl", "Bip001_L_UpperArm"}, {"bip001lupperarm", "Bip001_L_UpperArm"}, {"leftupperarm", "Bip001_L_UpperArm"}, {"upperarml", "Bip001_L_UpperArm"},
        {"elbowl", "Bip001_L_Forearm"}, {"bip001lforearm", "Bip001_L_Forearm"}, {"leftlowerarm", "Bip001_L_Forearm"}, {"forearml", "Bip001_L_Forearm"},
        {"wristl", "Bip001_L_Hand"}, {"bip001lhand", "Bip001_L_Hand"}, {"lefthand", "Bip001_L_Hand"}, {"handl", "Bip001_L_Hand"},
        // Right Arm
        {"scapular", "Bip001_R_Clavicle"}, {"bip001rclavicle", "Bip001_R_Clavicle"}, {"rightshoulder", "Bip001_R_Clavicle"},
        {"shoulderr", "Bip001_R_UpperArm"}, {"bip001rupperarm", "Bip001_R_UpperArm"}, {"rightupperarm", "Bip001_R_UpperArm"}, {"upperarmr", "Bip001_R_UpperArm"},
        {"elbowr", "Bip001_R_Forearm"}, {"bip001rforearm", "Bip001_R_Forearm"}, {"rightlowerarm", "Bip001_R_Forearm"}, {"forearmr", "Bip001_R_Forearm"},
        {"wristr", "Bip001_R_Hand"}, {"bip001rhand", "Bip001_R_Hand"}, {"righthand", "Bip001_R_Hand"}, {"handr", "Bip001_R_Hand"},
        // Left Leg (GFL2: Hip_L, Knee_L, Ankle_L, Toes_L)
        {"hipl", "Bip001_L_Thigh"}, {"bip001lthigh", "Bip001_L_Thigh"}, {"leftupperleg", "Bip001_L_Thigh"}, {"thighl", "Bip001_L_Thigh"},
        {"kneel", "Bip001_L_Calf"}, {"bip001lcalf", "Bip001_L_Calf"}, {"leftlowerleg", "Bip001_L_Calf"}, {"calfl", "Bip001_L_Calf"},
        {"anklel", "Bip001_L_Foot"}, {"bip001lfoot", "Bip001_L_Foot"}, {"leftfoot", "Bip001_L_Foot"}, {"footl", "Bip001_L_Foot"},
        {"toesl", "Bip001_L_Toe0"}, {"bip001ltoe0", "Bip001_L_Toe0"}, {"lefttoes", "Bip001_L_Toe0"}, {"toel", "Bip001_L_Toe0"},
        // Right Leg
        {"hipr", "Bip001_R_Thigh"}, {"bip001rthigh", "Bip001_R_Thigh"}, {"rightupperleg", "Bip001_R_Thigh"}, {"thighr", "Bip001_R_Thigh"},
        {"kneer", "Bip001_R_Calf"}, {"bip001rcalf", "Bip001_R_Calf"}, {"rightlowerleg", "Bip001_R_Calf"}, {"calfr", "Bip001_R_Calf"},
        {"ankler", "Bip001_R_Foot"}, {"bip001rfoot", "Bip001_R_Foot"}, {"rightfoot", "Bip001_R_Foot"}, {"footr", "Bip001_R_Foot"},
        {"toesr", "Bip001_R_Toe0"}, {"bip001rtoe0", "Bip001_R_Toe0"}, {"righttoes", "Bip001_R_Toe0"}, {"toer", "Bip001_R_Toe0"},
        // Left Fingers (GFL2: ThumbFinger1_L..3_L, IndexFinger1_L..3_L, MiddleFinger1_L..3_L, RingFinger1_L..3_L, PinkyFinger1_L..3_L)
        {"thumbfinger1l", "Bip001_L_Finger0"}, {"thumbfinger2l", "Bip001_L_Finger01"}, {"thumbfinger3l", "Bip001_L_Finger02"},
        {"indexfinger1l", "Bip001_L_Finger1"}, {"indexfinger2l", "Bip001_L_Finger11"}, {"indexfinger3l", "Bip001_L_Finger12"},
        {"middlefinger1l", "Bip001_L_Finger2"}, {"middlefinger2l", "Bip001_L_Finger21"}, {"middlefinger3l", "Bip001_L_Finger22"},
        {"ringfinger1l", "Bip001_L_Finger3"}, {"ringfinger2l", "Bip001_L_Finger31"}, {"ringfinger3l", "Bip001_L_Finger32"},
        {"pinkyfinger1l", "Bip001_L_Finger4"}, {"pinkyfinger2l", "Bip001_L_Finger41"}, {"pinkyfinger3l", "Bip001_L_Finger42"},
        // Right Fingers
        {"thumbfinger1r", "Bip001_R_Finger0"}, {"thumbfinger2r", "Bip001_R_Finger01"}, {"thumbfinger3r", "Bip001_R_Finger02"},
        {"indexfinger1r", "Bip001_R_Finger1"}, {"indexfinger2r", "Bip001_R_Finger11"}, {"indexfinger3r", "Bip001_R_Finger12"},
        {"middlefinger1r", "Bip001_R_Finger2"}, {"middlefinger2r", "Bip001_R_Finger21"}, {"middlefinger3r", "Bip001_R_Finger22"},
        {"ringfinger1r", "Bip001_R_Finger3"}, {"ringfinger2r", "Bip001_R_Finger31"}, {"ringfinger3r", "Bip001_R_Finger32"},
        {"pinkyfinger1r", "Bip001_R_Finger4"}, {"pinkyfinger2r", "Bip001_R_Finger41"}, {"pinkyfinger3r", "Bip001_R_Finger42"},
    };
    auto it = table.find(n);
    return it != table.end() ? it->second : std::string{};
}

Matrix ReadMatrix4x4(const Json& arr) {
    if (!arr.is_array() || arr.size() != 16) throw std::runtime_error("Invalid 16-float matrix");
    Matrix m{};
    // Unity Matrix4x4 is column-major: m[col*4 + row]
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 3; ++row) {
            double v = arr[col * 4 + row].get<double>();
            if (!std::isfinite(v)) throw std::runtime_error("Non-finite matrix element");
            m.cols[col].v[row] = v;
        }
    }
    return m;
}

Matrix Rigid(const Matrix& matrix) {
    const auto det = ufbx_matrix_determinant(&matrix);
    const auto t = ufbx_matrix_to_transform(&matrix);
    if (!std::isfinite(det) || std::abs(det) < 1e-9) {
        return Transform(t.translation, {0, 0, 0, 1}, {1, 1, 1});
    }
    return Transform(t.translation, Unit(t.rotation), {1, 1, 1});
}

struct TargetBone {
    std::string actualName;
    std::string semanticName;
    std::string path;
    int parent = -1;
    Matrix bind{};
    Matrix local{};
};

struct TargetSkeleton {
    std::string character;
    std::vector<TargetBone> bones;
    Pose namedBind;
};

TargetSkeleton ReadTarget(const Json& ref) {
    if (ref.value("format", std::string{}) != "gfl2-skeleton-reference")
        throw std::runtime_error("Unsupported skeleton reference format");
    TargetSkeleton target;
    target.character = ref.value("character", std::string("Unknown"));

    Matrix rootWorld = ufbx_identity_matrix;
    if (ref.contains("root_world_pos") && ref.contains("root_world_rot")) {
        auto p = ref.at("root_world_pos").get<std::array<double, 3>>();
        auto q = ref.at("root_world_rot").get<std::array<double, 4>>();
        rootWorld = Transform({p[0], p[1], p[2]}, AnimationImport::Unit(AnimationImport::Quat{q[0], q[1], q[2], q[3]}));
    }
    const Matrix invRoot = Inverse(rootWorld);

    // Optional bindpose map keyed by bone path
    std::unordered_map<std::string, Matrix> meshBinds;
    if (ref.contains("bindposes") && ref.at("bindposes").is_object()) {
        for (auto it = ref.at("bindposes").begin(); it != ref.at("bindposes").end(); ++it) {
            try {
                Matrix invBind = ReadMatrix4x4(it.value());
                if (std::abs(ufbx_matrix_determinant(&invBind)) > 1e-9) {
                    meshBinds[it.key()] = Rigid(Inverse(invBind));
                }
            } catch (...) {}
        }
    }

    std::unordered_map<std::string, int> pathToIndex;
    std::set<std::string> usedSemantic;
    for (const auto& b : ref.at("bones")) {
        TargetBone tb;
        tb.actualName = b.at("name").get<std::string>();
        tb.path = b.at("path").get<std::string>();
        tb.semanticName = ToSemanticBone(tb.actualName);
        if (!tb.semanticName.empty() && !usedSemantic.insert(tb.semanticName).second) {
            tb.semanticName.clear();
        }
        const std::string parentPath = b.value("parent_path", std::string{});
        auto pit = pathToIndex.find(parentPath);
        tb.parent = pit != pathToIndex.end() ? pit->second : -1;

        auto bit = meshBinds.find(tb.path);
        if (bit != meshBinds.end()) {
            tb.bind = bit->second;
        } else {
            auto p = b.at("world_pos").get<std::array<double, 3>>();
            auto q = b.at("world_rot").get<std::array<double, 4>>();
            Matrix w = Transform({p[0], p[1], p[2]}, AnimationImport::Unit(AnimationImport::Quat{q[0], q[1], q[2], q[3]}));
            tb.bind = Rigid(Mul(invRoot, w));
        }

        tb.local = tb.parent < 0 ? tb.bind : Mul(Inverse(target.bones[tb.parent].bind), tb.bind);
        pathToIndex[tb.path] = int(target.bones.size());
        if (!tb.semanticName.empty() && !target.namedBind.contains(tb.semanticName)) {
            target.namedBind[tb.semanticName] = tb.bind;
        }
        target.bones.push_back(std::move(tb));
    }

    RequireBody(target.namedBind);
    return target;
}

std::string SemanticChild(const std::string& name) {
    for (char side : {'L', 'R'}) {
        for (const auto& [parent, child] : {
                std::pair{"Clavicle", "UpperArm"}, {"UpperArm", "Forearm"},
                {"Forearm", "Hand"}, {"Hand", "Finger2"},
                {"Thigh", "Calf"}, {"Calf", "Foot"}, {"Foot", "Toe0"}}) {
            if (name == Side(side, parent)) return Side(side, child);
        }
    }
    return {};
}

struct Sample {
    float time;
    ::Quat rotation;
    ::Vec position;
};

Json EncodeSamples(const std::vector<Sample>& samples, bool positional) {
    const auto count = samples.size();
    std::vector<bool> keep(count, false);
    keep.front() = keep.back() = true;
    for (size_t start = 0; start + 1 < count;) {
        const size_t boundary = std::min(start + 180, count - 1);
        keep[boundary] = true;
        std::vector<std::pair<size_t, size_t>> pending{{start, boundary}};
        while (!pending.empty()) {
            const auto [first, last] = pending.back();
            pending.pop_back();
            const auto& a = samples[first];
            const auto& b = samples[last];
            size_t index = first;
            float worst = 1.f;
            for (size_t i = first + 1; i < last; ++i) {
                const auto& s = samples[i];
                const float u = (s.time - a.time) / std::max(1e-6f, b.time - a.time);
                const auto q = Blend(a.rotation, b.rotation, u);
                const float dot = q.x * s.rotation.x + q.y * s.rotation.y + q.z * s.rotation.z + q.w * s.rotation.w;
                float err = 2.f * std::acos(std::min(1.f, std::abs(dot))) / 0.008726646f;
                if (positional) {
                    const auto p = Lerp(a.position, b.position, u);
                    err = std::max(err, std::hypot(p.x - s.position.x, p.y - s.position.y, p.z - s.position.z) / 0.001f);
                }
                if (err > worst) { worst = err; index = i; }
            }
            if (index != first) {
                keep[index] = true;
                pending.emplace_back(first, index);
                pending.emplace_back(index, last);
            }
        }
        start = boundary;
    }
    auto keys = Json::array();
    for (size_t i = 0; i < count; ++i) {
        if (!keep[i]) continue;
        Json key{{"time", samples[i].time}, {"rotation", {samples[i].rotation.x, samples[i].rotation.y, samples[i].rotation.z, samples[i].rotation.w}}};
        if (positional) key["position"] = {samples[i].position.x, samples[i].position.y, samples[i].position.z};
        keys.push_back(std::move(key));
    }
    return keys;
}

template <class Motion>
Json Retarget(const Motion& motion, const TargetSkeleton& target, const Pose& sourceBind,
              const std::string& id, const std::string& label) {
    const double duration = motion.Duration();
    if (!std::isfinite(duration) || duration < 0.2 || duration > 3600.0)
        throw std::runtime_error("動畫長度須介於 0.2 秒至 1 小時之間");

    const auto conversion = Mul(Mul(BodyBasis(target.namedBind), Transform({}, {0, 0, 0, 1}, {1, 1, -1})),
                                Inverse(BodyBasis(sourceBind)));
    const auto reverse = Inverse(conversion);
    const auto heightScale = LegHeight(target.namedBind) / LegHeight(sourceBind);
    const auto origin = Position(motion.Sample(0).at("Bip001_Pelvis"));
    const auto steps = size_t(std::ceil(duration * motion.SampleRate()));

    std::vector<std::vector<Sample>> samples(target.bones.size());
    std::vector<Matrix> posed(target.bones.size());
    std::vector<std::string> children;
    children.reserve(target.bones.size());
    for (const auto& bone : target.bones) children.push_back(SemanticChild(bone.semanticName));

    for (size_t frame = 0; frame <= steps; ++frame) {
        const double t = (frame == steps) ? duration : double(frame) / motion.SampleRate();
        if (frame && float(t) <= float(double(frame - 1) / motion.SampleRate())) continue;
        const auto source = motion.Sample(t);
        const auto disp = Scale(ufbx_transform_position(&conversion, Sub(Position(source.at("Bip001_Pelvis")), origin)), heightScale);

        for (size_t i = 0; i < target.bones.size(); ++i) {
            const auto& bone = target.bones[i];
            const auto& parent = bone.parent < 0 ? ufbx_identity_matrix : posed[bone.parent];
            auto world = Mul(parent, bone.local);

            if (!bone.semanticName.empty() && target.namedBind.contains(bone.semanticName) && source.contains(bone.semanticName)) {
                const auto& rest = sourceBind.at(bone.semanticName);
                const auto& anim = source.at(bone.semanticName);
                const auto delta = ufbx_quat_mul(Rotation(anim), AnimationImport::Inverse(Rotation(rest)));
                const auto converted = Mul(Mul(conversion, Transform({}, delta)), reverse);
                auto rot = AnimationImport::Unit(ufbx_quat_mul(Rotation(converted), Rotation(bone.bind)));

                const auto& child = children[i];
                if (!child.empty() && target.namedBind.contains(child) && source.contains(child)) {
                    const auto srcDir = ufbx_transform_position(&conversion, Sub(Position(source.at(child)), Position(anim)));
                    const auto restDir = Sub(Position(target.namedBind.at(child)), Position(bone.bind));
                    const auto localAxis = ufbx_quat_rotate_vec3(AnimationImport::Inverse(Rotation(bone.bind)), restDir);
                    const auto observed = ufbx_quat_rotate_vec3(rot, localAxis);
                    if (Length(srcDir) > 1e-6 && Length(observed) > 1e-6) {
                        rot = AnimationImport::Unit(ufbx_quat_mul(DirectionRotation(observed, srcDir), rot));
                    }
                }
                const auto pos = (bone.semanticName == "Bip001_Pelvis") ? Add(Position(bone.bind), disp) : Position(world);
                world = Transform(pos, rot, {1, 1, 1});
            }
            posed[i] = world;
            if (bone.semanticName.empty()) continue;

            const auto local = Mul(Inverse(parent), world);
            const auto q = Rotation(local);
            const auto p = Position(local);
            samples[i].push_back({float(t),
                {float(q.x), float(q.y), float(q.z), float(q.w)},
                {float(p.x), float(p.y), float(p.z)}});
        }
    }

    auto tracks = Json::array();
    for (size_t i = 0; i < target.bones.size(); ++i) {
        if (samples[i].size() < 2) continue;
        const bool isPelvis = target.bones[i].semanticName == "Bip001_Pelvis";
        tracks.push_back({
            {"bone", target.bones[i].actualName},
            {"bone_path", target.bones[i].path},
            {"keys", EncodeSamples(samples[i], isPelvis)}
        });
    }

    Json out{
        {"format", "gfl2-animation"},
        {"version", 1},
        {"id", id},
        {"name", label},
        {"target_character", target.character},
        {"rotation_space", "absolute_local"},
        {"duration", float(duration)},
        {"tracks", std::move(tracks)}
    };
    GflAnim::Clip verify;
    if (!verify.Read(out)) throw std::runtime_error("生成的動畫 JSON 未通過格式驗證");
    return out;
}

std::vector<char> ReadBytes(const fs::path& path, uintmax_t limit) {
    const auto size = fs::file_size(path);
    if (!size || size > limit) throw std::runtime_error("檔案大小超出支援範圍");
    std::vector<char> data(static_cast<size_t>(size));
    std::ifstream in(path, std::ios::binary);
    if (!in.read(data.data(), std::streamsize(data.size()))) throw std::runtime_error("無法讀取輸入檔案");
    return data;
}

std::string Utf8(const fs::path& p) {
    auto s = p.u8string();
    return {s.begin(), s.end()};
}
}

int wmain(int argc, wchar_t** argv) {
    using namespace GflImport;
    try {
        fs::path sourcePath, refPath, outPath;
        std::string clipId = "clip_imported", clipName;
        int actorRole = 1;
        for (int i = 1; i + 1 < argc; i += 2) {
            std::wstring flag = argv[i];
            std::wstring val = argv[i + 1];
            if (flag == L"--source") sourcePath = val;
            else if (flag == L"--reference") refPath = val;
            else if (flag == L"--output") outPath = val;
            else if (flag == L"--id") clipId = Utf8(val);
            else if (flag == L"--name") clipName = Utf8(val);
            else if (flag == L"--actor") actorRole = (val == L"0") ? 0 : 1;
        }
        if (sourcePath.empty() || refPath.empty() || outPath.empty()) {
            throw std::runtime_error("用法: GFL2.AnimationImport.exe --source <vmd|fbx> --reference <skeleton.json> --output <out.json> [--id <id>] [--name <name>]");
        }
        if (clipName.empty()) clipName = Utf8(sourcePath.stem());

        Json refJson;
        {
            std::ifstream in(refPath, std::ios::binary);
            if (!in) throw std::runtime_error("找不到骨架參考檔");
            in >> refJson;
        }
        const auto target = ReadTarget(refJson);
        auto ext = sourcePath.extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

        Json result;
        if (ext == L".vmd") {
            const auto bytes = ReadBytes(sourcePath, 128ull * 1024 * 1024);
            VmdMotion motion(bytes);
            result = Retarget(motion, target, motion.Bind(), clipId, clipName);
        } else if (ext == L".fbx") {
            const auto bytes = ReadBytes(sourcePath, 512ull * 1024 * 1024);
            FbxMotion motion(bytes);
            result = Retarget(motion, target, motion.Bind(), clipId, clipName);
        } else {
            throw std::runtime_error("僅支援 .vmd 與 .fbx 動畫檔案");
        }

        result["actor"] = actorRole;
        fs::create_directories(outPath.parent_path());
        std::ofstream out(outPath, std::ios::binary);
        out << result.dump(2);
        if (!out) throw std::runtime_error("無法寫入輸出動畫檔");
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << std::endl;
        return 1;
    }
}
