#pragma once
#include "pose_math.h"
#include "third_party/nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace GflAnim {
using Json = nlohmann::json;

struct Key {
    float time = 0.f;
    Quat rotation{0.f, 0.f, 0.f, 1.f};
    std::optional<Vec> position;
};

struct Track {
    std::string bone;
    std::string bonePath;
    std::vector<Key> keys;

    size_t Upper(float time) const {
        return size_t(std::upper_bound(keys.begin(), keys.end(), time,
            [](float t, const Key& k) { return t < k.time; }) - keys.begin());
    }

    Quat SampleRotation(float time) const {
        if (keys.empty()) return {};
        auto i = Upper(time);
        if (i == 0) return keys.front().rotation;
        if (i >= keys.size()) return keys.back().rotation;
        float dt = keys[i].time - keys[i - 1].time;
        float u = dt > 1e-6f ? (time - keys[i - 1].time) / dt : 0.f;
        return Blend(keys[i - 1].rotation, keys[i].rotation, u);
    }

    std::optional<Vec> SamplePosition(float time) const {
        if (keys.empty() || !keys.front().position) return std::nullopt;
        auto i = Upper(time);
        if (i == 0) return keys.front().position;
        if (i >= keys.size()) return keys.back().position;
        if (!keys[i - 1].position || !keys[i].position) return std::nullopt;
        float dt = keys[i].time - keys[i - 1].time;
        float u = dt > 1e-6f ? (time - keys[i - 1].time) / dt : 0.f;
        return Lerp(*keys[i - 1].position, *keys[i].position, u);
    }
};

struct Clip {
    std::string id;
    std::string name;
    std::string targetCharacter;
    int actor = 1; // 0 = master (Ryu), 1 = partner (Doll)
    bool absolute = true;
    float duration = 0.f;
    std::vector<Track> tracks;

    bool Read(const Json& j) {
        try {
            const auto format = j.at("format").get<std::string>();
            if (format != "gfl2-animation" && format != "endfield-interaction-animation") return false;
            Clip candidate;
            candidate.id = j.at("id").get<std::string>();
            candidate.name = j.at("name").get<std::string>();
            candidate.duration = j.at("duration").get<float>();
            candidate.targetCharacter = j.value("target_character", std::string{});
            candidate.actor = j.value("actor", 1);
            candidate.absolute = j.value("rotation_space", std::string("absolute_local")) == "absolute_local";
            if (candidate.id.empty() || candidate.id.size() > 120 || candidate.name.empty() || candidate.name.size() > 200 ||
                !std::isfinite(candidate.duration) || candidate.duration < 0.05f) return false;

            const Json* trackArray = nullptr;
            if (j.contains("tracks") && j.at("tracks").is_array()) {
                trackArray = &j.at("tracks");
            } else if (j.contains("actors") && j.at("actors").is_array() && !j.at("actors").empty()) {
                trackArray = &j.at("actors")[0].at("tracks");
            }
            if (!trackArray || trackArray->empty() || trackArray->size() > 256) return false;

            std::set<std::string> seen;
            for (const auto& src : *trackArray) {
                Track track;
                track.bone = src.at("bone").get<std::string>();
                track.bonePath = src.value("bone_path", std::string{});
                if (track.bone.empty() || track.bone.size() > 160 || !seen.insert(track.bone).second) continue;
                const auto& keys = src.at("keys");
                if (!keys.is_array() || keys.size() < 2) continue;
                float prev = -1.f;
                for (const auto& k : keys) {
                    Key key;
                    key.time = k.at("time").get<float>();
                    const auto& rot = k.at("rotation");
                    if (!std::isfinite(key.time) || key.time < 0.f || key.time > candidate.duration + 0.01f ||
                        key.time <= prev || !rot.is_array() || rot.size() != 4) return false;
                    key.rotation = Unit({rot[0].get<float>(), rot[1].get<float>(), rot[2].get<float>(), rot[3].get<float>()});
                    if (!Valid(key.rotation)) return false;
                    if (k.contains("position")) {
                        const auto& p = k.at("position");
                        if (!p.is_array() || p.size() != 3) return false;
                        key.position = Vec{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()};
                        if (!Finite(*key.position)) return false;
                    }
                    prev = key.time;
                    track.keys.push_back(key);
                }
                if (track.keys.size() >= 2) candidate.tracks.push_back(std::move(track));
            }
            if (candidate.tracks.empty()) return false;
            *this = std::move(candidate);
            return true;
        } catch (...) {
            return false;
        }
    }

    Json Encode() const {
        auto trackJson = Json::array();
        for (const auto& track : tracks) {
            auto keyJson = Json::array();
            for (const auto& k : track.keys) {
                Json entry{{"time", k.time}, {"rotation", {k.rotation.x, k.rotation.y, k.rotation.z, k.rotation.w}}};
                if (k.position) entry["position"] = {k.position->x, k.position->y, k.position->z};
                keyJson.push_back(std::move(entry));
            }
            Json t{{"bone", track.bone}, {"keys", std::move(keyJson)}};
            if (!track.bonePath.empty()) t["bone_path"] = track.bonePath;
            trackJson.push_back(std::move(t));
        }
        return Json{
            {"format", "gfl2-animation"},
            {"version", 1},
            {"id", id},
            {"name", name},
            {"actor", actor},
            {"target_character", targetCharacter},
            {"rotation_space", absolute ? "absolute_local" : "additive_local"},
            {"duration", duration},
            {"tracks", std::move(trackJson)}
        };
    }
};

inline Json Slice(const Clip& clip, float start, float end, const std::string& id, const std::string& name) {
    if (!std::isfinite(start) || !std::isfinite(end) || start < 0.f || end > clip.duration + 1e-4f || end - start < 0.2f)
        throw std::runtime_error("片段至少 0.2 秒，且必須在動畫範圍內");
    end = std::min(end, clip.duration);
    Clip out;
    out.id = id;
    out.name = name;
    out.actor = clip.actor;
    out.targetCharacter = clip.targetCharacter;
    out.absolute = clip.absolute;
    out.duration = end - start;
    for (const auto& track : clip.tracks) {
        Track nt;
        nt.bone = track.bone;
        nt.bonePath = track.bonePath;
        auto add = [&](float t) {
            Key k;
            k.time = std::max(0.f, t - start);
            k.rotation = track.SampleRotation(t);
            k.position = track.SamplePosition(t);
            nt.keys.push_back(k);
        };
        add(start);
        for (const auto& k : track.keys) {
            if (k.time > start + 1e-4f && k.time < end - 1e-4f) add(k.time);
        }
        add(end);
        out.tracks.push_back(std::move(nt));
    }
    return out.Encode();
}
}
