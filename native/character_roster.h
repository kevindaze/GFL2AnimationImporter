#pragma once
#include "third_party/nlohmann/json.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace GflRoster {
using Json = nlohmann::json;

// Strip "(Clone)" and " [生成]" suffix so "GrozaSR01(Clone)" -> "GrozaSR01"
inline std::string CanonicalId(std::string raw) {
    if (auto p = raw.find(" [生成]"); p != std::string::npos) raw.erase(p);
    if (auto p = raw.find("(Clone)"); p != std::string::npos) raw.erase(p, 7);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.pop_back();
    return raw;
}

inline std::string Lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out += char(std::tolower(c));
    return out;
}

// Non-humanoid pets, props, or internal helper rigs that should never appear in character menus
inline bool IsNonCharacterModel(const std::string& rawName) {
    std::string low = Lower(CanonicalId(rawName));
    if (low.empty()) return true;
    for (const char* bad : {"puppy", "ryu_mmd", "ryu [", "dinergate", "visual_mesh",
                            "cameraanim", "btn_", "drone", "turret", "dummy", "prop_"}) {
        if (low.find(bad) != std::string::npos) return true;
    }
    return false;
}

// Complete playable Doll roster matched against GFL2 client internal model prefixes
inline const std::vector<std::pair<std::string, std::string>>& BuiltInCharacters() {
    static const std::vector<std::pair<std::string, std::string>> list{
        {"Leva", "萊婭 (Leva)"},
        {"Florence", "芙洛倫 (Florence)"},
        {"Groza", "閃電 (Groza)"},
        {"Charolic", "克羅麗科 (Charolic)"},
        {"Nemesis", "納美西絲 (Nemesis)"},
        {"Colphne", "寇爾芙 (Colphne)"},
        {"Vepley", "維普蕾 (Vepley)"},
        {"Suomi", "索米 (Suomi)"},
        {"Tololo", "托洛洛 (Tololo)"},
        {"Qiongjiu", "瓊玖 (Qiongjiu)"},
        {"Sabrina", "塞布麗娜 (Sabrina)"},
        {"Macqiato", "瑪綺朵 (Makiatto / Macqiato)"},
        {"Makiatto", "瑪綺朵 (Makiatto)"},
        {"Clukay", "可露凱 (Klukai / Clukay)"},
        {"Klukai", "可露凱 (Klukai)"},
        {"Peritya", "佩里緹亞 (Peritya)"},
        {"Mosinnagant", "莫辛納甘 (Mosin-Nagant)"},
        {"Sharkry", "夏克里 (Sharkry)"},
        {"Cheeta", "奇塔 (Cheeta)"},
        {"Ksenia", "科謝尼婭 (Ksenia)"},
        {"Nagant", "納甘 (Nagant)"},
        {"Lotta", "洛塔 (Lotta)"},
        {"Littara", "莉塔拉 (Littara)"},
        {"Ullrid", "烏爾麗德 (Ullrid)"},
        {"Papasha", "波波沙 (Papasha)"},
        {"Daiyan", "黛煙 (Daiyan)"},
        {"Centaureissi", "桑朵萊希 (Centaureissi)"},
        {"Dusevnyj", "杜莎妮 (Dushevnaya / Dusevnyj)"},
        {"ZhaoHui", "朝暉 (Zhaohui)"},
        {"Lenna", "萊娜 (Lenna)"},
        {"Lene", "萊涅 (Lene)"},
        {"Jiangyu", "絳雨 (Jiangyu)"},
        {"Biyoca", "比悠卡 (Belka / Biyoca)"},
        {"Andoris", "安朵絲 (Andoris)"},
        {"Mechty", "米什緹 (Mechty)"},
        {"Vector", "維克托 (Vector)"},
        {"YooHee", "幼熙 (Yoohee)"},
        {"Springfield", "春田 (Springfield)"},
        {"Qiuhua", "秋樺 (Qiuhua)"},
        {"Peri", "佩莉 (Peri)"},
        {"Faye", "緋 (Faye)"},
        {"Nikketa", "妮基塔 (Nikketa)"},
        {"Robella", "洛貝拉 (Robella)"},
        {"Voymastina", "沃伊瑪斯蒂娜 (Voymastina)"},
        {"Alva", "阿爾瓦 (Alva)"},
        {"Agent", "代理人 (Agent)"},
        {"Asteria", "阿斯特莉亞 (Asteria)"},
        {"Balthilde", "巴爾蒂爾德 (Balthilde)"},
        {"Basti", "巴斯蒂 (Basti)"},
        {"Cecilia", "塞西莉亞 (Cecilia)"},
        {"Cheyenne", "夏延 (Cheyenne)"},
        {"Eagletta", "伊格萊塔 (Eagletta)"},
        {"Faelynn", "菲琳 (Faelynn)"},
        {"Harpsy", "哈普西 (Harpsy)"},
        {"Helen", "海倫 (Helen)"},
        {"Koleda", "柯蕾達 (Koleda)"},
        {"Lewis", "劉易斯 (Lewis)"},
        {"Lind", "林德 (Lind)"},
        {"Liushih", "劉氏 (Liushih)"},
        {"Loreley", "羅蕾萊 (Loreley)"},
        {"Mityl", "米蒂爾 (Mityl)"},
        {"Phaetusa", "菲圖莎 (Phaetusa)"},
        {"Sakura", "櫻 (Sakura)"},
        {"Sextans", "六分儀 (Sextans)"},
        {"Soppo", "SOP-II (Soppo)"},
        {"Welrod", "威爾德 (Welrod)"},
        {"Mayling", "美玲 (Mayling)"}
    };
    return list;
}

