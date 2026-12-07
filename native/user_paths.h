#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GflUserPaths {

/// Returns %LOCALAPPDATA%\AnimationImporter\GFL2 (falling back to appHome\data if unavailable).
inline std::filesystem::path UserDataDir(const std::filesystem::path& appHome) {
    DWORD needed = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (needed > 1) {
        std::wstring buf(needed, L'\0');
        DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA", buf.data(), needed);
        if (copied > 0 && copied < needed) {
            buf.resize(copied);
            return std::filesystem::path(buf) / L"AnimationImporter" / L"GFL2";
        }
    }
    return appHome / L"data";
}

inline std::filesystem::path ClipsDir(const std::filesystem::path& appHome) {
    return UserDataDir(appHome) / L"clips";
}

inline std::filesystem::path PresetsFile(const std::filesystem::path& appHome) {
    return UserDataDir(appHome) / L"presets.json";
}

inline std::filesystem::path WhitelistFile(const std::filesystem::path& appHome) {
    return UserDataDir(appHome) / L"whitelist.json";
}

inline std::filesystem::path LauncherPathFile(const std::filesystem::path& appHome) {
    return UserDataDir(appHome) / L"launcher_path.txt";
}

inline std::filesystem::path BackupsDir(const std::filesystem::path& appHome) {
    return UserDataDir(appHome) / L"backups";
}

inline std::filesystem::path UiLangFile(const std::filesystem::path& appHome) {
    return UserDataDir(appHome) / L"ui_lang.txt";
}

/// Loads saved UI language index (0=zh-TW, 1=English, 2=Japanese). Defaults to 0.
inline int LoadUiLang(const std::filesystem::path& appHome) {
    std::ifstream in(UiLangFile(appHome), std::ios::binary);
    if (!in) return 0;
    std::string tok;
    if (!(in >> tok)) return 0;
    if (tok == "en" || tok == "1") return 1;
    if (tok == "ja" || tok == "jp" || tok == "2") return 2;
    return 0;
}

inline void SaveUiLang(const std::filesystem::path& appHome, int lang) {
    std::error_code ec;
    auto path = UiLangFile(appHome);
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << (lang == 1 ? "en" : lang == 2 ? "ja" : "zh");
}

struct LegacyMigrationItem {
    std::filesystem::path src;
    std::filesystem::path dst;
};

struct MigrationResult {
    int moved = 0;
    int replacedWithBackup = 0;
    int failed = 0;
};

/// Finds legacy personal settings, presets, imported clips, and backups stored in the app root folder.
inline std::vector<LegacyMigrationItem> FindLegacyUserData(const std::filesystem::path& appHome) {
    std::vector<LegacyMigrationItem> items;
    if (appHome.empty()) return items;
    const auto targetData = UserDataDir(appHome);
    const auto legacyData = appHome / L"data";
    if (legacyData == targetData) return items;

    std::error_code ec;
    auto checkFile = [&](const std::filesystem::path& src, const std::filesystem::path& dst) {
        if (std::filesystem::is_regular_file(src, ec)) items.push_back({src, dst});
    };

    checkFile(appHome / L"launcher_path.txt", LauncherPathFile(appHome));
    checkFile(legacyData / L"presets.json", PresetsFile(appHome));
    checkFile(legacyData / L"whitelist.json", WhitelistFile(appHome));
    checkFile(legacyData / L"skeleton_ref.json", targetData / L"skeleton_ref.json");
    checkFile(legacyData / L"skeleton_ref_master.json", targetData / L"skeleton_ref_master.json");

    const auto legacyClips = legacyData / L"clips";
    if (std::filesystem::is_directory(legacyClips, ec)) {
        for (const auto& ent : std::filesystem::directory_iterator(legacyClips, ec)) {
            if (!ent.is_regular_file(ec) || ent.path().extension() != L".json") continue;
            items.push_back({ent.path(), ClipsDir(appHome) / ent.path().filename()});
        }
    }

    for (const auto& legacyBackupDir : {legacyData / L"backups", appHome / L"backups"}) {
        if (!std::filesystem::is_directory(legacyBackupDir, ec)) continue;
        for (const auto& ent : std::filesystem::directory_iterator(legacyBackupDir, ec)) {
            if (!ent.is_regular_file(ec)) continue;
            items.push_back({ent.path(), BackupsDir(appHome) / ent.path().filename()});
        }
    }
    return items;
}

/// Moves detected legacy user files into %LOCALAPPDATA%\AnimationImporter\GFL2 and removes empty legacy folders.
inline MigrationResult MoveLegacyUserData(const std::filesystem::path& appHome) {
    MigrationResult res;
    auto items = FindLegacyUserData(appHome);
    if (items.empty()) return res;

    std::error_code ec;
    std::filesystem::create_directories(UserDataDir(appHome), ec);
    std::filesystem::create_directories(ClipsDir(appHome), ec);
    std::filesystem::create_directories(BackupsDir(appHome), ec);

    for (const auto& item : items) {
        if (!item.dst.parent_path().empty()) {
            std::filesystem::create_directories(item.dst.parent_path(), ec);
        }
        bool dstExists = std::filesystem::exists(item.dst, ec);
        if (!dstExists) {
            if (std::filesystem::copy_file(item.src, item.dst, std::filesystem::copy_options::none, ec)) {
                std::filesystem::remove(item.src, ec);
                ++res.moved;
            } else {
                ++res.failed;
            }
        } else {
            // Destination already exists: keep newer at dst, archive the older copy under backups\legacy_replaced
            auto srcTime = std::filesystem::last_write_time(item.src, ec);
            auto dstTime = std::filesystem::last_write_time(item.dst, ec);
            auto replacedDir = BackupsDir(appHome) / L"legacy_replaced";
            std::filesystem::create_directories(replacedDir, ec);
            if (!ec && srcTime > dstTime) {
                std::filesystem::copy_file(item.dst, replacedDir / item.dst.filename(),
                                           std::filesystem::copy_options::overwrite_existing, ec);
                if (std::filesystem::copy_file(item.src, item.dst, std::filesystem::copy_options::overwrite_existing, ec)) {
                    std::filesystem::remove(item.src, ec);
                    ++res.moved;
                } else {
                    ++res.failed;
                }
            } else {
                if (std::filesystem::copy_file(item.src, replacedDir / item.src.filename(),
                                               std::filesystem::copy_options::overwrite_existing, ec)) {
                    std::filesystem::remove(item.src, ec);
                    ++res.replacedWithBackup;
                } else {
                    ++res.failed;
                }
            }
        }
    }

    // Remove legacy subdirectories only if they are now completely empty
    for (const auto& dir : {appHome / L"data" / L"clips", appHome / L"data" / L"backups",
                            appHome / L"data", appHome / L"backups"}) {
        if (std::filesystem::is_directory(dir, ec) && std::filesystem::is_empty(dir, ec)) {
            std::filesystem::remove(dir, ec);
        }
    }
    return res;
}

} // namespace GflUserPaths
