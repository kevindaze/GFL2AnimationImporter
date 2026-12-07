#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GflIl2CppExports {

inline constexpr int kExportCount = 229;

enum Index : int {
    Idx_array_new = 7,
    Idx_assembly_get_image = 11,
    Idx_class_from_name = 18,
    Idx_class_from_type = 20,
    Idx_class_get_field_from_name = 28,
    Idx_class_get_fields = 29,
    Idx_class_get_method_from_name = 33,
    Idx_class_get_methods = 34,
    Idx_class_get_name = 35,
    Idx_class_get_namespace = 36,
    Idx_class_get_parent = 38,
    Idx_class_get_type = 43,
    Idx_domain_get = 75,
    Idx_domain_get_assemblies = 76,
    Idx_field_get_name = 79,
    Idx_field_get_type = 82,
    Idx_field_get_value = 83,
    Idx_field_set_value = 87,
    Idx_field_static_get_value = 89,
    Idx_gchandle_free = 111,
    Idx_gchandle_get_target = 112,
    Idx_gchandle_new = 113,
    Idx_get_corlib = 115,
    Idx_image_get_class = 118,
    Idx_image_get_class_count = 119,
    Idx_image_get_name = 122,
    Idx_method_get_name = 131,
    Idx_method_get_param = 133,
    Idx_method_get_param_count = 134,
    Idx_method_get_return_type = 136,
    Idx_object_get_class = 149,
    Idx_object_get_virtual_method = 151,
    Idx_object_new = 153,
    Idx_object_unbox = 154,
    Idx_runtime_invoke = 175,
    Idx_string_chars = 195,
    Idx_string_length = 198,
    Idx_string_new = 199,
    Idx_thread_attach = 203,
    Idx_thread_detach = 205,
    Idx_type_get_name = 215,
    Idx_type_get_object = 217
};

inline int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

/// Parses GFL2 obfuscated export names formatted as "i<2 lowercase hex digits><suffix>".
inline int ParseIndexedExportName(const char* name) {
    if (!name || name[0] != 'i') return -1;
    int h0 = HexDigit(name[1]);
    int h1 = HexDigit(name[2]);
    if (h0 < 0 || h1 < 0 || name[3] == '\0') return -1;
    // Un-obfuscated il2cpp exports start with "il..." which fails HexDigit('l'),
    // and standard non-IL2CPP exports (e.g. CloseZStream, UnityPal*) do not start with 'i'.
    int idx = (h0 << 4) | h1;
    return (idx >= 0 && idx < kExportCount) ? idx : -1;
}

/// Collects indexed obfuscated IL2CPP exports from a loaded GameAssembly.dll module.
inline int CollectLoadedModuleObfuscatedExports(HMODULE game, std::array<const char*, kExportCount>& outNames) {
    outNames.fill(nullptr);
    if (!game) return 0;
    const auto* base = reinterpret_cast<const char*>(game);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return 0;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
    if (nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) return 0;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || dir.Size < sizeof(IMAGE_EXPORT_DIRECTORY)) return 0;
    const auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
    if (!exp->AddressOfNames || exp->NumberOfNames == 0 || exp->NumberOfNames > 8192) return 0;
    const auto* nameRvas = reinterpret_cast<const uint32_t*>(base + exp->AddressOfNames);
    int found = 0;
    for (DWORD i = 0; i < exp->NumberOfNames; ++i) {
        if (!nameRvas[i]) continue;
        const char* name = base + nameRvas[i];
        int idx = ParseIndexedExportName(name);
        if (idx >= 0 && !outNames[idx]) {
            outNames[idx] = name;
            ++found;
        }
    }
    return found;
}