inline std::string DisplayName(const std::string& modelId) {
    std::string id = CanonicalId(modelId);
    std::string low = Lower(id);
    for (const auto& [prefix, label] : BuiltInCharacters()) {
        if (low.starts_with(Lower(prefix))) {
            return label + " [" + id + "]";
        }
    }
    return id;
}

// Base character key for grouping skins: "LevaSSR0102" -> "Leva", "Mayling_dorm" -> "Mayling_dorm"
inline std::string BaseCharacterKey(const std::string& modelId) {
    std::string id = CanonicalId(modelId);
    std::string low = Lower(id);
    for (const auto& [prefix, _] : BuiltInCharacters()) {
        if (low.starts_with(Lower(prefix))) return prefix;
    }
    return id;
}

inline std::string BaseCharacterLabel(const std::string& baseKey) {
    std::string low = Lower(baseKey);
    for (const auto& [prefix, label] : BuiltInCharacters()) {
        if (Lower(prefix) == low) return label;
    }
    return baseKey;
}

// Human-readable skin label for a model variant:
// "LevaSSR01" -> "原始 (SSR01)", "LevaSSR0102" -> "時裝 02 (SSR0102)"
inline std::string SkinLabel(const std::string& modelId) {
    std::string id = CanonicalId(modelId);
    std::string base = BaseCharacterKey(id);
    if (Lower(id) == Lower(base)) return "原始";
    std::string suffix = id.substr(base.size());
    std::string lowSuf = Lower(suffix);
    if (lowSuf == "ssr01" || lowSuf == "sr01" || lowSuf == "r01") {
        return "原始 (" + suffix + ")";
    }
    // e.g. SSR0101 -> 時裝 01, SR0103 -> 時裝 03, SSR0101_Supercar -> 時裝 01_Supercar
    auto pos = lowSuf.find("01");
    if (pos != std::string::npos && pos + 2 < suffix.size()) {
        return "時裝 " + suffix.substr(pos + 2) + " (" + suffix + ")";
    }
    return suffix.empty() ? "原始" : suffix;
}

// GFL2 player character prefab path template
inline std::string CharacterPrefabPath(const std::string& modelId) {
    std::string id = CanonicalId(modelId);
    return "Assets/ConfigPrefab/Character/Player/" + id + "/" + id + ".prefab";
}

