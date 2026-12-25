#include "xt/unreal/camera.h"

#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <numbers>
#include <optional>
#include <string_view>
#include <windows.h>

#include <imgui.h>

#include "xt/unreal/engine.h"
#include "xt/unreal/reflect.h"

namespace xt::unreal::camera
{
    namespace
    {
        struct View
        {
            ue::FVector location;
            ue::FRotator rotation;
            float fov = 90;
            // The world's time when the game last set the camera, once a frame.
            float time = 0;
        };

        // Game thread.
        engine::Weak camera;
        View last;
        int32_t timeAt = -1;
        int32_t locationAt = -1;
        int32_t rotationAt = -1;
        int32_t fovAt = -1;

        std::mutex lock;
        bool following = false;
        // The camera of each frame the game made and hasn't shown yet, oldest first.
        std::deque<View> made;

        bool Offsets()
        {
            if (timeAt >= 0)
                return true;
            // UE 4 has the public name in its older versions.
            for (const std::string_view cache : {"CameraCachePrivate", "CameraCache"})
            {
                const auto pov = [cache](std::string_view field) {
                    return reflect::NestedOffset("PlayerCameraManager", {cache, "POV", field}).value_or(-1);
                };
                locationAt = pov("Location");
                rotationAt = pov("Rotation");
                fovAt = pov("FOV");
                const int32_t time = reflect::NestedOffset("PlayerCameraManager", {cache, "Timestamp"}).value_or(-1);
                if (locationAt >= 0 && rotationAt >= 0 && fovAt >= 0 && time >= 0)
                {
                    timeAt = time;
                    return true;
                }
            }
            return false;
        }

        bool Same(const View& a, const View& b)
        {
            return a.time == b.time && a.fov == b.fov && std::memcmp(&a.location, &b.location, sizeof(a.location)) == 0 &&
                   std::memcmp(&a.rotation, &b.rotation, sizeof(a.rotation)) == 0;
        }
    }

    bool Follow(ue::UObject* manager)
    {
        const bool found = manager && Offsets();
        if (manager != camera.object)
            camera = found ? engine::MakeWeak(manager) : engine::Weak{};
        std::scoped_lock guard(lock);
        following = found;
        if (!found)
            made.clear();
        return found || !manager;
    }

    void Catch()
    {
        const auto manager = camera.object ? camera.Get() : nullptr;
        if (!manager)
            return;
        const View now{ue::Read<ue::FVector>(manager, static_cast<size_t>(locationAt)), ue::Read<ue::FRotator>(manager, static_cast<size_t>(rotationAt)),
            ue::Read<float>(manager, static_cast<size_t>(fovAt)), ue::Read<float>(manager, static_cast<size_t>(timeAt))};
        if (Same(now, last))
            return;
        // The engine never has more frames than this on the way.
        constexpr size_t Most = 3;
        std::scoped_lock guard(lock);
        if (now.time == last.time && !made.empty())
            made.back() = now;
        else
            made.push_back(now);
        if (made.size() > Most)
            made.pop_front();
        last = now;
    }

    // The game is already on a later frame when one is shown. With the camera as it is right then, markers run ahead of
    // the picture and shake while the view moves, so each frame gets the camera it was made with.
    bool Project(const float* position, float& x, float& y)
    {
        constexpr ULONGLONG Gap = 100;
        static int readAt = -1;
        static ULONGLONG usedAt = 0;
        static std::optional<View> view;
        if (const int frame = ImGui::GetFrameCount(); frame != readAt)
        {
            readAt = frame;
            const ULONGLONG now = GetTickCount64();
            std::scoped_lock guard(lock);
            // Nothing asked for a while, so the ones waiting are from frames long gone.
            while (now - usedAt > Gap && made.size() > 1)
                made.pop_front();
            usedAt = now;
            if (!following)
                view.reset();
            else if (!made.empty())
            {
                view = made.front();
                made.pop_front();
            }
        }
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        if (!view || screen.x < 1 || screen.y < 1)
            return false;

        constexpr double Radians = std::numbers::pi / 180.0;
        const double cp = std::cos(view->rotation.Pitch * Radians), sp = std::sin(view->rotation.Pitch * Radians);
        const double cy = std::cos(view->rotation.Yaw * Radians), sy = std::sin(view->rotation.Yaw * Radians);
        const double cr = std::cos(view->rotation.Roll * Radians), sr = std::sin(view->rotation.Roll * Radians);
        const double dx = position[0] - view->location.X, dy = position[1] - view->location.Y, dz = position[2] - view->location.Z;
        const double depth = dx * cp * cy + dy * cp * sy + dz * sp;
        if (depth < 1)
            return false;
        const double right = dx * (sr * sp * cy - cr * sy) + dy * (sr * sp * sy + cr * cy) - dz * sr * cp;
        const double up = -dx * (cr * sp * cy + sr * sy) + dy * (cy * sr - cr * sp * sy) + dz * cr * cp;
        const double wide = std::tan(view->fov * Radians / 2) * depth;
        x = static_cast<float>(0.5 + right / wide / 2);
        y = static_cast<float>(0.5 - up / wide / 2 * screen.x / screen.y);
        return x >= 0 && x <= 1 && y >= 0 && y <= 1;
    }
}
