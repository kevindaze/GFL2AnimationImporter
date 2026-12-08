#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "il2cpp_exports.h"
#include "user_paths.h"

#ifndef GFL2_VERSION_W
#define GFL2_VERSION_W L"0.0.3"
#endif

namespace fs = std::filesystem;

namespace {

constexpr const char* SupportedSunbornHash = "CB823D7E372BA2741B2732C3E865C076EEF43B0BEC63474BC150862E8D00C7E9";
constexpr const char* SupportedHaoplayHash = "D0A17CF397E18EF4FBFD190A8D2DA999C9E7945DEB5ED82066D81F4D60B052F8";

constexpr COLORREF kBgColor = RGB(15, 21, 29);
constexpr COLORREF kSidebarColor = RGB(22, 30, 40);
constexpr COLORREF kPanelColor = RGB(19, 27, 37);
constexpr COLORREF kBtnColor = RGB(32, 43, 58);
constexpr COLORREF kNavColor = RGB(43, 55, 70);
constexpr COLORREF kFgColor = RGB(234, 240, 246);
constexpr COLORREF kMutedColor = RGB(158, 178, 196);
constexpr COLORREF kAccentColor = RGB(249, 174, 108);
constexpr COLORREF kBorderColor = RGB(52, 66, 84);
constexpr COLORREF kErrColor = RGB(240, 115, 115);

enum ControlId {
    ID_PATH = 101,
    ID_BROWSE = 102,
    ID_LAUNCH = 103,
    ID_ATTACH = 104,
    ID_OPEN_DATA = 105,
    ID_OPEN_LOG = 106,
    ID_OPEN_CLIPS = 107,
    ID_OPEN_MODS = 108,
    ID_GPU_SKIN = 109,
    ID_LANG = 110,
    ID_LOG = 111
};

fs::path HomeDir() {
    wchar_t buf[32768]{};
    GetModuleFileNameW(nullptr, buf, 32768);
    return fs::path(buf).parent_path();
}

std::wstring Wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), int(utf8.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), int(utf8.size()), out.data(), n);
    return out;
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::mutex logMutex;
void AppendLog(const std::string& msg) {
    std::lock_guard<std::mutex> lock(logMutex);
    try {
        std::ofstream f(HomeDir() / L"launcher.log", std::ios::app);
        f << GetTickCount64() << " " << msg << "\n";
    } catch (...) {}
}

bool IsAdministrator() {
    BOOL admin = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &admin);
        FreeSid(adminGroup);
    }
    return admin != FALSE;
}

std::string Sha256File(const fs::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) throw std::runtime_error("找不到檔案：" + Utf8(filePath.wstring()));

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        throw std::runtime_error("無法初始化 SHA-256");

    std::string hex;
    try {
        DWORD objLen = 0, cbData = 0, hashLen = 0;
        BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0);
        BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0);
        std::vector<UCHAR> obj(objLen), digest(hashLen);
        if (BCryptCreateHash(alg, &hash, obj.data(), objLen, nullptr, 0, 0) != 0)
            throw std::runtime_error("無法建立 SHA-256 雜湊物件");

        std::vector<char> buf(1024 * 1024);
        while (in) {
            in.read(buf.data(), buf.size());
            auto got = in.gcount();
            if (got > 0 && BCryptHashData(hash, reinterpret_cast<PUCHAR>(buf.data()), ULONG(got), 0) != 0)
                throw std::runtime_error("雜湊計算失敗");
        }
        if (BCryptFinishHash(hash, digest.data(), hashLen, 0) != 0)
            throw std::runtime_error("無法完成 SHA-256");

        std::ostringstream oss;
        oss << std::uppercase << std::hex << std::setfill('0');
        for (UCHAR b : digest) oss << std::setw(2) << int(b);
        hex = oss.str();
    } catch (...) {
        if (hash) BCryptDestroyHash(hash);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
        throw;
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

uint32_t RvaToFileOffset(const std::vector<uint8_t>& pe, uint32_t rva) {
    if (pe.size() < sizeof(IMAGE_DOS_HEADER)) return 0;
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint32_t va = sec[i].VirtualAddress;
        uint32_t sz = std::max(sec[i].Misc.VirtualSize, sec[i].SizeOfRawData);
        if (rva >= va && rva < va + sz) {
            return sec[i].PointerToRawData + (rva - va);
        }
    }
    return 0;
}

uint32_t GetStartExportRva(const fs::path& dllPath) {
    std::ifstream in(dllPath, std::ios::binary);
    if (!in) throw std::runtime_error("找不到 GFL2.LoungePose.dll");
    std::vector<uint8_t> pe((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (pe.size() < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64))
        throw std::runtime_error("模組 DLL 檔案無效");
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) throw std::runtime_error("無效的 PE 標頭");
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) throw std::runtime_error("無效的 NT 標頭");

    uint32_t expRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    if (!expRva) throw std::runtime_error("模組缺少匯出表");
    uint32_t expOff = RvaToFileOffset(pe, expRva);
    auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(pe.data() + expOff);
    uint32_t namesOff = RvaToFileOffset(pe, exp->AddressOfNames);
    uint32_t ordsOff = RvaToFileOffset(pe, exp->AddressOfNameOrdinals);
    uint32_t funcsOff = RvaToFileOffset(pe, exp->AddressOfFunctions);
    auto* names = reinterpret_cast<const uint32_t*>(pe.data() + namesOff);
    auto* ords = reinterpret_cast<const uint16_t*>(pe.data() + ordsOff);
    auto* funcs = reinterpret_cast<const uint32_t*>(pe.data() + funcsOff);

    for (DWORD i = 0; i < exp->NumberOfNames; ++i) {
        uint32_t nameOff = RvaToFileOffset(pe, names[i]);
        if (nameOff && std::strcmp(reinterpret_cast<const char*>(pe.data() + nameOff), "GF2_Start") == 0) {
            return funcs[ords[i]];
        }
    }
    throw std::runtime_error("模組缺少 GF2_Start 匯出入口");
}

void CheckGameFiles(const fs::path& exePath, bool ciMode) {
    const auto dllPath = HomeDir() / L"GFL2.LoungePose.dll";
    const auto impPath = HomeDir() / L"GFL2.AnimationImport.exe";
    if (!fs::is_regular_file(dllPath)) throw std::runtime_error("找不到 GFL2.LoungePose.dll，請保留完整發行目錄。");
    if (!fs::is_regular_file(impPath)) throw std::runtime_error("找不到 GFL2.AnimationImport.exe，請保留完整發行目錄。");
    GetStartExportRva(dllPath);

    if (ciMode) return;
    if (!fs::is_regular_file(exePath) || _wcsicmp(exePath.filename().c_str(), L"GF2_Exilium.exe") != 0)
        throw std::runtime_error("請選擇遊戲目錄中的 GF2_Exilium.exe。");
    auto asmPath = exePath.parent_path() / L"GameAssembly.dll";
    auto hash = Sha256File(asmPath);
    std::string exportMode, exportErr;
    if (!GflIl2CppExports::InspectGameAssemblyFile(asmPath, exportMode, exportErr)) {
        if (hash != SupportedSunbornHash && hash != SupportedHaoplayHash) {
            throw std::runtime_error("GameAssembly.dll 版本尚未適配（" + exportErr + "）。\nSHA256: " + hash);
        }
        exportMode = "known-hash fallback";
    }
    const char* edition = (hash == SupportedSunbornHash) ? "Sunborn/Darkwinter 3.0.5400"
                        : (hash == SupportedHaoplayHash) ? "Haoplay"
                                                         : "Dynamic-IL2CPP";
    AppendLog(std::string("Verified GameAssembly.dll [") + edition + "] (" + exportMode + ") SHA256=" + hash);
}

