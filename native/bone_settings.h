#pragma once
#include "third_party/nlohmann/json.hpp"
#include <array>
#include <map>
#include <string>
#include <cmath>
#include <algorithm>
#include <cctype>

namespace GflBones {
using Json = nlohmann::json;
using Values = std::array<float, 9>; // pos XYZ (cm), rot XYZ (deg), scale XYZ

inline Values Defaults() { return {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f}; }

inline bool ValidKey(const std::string& key) {
    return !key.empty() && key.size() <= 2048 && key.find_first_of("\r\n") == std::string::npos;
}

inline bool Valid(const Values& v, bool isRoot = false) {
    for (int i = 0; i < 9; ++i) {
        const float lo = i < 3 ? (isRoot ? -300.f : -100.f) : i < 6 ? -180.f : 0.1f;
        const float hi = i < 3 ? (isRoot ? 300.f : 100.f) : i < 6 ? 180.f : 3.0f;
        if (!std::isfinite(v[i]) || v[i] < lo || v[i] > hi) return false;
    }
    return true;
}

struct Settings {
    std::map<std::string, Values> offsets;

    Values Get(const std::string& key) const {
        auto it = offsets.find(key);
        return it == offsets.end() ? Defaults() : it->second;
    }

    bool Set(const std::string& key, Values v) {
        if (!ValidKey(key) || !Valid(v, key == "@root")) return false;
        if (v == Defaults()) {
            offsets.erase(key);
        } else {
            if (!offsets.contains(key) && offsets.size() >= 1200) return false;
            offsets[key] = v;
        }
        return true;
    }

    Json Encode() const { return Json(offsets); }

    bool Read(const Json& j) {
        try {
            if (!j.is_object() || j.size() > 1200) return false;
            Settings next;
            for (auto it = j.begin(); it != j.end(); ++it) {
                if (!next.Set(it.key(), it.value().get<Values>())) return false;
            }
            *this = std::move(next);
            return true;
        } catch (...) {
            return false;
        }
    }

    void Reset() { offsets.clear(); }
};

inline std::string Lower(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) out += char(std::tolower(c));
    return out;
}

inline std::string Group(const std::string& name) {
    if (name == "@root") return "人物根節點";
    const auto low = Lower(name);
    if (low.find("finger") != std::string::npos || low.find("thumb") != std::string::npos ||
        low.find("index") != std::string::npos || low.find("middle") != std::string::npos ||
        low.find("ring") != std::string::npos || low.find("pinky") != std::string::npos ||
        name.find("指") != std::string::npos)
        return "手指";
    if (low.find("shoulder") != std::string::npos || low.find("scapula") != std::string::npos ||
        low.find("clavicle") != std::string::npos || low.find("elbow") != std::string::npos ||
        low.find("wrist") != std::string::npos || low.find("arm") != std::string::npos ||
        low.find("hand") != std::string::npos ||
        name.find("肩") != std::string::npos || name.find("腕") != std::string::npos ||
        name.find("ひじ") != std::string::npos || name.find("手首") != std::string::npos ||
        name.find("手捩") != std::string::npos)
        return "手臂／手腕";
    if (low.find("head") != std::string::npos || low.find("neck") != std::string::npos ||
        low.find("face") != std::string::npos || low.find("eye") != std::string::npos ||
        low.find("jaw") != std::string::npos ||
        name.find("頭") != std::string::npos || name.find("首") != std::string::npos ||
        name.find("目") != std::string::npos || name.find("顔") != std::string::npos)
        return "頭／頸／臉";
    if (low.find("spine") != std::string::npos || low.find("chest") != std::string::npos ||
        low.find("pelvis") != std::string::npos || low == "root_m" || low == "root" ||
        low == "root2" || low == "bip001" ||
        name.find("センター") != std::string::npos || name.find("グルーブ") != std::string::npos ||
        name.find("上半身") != std::string::npos || name.find("下半身") != std::string::npos ||
        name.find("腰") != std::string::npos || name.find("全ての親") != std::string::npos)
        return "腰／脊椎／骨架根";
    if (low.find("hip") != std::string::npos || low.find("thigh") != std::string::npos ||
        low.find("knee") != std::string::npos || low.find("calf") != std::string::npos ||
        low.find("ankle") != std::string::npos || low.find("foot") != std::string::npos ||
        low.find("toe") != std::string::npos ||
        name.find("足") != std::string::npos || name.find("ひざ") != std::string::npos ||
        name.find("つま先") != std::string::npos)
        return "腿／腳";
    if (low.find("hair") != std::string::npos || low.find("cloth") != std::string::npos ||
        low.find("piaodai") != std::string::npos || low.find("weapon") != std::string::npos)
        return "頭髮／服裝／配件";
    return "其他骨架";
}

inline int GroupOrder(const std::string& group) {
    if (group == "人物根節點") return 0;
    if (group == "腰／脊椎／骨架根") return 1;
    if (group == "頭／頸／臉") return 2;
    if (group == "手臂／手腕") return 3;
    if (group == "手指") return 4;
    if (group == "腿／腳") return 5;
    if (group == "頭髮／服裝／配件") return 6;
    return 7;
}
}