// Compute BitConverter.ToString(MD5(Encoding.Unicode.GetBytes(asciiOrUtf8Path)))
// Matches GFL2 catalog_main_*.bin hashed Addressables keys exactly!
inline std::string Md5Utf16DashHex(const std::string& asciiPath) {
    // Convert ASCII/UTF-8 path to UTF-16LE bytes (all Unity asset paths here are ASCII)
    std::vector<uint8_t> msg;
    msg.reserve(asciiPath.size() * 2 + 64);
    for (unsigned char c : asciiPath) {
        msg.push_back(c);
        msg.push_back(0);
    }
    uint64_t bitLen = static_cast<uint64_t>(msg.size()) * 8ULL;
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) msg.push_back(0x00);
    for (int i = 0; i < 8; ++i) msg.push_back(static_cast<uint8_t>((bitLen >> (8 * i)) & 0xFF));

    static constexpr uint32_t k[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
    };
    static constexpr uint32_t s[64] = {
        7,12,17,22, 7,12,17,22, 7,12,17,22, 7,12,17,22,
        5, 9,14,20, 5, 9,14,20, 5, 9,14,20, 5, 9,14,20,
        4,11,16,23, 4,11,16,23, 4,11,16,23, 4,11,16,23,
        6,10,15,21, 6,10,15,21, 6,10,15,21, 6,10,15,21
    };
    uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t M[16];
        for (int j = 0; j < 16; ++j) {
            M[j] = uint32_t(msg[off + j * 4]) |
                   (uint32_t(msg[off + j * 4 + 1]) << 8) |
                   (uint32_t(msg[off + j * 4 + 2]) << 16) |
                   (uint32_t(msg[off + j * 4 + 3]) << 24);
        }
        uint32_t A = a0, B = b0, C = c0, D = d0;
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t F = 0, g = 0;
            if (i < 16) { F = (B & C) | ((~B) & D); g = i; }
            else if (i < 32) { F = (D & B) | ((~D) & C); g = (5 * i + 1) % 16; }
            else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) % 16; }
            else { F = C ^ (B | (~D)); g = (7 * i) % 16; }
            uint32_t tmp = D;
            D = C;
            C = B;
            uint32_t x = A + F + k[i] + M[g];
            B = B + ((x << s[i]) | (x >> (32 - s[i])));
            A = tmp;
        }
        a0 += A; b0 += B; c0 += C; d0 += D;
    }
    uint8_t digest[16];
    uint32_t words[4]{a0, b0, c0, d0};
    for (int i = 0; i < 4; ++i) {
        digest[i * 4 + 0] = uint8_t(words[i] & 0xFF);
        digest[i * 4 + 1] = uint8_t((words[i] >> 8) & 0xFF);
        digest[i * 4 + 2] = uint8_t((words[i] >> 16) & 0xFF);
        digest[i * 4 + 3] = uint8_t((words[i] >> 24) & 0xFF);
    }
    char out[48]{};
    for (int i = 0; i < 16; ++i) {
        std::snprintf(out + i * 3, 4, i < 15 ? "%02X-" : "%02X", digest[i]);
    }
    return std::string(out);
}

struct Entry {
    std::string id;
    std::string label;
    bool loadedInMemory = false;
    bool enabled = true;
};

struct Whitelist {
    std::set<std::string> disabled;
    std::set<std::string> discoveredModels;
    std::map<std::string, std::string> skinBindings; // baseKey -> bound modelId (e.g. "Leva" -> "LevaSSR0102")
    std::map<std::string, std::map<std::string, int>> modularBindings; // modelId -> { slotKey -> activeVariant (0=hidden, 1..N=P1..PN) }

    bool Allows(const std::string& modelId) const {
        std::string id = CanonicalId(modelId);
        if (id.empty()) return false;
        if (disabled.contains(id)) return false;
        std::string bk = BaseCharacterKey(id);
        if (!bk.empty() && disabled.contains(bk)) return false;
        std::string low = Lower(id);
        for (const auto& d : disabled) {
            if (low.starts_with(Lower(d))) return false;
        }
        return true;
    }

    void Toggle(const std::string& id) {
        std::string c = BaseCharacterKey(id);
        if (c.empty()) c = CanonicalId(id);
        if (c.empty()) return;
        if (disabled.contains(c)) disabled.erase(c);
        else disabled.insert(c);
    }

    void BindSkin(const std::string& baseKeyOrModel, const std::string& modelId) {
        std::string bk = BaseCharacterKey(baseKeyOrModel);
        std::string mid = CanonicalId(modelId);
        if (!bk.empty() && !mid.empty()) skinBindings[bk] = mid;
    }

