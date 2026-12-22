#include "items.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <thread>
#include <vector>

#include "xt/core/log.h"
#include "xt/features/browser.h"
#include "xt/toast.h"

namespace sandbox::items
{
    namespace
    {
        struct Kind
        {
            const char* category;
            const char* symbol;
            const char* tone;
            const char* detail;
            std::array<const char*, 5> nouns;
        };

        constexpr Kind Kinds[] = {
            {"Weapons", "crosshair", "rose", "Weapon", {"Pistol", "Rifle", "Shotgun", "Crossbow", "Revolver"}},
            {"Vehicles", "car", "blue", "Vehicle", {"Buggy", "Truck", "Bike", "Van", "Hatchback"}},
            {"Outfits", "user", "purple", "Outfit", {"Jacket", "Boots", "Helmet", "Gloves", "Coat"}},
            {"Food", "heart", "emerald", "Food", {"Ration", "Apple", "Stew", "Soda", "Jerky"}},
            {"Tools", "wrench", "amber", "Tool", {"Wrench", "Torch", "Crowbar", "Drill", "Scanner"}},
            {"Materials", "package", "teal", "Material", {"Scrap", "Copper", "Glass", "Rubber", "Cloth"}},
        };
        constexpr const char* Adjectives[] = {"Rusty", "Shiny", "Old", "Heavy", "Light", "Worn", "Spare", "Rare"};

        // The same numbers every run, so shots match.
        uint32_t Hash(uint32_t value)
        {
            value ^= value >> 16;
            value *= 0x7FEB352Du;
            value ^= value >> 15;
            value *= 0x846CA68Bu;
            value ^= value >> 16;
            return value;
        }

        // A tile in a colour from the key, with a shape for its kind. Every 7th has none, so the fallback shows.
        bool Art(uint64_t key, xt::ui::icons::Image& image)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (key % 7 == 0)
                return false;
            constexpr int Size = 128;
            image.width = image.height = Size;
            image.alpha.assign(Size * Size, 0);
            image.colour.assign(Size * Size * 3, 0);
            const uint32_t hash = Hash(static_cast<uint32_t>(key));
            const float hue = static_cast<float>(hash % 360) / 60.0f;
            const auto channel = [&](float shift) {
                const float k = std::fmod(shift + hue, 6.0f);
                return std::clamp(1.0f - std::max(0.0f, std::min({k, 4.0f - k, 1.0f})), 0.0f, 1.0f);
            };
            const float base[3] = {channel(5), channel(3), channel(1)};
            const int kind = static_cast<int>((key / 1000) % std::size(Kinds));
            for (int y = 0; y < Size; ++y)
                for (int x = 0; x < Size; ++x)
                {
                    const float u = (static_cast<float>(x) + 0.5f) / Size * 2 - 1;
                    const float v = (static_cast<float>(y) + 0.5f) / Size * 2 - 1;
                    // A rounded square for the tile.
                    const float edge = std::pow(std::pow(std::abs(u), 8.0f) + std::pow(std::abs(v), 8.0f), 1.0f / 8.0f);
                    if (edge > 0.96f)
                        continue;
                    float light = 0.55f + 0.35f * (1 - (v + 1) * 0.5f);
                    float inside = 0;
                    switch (kind)
                    {
                    case 0: inside = std::hypot(u, v) < 0.45f ? 1.0f : 0.0f; break;
                    case 1: inside = std::abs(u) < 0.5f && std::abs(v) < 0.3f ? 1.0f : 0.0f; break;
                    case 2: inside = std::abs(u) + std::abs(v) < 0.55f ? 1.0f : 0.0f; break;
                    case 3: inside = v > -0.4f && v < 0.45f && std::abs(u) < (v + 0.4f) * 0.6f ? 1.0f : 0.0f; break;
                    case 4: inside = std::abs(std::hypot(u, v) - 0.38f) < 0.1f ? 1.0f : 0.0f; break;
                    default: inside = std::abs(u) < 0.45f && std::fmod(v + 2.0f, 0.3f) < 0.15f && std::abs(v) < 0.45f ? 1.0f : 0.0f;
                    }
                    if (inside > 0)
                        light = 1.0f;
                    const size_t at = static_cast<size_t>(y * Size + x);
                    image.alpha[at] = 255;
                    for (int c = 0; c < 3; ++c)
                    {
                        const float value = inside > 0 ? 0.92f + 0.08f * base[c] : base[c] * light * 0.85f + 0.08f;
                        image.colour[at * 3 + static_cast<size_t>(c)] = static_cast<unsigned char>(std::clamp(value, 0.0f, 1.0f) * 255);
                    }
                }
            return true;
        }
    }

    void Add(xt::catalog::Page& page, int count)
    {
        using namespace xt;
        auto* spawn = catalog::Make<Browser>("items.spawn", "Spawn", "Every item there is.");
        for (const Kind& kind : Kinds)
            spawn->categories.push_back({kind.category, kind.symbol, kind.tone});
        spawn->columns = {{"Weight", " kg"}, {"Value", ""}};
        spawn->primary = {"Spawn",
            [](const browse::Entry& entry, int amount) {
                log::Info("sandbox: spawn {} x{}", entry.name, amount);
                return std::string();
            },
            99, "", "Drops it at your feet."};
        spawn->secondary = {"Give a Crate",
            [](const browse::Entry& entry, int) {
                log::Info("sandbox: crate of {}", entry.name);
                toast::Success("A crate of " + entry.name + " is on its way");
                return std::string("Crate on its way");
            },
            1, "A crate holds 50. Your bag might not take them all.", "Fifty of it, in a crate."};
        spawn->art = &Art;
        spawn->lock = [](const browse::Entry& entry) {
            return entry.values[1] > 950 ? std::string("Too rare to spawn") : std::string();
        };

        std::vector<browse::Entry> list;
        const int perKind = 40;
        for (int i = 0; i < count; ++i)
        {
            const int kind = (i / perKind) % static_cast<int>(std::size(Kinds));
            const int within = i % perKind;
            const int round = i / (perKind * static_cast<int>(std::size(Kinds)));
            const Kind& each = Kinds[kind];
            browse::Entry entry;
            entry.key = static_cast<uint64_t>(kind) * 1000 + static_cast<uint64_t>(within) + 1 +
                        static_cast<uint64_t>(round) * 100000;
            entry.name = std::format("{} {}", Adjectives[within % 8], each.nouns[static_cast<size_t>(within / 8)]);
            if (round > 0)
                entry.name += std::format(" {}", round + 1);
            entry.detail = each.detail;
            entry.category = kind;
            entry.tags = each.category;
            const uint32_t hash = Hash(static_cast<uint32_t>(entry.key));
            entry.values = {static_cast<float>(hash % 250) / 10.0f, static_cast<float>(hash / 251 % 1000), 0, 0};
            entry.about = std::format("A {} {} from the sandbox's made-up list. It weighs {:g} kg and sells for {:g}.",
                Adjectives[within % 8], each.nouns[static_cast<size_t>(within / 8)], entry.values[0], entry.values[1]);
            list.push_back(std::move(entry));
        }
        spawn->Set(std::move(list));
        catalog::AddBrowser(page, "Spawn", spawn);
    }
}
