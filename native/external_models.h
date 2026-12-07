#pragma once
#include "third_party/nlohmann/json.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace GflExternalModels {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr const char* BridgeFileName = "GAI.ExternalControls.ini";
inline constexpr const char* BridgeMarker = "; GAI EXTERNAL CONTROLS v1";

inline std::string Utf8(const fs::path& p) {
    auto s = p.u8string();
    return {s.begin(), s.end()};
}

inline std::string Trim(std::string s) {
    auto a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

inline std::string Lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

struct Control {
    std::string name;
    std::string binding;
    std::string iniSpace;
    float low = 0.f;
    float high = 1.f;
    float value = 0.f;
    bool integer = false;
    bool dirty = false;
};

struct ModEntry {
    fs::path folder;
    std::string folderName;
    std::string displayName;
    std::string character;
    bool enabled = true;
    bool requiresGpuSkinning = false;
    int iniCount = 0;
    std::vector<Control> controls;
};

struct ScanResult {
    fs::path modsDir;
    std::vector<ModEntry> mods;
    std::vector<std::string> errors;
    bool bridgePresent = false;
};

inline void ParseIniControls(const fs::path& iniFile, const fs::path& modsRoot, std::vector<Control>& out) {
    std::error_code ec;
    if (fs::file_size(iniFile, ec) > 8ull * 1024 * 1024) return;
    std::ifstream in(iniFile, std::ios::binary);
    if (!in) return;
    std::string content((std::istreambuf_iterator<char>(in)), {});
    std::istringstream stream(content);

    std::string line, comment, space;
    std::map<std::string, std::set<float>> numbers;
    std::set<std::string> continuous;
    std::vector<Control> local;

    static const std::regex declRe(R"(^global\s+persist\s+(\$[A-Za-z_][A-Za-z_0-9]*)\s*=\s*([-+0-9.eE]+)\s*$)", std::regex::icase);
    static const std::regex numUseRe(R"((\$[A-Za-z_][A-Za-z_0-9]*)\s*(?:==|>=|<=|>|<|=)\s*([-+0-9.eE]+))");
    static const std::regex assignMathRe(R"(^\s*(\$[A-Za-z_][A-Za-z_0-9]*)\s*=)");

    while (std::getline(stream, line)) {
        line = Trim(line);
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        if (Lower(line).starts_with("namespace")) {
            auto eq = line.find('=');
            if (eq != std::string::npos) space = Trim(line.substr(eq + 1));
            continue;
        }
        if (line.starts_with("[")) { comment.clear(); continue; }
        if (line.starts_with(";")) { comment = Trim(line.substr(1)); continue; }
        if (line.find('+') != std::string::npos || line.find('*') != std::string::npos || line.find('/') != std::string::npos) {
            std::smatch m;
            if (std::regex_search(line, m, assignMathRe)) continuous.insert(m[1]);
        }
        auto semi = line.find(';');
        if (semi != std::string::npos) line = Trim(line.substr(0, semi));

        std::smatch m;
        if (std::regex_match(line, m, declRe)) {
            try {
                float val = std::stof(m[2]);
                if (!std::isfinite(val)) continue;
                std::string binding = m[1];
                std::string low = Lower(binding);
                if (low.find("version") != std::string::npos || low.find("first_run") != std::string::npos) continue;
                Control c;
                c.binding = binding;
                c.name = comment.empty() ? binding : comment;
                c.value = val;
                local.push_back(std::move(c));
                numbers[binding].insert(val);
            } catch (...) {}
        }
        for (auto it = std::sregex_iterator(line.begin(), line.end(), numUseRe); it != std::sregex_iterator(); ++it) {
            try {
                float val = std::stof((*it)[2]);
                if (std::isfinite(val)) numbers[(*it)[1]].insert(val);
            } catch (...) {}
        }
    }

    if (space.empty()) {
        auto rel = iniFile.lexically_relative(modsRoot);
        if (!rel.empty() && *rel.begin() != "..") {
            space = Utf8(rel);
            std::replace(space.begin(), space.end(), '/', '\\');
        }
    }

    for (auto& c : local) {
        c.iniSpace = space;
        auto& nums = numbers[c.binding];
        if (!nums.empty()) {
            c.low = *nums.begin();
            c.high = *nums.rbegin();
        }
        if (c.low == c.high) {
            c.low = std::min(0.f, c.value);
            c.high = std::max(1.f, c.value);
        }
        c.integer = !continuous.contains(c.binding) &&
                    std::all_of(nums.begin(), nums.end(), [](float v) { return std::floor(v) == v; });
        out.push_back(std::move(c));
    }
}

inline ScanResult ScanModsFolder(const fs::path& modsDir) {
    ScanResult res;
    res.modsDir = modsDir;
    std::error_code ec;
    fs::create_directories(modsDir, ec);
    res.bridgePresent = fs::is_regular_file(modsDir / BridgeFileName, ec);

    std::vector<fs::path> folders;
    for (auto it = fs::directory_iterator(modsDir, fs::directory_options::skip_permission_denied, ec);
         it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_directory()) folders.push_back(it->path());
    }
    std::sort(folders.begin(), folders.end());

    for (const auto& folder : folders) {
        ModEntry mod;
        mod.folder = folder;
        mod.folderName = Utf8(folder.filename());
        std::string lowName = Lower(mod.folderName);
        if (lowName.starts_with("disabled_")) {
            mod.enabled = false;
            mod.displayName = mod.folderName.substr(9);
        } else if (lowName.starts_with("disabled")) {
            mod.enabled = false;
            mod.displayName = mod.folderName.substr(8);
        } else {
            mod.enabled = true;
            mod.displayName = mod.folderName;
        }

        // Optional DollMI gf2mod.json metadata
        auto metaPath = folder / L"gf2mod.json";
        if (fs::is_regular_file(metaPath, ec)) {
            try {
                std::ifstream in(metaPath, std::ios::binary);
                Json j;
                in >> j;
                if (j.contains("name") && j["name"].is_string() && !j["name"].get<std::string>().empty())
                    mod.displayName = j["name"].get<std::string>();
                mod.character = j.value("character", std::string{});
                mod.requiresGpuSkinning = j.value("requires_gpu_skinning", false);
            } catch (...) {}
        }

        for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            if (it.depth() > 6 || !it->is_regular_file()) continue;
            if (Lower(Utf8(it->path().extension())) == ".ini") {
                ++mod.iniCount;
                if (mod.enabled) ParseIniControls(it->path(), modsDir, mod.controls);
            }
        }
        if (mod.iniCount > 0) res.mods.push_back(std::move(mod));
    }
    return res;
}

