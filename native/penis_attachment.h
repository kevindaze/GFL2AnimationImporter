#pragma once
#include "pose_math.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>

namespace GflAttach {

inline float Length(Vec a) { return std::sqrt(Dot(a, a)); }

inline bool Normalize(Vec& a) {
    float len = Length(a);
    if (!std::isfinite(len) || len < 0.0001f) return false;
    a = a * (1.f / len);
    return true;
}

struct Entrance {
    Vec center, right, up, outward;
    float width = 0.015f;
    float height = 0.0045f;
    float gap = 0.f;
};

struct Probe {
    Vec base, tip;
};

enum class Target : int {
    Off = 0,
    Mouth = 1,
    Pelvis = 2,
    LeftHand = 3,
    RightHand = 4
};

inline constexpr std::array<std::string_view, 5> TargetKeys{
    "off", "mouth", "pelvis", "left_hand", "right_hand"
};

inline constexpr size_t TargetCount = TargetKeys.size() - 1; // 4 active targets
inline constexpr std::array<float, 3> OffsetLimits{5.f, 10.f, 10.f}; // cm: X, Y, Z
inline constexpr unsigned long long MarkerDurationMs = 5000;

inline bool MarkerVisible(unsigned long long now, unsigned long long expires) {
    return now < expires;
}

using Offset = std::array<float, 3>;
using Offsets = std::array<Offset, TargetCount>;

inline std::string_view TargetKey(Target target) {
    int idx = static_cast<int>(target);
    if (idx < 0 || idx >= int(TargetKeys.size())) return "off";
    return TargetKeys[static_cast<size_t>(idx)];
}

inline Target ParseTarget(std::string_view key) {
    for (size_t i = 0; i < TargetKeys.size(); ++i) {
        if (TargetKeys[i] == key) return static_cast<Target>(i);
    }
    return Target::Off;
}

inline Offset ClampOffset(Offset cm) {
    for (size_t i = 0; i < 3; ++i) {
        if (!std::isfinite(cm[i])) cm[i] = 0.f;
        cm[i] = std::clamp(cm[i], -OffsetLimits[i], OffsetLimits[i]);
    }
    return cm;
}

struct Axes {
    Vec right, up, forward;
};

inline Vec OffsetAnchor(Vec anchor, const Axes& axes, const Offset& cm) {
    return anchor + ((axes.right * cm[0]) + (axes.up * cm[1]) + (axes.forward * cm[2])) * 0.01f;
}

inline Vec ProjectToTipDepth(const Entrance& mouth, const Probe& probe, Vec target) {
    const Vec shaft = probe.tip - probe.base;
    const float axial = Dot(shaft, mouth.outward);
    const Vec radial = shaft - mouth.outward * axial;
    const Vec center = probe.tip - radial;
    Vec direction = target - center;
    direction = direction - mouth.outward * Dot(direction, mouth.outward);
    return Normalize(direction) ? (center + direction * Length(radial)) : probe.tip;
}

enum class FollowGate { Accepted, Invalid, Distance, Behind, Lateral, Reach };

inline const char* FollowGateName(FollowGate gate) {
    switch (gate) {
    case FollowGate::Accepted: return "accepted";
    case FollowGate::Invalid:  return "invalid";
    case FollowGate::Distance: return "distance";
    case FollowGate::Behind:   return "behind";
    case FollowGate::Lateral:  return "lateral";
    case FollowGate::Reach:    return "reach";
    }
    return "invalid";
}

// Mouth target follow gate & desired tip offset (ported from EAI MouthContact::FollowTarget)
inline FollowGate FollowTarget(const Entrance& mouth, const Probe& probe, bool engaged,
                               Vec& offset, bool aimAtOpening = true) {
    offset = {};
    if (!Finite(mouth.center) || !Finite(mouth.outward) || !Finite(mouth.right) || !Finite(mouth.up))
        return FollowGate::Invalid;
    const Vec entry = probe.tip - mouth.center;
    const float distance = Length(entry);
    const float length = Length(probe.tip - probe.base);
    if (!std::isfinite(distance) || !std::isfinite(length) || length < 0.015f)
        return FollowGate::Invalid;
    if (distance > (engaged ? 0.145f : 0.095f))
        return FollowGate::Distance;
    const float baseFront = Dot(probe.base - mouth.center, mouth.outward);
    const float tipFront = Dot(entry, mouth.outward);
    const bool atLips = Length(entry) < 0.024f && std::abs(tipFront) < 0.018f;
    if (!atLips && (baseFront < -0.085f || (baseFront < -0.025f && tipFront < -0.035f)))
        return FollowGate::Behind;
    const float sideMargin = aimAtOpening ? 0.060f : 0.025f;
    const float verticalMargin = aimAtOpening ? 0.075f : 0.040f;
    if (!engaged && (std::abs(Dot(entry, mouth.right)) > mouth.width + sideMargin ||
                     std::abs(Dot(entry, mouth.up)) > verticalMargin))
        return FollowGate::Lateral;
    Vec tip{};
    if (aimAtOpening) {
        Vec direction = mouth.center - probe.base;
        if (!Normalize(direction)) return FollowGate::Reach;
        tip = probe.base + direction * length;
    } else {
        tip = ProjectToTipDepth(mouth, probe, mouth.center);
    }
    if (Length(tip - mouth.center) > (engaged ? 0.09f : 0.065f))
        return FollowGate::Reach;
    offset = tip - probe.tip;
    return FollowGate::Accepted;
}

// Hand palm target follow gate (ported from EAI MouthContact::FollowPoint)
inline FollowGate FollowPoint(const Probe& probe, Vec center, bool engaged) {
    if (!Finite(center) || !Finite(probe.base) || !Finite(probe.tip))
        return FollowGate::Invalid;
    const float distance = Length(center - probe.tip);
    if (!std::isfinite(distance)) return FollowGate::Invalid;
    if (distance > (engaged ? 0.09f : 0.055f)) return FollowGate::Distance;
    const Vec shaft = probe.tip - probe.base;
    const Vec direction = center - probe.base;
    const float radius = Length(shaft);
    const float reach = Length(direction);
    if (!std::isfinite(radius) || !std::isfinite(reach) || radius < 0.015f || reach < 0.015f ||
        std::abs(radius - reach) > (engaged ? 0.055f : 0.03f) ||
        Dot(shaft, direction) < 0.5f * radius * reach)
        return FollowGate::Reach;
    return FollowGate::Accepted;
}

// Test whether the rendered shaft segment crosses the pelvic entrance anchor
inline bool CrossesPelvicAnchor(const Probe& probe, Vec anchor) {
    Vec axis = probe.tip - probe.base;
    const float length = Length(axis);
    if (!Normalize(axis) || !Finite(anchor)) return false;
    const Vec offset = anchor - probe.base;
    const float along = Dot(offset, axis);
    return along >= 0.f && (length - along) >= 0.003f && Length(offset - axis * along) <= 0.008f;
}

struct PelvicApproach {
    FollowGate gate = FollowGate::Invalid;
    float reach = 0.f;
    float length = 0.f;
    Quat rotation{};
};

// Pelvis target follow (ported from EAI MouthContact::FollowPelvis)
inline PelvicApproach FollowPelvis(const Probe& probe, Vec center) {
    Vec axis = probe.tip - probe.base;
    Vec offset = center - probe.base;
    const float length = Length(axis);
    const float reach = Length(offset);
    if (!std::isfinite(reach) || length < 0.015f || !Normalize(axis)) return {};
    constexpr float attachmentReachMultiplier = 1.3f;
    if (reach > length * attachmentReachMultiplier + 1e-5f)
        return {FollowGate::Reach, reach, length, {}};
    if (!Normalize(offset))
        return {FollowGate::Accepted, reach, length, {}};
    Vec perpendicular = Cross(axis, offset);
    const float sine = Length(perpendicular);
    const float cosine = Dot(axis, offset);
    if (sine < 1e-6f) {
        if (cosine >= 0.f) return {FollowGate::Accepted, reach, length, {}};
        perpendicular = Cross(axis, std::abs(axis.x) < 0.8f ? Vec{1, 0, 0} : Vec{0, 1, 0});
        Normalize(perpendicular);
        return {FollowGate::Accepted, reach, length, {perpendicular.x, perpendicular.y, perpendicular.z, 0.f}};
    }
    const float half = std::atan2(sine, cosine) * 0.5f;
    perpendicular = perpendicular * (std::sin(half) / sine);
    return {FollowGate::Accepted, reach, length, {perpendicular.x, perpendicular.y, perpendicular.z, std::cos(half)}};
}

inline Vec PalmAnchor(Vec wrist, Vec middle) {
    return wrist + (middle - wrist) * 0.55f;
}

inline bool PalmAxes(Vec wrist, Vec middle, Vec index, Vec little, bool left, Axes& axes) {
    Vec up = middle - wrist;
    if (!Normalize(up)) return false;
    Vec side = little - index;
    if (!Normalize(side)) return false;
    Vec forward = Cross(side, up);
    if (!Normalize(forward)) return false;
    if (!left) forward = forward * -1.f;
    axes = {Cross(up, forward), up, forward};
    return true;
}

inline bool PelvicAnchor(Vec left, Vec right, Vec spine, Vec bodyForward, Vec& anchor, Axes* axes = nullptr) {
    Vec across = right - left;
    const float width = Length(across);
    const Vec hips = (left + right) * 0.5f;
    if (!Normalize(across)) return false;
    Vec up = spine - hips;
    up = up - across * Dot(up, across);
    if (!Normalize(up)) return false;
    Vec forward = Cross(across, up);
    if (Dot(forward, bodyForward) < 0.f) forward = forward * -1.f;
    if (axes) *axes = {Cross(up, forward), up, forward};
    anchor = hips + ((forward * 0.27f) - (up * 0.24f)) * width;
    return Finite(anchor);
}

// Clamped aim rotation (max 60 deg = 1.04719755 rad)
inline Quat AimRotation(Vec original, Vec aim, float maxAngleRad = 1.04719755f) {
    if (!Normalize(original) || !Normalize(aim)) return {};
    Vec axis = Cross(original, aim);
    const float sine = Length(axis);
    const float cosine = std::clamp(Dot(original, aim), -1.f, 1.f);
    if (sine < 0.0001f) return {};
    axis = axis * (1.f / sine);
    const float half = std::min(std::atan2(sine, cosine), maxAngleRad) * 0.5f;
    return Unit({axis.x * std::sin(half), axis.y * std::sin(half), axis.z * std::sin(half), std::cos(half)});
}

inline Vec RotateAround(Vec pivot, Quat rotation, Vec point) {
    return pivot + Rotate(rotation, point - pivot);
}

// Convert a world-space delta rotation on a bone into its new localRotation
inline Quat ComputeBoneLocalRotation(Quat parentWorldRot, Quat currentWorldRot, Quat worldDelta) {
    Quat desiredWorld = Unit(worldDelta * currentWorldRot);
    return Unit(Inverse(Unit(parentWorldRot)) * desiredWorld);
}

// Distance from root section (first 35% of shaft) to pelvic anchor (for future audio/climax hooks)
inline float RootSurfaceDistance(const Probe& probe, Vec anchor) {
    const Vec rootSection = (probe.tip - probe.base) * 0.35f;
    const Vec offset = anchor - probe.base;
    const float lenSq = Dot(rootSection, rootSection);
    if (lenSq <= 1e-8f) return Length(offset);
    const float along = std::clamp(Dot(offset, rootSection) / lenSq, 0.f, 1.f);
    return Length(offset - rootSection * along);
}

inline bool EnterRootContact(float distance, bool& touching) {
    constexpr float enterDistance = 0.032f;
    constexpr float releaseDistance = 0.042f;
    const bool wasTouching = touching;
    touching = std::isfinite(distance) && distance >= 0.f &&
               distance <= (wasTouching ? releaseDistance : enterDistance);
    return touching && !wasTouching;
}

// Mouth capsule/segment insertion & jaw opening (adapted for bone-rigged Ryu shaft)
inline float OpeningForThickness(float thickness) {
    if (!std::isfinite(thickness) || thickness <= 0.f) return 0.f;
    constexpr float knee = 0.018f;
    if (thickness <= knee) return thickness;
    return knee + knee * (1.f - std::exp(-(thickness - knee) / knee));
}

struct MouthContactSample {
    bool touching = false;
    bool inserted = false;
    float thickness = 0.f;
};

inline MouthContactSample SampleMouthContact(const Entrance& mouth, const Probe& probe, float shaftDiameter = 0.032f) {
    MouthContactSample out{};
    if (!Finite(mouth.center) || !Finite(probe.base) || !Finite(probe.tip)) return out;
    auto toLocal = [&](Vec w) -> Vec {
        Vec p = w - mouth.center;
        return {Dot(p, mouth.right), Dot(p, mouth.up), Dot(p, mouth.outward)};
    };
    const Vec b = toLocal(probe.base);
    const Vec t = toLocal(probe.tip);
    const Vec d = t - b;
    const float lenSq = Dot(d, d);
    if (lenSq < 1e-6f) return out;
    // Closest point on shaft segment to mouth origin (0,0,0)
    const float u = std::clamp(-Dot(b, d) / lenSq, 0.f, 1.f);
    const Vec closest = b + d * u;
    const float radius = shaftDiameter * 0.5f;
    const float horizLimit = mouth.width * 0.72f + radius;
    const float vertLimit = mouth.height + radius;
    if (std::abs(closest.x) <= horizLimit && std::abs(closest.y) <= vertLimit &&
        std::abs(closest.z) <= 0.012f + radius) {
        out.touching = true;
        // Shaft passes through lip plane (z=0) toward interior (z < -0.0035)
        if (b.z >= -0.0015f && t.z <= -0.0035f && (b.z - t.z) > 0.004f) {
            const float s = (0.f - b.z) / (t.z - b.z);
            const Vec crossPt = b + d * std::clamp(s, 0.f, 1.f);
            if (std::abs(crossPt.x) <= horizLimit && std::abs(crossPt.y) <= vertLimit) {
                out.inserted = true;
                out.thickness = shaftDiameter;
            }
        }
    }
    return out;
}

struct LipOpening {
    bool touching = false;
    float opening = 0.f;
    float requested = 0.f;
    float missingTime = 0.f;