    void SetModularPart(const std::string& modelId, const std::string& slotKey, int variant) {
        std::string mid = CanonicalId(modelId);
        if (mid.empty() || slotKey.empty() || variant < 0) return;
        modularBindings[mid][slotKey] = variant;
    }

    void SetModularParts(const std::string& modelId, const std::map<std::string, int>& parts) {
        std::string mid = CanonicalId(modelId);
        if (mid.empty()) return;
        if (parts.empty()) modularBindings.erase(mid);
        else modularBindings[mid] = parts;
    }

    const std::map<std::string, int>* GetModularParts(const std::string& modelId) const {
        std::string mid = CanonicalId(modelId);
        auto it = modularBindings.find(mid);
        return (it != modularBindings.end() && !it->second.empty()) ? &it->second : nullptr;
    }

    // Given a base character key (e.g. "Leva") or modelId, return the bound skin if one is bound,
    // otherwise the shortest discovered model for that base character, otherwise the input itself.
    std::string ResolveBoundModel(const std::string& idOrBase) const {
        std::string c = CanonicalId(idOrBase);
        if (c.empty()) return {};
        std::string bk = BaseCharacterKey(c);
        // If caller explicitly passed a full skin modelId that exists in discoveredModels, honor it when different from baseKey
        if (Lower(c) != Lower(bk) && discoveredModels.contains(c)) return c;
        auto it = skinBindings.find(bk);
        if (it != skinBindings.end() && !it->second.empty()) return it->second;
        std::string best;
        for (const auto& m : discoveredModels) {
            if (BaseCharacterKey(m) == bk) {
                if (best.empty() || m.size() < best.size()) best = m;
            }
        }
        return best.empty() ? c : best;
    }

    void RegisterDiscovered(const std::string& modelId) {
        std::string c = CanonicalId(modelId);
        if (!c.empty() && !IsNonCharacterModel(c)) discoveredModels.insert(c);
    }

    std::vector<Entry> BuildRoster() const {
        std::vector<Entry> out;
        std::set<std::string> coveredPrefixes;

        for (const auto& id : discoveredModels) {
            Entry e;
            e.id = id;
            e.label = DisplayName(id);
            e.loadedInMemory = true;
            e.enabled = Allows(id);
            out.push_back(std::move(e));
            std::string low = Lower(id);
            for (const auto& [prefix, _] : BuiltInCharacters()) {
                if (low.starts_with(Lower(prefix))) coveredPrefixes.insert(prefix);
            }
        }

        for (const auto& [prefix, label] : BuiltInCharacters()) {
            if (coveredPrefixes.contains(prefix)) continue;
            Entry e;
            e.id = prefix;
            e.label = label;
            e.loadedInMemory = false;
            e.enabled = !disabled.contains(prefix);
            out.push_back(std::move(e));
        }
        return out;
    }

    Json Encode() const {
        return Json{
            {"schema", 3},
            {"disabled", disabled},
            {"skin_bindings", skinBindings},
            {"modular_bindings", modularBindings}
        };
    }

    bool Read(const Json& j) {
        try {
            if (j.is_array()) {
                disabled = j.get<std::set<std::string>>();
                return true;
            }
            if (j.is_object()) {
                if (j.contains("disabled") && j["disabled"].is_array()) {
                    disabled = j["disabled"].get<std::set<std::string>>();
                }
                if (j.contains("skin_bindings") && j["skin_bindings"].is_object()) {
                    skinBindings = j["skin_bindings"].get<std::map<std::string, std::string>>();
                }
                if (j.contains("modular_bindings") && j["modular_bindings"].is_object()) {
                    modularBindings.clear();
                    for (auto it = j["modular_bindings"].begin(); it != j["modular_bindings"].end(); ++it) {
                        if (!it.value().is_object()) continue;
                        std::map<std::string, int> parts;
                        for (auto pit = it.value().begin(); pit != it.value().end(); ++pit) {
                            if (pit.value().is_number_integer()) {
                                int v = pit.value().get<int>();
                                if (v >= 0) parts[pit.key()] = v;
                            }
                        }
                        if (!parts.empty()) modularBindings[CanonicalId(it.key())] = std::move(parts);
                    }
                }
                return true;
            }
            return false;
        } catch (...) {
            return false;
        }
    }
};

} // namespace GflRoster
