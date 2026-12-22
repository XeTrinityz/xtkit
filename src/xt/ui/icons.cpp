#include "xt/ui/icons.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

#include <imgui_internal.h>

#include "xt/core/log.h"

namespace xt::ui::icons
{
    namespace
    {
        // Each icon is kept at these heights, so it's never drawn at less than half the size it was made at. The
        // texture has no mipmaps, and shrinking by more than half makes thin lines shimmer.
        constexpr std::array<int, 4> Levels{128, 64, 32, 16};
        // Clear pixels around each icon, so filtering never picks up a neighbour.
        constexpr int Pad = 2;
        // Icons wrap onto a new shelf past this, so the atlas stays a sensible shape.
        constexpr int AtlasWidth = 2048;

        struct Placed
        {
            ImVec2 uvMin;
            ImVec2 uvMax;
            int height = 0;
        };

        using Sized = std::optional<std::array<Image, Levels.size()>>;

        // Filled by Add, packed by Finish, then only read once `loaded` says so. Indexed by id less one.
        std::vector<Sized> added;
        std::vector<bool> coloured;
        std::vector<float> aspects;
        std::vector<std::array<Placed, Levels.size()>> placed;
        Image atlas;
        std::atomic<bool> loaded = false;

        // Render thread only.
        ImTextureData texture;
        bool registered = false;

        size_t Index(Icon icon)
        {
            return static_cast<size_t>(icon.id) - 1;
        }

        // Every size of one icon from `from` down, or none when it's blank. The sizes before `from` stay empty.
        Sized Sizes(const Image& image, size_t from)
        {
            int left = image.width, top = image.height, right = -1, bottom = -1;
            for (int y = 0; y < image.height; ++y)
                for (int x = 0; x < image.width; ++x)
                    if (image.alpha[static_cast<size_t>(y) * image.width + x])
                    {
                        left = std::min(left, x);
                        right = std::max(right, x);
                        top = std::min(top, y);
                        bottom = std::max(bottom, y);
                    }
            if (right < 0)
                return std::nullopt;
            std::array<Image, Levels.size()> sizes;
            for (size_t k = from; k < Levels.size(); ++k)
                sizes[k] = Shrink(image, left, top, right - left + 1, bottom - top + 1, Levels[k]);
            return sizes;
        }

        // Shelves of one size each, left to right, wrapping at AtlasWidth.
        void Pack(const std::vector<Sized>& icons)
        {
            struct Spot
            {
                int x;
                int y;
            };
            const size_t count = icons.size();
            std::vector<std::array<Spot, Levels.size()>> spots(count);
            aspects.assign(count, 0.0f);
            placed.assign(count, {});
            int width = 0;
            int y = Pad;
            for (size_t k = 0; k < Levels.size(); ++k)
            {
                int x = Pad;
                int shelf = 0;
                for (size_t i = 0; i < count; ++i)
                {
                    if (!icons[i])
                        continue;
                    const Image& image = (*icons[i])[k];
                    if (!image.height)
                        continue;
                    if (x + image.width + Pad > AtlasWidth && x > Pad)
                    {
                        x = Pad;
                        y += shelf + Pad;
                        shelf = 0;
                    }
                    spots[i][k] = {x, y};
                    x += image.width + Pad;
                    width = std::max(width, x);
                    shelf = std::max(shelf, image.height);
                }
                y += shelf + Pad;
            }

            const int height = y;
            atlas.width = width;
            atlas.height = height;
            atlas.alpha.assign(static_cast<size_t>(width) * height, 0);
            // White everywhere, even where it's clear, so filtering at the edges doesn't darken a tint.
            atlas.colour.assign(atlas.alpha.size() * 3, 255);
            for (size_t i = 0; i < count; ++i)
            {
                if (!icons[i])
                    continue;
                for (size_t k = 0; k < Levels.size(); ++k)
                {
                    const Image& image = (*icons[i])[k];
                    const auto [x, top] = spots[i][k];
                    for (int row = 0; row < image.height; ++row)
                    {
                        const size_t to = static_cast<size_t>(top + row) * width + x;
                        const size_t from = static_cast<size_t>(row) * image.width;
                        std::memcpy(&atlas.alpha[to], &image.alpha[from], static_cast<size_t>(image.width));
                        if (coloured[i])
                            std::memcpy(&atlas.colour[to * 3], &image.colour[from * 3], static_cast<size_t>(image.width) * 3);
                    }
                    placed[i][k] = {ImVec2(static_cast<float>(x) / width, static_cast<float>(top) / height),
                        ImVec2(static_cast<float>(x + image.width) / width, static_cast<float>(top + image.height) / height),
                        image.height};
                }
                const auto& largest = *std::ranges::find_if(*icons[i], [](const Image& image) { return image.height > 0; });
                aspects[i] = static_cast<float>(largest.width) / static_cast<float>(largest.height);
            }
        }
    }

