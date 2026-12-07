#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GflPmx {

struct Vec2 { float x = 0.f, y = 0.f; };
struct Vec3 { float x = 0.f, y = 0.f, z = 0.f; };

// Matches UnityEngine.BoneWeight layout exactly (32 bytes): 4 floats then 4 ints!
struct UnityBoneWeight {
    float weight0 = 0.f, weight1 = 0.f, weight2 = 0.f, weight3 = 0.f;
    int boneIndex0 = 0, boneIndex1 = 0, boneIndex2 = 0, boneIndex3 = 0;
};

struct Material {
    std::string name;
    float diffuse[4]{1.f, 1.f, 1.f, 1.f};
    int textureIndex = -1;
    int indexOffset = 0;
    int indexCount = 0;
};

struct Bone {
    std::string name;
    std::string nameEn;
    int parent = -1;
    Vec3 worldPos{};
    Vec3 localPos{};
};

struct Model {
    std::string name;
    std::vector<Vec3> vertices;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<UnityBoneWeight> weights;
    std::vector<int> indices;
    std::vector<std::string> textures;
    std::vector<Material> materials;
    std::vector<Bone> bones;
};

struct RgbaImage {
    int width = 0;
    int height = 0;
    bool hasAlpha = false;     // true when 32-bit BMP actually uses partial/zero alpha transparency
    std::vector<uint8_t> rgba; // bottom-up RGBA32 (Unity native Texture2D layout)
};

namespace Detail {

struct Reader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    bool ok = true;