inline bool ToggleModEnabled(ModEntry& mod, std::string& errorOut) {
    try {
        auto parent = mod.folder.parent_path();
        std::wstring fname = mod.folder.filename().wstring();
        std::wstring newName;
        if (mod.enabled) {
            newName = L"DISABLED_" + fname;
        } else {
            std::string low = Lower(mod.folderName);
            if (low.starts_with("disabled_")) newName = fname.substr(9);
            else if (low.starts_with("disabled")) newName = fname.substr(8);
            else newName = fname;
        }
        fs::path dest = parent / newName;
        if (fs::exists(dest)) {
            errorOut = "目標資料夾名稱已存在";
            return false;
        }
        fs::rename(mod.folder, dest);
        mod.folder = dest;
        mod.folderName = Utf8(dest.filename());
        mod.enabled = !mod.enabled;
        return true;
    } catch (const std::exception& ex) {
        errorOut = ex.what();
        return false;
    }
}

inline bool WriteControlBridge(const ScanResult& scan, std::string& errorOut) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << BridgeMarker << "\n; Generated by GFL2 Animation Importer. Press F10 in-game to apply.\n\n[Present]\n";
    int count = 0;
    for (const auto& mod : scan.mods) {
        if (!mod.enabled) continue;
        for (const auto& c : mod.controls) {
            if (!c.dirty || c.iniSpace.empty() || c.binding.size() < 2) continue;
            float v = (c.value == 0.0f) ? 0.0f : c.value; // avoid "-0"
            out << "post $\\" << c.iniSpace << "\\" << c.binding.substr(1) << " = " << std::setprecision(7) << v << "\n";
            ++count;
        }
    }
    if (!count) {
        errorOut = "尚未修改任何外型參數";
        return false;
    }
    try {
        std::ofstream f(scan.modsDir / BridgeFileName, std::ios::binary);
        f << out.str();
        return bool(f);
    } catch (const std::exception& ex) {
        errorOut = ex.what();
        return false;
    }
}

inline void RemoveControlBridge(const fs::path& modsDir) {
    std::error_code ec;
    fs::remove(modsDir / BridgeFileName, ec);
}

} // namespace GflExternalModels