    bool HasEntered() const { return requested > 0.f; }

    void Step(bool contact, bool inserted, float sampleThickness, float dt) {
        const float elapsed = (std::isfinite(dt) && dt > 0.f) ? std::min(dt, 0.05f) : 0.f;
        if (contact) {
            missingTime = 0.f;
            touching = true;
            if (inserted || HasEntered()) {
                if (sampleThickness > 0.f && std::isfinite(sampleThickness))
                    requested = OpeningForThickness(sampleThickness);
                else if (!HasEntered())
                    requested = OpeningForThickness(0.006f);
            }
        } else if (touching) {
            missingTime += elapsed;
            if (missingTime >= 0.12f) {
                requested = 0.f;
                touching = false;
            }
        }
        const float release = touching ? 5.f : 12.f;
        const float rate = requested > opening ? 20.f : release;
        opening += (requested - opening) * (1.f - std::exp(-rate * elapsed));
    }
};

inline float JawAngle(float opening, float gap, float lever) {
    if (!std::isfinite(opening) || !std::isfinite(gap) || !std::isfinite(lever)) return 0.f;
    const float needed = std::max(0.f, opening - std::max(0.f, gap));
    return std::min(0.42f, std::atan2(needed, std::clamp(lever, 0.07f, 0.13f)));
}

} // namespace GflAttach
