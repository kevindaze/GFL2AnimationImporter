#pragma once
#include "bone_settings.h"
#include "penis_attachment.h"
#include <array>
#include <map>
#include <string>
#include <vector>

namespace GflPresets {
using Json = nlohmann::json;

struct Calibration {
    std::string target;
    std::string animation;
    std::string masterAnimation;
    bool loop = true;
    bool masterLoop = true;
    float speed = 1.0f;
    float rangeStart = 0.0f;
    float rangeEnd = 0.0f;
    bool rangeLoop = false;
    GflBones::Settings bones;
    GflBones::Settings masterBones;
    GflAttach::Target attachmentTarget = GflAttach::Target::Off;
    GflAttach::Offsets attachmentOffsets{};

    Json Encode() const {
        Json attOff = Json::object();
        for (size_t i = 0; i < GflAttach::TargetCount; ++i) {
            attOff[std::string(GflAttach::TargetKeys[i + 1])] = attachmentOffsets[i];
        }
        return Json{
            {"target", target},
            {"animation", animation},
            {"master_animation", masterAnimation},
            {"loop", loop},
            {"master_loop", masterLoop},
            {"speed", speed},
            {"range_start", rangeStart},
            {"range_end", rangeEnd},
            {"range_loop", rangeLoop},
            {"bones", bones.Encode()},
            {"master_bones", masterBones.Encode()},
            {"attachment_target", std::string(GflAttach::TargetKey(attachmentTarget))},
            {"attachment_offsets_cm", attOff}
        };
    }

    bool Read(const Json& j) {
        try {
            Calibration c;
            c.target = j.value("target", std::string{});
            c.animation = j.at("animation").get<std::string>();
            c.masterAnimation = j.value("master_animation", std::string{});
            c.loop = j.value("loop", true);
            c.masterLoop = j.value("master_loop", true);
            c.speed = std::clamp(j.value("speed", 1.0f), 0.1f, 3.0f);
            c.rangeStart = std::max(0.0f, j.value("range_start", 0.0f));
            c.rangeEnd = std::max(0.0f, j.value("range_end", 0.0f));
            c.rangeLoop = j.value("range_loop", false);
            if (j.contains("bones") && !c.bones.Read(j.at("bones"))) return false;
            if (j.contains("master_bones") && !c.masterBones.Read(j.at("master_bones"))) return false;
            if (j.contains("attachment_target") && j.at("attachment_target").is_string()) {
                c.attachmentTarget = GflAttach::ParseTarget(j.at("attachment_target").get<std::string>());
            }
            if (j.contains("attachment_offsets_cm") && j.at("attachment_offsets_cm").is_object()) {
                const auto& off = j.at("attachment_offsets_cm");
                for (size_t i = 0; i < GflAttach::TargetCount; ++i) {
                    const std::string k(GflAttach::TargetKeys[i + 1]);
                    if (off.contains(k) && off.at(k).is_array() && off.at(k).size() == 3) {
                        c.attachmentOffsets[i] = GflAttach::ClampOffset(off.at(k).get<GflAttach::Offset>());
                    }
                }
            }
            *this = std::move(c);
            return true;
        } catch (...) {
            return false;
        }
    }
};

struct Pair {
    std::string id;
    std::string name;
    std::string original;
    Calibration base;
    std::map<std::string, Calibration> variants;
};

struct Slot {
    bool enabled = false;
    std::string pairId;
};

struct Library {
    std::vector<Pair> pairs;
    std::array<Slot, 9> slots{};
    bool allowReuse = true;
    unsigned nextId = 1;

    Pair* Find(const std::string& id) {
        for (auto& p : pairs) if (p.id == id) return &p;
        return nullptr;
    }

    const Pair* Find(const std::string& id) const {
        for (const auto& p : pairs) if (p.id == id) return &p;
        return nullptr;
    }

    bool HasRole(const std::string& id, const std::string& role) const {
        auto p = Find(id);
        return p && p->variants.contains(role);
    }

