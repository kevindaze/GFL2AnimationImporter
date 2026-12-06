#pragma once
#include "pose_math.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <array>
#include <atomic>
#include <cmath>
#include <algorithm>
#include "third_party/minhook/include/MinHook.h"

namespace GflFreeCamera {
inline bool ValidHotkey(int key) {
    return (key >= VK_F1 && key <= VK_F12) || (key >= '0' && key <= '9') ||
           (key >= 'A' && key <= 'Z' && key != 'W' && key != 'A' && key != 'S' && key != 'D' && key != 'E' && key != 'Q');
}

struct View {
    Vec position{};
    float yaw = 0.f;
    float pitch = 0.f;

    bool Capture(Vec p, Quat q) {
        if (!Finite(p) || !Valid(q)) return false;
        q = Unit(q);
        auto forward = Rotate(q, {0.f, 0.f, 1.f});
        position = p;
        yaw = std::atan2(forward.x, forward.z) * 57.29577951f;
        pitch = -std::asin(std::clamp(forward.y, -1.f, 1.f)) * 57.29577951f;
        return true;
    }

    Quat Rotation() const { return YawPitch(yaw, pitch); }

    void Step(float dt, float right, float up, float forward, float mouseX, float mouseY, float speedMultiplier = 1.f) {
        yaw = std::remainder(yaw + mouseX * 0.15f, 360.f);
        pitch = std::clamp(pitch + mouseY * 0.15f, -89.f, 89.f);
        auto motion = Rotate(Rotation(), {right, 0.f, forward});
        motion.y += up;
        float len = std::sqrt(Dot(motion, motion));
        if (!std::isfinite(dt) || dt <= 0.f || !std::isfinite(len) || len < 1e-6f) return;
        float scale = 3.0f * speedMultiplier * std::min(dt, 0.05f) / std::max(1.f, len);
        position = position + motion * scale;
    }
};

struct RawInputGate {
    std::atomic_bool enabled{false};
    std::atomic_bool blocked{false};
    std::atomic_bool installed{false};
    std::atomic<int> mouseX{0};
    std::atomic<int> mouseY{0};
    std::atomic_bool rmbDown{false};

    using DataFn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
    using BufferFn = UINT(WINAPI*)(PRAWINPUT, PUINT, UINT);
    inline static DataFn nextData = nullptr;
    inline static BufferFn nextBuffer = nullptr;
    inline static RawInputGate* instance = nullptr;

    void ProcessRaw(RAWINPUT& input, size_t available) {
        if (available < sizeof(RAWINPUTHEADER) || input.header.dwSize > available) return;
        if (input.header.dwType == RIM_TYPEMOUSE) {
            if (input.header.dwSize < offsetof(RAWINPUT, data) + sizeof(RAWMOUSE)) return;
            auto& mouse = input.data.mouse;
            if (mouse.usButtonFlags & RI_MOUSE_RIGHT_BUTTON_DOWN) rmbDown = true;
            if (mouse.usButtonFlags & RI_MOUSE_RIGHT_BUTTON_UP) rmbDown = false;
            if (enabled.load() && (rmbDown.load() || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) &&
                !(mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                mouseX += mouse.lLastX;
                mouseY += mouse.lLastY;
            }
            if (blocked.load()) {
                mouse.lLastX = 0;
                mouse.lLastY = 0;
                mouse.usButtonFlags = 0;
                mouse.usButtonData = 0;
                mouse.ulRawButtons = 0;
            }
        } else if (input.header.dwType == RIM_TYPEKEYBOARD && blocked.load()) {
            if (input.header.dwSize < offsetof(RAWINPUT, data) + sizeof(RAWKEYBOARD)) return;
            auto& key = input.data.keyboard;
            key.Flags |= RI_KEY_BREAK;
            key.Message = (key.Message == WM_SYSKEYDOWN || key.Message == WM_SYSKEYUP) ? WM_SYSKEYUP : WM_KEYUP;
        }
    }

    static UINT WINAPI HookData(HRAWINPUT handle, UINT cmd, LPVOID data, PUINT size, UINT header) {
        UINT cap = size ? *size : 0;
        UINT res = nextData ? nextData(handle, cmd, data, size, header) : UINT(-1);
        if (instance && cmd == RID_INPUT && data && header == sizeof(RAWINPUTHEADER) &&
            res != UINT(-1) && res <= cap && res >= sizeof(RAWINPUTHEADER)) {
            instance->ProcessRaw(*static_cast<RAWINPUT*>(data), res);
        }
        return res;
    }

    static UINT WINAPI HookBuffer(PRAWINPUT data, PUINT size, UINT header) {
        UINT cap = size ? *size : 0;
        UINT count = nextBuffer ? nextBuffer(data, size, header) : UINT(-1);
        if (instance && data && header == sizeof(RAWINPUTHEADER) && count != UINT(-1)) {
            size_t offset = 0;
            for (UINT i = 0; i < count && offset + sizeof(RAWINPUTHEADER) <= cap; ++i) {
                auto& input = *reinterpret_cast<RAWINPUT*>(reinterpret_cast<BYTE*>(data) + offset);
                size_t bytes = input.header.dwSize;
                if (bytes < sizeof(RAWINPUTHEADER) || bytes > cap - offset) break;
                instance->ProcessRaw(input, bytes);
                offset += (bytes + sizeof(void*) - 1) & ~(sizeof(void*) - 1);
            }
        }
        return count;
    }

    bool Install() {
        if (installed.load()) return true;
        instance = this;
        auto user32 = GetModuleHandleW(L"user32.dll");
        auto data = user32 ? GetProcAddress(user32, "GetRawInputData") : nullptr;
        auto buf = user32 ? GetProcAddress(user32, "GetRawInputBuffer") : nullptr;
        if (!data || !buf) return false;
        MH_Initialize();
        if (MH_CreateHook(reinterpret_cast<void*>(data), reinterpret_cast<void*>(&HookData), reinterpret_cast<void**>(&nextData)) == MH_OK) {
            MH_EnableHook(reinterpret_cast<void*>(data));
        }
        if (MH_CreateHook(reinterpret_cast<void*>(buf), reinterpret_cast<void*>(&HookBuffer), reinterpret_cast<void**>(&nextBuffer)) == MH_OK) {
            MH_EnableHook(reinterpret_cast<void*>(buf));
        }
        installed = true;
        return true;
    }
};
}