    bool Has(size_t n) const { return ok && pos + n <= size; }
    void Skip(size_t n) {
        if (!Has(n)) { ok = false; return; }
        pos += n;
    }
    template <class T>
    T Read() {
        T v{};
        if (!Has(sizeof(T))) { ok = false; return v; }
        std::memcpy(&v, data + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    int ReadSignedIndex(uint8_t bytes) {
        if (bytes == 1) return int(Read<int8_t>());
        if (bytes == 2) return int(Read<int16_t>());
        if (bytes == 4) return int(Read<int32_t>());
        ok = false;
        return -1;
    }
    int ReadVertexIndex(uint8_t bytes) {
        if (bytes == 1) return int(Read<uint8_t>());
        if (bytes == 2) return int(Read<uint16_t>());
        if (bytes == 4) return int(Read<int32_t>());
        ok = false;
        return 0;
    }
    std::string ReadText(uint8_t encoding) {
        int32_t len = Read<int32_t>();
        if (len < 0 || !Has(size_t(len))) { ok = false; return {}; }
        const uint8_t* ptr = data + pos;
        pos += size_t(len);
        if (encoding == 1) {
            return std::string(reinterpret_cast<const char*>(ptr), size_t(len));
        }
        // UTF-16LE -> UTF-8
        std::string out;
        out.reserve(size_t(len));
        for (size_t i = 0; i + 1 < size_t(len); i += 2) {
            uint16_t ch = uint16_t(ptr[i]) | (uint16_t(ptr[i + 1]) << 8);
            if (ch < 0x80) {
                out.push_back(char(ch));
            } else if (ch < 0x800) {
                out.push_back(char(0xC0 | (ch >> 6)));
                out.push_back(char(0x80 | (ch & 0x3F)));
            } else {
                out.push_back(char(0xE0 | (ch >> 12)));
                out.push_back(char(0x80 | ((ch >> 6) & 0x3F)));
                out.push_back(char(0x80 | (ch & 0x3F)));
            }
        }
        return out;
    }
};

} // namespace Detail

inline bool ParsePmxBytes(const uint8_t* data, size_t size, Model& out, std::string& error, float scale = 0.08f) {
    out = {};
    Detail::Reader r{data, size, 0, true};
    if (!r.Has(9) || std::memcmp(data, "PMX ", 4) != 0) {
        error = "無效的 PMX 檔頭";
        return false;
    }
    r.Skip(4);
    float version = r.Read<float>();
    if (version < 2.0f || version > 2.2f) {
        error = "不支援的 PMX 版本";
        return false;
    }
    uint8_t gCount = r.Read<uint8_t>();
    if (gCount < 8 || !r.Has(gCount)) {
        error = "PMX 全域設定損毀";
        return false;
    }
    uint8_t g[8]{};
    for (int i = 0; i < 8; ++i) g[i] = r.Read<uint8_t>();
    if (gCount > 8) r.Skip(gCount - 8);

    uint8_t enc = g[0];
    uint8_t addUv = g[1];
    uint8_t vIdxSize = g[2];
    uint8_t tIdxSize = g[3];
    uint8_t bIdxSize = g[5];

    out.name = r.ReadText(enc);
    (void)r.ReadText(enc); // nameEn
    (void)r.ReadText(enc); // commentJp
    (void)r.ReadText(enc); // commentEn

    int32_t vCount = r.Read<int32_t>();
    if (!r.ok || vCount <= 0 || vCount > 500000) {
        error = "PMX 頂點數無效";
        return false;
    }
    out.vertices.resize(size_t(vCount));
    out.normals.resize(size_t(vCount));
    out.uvs.resize(size_t(vCount));
    out.weights.resize(size_t(vCount));

    for (int32_t i = 0; i < vCount && r.ok; ++i) {
        Vec3 p = r.Read<Vec3>();
        Vec3 n = r.Read<Vec3>();
        Vec2 uv = r.Read<Vec2>();
        if (addUv > 0) r.Skip(size_t(addUv) * 16);

        out.vertices[size_t(i)] = {p.x * scale, p.y * scale, p.z * scale};
        out.normals[size_t(i)] = n;
        out.uvs[size_t(i)] = {uv.x, 1.f - uv.y}; // Flip V for Unity Texture2D

        UnityBoneWeight bw{};
        uint8_t wt = r.Read<uint8_t>();
        if (wt == 0) {
            bw.boneIndex0 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.weight0 = 1.f;
        } else if (wt == 1) {
            bw.boneIndex0 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.boneIndex1 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.weight0 = r.Read<float>();
            bw.weight1 = 1.f - bw.weight0;
        } else if (wt == 2 || wt == 4) {
            bw.boneIndex0 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.boneIndex1 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.boneIndex2 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.boneIndex3 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.weight0 = r.Read<float>();
            bw.weight1 = r.Read<float>();
            bw.weight2 = r.Read<float>();
            bw.weight3 = r.Read<float>();
        } else if (wt == 3) {
            bw.boneIndex0 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.boneIndex1 = std::max(0, r.ReadSignedIndex(bIdxSize));
            bw.weight0 = r.Read<float>();
            bw.weight1 = 1.f - bw.weight0;
            r.Skip(36); // SDEF C, R0, R1
        } else {
            error = "未知的 PMX 權重類型";
            return false;
        }
        float sum = bw.weight0 + bw.weight1 + bw.weight2 + bw.weight3;
        if (sum > 1e-5f) {
            bw.weight0 /= sum; bw.weight1 /= sum; bw.weight2 /= sum; bw.weight3 /= sum;
        } else {
            bw.weight0 = 1.f;
        }
        out.weights[size_t(i)] = bw;
        (void)r.Read<float>(); // edgeScale
    }

    int32_t iCount = r.Read<int32_t>();
    if (!r.ok || iCount <= 0 || iCount > 2000000) {
        error = "PMX 索引數無效";
        return false;
    }
    out.indices.resize(size_t(iCount));
    for (int32_t i = 0; i < iCount && r.ok; ++i) {
        out.indices[size_t(i)] = r.ReadVertexIndex(vIdxSize);
    }

    int32_t tCount = r.Read<int32_t>();
    if (!r.ok || tCount < 0 || tCount > 4096) {
        error = "PMX 貼圖表無效";
        return false;
    }
    out.textures.resize(size_t(tCount));
    for (int32_t i = 0; i < tCount && r.ok; ++i) {
        out.textures[size_t(i)] = r.ReadText(enc);
    }

    int32_t mCount = r.Read<int32_t>();
    if (!r.ok || mCount < 0 || mCount > 4096) {
        error = "PMX 材質表無效";
        return false;
    }
    out.materials.resize(size_t(mCount));
    int runningIdx = 0;
    for (int32_t i = 0; i < mCount && r.ok; ++i) {
        auto& mat = out.materials[size_t(i)];
        mat.name = r.ReadText(enc);
        (void)r.ReadText(enc); // nameEn
        for (int c = 0; c < 4; ++c) mat.diffuse[c] = r.Read<float>();
        r.Skip(12 + 4 + 12); // specular3 + specPower + ambient3
        r.Skip(1 + 16 + 4);  // drawFlags + edgeColor4 + edgeSize
        mat.textureIndex = r.ReadSignedIndex(tIdxSize);
        (void)r.ReadSignedIndex(tIdxSize); // sphereTex
        (void)r.Read<uint8_t>();           // sphereMode
        uint8_t toonFlag = r.Read<uint8_t>();
        if (toonFlag == 0) (void)r.ReadSignedIndex(tIdxSize);
        else (void)r.Read<uint8_t>();
        (void)r.ReadText(enc); // memo
        mat.indexOffset = runningIdx;
        mat.indexCount = r.Read<int32_t>();
        runningIdx += mat.indexCount;
    }

    int32_t bCount = r.Read<int32_t>();
    if (!r.ok || bCount <= 0 || bCount > 8192) {
        error = "PMX 骨骼表無效";
        return false;
    }
    out.bones.resize(size_t(bCount));
    for (int32_t i = 0; i < bCount && r.ok; ++i) {
        auto& b = out.bones[size_t(i)];
        b.name = r.ReadText(enc);
        b.nameEn = r.ReadText(enc);
        Vec3 p = r.Read<Vec3>();
        b.worldPos = {p.x * scale, p.y * scale, p.z * scale};
        b.parent = r.ReadSignedIndex(bIdxSize);
        (void)r.Read<int32_t>(); // deformLayer
        uint16_t flags = r.Read<uint16_t>();
        if (flags & 0x0001) (void)r.ReadSignedIndex(bIdxSize);
        else r.Skip(12);
        if ((flags & 0x0100) || (flags & 0x0200)) {
            (void)r.ReadSignedIndex(bIdxSize);
            (void)r.Read<float>();
        }
        if (flags & 0x0400) r.Skip(12);
        if (flags & 0x0800) r.Skip(24);
        if (flags & 0x2000) r.Skip(4);
        if (flags & 0x0020) {
            (void)r.ReadSignedIndex(bIdxSize);
            r.Skip(8); // loopCount + limitRad
            int32_t links = r.Read<int32_t>();
            for (int32_t k = 0; k < links && r.ok; ++k) {
                (void)r.ReadSignedIndex(bIdxSize);
                uint8_t hasLimit = r.Read<uint8_t>();
                if (hasLimit) r.Skip(24);
            }
        }
    }
    if (!r.ok) {
        error = "讀取 PMX 檔案時發生截斷";
        return false;
    }

    // Compute local positions relative to parent bone
    for (size_t i = 0; i < out.bones.size(); ++i) {
        int p = out.bones[i].parent;
        if (p >= 0 && size_t(p) < out.bones.size()) {
            out.bones[i].localPos = {
                out.bones[i].worldPos.x - out.bones[size_t(p)].worldPos.x,
                out.bones[i].worldPos.y - out.bones[size_t(p)].worldPos.y,
                out.bones[i].worldPos.z - out.bones[size_t(p)].worldPos.z
            };
        } else {
            out.bones[i].localPos = out.bones[i].worldPos;
        }
    }
    // Clamp bone indices into valid range
    int maxBone = int(out.bones.size()) - 1;
    for (auto& bw : out.weights) {
        bw.boneIndex0 = std::clamp(bw.boneIndex0, 0, maxBone);
        bw.boneIndex1 = std::clamp(bw.boneIndex1, 0, maxBone);
        bw.boneIndex2 = std::clamp(bw.boneIndex2, 0, maxBone);
        bw.boneIndex3 = std::clamp(bw.boneIndex3, 0, maxBone);
    }
    return true;
}

inline bool LoadPmxFile(const std::filesystem::path& path, Model& out, std::string& error, float scale = 0.08f) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "無法開啟 PMX 檔案";
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        error = "PMX 檔案為空";
        return false;
    }
    return ParsePmxBytes(bytes.data(), bytes.size(), out, error, scale);
}