    std::string Create(Calibration cal, const std::string& name) {
        Pair p;
        do { p.id = "pair_" + std::to_string(nextId++); } while (Find(p.id));
        p.name = name.empty() ? cal.animation : name;
        p.original = cal.target;
        p.base = cal;
        p.variants[cal.target] = std::move(cal);
        pairs.push_back(std::move(p));
        return pairs.back().id;
    }

    bool Rename(const std::string& id, std::string name) {
        auto p = Find(id);
        auto first = name.find_first_not_of(" \t\r\n");
        if (!p || first == std::string::npos) return false;
        name = name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1);
        if (name.size() > 200) return false;
        p->name = std::move(name);
        return true;
    }

    bool Delete(const std::string& id) {
        auto it = std::remove_if(pairs.begin(), pairs.end(), [&](const Pair& p) { return p.id == id; });
        if (it == pairs.end()) return false;
        pairs.erase(it, pairs.end());
        for (auto& slot : slots) {
            if (slot.pairId == id) { slot.pairId.clear(); slot.enabled = false; }
        }
        return true;
    }

    bool UpsertRole(const std::string& id, Calibration cal) {
        auto p = Find(id);
        if (!p) return false;
        if (cal.target == p->original) p->base = cal;
        p->variants[cal.target] = std::move(cal);
        return true;
    }

    bool Resolve(const std::string& id, const std::string& currentRole, Calibration& out) const {
        auto p = Find(id);
        if (!p) return false;
        auto it = p->variants.find(currentRole);
        if (it != p->variants.end()) {
            out = it->second;
            return true;
        }
        if (!allowReuse && !currentRole.empty() && currentRole != p->original) return false;
        out = p->base;
        if (!currentRole.empty()) out.target = currentRole;
        return true;
    }

    Json Encode() const {
        auto pairList = Json::array();
        for (const auto& p : pairs) {
            auto vars = Json::object();
            for (const auto& [role, cal] : p.variants) vars[role] = cal.Encode();
            pairList.push_back({
                {"id", p.id},
                {"name", p.name},
                {"original", p.original},
                {"base", p.base.Encode()},
                {"variants", std::move(vars)}
            });
        }
        auto slotList = Json::array();
        for (const auto& s : slots) slotList.push_back({{"enabled", s.enabled}, {"pair_id", s.pairId}});
        return Json{
            {"schema", 1},
            {"allow_reuse", allowReuse},
            {"next_id", nextId},
            {"pairs", std::move(pairList)},
            {"slots", std::move(slotList)}
        };
    }

    bool Read(const Json& j) {
        try {
            if (j.at("schema") != 1) return false;
            Library next;
            next.allowReuse = j.value("allow_reuse", true);
            next.nextId = j.value("next_id", 1u);
            for (const auto& item : j.at("pairs")) {
                Pair p;
                p.id = item.at("id").get<std::string>();
                p.name = item.at("name").get<std::string>();
                p.original = item.value("original", std::string{});
                if (!p.base.Read(item.at("base"))) return false;
                if (item.contains("variants") && item.at("variants").is_object()) {
                    for (const auto& [role, data] : item.at("variants").items()) {
                        Calibration cal;
                        if (cal.Read(data)) p.variants[role] = std::move(cal);
                    }
                }
                if (!p.variants.contains(p.original)) p.variants[p.original] = p.base;
                next.pairs.push_back(std::move(p));
            }
            if (j.contains("slots") && j.at("slots").is_array()) {
                for (size_t i = 0; i < std::min<size_t>(9, j.at("slots").size()); ++i) {
                    next.slots[i].enabled = j.at("slots")[i].value("enabled", false);
                    next.slots[i].pairId = j.at("slots")[i].value("pair_id", std::string{});
                    if (!next.Find(next.slots[i].pairId)) {
                        next.slots[i].enabled = false;
                        next.slots[i].pairId.clear();
                    }
                }
            }
            *this = std::move(next);
            return true;
        } catch (...) {
            return false;
        }
    }
};
}