std::wstring QueryProcessPath(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) throw std::runtime_error("無法查詢行程路徑 (權限不足或行程已結束)");
    wchar_t buf[32768]{};
    DWORD size = 32768;
    BOOL ok = QueryFullProcessImageNameW(h, 0, buf, &size);
    CloseHandle(h);
    if (!ok) throw std::runtime_error("無法讀取行程路徑");
    return buf;
}

std::vector<DWORD> FindGamePids() {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{sizeof(pe)};
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"GF2_Exilium.exe") == 0) pids.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

HMODULE FindRemoteModule(HANDLE proc, const wchar_t* modName, std::wstring* fullPath = nullptr) {
    HMODULE mods[1024]{};
    DWORD needed = 0;
    if (!EnumProcessModulesEx(proc, mods, sizeof(mods), &needed, LIST_MODULES_64BIT)) return nullptr;
    DWORD count = std::min<DWORD>(needed / sizeof(HMODULE), 1024);
    for (DWORD i = 0; i < count; ++i) {
        wchar_t name[MAX_PATH]{};
        if (GetModuleBaseNameW(proc, mods[i], name, MAX_PATH) && _wcsicmp(name, modName) == 0) {
            if (fullPath) {
                wchar_t fp[32768]{};
                if (GetModuleFileNameExW(proc, mods[i], fp, 32768)) *fullPath = fp;
            }
            return mods[i];
        }
    }
    return nullptr;
}

// DollMI-compatible Unity PlayerSettings.gpuSkinning patcher (required by 3DMigoto VB0/CS character mods).
// Finds "public.app-category.games" (4-byte length 25 + 4-byte aligned zero padding) in globalgamemanagers,
// backs up the original once to data\backups\globalgamemanagers.orig, and sets the single byte to 1.
// Detect Steam library layout (...\steamapps\common\<folder>[\GF2 Game]\GF2_Exilium.exe)
// and resolve its Steam AppID from appmanifest_*.acf so Steam performs a single launch
// instead of killing and relaunching GF2_Exilium.exe (which drops 3DMigoto).
std::string ParseAcfQuotedValue(const std::string& text, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        size_t i = pos + needle.size();
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
        if (i < text.size() && text[i] == '"') {
            size_t end = text.find('"', i + 1);
            if (end != std::string::npos) return text.substr(i + 1, end - i - 1);
        }
        pos = i;
    }
    return {};
}

std::string ResolveSteamAppId(const fs::path& exePath) {
    std::error_code ec;
    fs::path dir = exePath.parent_path();
    if (dir.empty()) return {};
    if (_wcsicmp(dir.filename().c_str(), L"GF2 Game") == 0) dir = dir.parent_path();
    fs::path common = dir.parent_path();
    fs::path steamApps = common.parent_path();
    if (_wcsicmp(common.filename().c_str(), L"common") != 0 ||
        _wcsicmp(steamApps.filename().c_str(), L"steamapps") != 0)
        return {};
    std::string folderName = Utf8(dir.filename().wstring());
    if (folderName.empty()) return {};
    auto eqIcase = [](const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        return true;
    };
    for (const auto& entry : fs::directory_iterator(steamApps, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        auto fn = entry.path().filename().wstring();
        if (fn.size() < 16 || _wcsnicmp(fn.c_str(), L"appmanifest_", 12) != 0 ||
            _wcsicmp(entry.path().extension().c_str(), L".acf") != 0)
            continue;
        std::ifstream in(entry.path(), std::ios::binary);
        if (!in) continue;
        std::string content((std::istreambuf_iterator<char>(in)), {});
        std::string installDir = ParseAcfQuotedValue(content, "installdir");
        if (!eqIcase(installDir, folderName)) continue;
        std::string appId = ParseAcfQuotedValue(content, "appid");
        if (!appId.empty() && appId.size() <= 12 &&
            std::all_of(appId.begin(), appId.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
            return appId;
        }
    }
    return {};
}

void EnsureGpuSkinningEnabled(const fs::path& exePath) {
    try {
        std::wstring stem = exePath.stem().wstring();
        fs::path ggm = exePath.parent_path() / (stem + L"_Data") / L"globalgamemanagers";
        if (!fs::is_regular_file(ggm)) return;

        std::ifstream in(ggm, std::ios::binary);
        if (!in) return;
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();

        constexpr std::string_view anchor = "public.app-category.games";
        auto findAnchor = [&](size_t start) -> size_t {
            if (start + anchor.size() > data.size()) return std::string::npos;
            for (size_t i = start; i + anchor.size() <= data.size(); ++i) {
                if (std::memcmp(data.data() + i, anchor.data(), anchor.size()) == 0) return i;
            }
            return std::string::npos;
        };

        size_t pos = findAnchor(4);
        if (pos == std::string::npos || findAnchor(pos + 1) != std::string::npos) {
            AppendLog("GPU Skinning: anchor not uniquely found in globalgamemanagers; skipped");
            return;
        }
        uint32_t lenPrefix = 0;
        std::memcpy(&lenPrefix, data.data() + pos - 4, 4);
        if (lenPrefix != anchor.size()) {
            AppendLog("GPU Skinning: unexpected anchor length prefix; skipped");
            return;
        }
        size_t end = pos + anchor.size();
        size_t off = end + ((4 - (end % 4)) % 4);
        if (off >= data.size()) return;
        for (size_t p = end; p < off; ++p) {
            if (data[p] != 0) {
                AppendLog("GPU Skinning: non-zero alignment padding; skipped");
                return;
            }
        }
        if (data[off] == 1) {
            AppendLog("GPU Skinning: already enabled (1) in globalgamemanagers");
            return;
        }
        if (data[off] != 0) {
            AppendLog("GPU Skinning: unexpected value " + std::to_string(data[off]) + "; skipped");
            return;
        }

        // Back up original file once before modifying
        fs::path backupDir = GflUserPaths::BackupsDir(HomeDir());
        fs::create_directories(backupDir);
        fs::path backupPath = backupDir / L"globalgamemanagers.orig";
        if (!fs::exists(backupPath)) {
            fs::copy_file(ggm, backupPath);
        }

        data[off] = 1;
        fs::path tmp = ggm;
        tmp += L".gai.tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
            if (!out) {
                AppendLog("GPU Skinning: failed to write temp file");
                return;
            }
        }
        if (!MoveFileExW(tmp.c_str(), ggm.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str());
            AppendLog("GPU Skinning: MoveFileExW failed err=" + std::to_string(GetLastError()));
            return;
        }
        AppendLog("GPU Skinning: enabled (0 -> 1) in globalgamemanagers (backup saved to " + Utf8(backupPath.wstring()) + ")");
    } catch (const std::exception& ex) {
        AppendLog(std::string("GPU Skinning check error: ") + ex.what());
    }
}

bool HasVisibleWindow(DWORD pid) {
    struct FindData { DWORD pid; bool found; } data{pid, false};
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* d = reinterpret_cast<FindData*>(lp);
        DWORD wpid = 0;
        GetWindowThreadProcessId(hwnd, &wpid);
        if (wpid == d->pid && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
            d->found = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&data));
    return data.found;
}