inline bool LoadBmpRgba(const std::filesystem::path& path, RgbaImage& out) {
    out = {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 54 || bytes[0] != 'B' || bytes[1] != 'M') return false;

    uint32_t dataOff = 0, comp = 0;
    int32_t w = 0, h = 0;
    uint16_t bpp = 0;
    std::memcpy(&dataOff, bytes.data() + 10, 4);
    std::memcpy(&w, bytes.data() + 18, 4);
    std::memcpy(&h, bytes.data() + 22, 4);
    std::memcpy(&bpp, bytes.data() + 28, 2);
    std::memcpy(&comp, bytes.data() + 30, 4);
    if (w <= 0 || w > 8192 || h == 0 || std::abs(h) > 8192) return false;
    if (comp != 0 || (bpp != 24 && bpp != 32)) return false;

    bool topDown = (h < 0);
    int absH = std::abs(h);
    size_t srcStride = ((size_t(w) * (bpp / 8)) + 3u) & ~size_t(3u);
    if (size_t(dataOff) + srcStride * size_t(absH) > bytes.size()) return false;

    out.width = w;
    out.height = absH;
    out.hasAlpha = false;
    out.rgba.resize(size_t(w) * size_t(absH) * 4);

    // For 32-bit BMPs, distinguish real RGBA alpha (some pixels >0 and some <250)
    // from legacy RGBX BMPs where every alpha byte is 0!
    bool realAlphaChannel = false;
    if (bpp == 32) {
        bool anyNonZero = false, anyTransparent = false;
        for (int y = 0; y < absH && !(anyNonZero && anyTransparent); ++y) {
            const uint8_t* src = bytes.data() + dataOff + size_t(y) * srcStride;
            for (int x = 0; x < w; ++x) {
                uint8_t a = src[x * 4 + 3];
                if (a > 0) anyNonZero = true;
                if (a < 250) anyTransparent = true;
            }
        }
        realAlphaChannel = anyNonZero;
        out.hasAlpha = (anyNonZero && anyTransparent);
    }

    for (int y = 0; y < absH; ++y) {
        int srcY = topDown ? (absH - 1 - y) : y; // Unity Texture2D expects bottom-up rows!
        const uint8_t* src = bytes.data() + dataOff + size_t(srcY) * srcStride;
        uint8_t* dst = out.rgba.data() + size_t(y) * size_t(w) * 4;
        if (bpp == 32) {
            for (int x = 0; x < w; ++x) {
                dst[x * 4 + 0] = src[x * 4 + 2]; // R
                dst[x * 4 + 1] = src[x * 4 + 1]; // G
                dst[x * 4 + 2] = src[x * 4 + 0]; // B
                dst[x * 4 + 3] = realAlphaChannel ? src[x * 4 + 3] : 255;
            }
        } else {
            for (int x = 0; x < w; ++x) {
                dst[x * 4 + 0] = src[x * 3 + 2];
                dst[x * 4 + 1] = src[x * 3 + 1];
                dst[x * 4 + 2] = src[x * 3 + 0];
                dst[x * 4 + 3] = 255;
            }
        }
    }
    return true;
}

} // namespace GflPmx