/// Validates an on-disk GameAssembly.dll by checking its PE export directory for standard
/// or GFL2 indexed IL2CPP APIs, independent of server region or minor patch SHA-256.
inline bool InspectGameAssemblyFile(const std::filesystem::path& asmPath, std::string& outMode, std::string& outErr) {
    std::ifstream in(asmPath, std::ios::binary);
    if (!in) {
        outErr = "找不到 GameAssembly.dll";
        return false;
    }
    std::vector<uint8_t> pe((std::istreambuf_iterator<char>(in)), {});
    if (pe.size() < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64)) {
        outErr = "GameAssembly.dll 檔案過小或格式無效";
        return false;
    }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        size_t(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > pe.size()) {
        outErr = "GameAssembly.dll 不是有效的 Windows PE 執行檔";
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        outErr = "GameAssembly.dll 不是 64 位元映像檔";
        return false;
    }
    if (nt->FileHeader.NumberOfSections == 0 || nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) {
        outErr = "GameAssembly.dll 缺少 PE 匯出區段";
        return false;
    }
    size_t secStart = size_t(dos->e_lfanew) + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + nt->FileHeader.SizeOfOptionalHeader;
    size_t secCount = nt->FileHeader.NumberOfSections;
    if (secStart + secCount * sizeof(IMAGE_SECTION_HEADER) > pe.size()) {
        outErr = "GameAssembly.dll 區段表損毀";
        return false;
    }
    const auto* secs = reinterpret_cast<const IMAGE_SECTION_HEADER*>(pe.data() + secStart);
    auto rvaToOff = [&](uint32_t rva) -> uint32_t {
        for (size_t i = 0; i < secCount; ++i) {
            uint32_t va = secs[i].VirtualAddress;
            uint32_t lim = (secs[i].Misc.VirtualSize > secs[i].SizeOfRawData)
                               ? secs[i].Misc.VirtualSize
                               : secs[i].SizeOfRawData;
            if (rva >= va && rva < va + lim) {
                uint32_t off = secs[i].PointerToRawData + (rva - va);
                return (off < pe.size()) ? off : 0;
            }
        }
        return 0;
    };

    const auto& expDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    uint32_t expOff = expDir.VirtualAddress ? rvaToOff(expDir.VirtualAddress) : 0;
    if (!expOff || size_t(expOff) + sizeof(IMAGE_EXPORT_DIRECTORY) > pe.size()) {
        outErr = "GameAssembly.dll 缺少匯出表";
        return false;
    }
    const auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(pe.data() + expOff);
    uint32_t namesOff = rvaToOff(exp->AddressOfNames);
    if (!namesOff || exp->NumberOfNames == 0 || exp->NumberOfNames > 8192 ||
        size_t(namesOff) + size_t(exp->NumberOfNames) * 4 > pe.size()) {
        outErr = "GameAssembly.dll 匯出名稱表無效";
        return false;
    }

    const auto* nameRvas = reinterpret_cast<const uint32_t*>(pe.data() + namesOff);
    bool hasPlainDomain = false, hasPlainInvoke = false, hasPlainClassFromName = false;
    std::array<bool, kExportCount> hasIdx{};
    int idxCount = 0;

    for (DWORD i = 0; i < exp->NumberOfNames; ++i) {
        uint32_t noff = rvaToOff(nameRvas[i]);
        if (!noff) continue;
        size_t end = noff;
        while (end < pe.size() && end - noff < 128 && pe[end] != 0) ++end;
        if (end >= pe.size() || pe[end] != 0) continue;
        const char* nm = reinterpret_cast<const char*>(pe.data() + noff);
        if (std::strcmp(nm, "il2cpp_domain_get") == 0) hasPlainDomain = true;
        else if (std::strcmp(nm, "il2cpp_runtime_invoke") == 0) hasPlainInvoke = true;
        else if (std::strcmp(nm, "il2cpp_class_from_name") == 0) hasPlainClassFromName = true;
        int idx = ParseIndexedExportName(nm);
        if (idx >= 0 && !hasIdx[idx]) {
            hasIdx[idx] = true;
            ++idxCount;
        }
    }

    if (hasPlainDomain && hasPlainInvoke && hasPlainClassFromName) {
        outMode = "standard IL2CPP exports";
        return true;
    }

    constexpr int kRequired[] = {
        Idx_domain_get, Idx_get_corlib, Idx_domain_get_assemblies, Idx_assembly_get_image,
        Idx_image_get_name, Idx_class_from_name, Idx_class_get_method_from_name, Idx_class_get_type,
        Idx_type_get_object, Idx_runtime_invoke, Idx_object_unbox, Idx_object_get_class,
        Idx_object_get_virtual_method, Idx_array_new, Idx_thread_attach, Idx_thread_detach,
        Idx_gchandle_new, Idx_gchandle_free, Idx_gchandle_get_target, Idx_string_length, Idx_string_chars
    };
    for (int req : kRequired) {
        if (!hasIdx[req]) {
            outErr = "GameAssembly.dll 缺少必要 IL2CPP 匯出索引 (" + std::to_string(req) + ")";
            return false;
        }
    }

    outMode = "indexed IL2CPP exports (" + std::to_string(idxCount) + ")";
    return true;
}

} // namespace GflIl2CppExports