void InjectAndStart(DWORD pid, const fs::path& exePath) {
    auto runningPath = QueryProcessPath(pid);
    if (_wcsicmp(fs::weakly_canonical(runningPath).c_str(), fs::weakly_canonical(exePath).c_str()) != 0)
        throw std::runtime_error("執行中的遊戲與選擇路徑不同。");

    const auto dllPath = fs::weakly_canonical(HomeDir() / L"GFL2.LoungePose.dll");
    uint32_t startRva = GetStartExportRva(dllPath);

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!proc) throw std::runtime_error("無法開啟遊戲行程（請確認已以系統管理員身分執行）。");

    try {
        std::wstring existingPath;
        HMODULE remoteMod = FindRemoteModule(proc, L"GFL2.LoungePose.dll", &existingPath);
        if (!remoteMod) {
            HMODULE localK32 = GetModuleHandleW(L"kernel32.dll");
            FARPROC localLoadLib = GetProcAddress(localK32, "LoadLibraryW");
            HMODULE remoteK32 = FindRemoteModule(proc, L"kernel32.dll");
            if (!localLoadLib || !remoteK32) throw std::runtime_error("找不到目標行程的 kernel32.dll");
            uintptr_t remoteLoadLib = reinterpret_cast<uintptr_t>(remoteK32) +
                (reinterpret_cast<uintptr_t>(localLoadLib) - reinterpret_cast<uintptr_t>(localK32));

            std::wstring pathStr = dllPath.wstring();
            size_t byteLen = (pathStr.size() + 1) * sizeof(wchar_t);
            LPVOID mem = VirtualAllocEx(proc, nullptr, byteLen, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (!mem) throw std::runtime_error("遠端記憶體配置失敗");

            SIZE_T written = 0;
            if (!WriteProcessMemory(proc, mem, pathStr.c_str(), byteLen, &written) || written != byteLen) {
                VirtualFreeEx(proc, mem, 0, MEM_RELEASE);
                throw std::runtime_error("遠端寫入模組路徑失敗");
            }

            HANDLE th = CreateRemoteThread(proc, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteLoadLib), mem, 0, nullptr);
            if (!th) {
                VirtualFreeEx(proc, mem, 0, MEM_RELEASE);
                throw std::runtime_error("無法建立遠端執行緒載入模組");
            }
            DWORD wait = WaitForSingleObject(th, 15000);
            CloseHandle(th);
            if (wait == WAIT_OBJECT_0) VirtualFreeEx(proc, mem, 0, MEM_RELEASE);
            if (wait != WAIT_OBJECT_0) throw std::runtime_error("等待模組載入逾時");

            remoteMod = FindRemoteModule(proc, L"GFL2.LoungePose.dll");
            if (!remoteMod) throw std::runtime_error("Windows 未成功載入 GFL2.LoungePose.dll");
            AppendLog("LoadLibraryW succeeded for pid=" + std::to_string(pid));
        }

        uintptr_t startAddr = reinterpret_cast<uintptr_t>(remoteMod) + startRva;
        HANDLE startTh = CreateRemoteThread(proc, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(startAddr), nullptr, 0, nullptr);
        if (!startTh) throw std::runtime_error("無法啟動模組 GF2_Start");
        CloseHandle(startTh);
        AppendLog("Dispatched GF2_Start for pid=" + std::to_string(pid));
    } catch (...) {
        CloseHandle(proc);
        throw;
    }
    CloseHandle(proc);
}

int RunSelfTest(bool ciMode, const std::wstring& gameArg) {
    auto outPath = HomeDir() / L"self-test.txt";
    try {
        fs::path exe = gameArg.empty() ? fs::path(L"G:\\GF2Exilium\\GF2 Game\\GF2_Exilium.exe") : fs::path(gameArg);
        CheckGameFiles(exe, ciMode);

        wchar_t selfBuf[32768]{};
        GetModuleFileNameW(nullptr, selfBuf, 32768);
        auto queried = QueryProcessPath(GetCurrentProcessId());
        if (_wcsicmp(selfBuf, queried.c_str()) != 0) throw std::runtime_error("Limited process path query mismatch");

        auto dllPath = HomeDir() / L"GFL2.LoungePose.dll";
        auto logPath = fs::is_regular_file(HomeDir() / L"logs" / L"runtime.log")
                           ? (HomeDir() / L"logs" / L"runtime.log")
                           : (HomeDir() / L"runtime.log");
        auto statusPath = HomeDir() / L"status.ini";
        uintmax_t logSize = fs::is_regular_file(logPath) ? fs::file_size(logPath) : 0;
        auto statusTime = fs::is_regular_file(statusPath) ? fs::last_write_time(statusPath) : fs::file_time_type{};

        HMODULE mod = LoadLibraryW(dllPath.c_str());
        if (!mod) throw std::runtime_error("Cannot load GFL2.LoungePose.dll");
        try {
            FARPROC start = GetProcAddress(mod, "GF2_Start");
            if (!start) throw std::runtime_error("Missing GF2_Start export");
            if (reinterpret_cast<uintptr_t>(start) != reinterpret_cast<uintptr_t>(mod) + GetStartExportRva(dllPath))
                throw std::runtime_error("Explicit start RVA mismatch");
            Sleep(250);
            uintmax_t afterSize = fs::is_regular_file(logPath) ? fs::file_size(logPath) : 0;
            auto afterTime = fs::is_regular_file(statusPath) ? fs::last_write_time(statusPath) : fs::file_time_type{};
            if (afterSize != logSize || afterTime != statusTime)
                throw std::runtime_error("DLL must not bootstrap on LoadLibrary");
        } catch (...) {
            FreeLibrary(mod);
            throw;
        }
        FreeLibrary(mod);

        // Verify Steam AppID resolution from steamapps/appmanifest_*.acf (direct and GF2 Game layouts)
        {
            fs::path tmpSteam = fs::temp_directory_path() / (L"gfl2_steam_test_" + std::to_wstring(GetCurrentProcessId()));
            fs::remove_all(tmpSteam);
            fs::create_directories(tmpSteam / L"steamapps" / L"common" / L"GIRLS' FRONTLINE 2 EXILIUM" / L"GF2 Game");
            {
                std::ofstream acf(tmpSteam / L"steamapps" / L"appmanifest_3308670.acf", std::ios::binary);
                acf << "\"AppState\"\n{\n\t\"appid\"\t\t\"3308670\"\n\t\"installdir\"\t\t\"GIRLS' FRONTLINE 2 EXILIUM\"\n}\n";
            }
            fs::path directExe = tmpSteam / L"steamapps" / L"common" / L"GIRLS' FRONTLINE 2 EXILIUM" / L"GF2_Exilium.exe";
            fs::path nestedExe = tmpSteam / L"steamapps" / L"common" / L"GIRLS' FRONTLINE 2 EXILIUM" / L"GF2 Game" / L"GF2_Exilium.exe";
            if (ResolveSteamAppId(directExe) != "3308670") throw std::runtime_error("Steam direct AppID resolution failed");
            if (ResolveSteamAppId(nestedExe) != "3308670") throw std::runtime_error("Steam nested AppID resolution failed");
            if (!ResolveSteamAppId(L"G:\\GF2Exilium\\GF2 Game\\GF2_Exilium.exe").empty())
                throw std::runtime_error("Standalone path must not resolve Steam AppID");
            fs::remove_all(tmpSteam);
        }

        std::ofstream out(outPath, std::ios::binary);
        out << "PASS: native standalone launcher, limited process path query, game check, Steam AppID detection, GF2_Start RVA, DLL load without bootstrap\n";
        return 0;
    } catch (const std::exception& ex) {
        std::ofstream out(outPath, std::ios::binary);
        out << "FAIL: " << ex.what() << "\n";
        return 1;
    }
}

// DollMI-compatible Unity PlayerSettings.gpuSkinning reader & safe toggler
int ReadGpuSkinning(const fs::path& exePath) {
    // Returns 1=On, 0=Off, -1=Unknown
    auto ggm = exePath.parent_path() / (exePath.stem().wstring() + L"_Data") / L"globalgamemanagers";
    std::ifstream in(ggm, std::ios::binary);
    if (!in) return -1;
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
    const std::string anchor = "public.app-category.games";
    auto it = std::search(data.begin(), data.end(), anchor.begin(), anchor.end());
    if (it == data.end()) return -1;
    size_t pos = size_t(it - data.begin());
    if (pos < 4) return -1;
    uint32_t len = 0;
    std::memcpy(&len, &data[pos - 4], 4);
    if (len != anchor.size()) return -1;
    size_t end = pos + anchor.size();
    size_t off = end + ((4 - (end % 4)) % 4);
    if (off >= data.size() || data[off] > 1) return -1;
    return data[off];
}