    Image Shrink(const Image& source, int left, int top, int width, int height, int toHeight)
    {
        Image out;
        out.height = std::min(toHeight, height);
        out.width = std::max(1, static_cast<int>(std::lround(static_cast<double>(out.height) * width / height)));
        out.alpha.resize(static_cast<size_t>(out.width) * out.height);
        out.colour.assign(out.alpha.size() * 3, 255);
        const bool hasColour = source.colour.size() == source.alpha.size() * 3;
        for (int y = 0; y < out.height; ++y)
        {
            const int y0 = top + y * height / out.height;
            const int y1 = std::max(y0 + 1, top + (y + 1) * height / out.height);
            for (int x = 0; x < out.width; ++x)
            {
                const int x0 = left + x * width / out.width;
                const int x1 = std::max(x0 + 1, left + (x + 1) * width / out.width);
                int sum = 0;
                std::array<int64_t, 3> tint{};
                for (int sy = y0; sy < y1; ++sy)
                    for (int sx = x0; sx < x1; ++sx)
                    {
                        const size_t at = static_cast<size_t>(sy) * source.width + sx;
                        const int a = source.alpha[at];
                        sum += a;
                        if (hasColour)
                            for (int k = 0; k < 3; ++k)
                                tint[k] += static_cast<int64_t>(source.colour[at * 3 + k]) * a;
                    }
                const size_t to = static_cast<size_t>(y) * out.width + x;
                out.alpha[to] = static_cast<unsigned char>(sum / ((y1 - y0) * (x1 - x0)));
                if (hasColour && sum > 0)
                    for (int k = 0; k < 3; ++k)
                        out.colour[to * 3 + k] = static_cast<unsigned char>(tint[k] / sum);
            }
        }
        return out;
    }

    bool Add(Icon icon, const Image& image, bool isColoured, bool drawnSmall)
    {
        if (!icon || Ready())
            return false;
        auto sizes = Sizes(image, drawnSmall ? 1 : 0);
        if (!sizes)
            return false;
        const size_t index = Index(icon);
        if (index >= added.size())
        {
            added.resize(index + 1);
            coloured.resize(index + 1);
        }
        added[index] = std::move(sizes);
        coloured[index] = isColoured;
        return true;
    }

    void Finish()
    {
        if (Ready())
            return;
        Pack(added);
        added = {};
        loaded.store(true, std::memory_order_release);
        log::Info("icons {} in the atlas, {} in colour, atlas {}x{}",
            std::ranges::count_if(aspects, [](float aspect) { return aspect > 0; }), std::ranges::count(coloured, true),
            atlas.width, atlas.height);
    }

    void Upload()
    {
        if (registered || !loaded.load(std::memory_order_acquire) || !atlas.width)
            return;
        texture.Create(ImTextureFormat_RGBA32, atlas.width, atlas.height);
        auto* pixels = static_cast<unsigned char*>(texture.GetPixels());
        for (size_t i = 0; i < atlas.alpha.size(); ++i)
        {
            std::memcpy(&pixels[i * 4], &atlas.colour[i * 3], 3);
            pixels[i * 4 + 3] = atlas.alpha[i];
        }
        ImGui::RegisterUserTexture(&texture);
        registered = true;
        atlas.alpha = {};
        atlas.colour = {};
    }

    bool Ready()
    {
        return loaded.load(std::memory_order_acquire);
    }

    bool Has(Icon icon)
    {
        return registered && icon && Index(icon) < aspects.size() && aspects[Index(icon)] > 0;
    }

    ImVec2 Extent(Icon icon, float size)
    {
        if (!Has(icon))
            return ImVec2(0, 0);
        const float aspect = aspects[Index(icon)];
        const float height = size / std::pow(aspect, 0.25f);
        return ImVec2(std::round(height * aspect), std::round(height));
    }

    ImVec2 AtHeight(Icon icon, float height)
    {
        if (!Has(icon))
            return ImVec2(0, 0);
        return ImVec2(std::round(height * aspects[Index(icon)]), std::round(height));
    }

    void Draw(Icon icon, ImVec2 centre, float size, ImU32 colour, float maxWidth, ImDrawList* list)
    {
        ImVec2 extent = Extent(icon, size);
        if (extent.y <= 0)
            return;
        if (maxWidth > 0 && extent.x > maxWidth)
            extent = ImVec2(std::round(maxWidth), std::round(extent.y * maxWidth / extent.x));
        const ImVec2 min(std::round(centre.x - extent.x / 2), std::round(centre.y - extent.y / 2));
        DrawIn(icon, min, ImVec2(min.x + extent.x, min.y + extent.y), colour, list);
    }

    void DrawIn(Icon icon, ImVec2 min, ImVec2 max, ImU32 colour, ImDrawList* list)
    {
        if (!Has(icon) || max.y <= min.y)
            return;
        const auto& sizes = placed[Index(icon)];
        // The smallest size still at least this tall, or the largest there is. Small icons have no 128 size.
        size_t pick = 0;
        while (pick + 1 < sizes.size() && !sizes[pick].height)
            ++pick;
        for (size_t k = pick; k < sizes.size(); ++k)
            if (static_cast<float>(sizes[k].height) >= max.y - min.y)
                pick = k;
        // A coloured icon keeps its own colours and only takes the tint's alpha, so it still dims and fades.
        if (coloured[Index(icon)])
            colour = (colour & IM_COL32_A_MASK) | (IM_COL32_WHITE & ~IM_COL32_A_MASK);
        (list ? list : ImGui::GetForegroundDrawList())
            ->AddImage(texture.GetTexRef(), min, max, sizes[pick].uvMin, sizes[pick].uvMax, colour);
    }
}