bool ToggleGpuSkinning(const fs::path& exePath, std::string& msgOut) {
    if (!FindGamePids().empty()) {
        msgOut = "請先關閉遊戲再切換 GPU Skinning。";
        return false;
    }
    auto ggm = exePath.parent_path() / (exePath.stem().wstring() + L"_Data") / L"globalgamemanagers";
    std::ifstream in(ggm, std::ios::binary);
    if (!in) { msgOut = "找不到 globalgamemanagers 檔案。"; return false; }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
    in.close();

    const std::string anchor = "public.app-category.games";
    auto it = std::search(data.begin(), data.end(), anchor.begin(), anchor.end());
    if (it == data.end()) { msgOut = "無法定位 GPU Skinning 欄位。"; return false; }
    size_t pos = size_t(it - data.begin());
    size_t end = pos + anchor.size();
    size_t off = end + ((4 - (end % 4)) % 4);
    if (pos < 4 || off >= data.size() || data[off] > 1) { msgOut = "GPU Skinning 格式不相符，未修改。"; return false; }

    auto backupDir = GflUserPaths::BackupsDir(HomeDir());
    fs::create_directories(backupDir);
    auto backupFile = backupDir / (L"globalgamemanagers_" + std::to_wstring(GetTickCount64()) + L".bak");
    fs::copy_file(ggm, backupFile, fs::copy_options::overwrite_existing);

    uint8_t nextVal = data[off] ? 0 : 1;
    data[off] = nextVal;
    auto tmp = ggm;
    tmp += L".gai.tmp";
    {
        std::ofstream out(tmp, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        if (!out) { msgOut = "寫入暫存檔失敗。"; return false; }
    }
    if (!MoveFileExW(tmp.c_str(), ggm.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        msgOut = "替換 globalgamemanagers 失敗。";
        return false;
    }
    msgOut = nextVal ? "GPU Skinning 已開啟（已備份至 AppData\\backups/）" : "GPU Skinning 已關閉（已備份至 AppData\\backups/）";
    AppendLog(msgOut);
    return true;
}

// ---------- Win32 Launcher UI (EAI-styled) ----------
struct App {
    HWND hwnd = nullptr;
    HWND pathEdit = nullptr, browseBtn = nullptr, launchBtn = nullptr, attachBtn = nullptr, gpuBtn = nullptr;
    HWND openDataBtn = nullptr, openLogBtn = nullptr, openClipsBtn = nullptr, openModsBtn = nullptr;
    HWND langCombo = nullptr, logEdit = nullptr;
    HBRUSH bgBrush = CreateSolidBrush(kBgColor);
    HBRUSH panelBrush = CreateSolidBrush(kPanelColor);
    HFONT fontRegular = nullptr, fontBold = nullptr, fontHeading = nullptr, fontBrand = nullptr, fontMono = nullptr;
    int dpi = 96;
    int uiLang = 0; // 0=zh-TW, 1=English, 2=Japanese
    bool isAdmin = false;
    std::atomic_bool busy{false};
    std::atomic<DWORD> gamePid{0};
    std::mutex stateMutex;
    std::wstring statusText = L"準備就緒";
    bool statusError = false;
    bool statusAccent = false;
    std::wstring statusDetail;
    std::wstring lastLog;

    int S(int v) const { return MulDiv(v, dpi, 96); }
    const wchar_t* Tr(const wchar_t* zh, const wchar_t* en, const wchar_t* ja = nullptr) const {
        if (uiLang == 1) return en;
        if (uiLang == 2) return ja ? ja : en;
        return zh;
    }

    void LoadSavedPath() {
        std::wstring saved = L"G:\\GF2Exilium\\GF2 Game\\GF2_Exilium.exe";
        std::ifstream in(GflUserPaths::LauncherPathFile(HomeDir()), std::ios::binary);
        if (in) {
            std::string line;
            if (std::getline(in, line) && !line.empty()) saved = Wide(line);
        }
        SetWindowTextW(pathEdit, saved.c_str());
    }

    void PromptLegacyMigrationIfNeeded(HWND w) {
        auto items = GflUserPaths::FindLegacyUserData(HomeDir());
        if (items.empty()) return;

        std::wstring targetDir = GflUserPaths::UserDataDir(HomeDir()).wstring();
        std::wstring prompt = (uiLang == 1)
            ? (L"Detected " + std::to_wstring(items.size()) +
               L" legacy personal data/setting file(s) in the application root folder:\n"
               L"  - Paired presets (presets.json), imported clips (clips\\)\n"
               L"  - Whitelist / skin bindings (whitelist.json), launcher path, backups\n\n"
               L"Personal data is now stored in:\n" + targetDir +
               L"\n\nMove these files to the new folder now?")
            : (uiLang == 2)
            ? (L"アプリケーションのルートフォルダ内に " + std::to_wstring(items.size()) +
               L" 件の旧形式データ／設定が見つかりました：\n"
               L"  ・ペアアニメとスロット設定（presets.json）\n"
               L"  ・読み込み済みアニメ（data\\clips\\*.json）\n"
               L"  ・ホワイトリスト／衣装紐付け（whitelist.json）\n"
               L"  ・ゲームパス設定とバックアップ（launcher_path.txt / backups）\n\n"
               L"新バージョンでは以下のフォルダに個人データを保存します：\n" + targetDir +
               L"\n\n今すぐ新しいフォルダへ移動しますか？")
            : (L"偵測到程式根目錄內有 " + std::to_wstring(items.size()) +
               L" 筆舊版個人設定／動畫資料：\n"
               L"  · 配對動畫與槽位預設（presets.json）\n"
               L"  · 已匯入的動作檔（data\\clips\\*.json）\n"
               L"  · 角色白名單與時裝綁定（whitelist.json）\n"
               L"  · 啟動器遊戲路徑設定與原始備份（launcher_path.txt / backups）\n\n"
               L"新版統一將個人資料與設定儲存於：\n" + targetDir +
               L"\n\n是否立即將這些檔案遷移至上述路徑？");

        int choice = MessageBoxW(w, prompt.c_str(), L"GFL2 Animation Importer",
                                 MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON1);
        if (choice == IDYES) {
            auto res = GflUserPaths::MoveLegacyUserData(HomeDir());
            LoadSavedPath();
            UpdateGpuButtonText();
            AppendLog("Migrated legacy user data to " + Utf8(targetDir) +
                      " (moved=" + std::to_string(res.moved) +
                      " archived=" + std::to_string(res.replacedWithBackup) +
                      " failed=" + std::to_string(res.failed) + ")");
            SetStatus(Tr(L"已完成個人資料遷移", L"Migration Complete", L"データ移行完了"),
                      Wide(Utf8(targetDir)), res.failed == 0, res.failed > 0);
            RefreshLogs();

            std::wstring doneMsg = (uiLang == 1)
                ? (L"Migrated " + std::to_wstring(res.moved + res.replacedWithBackup) +
                   L" file(s) to:\n" + targetDir +
                   (res.failed > 0 ? (L"\n\nFailed: " + std::to_wstring(res.failed)) : L""))
                : (uiLang == 2)
                ? (std::to_wstring(res.moved + res.replacedWithBackup) +
                   L" 件のファイル移行が完了しました：\n" + targetDir +
                   (res.failed > 0 ? (L"\n\n失敗件数：" + std::to_wstring(res.failed)) : L""))
                : (L"已將 " + std::to_wstring(res.moved + res.replacedWithBackup) +
                   L" 筆個人設定與動畫資料遷移至：\n" + targetDir +
                   (res.failed > 0 ? (L"\n\n遷移失敗筆數：" + std::to_wstring(res.failed)) : L""));
            MessageBoxW(w, doneMsg.c_str(), L"GFL2 Animation Importer",
                        MB_OK | (res.failed > 0 ? MB_ICONWARNING : MB_ICONINFORMATION));
        } else {
            AppendLog("User declined legacy data migration; legacy files remain in application root.");
            SetStatus(Tr(L"未遷移舊資料（將讀取空白設定）", L"Legacy Data Not Migrated", L"旧データ未移行（初期設定を使用）"),
                      Wide(Utf8(targetDir)), false, true);
            RefreshLogs();

            std::wstring warnMsg = (uiLang == 1)
                ? (L"You chose NOT to migrate the legacy files. Because the new version only reads:\n" +
                   targetDir +
                   L"\n\nKeeping files in the root folder will cause:\n"
                   L"1. Your previously imported animations, paired presets, slots (Num1-9), and whitelist/skin bindings will NOT appear in-game.\n"
                   L"2. The launcher will NOT read your saved game path or previous globalgamemanagers backup.\n"
                   L"3. Updating or overwriting the program folder later may overwrite or lose your old data.\n\n"
                   L"Reopen the launcher anytime and choose Yes to migrate them safely.")
                : (uiLang == 2)
                ? (L"旧データの移行を行わない設定が選択されました。\n"
                   L"新バージョンでは次のフォルダのみを参照します：\n" + targetDir +
                   L"\n\nこのまま起動すると以下の問題が発生します：\n"
                   L"1. 以前読み込んだアニメ（clips）、ペア設定やショートカットスロット（presets.json）、キャラ設定（whitelist.json）などがゲーム内で表示されません。\n"
                   L"2. 保存済みのゲームパスや以前の globalgamemanagers バックアップが読み込まれません。\n"
                   L"3. 今後のアップデートで本体フォルダを上書きすると、旧設定が失われる恐れがあります。\n\n"
                   L"元の設定を使う場合は、再度ランチャーを起動して「はい」を選択してください。")
                : (L"您選擇不遷移舊資料。\n"
                   L"新版主程式與遊戲內面板僅會讀寫：\n" + targetDir +
                   L"\n\n這將會導致以下問題：\n"
                   L"1. 先前匯入的動畫（clips）、配對預設與快捷槽位（presets.json）、角色白名單／時裝綁定（whitelist.json）與骨架調整在遊戲內將「全部不會顯示」。\n"
                   L"2. 啟動器無法讀取先前記住的遊戲路徑與 globalgamemanagers 原始備份。\n"
                   L"3. 日後更新覆蓋程式主目錄時，留在根目錄的個人資料仍有遺失風險。\n\n"
                   L"若想恢復原本設定，下次開啟啟動器時選擇「是」即可安全遷移。");
            MessageBoxW(w, warnMsg.c_str(), L"GFL2 Animation Importer", MB_OK | MB_ICONWARNING);
        }
    }

    void SavePath(const std::wstring& p) {
        auto pf = GflUserPaths::LauncherPathFile(HomeDir());
        std::error_code ec;
        fs::create_directories(pf.parent_path(), ec);
        std::ofstream out(pf, std::ios::binary);
        out << Utf8(p);
    }

    void CreateFonts(HWND w) {
        dpi = GetDpiForWindow(w);
        if (fontRegular) DeleteObject(fontRegular);
        if (fontBold) DeleteObject(fontBold);
        if (fontHeading) DeleteObject(fontHeading);
        if (fontBrand) DeleteObject(fontBrand);
        if (fontMono) DeleteObject(fontMono);
        fontRegular = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
        fontBold = CreateFontW(-S(14), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
        fontHeading = CreateFontW(-S(28), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
        fontBrand = CreateFontW(-S(46), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        fontMono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
        for (HWND c : {pathEdit, browseBtn, launchBtn, attachBtn, gpuBtn, openDataBtn, openLogBtn, openClipsBtn, openModsBtn, langCombo})
            if (c) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(fontRegular), TRUE);
        if (logEdit) SendMessageW(logEdit, WM_SETFONT, reinterpret_cast<WPARAM>(fontMono), TRUE);
    }

    void Layout(HWND w) {
        RECT r{};
        GetClientRect(w, &r);
        int x = S(252), right = r.right - S(28), width = std::max(S(200), right - x);
        MoveWindow(pathEdit, x, S(136), width - S(116), S(34), TRUE);
        MoveWindow(browseBtn, right - S(106), S(134), S(106), S(36), TRUE);
        MoveWindow(launchBtn, x, S(188), S(216), S(42), TRUE);
        MoveWindow(attachBtn, x + S(228), S(188), S(176), S(42), TRUE);
        MoveWindow(gpuBtn, x + S(416), S(188), S(180), S(42), TRUE);

        MoveWindow(openDataBtn, S(20), S(210), S(180), S(36), TRUE);
        MoveWindow(openLogBtn, S(20), S(254), S(180), S(36), TRUE);
        MoveWindow(openClipsBtn, S(20), S(298), S(180), S(36), TRUE);
        MoveWindow(openModsBtn, S(20), S(342), S(180), S(36), TRUE);
        MoveWindow(langCombo, S(20), S(418), S(180), S(100), TRUE);

        int logTop = std::max(S(342), int(r.bottom) - S(260));
        MoveWindow(logEdit, x + S(14), logTop + S(38), width - S(28), std::max(S(80), int(r.bottom) - logTop - S(72)), TRUE);
        InvalidateRect(w, nullptr, TRUE);
    }

    void UpdateGpuButtonText() {
        wchar_t buf[32768]{};
        GetWindowTextW(pathEdit, buf, 32768);
        int st = ReadGpuSkinning(fs::path(buf));
        std::wstring label = (st == 1) ? Tr(L"GPU Skinning：開", L"GPU Skinning: ON", L"GPU Skinning：オン")
                           : (st == 0) ? Tr(L"GPU Skinning：關", L"GPU Skinning: OFF", L"GPU Skinning：オフ")
                                       : Tr(L"GPU Skinning：未知", L"GPU Skinning: ?", L"GPU Skinning：不明");
        SetWindowTextW(gpuBtn, label.c_str());
    }

    void Localize(HWND w) {
        SetWindowTextW(browseBtn, Tr(L"選擇遊戲…", L"Browse…", L"参照…"));
        SetWindowTextW(launchBtn, Tr(L"▶ 啟動遊戲並載入模組", L"▶ Launch Game", L"▶ ゲーム起動＆読込"));
        SetWindowTextW(attachBtn, Tr(L"連接執行中的遊戲", L"Attach Running", L"起動中のゲームに接続"));
        SetWindowTextW(openDataBtn, Tr(L"開啟資料目錄", L"Open Data Folder", L"データフォルダを開く"));
        SetWindowTextW(openLogBtn, Tr(L"開啟日誌目錄", L"Open Logs", L"ログフォルダを開く"));
        SetWindowTextW(openClipsBtn, Tr(L"開啟動畫目錄", L"Open Clips Folder", L"アニメフォルダを開く"));
        SetWindowTextW(openModsBtn, Tr(L"開啟 Mods 資料夾", L"Open Mods Folder", L"Mods フォルダを開く"));
        UpdateGpuButtonText();
        RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    void SetStatus(const std::wstring& title, const std::wstring& detail, bool accent, bool err) {
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            statusText = title;
            statusDetail = detail;
            statusAccent = accent;
            statusError = err;
        }
        if (hwnd) PostMessageW(hwnd, WM_APP + 1, 0, 0);
    }

    void RefreshLogs() {
        std::wstring combined;
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (!statusDetail.empty()) combined += statusDetail + L"\r\n\r\n";
        }
        struct LogSource { const wchar_t* label; fs::path path; };
        const LogSource sources[] = {
            {L"launcher.log", HomeDir() / L"launcher.log"},
            {L"runtime.log", fs::is_regular_file(HomeDir() / L"logs" / L"runtime.log")
                                 ? (HomeDir() / L"logs" / L"runtime.log")
                                 : (HomeDir() / L"runtime.log")}
        };
        for (const auto& src : sources) {
            const auto& p = src.path;
            if (!fs::is_regular_file(p)) continue;
            try {
                std::ifstream in(p, std::ios::binary);
                auto sz = fs::file_size(p);
                if (sz > 16384) in.seekg(std::streamoff(sz - 16384));
                std::string raw((std::istreambuf_iterator<char>(in)), {});
                std::string crlf;
                crlf.reserve(raw.size() + 64);
                for (size_t i = 0; i < raw.size(); ++i) {
                    if (raw[i] == '\n' && (i == 0 || raw[i - 1] != '\r')) crlf += "\r\n";
                    else crlf += raw[i];
                }
                combined += std::wstring(L"=== ") + src.label + L" ===\r\n" + Wide(crlf) + L"\r\n";
            } catch (...) {}
        }
        if (combined.empty()) {
            combined = Tr(L"選擇遊戲路徑後，按「▶ 啟動遊戲並載入模組」即可直接啟動並自動掛載。",
                          L"Select GF2_Exilium.exe and click Launch Game to start and auto-attach.",
                          L"GF2_Exilium.exe を選択後、「▶ ゲーム起動＆読込」をクリックしてください。");
        }
        if (combined != lastLog) {
            lastLog = combined;
            SetWindowTextW(logEdit, lastLog.c_str());
            SendMessageW(logEdit, EM_SETSEL, lastLog.size(), lastLog.size());
            SendMessageW(logEdit, EM_SCROLLCARET, 0, 0);
        }
    }

    void PollRuntimeStatus() {
        DWORD pid = gamePid.load();
        if (pid != 0 && !busy.load()) {
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            DWORD code = 0;
            bool alive = h && GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
            if (h) CloseHandle(h);
            if (!alive) {
                gamePid = 0;
                SetStatus(Tr(L"遊戲已結束", L"Game Exited", L"ゲーム終了"), L"", false, false);
            } else {
                std::ifstream in(HomeDir() / L"status.ini");
                if (in) {
                    std::string line, st, msg, spid;
                    while (std::getline(in, line)) {
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        auto eq = line.find('=');
                        if (eq == std::string::npos) continue;
                        auto k = line.substr(0, eq), v = line.substr(eq + 1);
                        if (k == "state") st = v;
                        else if (k == "message") msg = v;
                        else if (k == "pid") spid = v;
                    }
                    if (spid == std::to_string(pid)) {
                        if (st == "ready") SetStatus(Tr(L"宿主已載入", L"Host Loaded", L"ロード完了"), Wide(msg), true, false);
                        else if (st == "error") SetStatus(Tr(L"模組錯誤", L"Runtime Error", L"実行時エラー"), Wide(msg), false, true);
                        else if (st == "initializing") SetStatus(Tr(L"初始化中…", L"Initializing…", L"初期化中…"), Wide(msg), true, false);
                        else SetStatus(Tr(L"等待遊戲渲染", L"Waiting…", L"待機中…"), Wide(msg), true, false);
                    }
                }
            }
        }
        RefreshLogs();
    }

    void StartLaunchWorker(bool launchIfNotRunning) {
        if (busy.exchange(true)) return;
        EnableWindow(launchBtn, FALSE);
        EnableWindow(attachBtn, FALSE);

        wchar_t pathBuf[32768]{};
        GetWindowTextW(pathEdit, pathBuf, 32768);
        fs::path exePath(pathBuf);
        SavePath(pathBuf);

        std::thread([this, exePath, launchIfNotRunning]() {
            try {
                SetStatus(Tr(L"檢查遊戲檔案…", L"Checking…", L"ファイル確認中…"), L"", true, false);
                AppendLog(std::string("Launcher administrator=") + (isAdmin ? "true" : "false"));
                CheckGameFiles(exePath, false);

                auto pids = FindGamePids();
                if (pids.size() > 1) throw std::runtime_error("偵測到多個遊戲行程，請保留一個。");

                DWORD targetPid = 0;
                if (pids.size() == 1) {
                    targetPid = pids[0];
                } else {
                    if (!launchIfNotRunning)
                        throw std::runtime_error("遊戲尚未執行，請改按「▶ 啟動遊戲並載入模組」。");

                    SetStatus(Tr(L"啟動遊戲中…", L"Launching…", L"起動中…"),
                              Tr(L"正在直接啟動 GF2_Exilium.exe，等待視窗與 GameAssembly 就緒後自動載入模組…",
                                 L"Launching GF2_Exilium.exe and waiting for initialization…",
                                 L"GF2_Exilium.exe を起動し、GameAssembly の準備完了を待っています…"), true, false);
                    AppendLog("Direct-launching " + Utf8(exePath.wstring()));

                    // 1. Enable Unity GPU Skinning (DollMI) so 3DMigoto VB0/ComputeShader character mods work!
                    EnsureGpuSkinningEnabled(exePath);

                    // 2. Start bundled DollMI 3DMigoto Loader beside Mods\ so external models load automatically
                    fs::create_directories(HomeDir() / L"Mods");
                    auto dollmiDir = HomeDir();
                    auto loaderExe = dollmiDir / L"3DMigoto Loader.exe";
                    if (!fs::is_regular_file(loaderExe)) {
                        dollmiDir = HomeDir() / L"runtime" / L"dollmi";
                        loaderExe = dollmiDir / L"3DMigoto Loader.exe";
                    }
                    if (fs::is_regular_file(loaderExe)) {
                        AppendLog("Starting bundled 3DMigoto Loader (DollMI) from " + Utf8(dollmiDir.wstring()));
                        SHELLEXECUTEINFOW lsei{sizeof(lsei)};
                        lsei.fMask = SEE_MASK_NOCLOSEPROCESS;
                        lsei.lpVerb = L"open";
                        lsei.lpFile = loaderExe.c_str();
                        auto ldir = dollmiDir.wstring();
                        lsei.lpDirectory = ldir.c_str();
                        lsei.nShow = SW_SHOWMINNOACTIVE;
                        if (ShellExecuteExW(&lsei)) {
                            Sleep(1500); // Match DollMI warmup window so 3DMigoto Loader is armed
                            if (lsei.hProcess) {
                                DWORD ec = 0;
                                if (GetExitCodeProcess(lsei.hProcess, &ec) && ec != STILL_ACTIVE) {
                                    AppendLog("Warning: 3DMigoto Loader exited early with code=" + std::to_string(ec));
                                }
                                CloseHandle(lsei.hProcess);
                            }
                        } else {
                            AppendLog("Failed to start 3DMigoto Loader err=" + std::to_string(GetLastError()));
                        }
                    }

                    std::string steamAppId = ResolveSteamAppId(exePath);
                    SHELLEXECUTEINFOW sei{sizeof(sei)};
                    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
                    sei.lpVerb = L"open";
                    std::wstring steamUri;
                    std::wstring dir = exePath.parent_path().wstring();
                    if (!steamAppId.empty()) {
                        steamUri = L"steam://rungameid/" + Wide(steamAppId);
                        AppendLog("Steam install detected (appid=" + steamAppId + "); launching via " + Utf8(steamUri));
                        SetStatus(Tr(L"透過 Steam 啟動遊戲…", L"Launching via Steam…", L"Steam 経由で起動中…"),
                                  Tr(L"偵測到 Steam 版遊戲，正透過 Steam 單次啟動以避免 3DMigoto 被重啟中斷…",
                                     L"Steam edition detected; launching via Steam to prevent double-restart.",
                                     L"Steam 版を検出。二重再起動を防ぐため Steam 経由で起動しています…"), true, false);
                        sei.lpFile = steamUri.c_str();
                    } else {
                        sei.lpFile = exePath.c_str();
                        sei.lpDirectory = dir.c_str();
                    }
                    sei.nShow = SW_SHOWNORMAL;
                    if (!ShellExecuteExW(&sei))
                        throw std::runtime_error(steamAppId.empty() ? "無法啟動 GF2_Exilium.exe" : "無法透過 Steam 啟動遊戲");
                    if (sei.hProcess) CloseHandle(sei.hProcess);

                    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
                    while (std::chrono::steady_clock::now() < deadline) {
                        auto found = FindGamePids();
                        if (!found.empty()) {
                            DWORD cand = found[0];
                            if (HasVisibleWindow(cand)) {
                                HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, cand);
                                bool loaded = h && FindRemoteModule(h, L"GameAssembly.dll") != nullptr;
                                if (h) CloseHandle(h);
                                if (loaded) { targetPid = cand; break; }
                            }
                        }
                        Sleep(1000);
                    }
                    if (!targetPid)
                        throw std::runtime_error("等待遊戲啟動逾時（90 秒），請待遊戲畫面出現後按「連接執行中的遊戲」。");

                    SetStatus(Tr(L"等待 Unity 就緒…", L"Waiting for Unity…", L"Unity 待機中…"),
                              Tr(L"已偵測到遊戲視窗，等待 IL2CPP 引擎完成初始化（約 8 秒）…",
                                 L"Game window detected; waiting 8s for IL2CPP…",
                                 L"ゲームウィンドウを検出しました。IL2CPP 初期化のため約8秒待機しています…"), true, false);
                    Sleep(8000);
                }

                SetStatus(Tr(L"載入模組中…", L"Injecting…", L"読込中…"), L"", true, false);
                InjectAndStart(targetPid, exePath);
                gamePid = targetPid;
                SetStatus(Tr(L"宿主已載入", L"Host Loaded", L"接続完了"),
                          Tr(L"模組已自動載入！進入整備室／休息室後按 Num0 開啟 GAI 面板。",
                             L"Host loaded! Press Num0 in-game to open the GAI panel.",
                             L"ロード完了！整備室・休憩室で Num0 を押すと GAI パネルが開きます。"), true, false);
            } catch (const std::exception& ex) {
                AppendLog(std::string("Launch/Attach failed: ") + ex.what());
                SetStatus(Tr(L"啟動／連接失敗", L"Failed", L"起動／接続失敗"), Wide(ex.what()), false, true);
            }
            busy = false;
            if (hwnd) PostMessageW(hwnd, WM_APP + 2, 0, 0);
        }).detach();
    }

    void Paint(HWND w) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        RECT rect{};
        GetClientRect(w, &rect);
        FillRect(dc, &rect, bgBrush);

        int width = MulDiv(rect.right, 96, dpi), height = MulDiv(rect.bottom, 96, dpi);
        HBRUSH sideBrush = CreateSolidBrush(kSidebarColor);
        RECT sideRect{0, 0, S(220), rect.bottom};
        FillRect(dc, &sideRect, sideBrush);
        DeleteObject(sideBrush);

        auto drawTxt = [&](const std::wstring& t, int x, int y, int cw, int ch, HFONT f, COLORREF c, UINT flags = DT_LEFT | DT_WORDBREAK) {
            SelectObject(dc, f);
            SetTextColor(dc, c);
            SetBkMode(dc, TRANSPARENT);
            RECT r{S(x), S(y), S(x + cw), S(y + ch)};
            DrawTextW(dc, t.c_str(), -1, &r, flags);
        };

        drawTxt(L"GAI", 20, 26, 180, 64, fontBrand, kAccentColor);
        drawTxt(L"GFL2 Animation\nImporter", 22, 96, 180, 48, fontRegular, kFgColor);

        HBRUSH navBrush = CreateSolidBrush(kNavColor);
        RECT navRect{S(20), S(156), S(200), S(194)};
        FillRect(dc, &navRect, navBrush);
        DeleteObject(navBrush);
        drawTxt(Tr(L"遊戲啟動", L"Game Launcher", L"ゲーム起動"), 34, 166, 155, 24, fontRegular, kAccentColor);

        drawTxt(Tr(L"語言", L"Language", L"言語"), 20, 394, 180, 24, fontRegular, kMutedColor);
        drawTxt(std::wstring(Tr(L"版本 v", L"Version v", L"バージョン v")) + GFL2_VERSION_W, 20, height - 62, 180, 24, fontRegular, kMutedColor);
        drawTxt(L"Windows x64", 20, height - 38, 180, 24, fontRegular, kMutedColor);

        drawTxt(Tr(L"啟動遊戲", L"Launch Game", L"ゲーム起動"), 252, 24, width - 430, 42, fontHeading, kFgColor);
        std::wstring sub = std::wstring(L"GFL2 Animation Importer  ·  v") + GFL2_VERSION_W +
                           (isAdmin ? Tr(L"  ·  系統管理員", L"  ·  Administrator", L"  ·  管理者権限") : L"");
        drawTxt(sub, 252, 72, width - 300, 24, fontRegular, kMutedColor);
        drawTxt(Tr(L"遊戲路徑", L"Game Path", L"ゲームパス"), 252, 110, 300, 24, fontRegular, kFgColor);

        std::wstring st;
        bool stAccent = false, stErr = false;
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            st = statusText; stAccent = statusAccent; stErr = statusError;
        }
        drawTxt(st, width - 220, 34, 192, 36, fontBold, stErr ? kErrColor : stAccent ? kAccentColor : kMutedColor, DT_RIGHT | DT_SINGLELINE);

        drawTxt(Tr(L"按「▶ 啟動遊戲並載入模組」將直接開啟 GF2_Exilium.exe 並自動掛載，進入整備室／休息室後按 Num0 開啟 GAI 面板。",
                   L"Click Launch Game to start GF2_Exilium.exe and auto-attach. Press Num0 in-game to open the GAI panel.",
                   L"「▶ ゲーム起動＆読込」を押すと GF2_Exilium.exe を起動して自動接続します。ゲーム内で Num0 を押すとパネルが開きます。"),
                252, 246, width - 286, 44, fontRegular, kMutedColor);
        drawTxt(Tr(L"功能：VMD / FBX 動畫匯入 · 全骨架掃描與 9 軸微調 · 外部模型 (DollMI) · 角色生成與白名單 · 自由相機 (X)",
                   L"Features: VMD/FBX Import · Skeleton Editor · External Mods · Spawn & Whitelist · Freecam (X)",
                   L"機能：VMD / FBX 読込 · ボーン調整 · 外部モデル (DollMI) · キャラ生成＆換装パーツ · フリーカメラ (X)"),
                252, 294, width - 286, 40, fontRegular, RGB(125, 148, 172));

        int logTop = std::max(342, height - 260);
        RECT logPanel{S(252), S(logTop), rect.right - S(28), rect.bottom - S(28)};
        FillRect(dc, &logPanel, panelBrush);
        drawTxt(Tr(L"啟動與宿主日誌", L"Launch and Host Logs", L"起動＆ホストログ"), 266, logTop + 12, width - 310, 24, fontRegular, kMutedColor);

        EndPaint(w, &ps);
    }

    void DrawButton(const DRAWITEMSTRUCT* dis) {
        bool isPrimary = (dis->CtlID == ID_LAUNCH);
        bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        COLORREF bg = isPrimary ? (disabled ? RGB(130, 96, 66) : pressed ? RGB(220, 148, 86) : kAccentColor)
                                : (disabled ? RGB(26, 34, 46) : pressed ? RGB(48, 63, 84) : kBtnColor);
        COLORREF fg = isPrimary ? kBgColor : (disabled ? kMutedColor : kFgColor);
        HBRUSH b = CreateSolidBrush(bg);
        FillRect(dis->hDC, &dis->rcItem, b);
        DeleteObject(b);
        HBRUSH border = CreateSolidBrush(isPrimary ? kAccentColor : kBorderColor);
        FrameRect(dis->hDC, &dis->rcItem, border);
        DeleteObject(border);

        wchar_t label[128]{};
        GetWindowTextW(dis->hwndItem, label, 128);
        SelectObject(dis->hDC, isPrimary ? fontBold : fontRegular);
        SetTextColor(dis->hDC, fg);
        SetBkMode(dis->hDC, TRANSPARENT);
        RECT r = dis->rcItem;
        DrawTextW(dis->hDC, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
} app;

HWND MakeBtn(HWND parent, const wchar_t* text, int id) {
    return CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                         0, 0, 0, 0, parent, reinterpret_cast<HMENU>(INT_PTR(id)), nullptr, nullptr);
}

LRESULT CALLBACK WndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        app.hwnd = w;
        app.pathEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, w, reinterpret_cast<HMENU>(ID_PATH), nullptr, nullptr);
        app.browseBtn = MakeBtn(w, L"選擇遊戲…", ID_BROWSE);
        app.launchBtn = MakeBtn(w, L"▶ 啟動遊戲並載入模組", ID_LAUNCH);
        app.attachBtn = MakeBtn(w, L"連接執行中的遊戲", ID_ATTACH);
        app.gpuBtn = MakeBtn(w, L"GPU Skinning", ID_GPU_SKIN);
        app.openDataBtn = MakeBtn(w, L"開啟資料目錄", ID_OPEN_DATA);
        app.openLogBtn = MakeBtn(w, L"開啟日誌目錄", ID_OPEN_LOG);
        app.openClipsBtn = MakeBtn(w, L"開啟動畫目錄", ID_OPEN_CLIPS);
        app.openModsBtn = MakeBtn(w, L"開啟 Mods 資料夾", ID_OPEN_MODS);
        app.langCombo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 0, 0, 0, 0, w, reinterpret_cast<HMENU>(ID_LANG), nullptr, nullptr);
        SendMessageW(app.langCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"中文（繁體）"));
        SendMessageW(app.langCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"English"));
        SendMessageW(app.langCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"日本語"));
        app.uiLang = GflUserPaths::LoadUiLang(HomeDir());
        SendMessageW(app.langCombo, CB_SETCURSEL, app.uiLang, 0);
        if (app.uiLang != 0) app.statusText = app.Tr(L"準備就緒", L"Ready", L"準備完了");
        app.logEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL, 0, 0, 0, 0, w, reinterpret_cast<HMENU>(ID_LOG), nullptr, nullptr);
        app.CreateFonts(w);
        app.LoadSavedPath();
        app.Localize(w);
        app.Layout(w);
        app.RefreshLogs();
        SetTimer(w, 1, 1000, nullptr);
        return 0;
    case WM_SIZE: app.Layout(w); return 0;
    case WM_DPICHANGED: app.CreateFonts(w); app.Layout(w); return 0;
    case WM_PAINT: app.Paint(w); return 0;
    case WM_DRAWITEM: app.DrawButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp)); return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, kFgColor);
        SetBkColor(dc, kPanelColor);
        return reinterpret_cast<LRESULT>(app.panelBrush);
    }
    case WM_TIMER: app.PollRuntimeStatus(); return 0;
    case WM_APP + 1:
        InvalidateRect(w, nullptr, FALSE);
        app.RefreshLogs();
        return 0;
    case WM_APP + 2:
        EnableWindow(app.launchBtn, TRUE);
        EnableWindow(app.attachBtn, TRUE);
        InvalidateRect(w, nullptr, FALSE);
        app.RefreshLogs();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == ID_LANG && HIWORD(wp) == CBN_SELCHANGE) {
            int sel = int(SendMessageW(app.langCombo, CB_GETCURSEL, 0, 0));
            app.uiLang = (sel >= 0 && sel <= 2) ? sel : 0;
            GflUserPaths::SaveUiLang(HomeDir(), app.uiLang);
            if (!app.busy.load() && app.gamePid.load() == 0) {
                app.SetStatus(app.Tr(L"準備就緒", L"Ready", L"準備完了"), L"", false, false);
            }
            app.Localize(w);
        } else if (id == ID_BROWSE) {
            wchar_t file[32768]{};
            GetWindowTextW(app.pathEdit, file, 32768);
            OPENFILENAMEW ofn{sizeof(ofn)};
            ofn.hwndOwner = w;
            ofn.lpstrFilter = L"少女前線 2\0GF2_Exilium.exe\0\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = 32768;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) { SetWindowTextW(app.pathEdit, file); app.SavePath(file); }
        } else if (id == ID_LAUNCH) {
            app.StartLaunchWorker(true);
        } else if (id == ID_ATTACH) {
            app.StartLaunchWorker(false);
        } else if (id == ID_OPEN_DATA || id == ID_OPEN_LOG || id == ID_OPEN_CLIPS || id == ID_OPEN_MODS) {
            fs::path target = (id == ID_OPEN_DATA) ? GflUserPaths::UserDataDir(HomeDir())
                            : (id == ID_OPEN_CLIPS) ? GflUserPaths::ClipsDir(HomeDir())
                            : (id == ID_OPEN_MODS) ? (HomeDir() / L"Mods")
                            : HomeDir();
            fs::create_directories(target);
            ShellExecuteW(w, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (id == ID_GPU_SKIN) {
            wchar_t file[32768]{};
            GetWindowTextW(app.pathEdit, file, 32768);
            std::string gpuMsg;
            bool ok = ToggleGpuSkinning(fs::path(file), gpuMsg);
            app.UpdateGpuButtonText();
            app.SetStatus(ok ? app.Tr(L"GPU Skinning 已更新", L"GPU Skinning Updated", L"GPU Skinning 更新完了")
                             : app.Tr(L"無法變更 GPU Skinning", L"GPU Skinning Failed", L"GPU Skinning 変更失敗"),
                          Wide(gpuMsg), ok, !ok);
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize = {app.S(840), app.S(580)};
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool selfTest = false, ciMode = false, noElevate = false;
    std::wstring gameArg;
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--self-test") == 0) selfTest = true;
        else if (wcscmp(argv[i], L"--ci") == 0) ciMode = true;
        else if (wcscmp(argv[i], L"--no-elevate") == 0) noElevate = true;
        else if (argv[i][0] != L'-') gameArg = argv[i];
    }
    LocalFree(argv);

    if (selfTest) return RunSelfTest(ciMode, gameArg);

    app.isAdmin = IsAdministrator();
    if (!app.isAdmin && !noElevate) {
        wchar_t selfPath[32768]{};
        GetModuleFileNameW(nullptr, selfPath, 32768);
        auto res = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"runas", selfPath, nullptr, HomeDir().c_str(), SW_SHOWNORMAL));
        if (res <= 32) {
            MessageBoxW(nullptr, L"需要系統管理員權限才能啟動並載入遊戲內面板，請同意 Windows 權限提示。", L"GFL2 Animation Importer", MB_OK | MB_ICONWARNING);
        }
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.hInstance = inst;
    cls.lpfnWndProc = WndProc;
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    cls.lpszClassName = L"GFL2.AnimationImporter.Launcher";
    RegisterClassExW(&cls);

    std::wstring title = std::wstring(L"GFL2 Animation Importer v") + GFL2_VERSION_W + (app.isAdmin ? L" (Administrator)" : L"");
    HWND w = CreateWindowExW(0, cls.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 920, 620, nullptr, nullptr, inst, nullptr);
    if (!w) return 1;
    ShowWindow(w, show);
    UpdateWindow(w);
    app.PromptLegacyMigrationIfNeeded(w);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
