#include "picture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <imgui.h>

#include "png.h"

namespace offline
{
    namespace
    {
        using Colour = std::array<float, 3>;

        float Edge(ImVec2 a, ImVec2 b, float x, float y)
        {
            return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
        }

        // Two triangles that share an edge must not both draw the pixels on it, or it shows as a line when they're
        // see-through. A GPU gives them to the top or left one.
        bool TopLeft(ImVec2 from, ImVec2 to, float area)
        {
            const float side = area > 0 ? 1.0f : -1.0f;
            const float x = (to.x - from.x) * side;
            const float y = (to.y - from.y) * side;
            return y < 0 || (y == 0 && x > 0);
        }

        std::array<float, 4> Sample(const ImTextureData& texture, float u, float v)
        {
            const float x = u * static_cast<float>(texture.Width) - 0.5f;
            const float y = v * static_cast<float>(texture.Height) - 0.5f;
            const int left = static_cast<int>(std::floor(x));
            const int top = static_cast<int>(std::floor(y));
            const float across = x - static_cast<float>(left);
            const float down = y - static_cast<float>(top);
            std::array<float, 4> sum{};
            for (int corner = 0; corner < 4; ++corner)
            {
                const bool right = (corner & 1) != 0;
                const bool low = (corner >> 1) != 0;
                const int px = std::clamp(left + (right ? 1 : 0), 0, texture.Width - 1);
                const int py = std::clamp(top + (low ? 1 : 0), 0, texture.Height - 1);
                const float share = (right ? across : 1 - across) * (low ? down : 1 - down) / 255.0f;
                const unsigned char* pixel = texture.Pixels + (py * texture.Width + px) * texture.BytesPerPixel;
                for (int c = 0; c < 4; ++c)
                    // A one byte texture is white with only its alpha kept.
                    sum[c] += share * static_cast<float>(texture.BytesPerPixel == 4 ? pixel[c] : c == 3 ? pixel[0] : 255);
            }
            return sum;
        }

        void Triangle(const std::array<ImDrawVert, 3>& corners, const ImVec4& clip, const ImTextureData* texture, Picture& picture)
        {
            const ImVec2 a = corners[0].pos;
            const ImVec2 b = corners[1].pos;
            const ImVec2 c = corners[2].pos;
            const float area = Edge(a, b, c.x, c.y);
            if (std::abs(area) < 1e-6f)
                return;
            const std::array<bool, 3> owns = {TopLeft(b, c, area), TopLeft(c, a, area), TopLeft(a, b, area)};
            const int left = std::max({0, static_cast<int>(clip.x), static_cast<int>(std::min({a.x, b.x, c.x})) - 1});
            const int top = std::max({0, static_cast<int>(clip.y), static_cast<int>(std::min({a.y, b.y, c.y})) - 1});
            const int right = std::min({picture.width, static_cast<int>(clip.z), static_cast<int>(std::max({a.x, b.x, c.x})) + 2});
            const int bottom = std::min({picture.height, static_cast<int>(clip.w), static_cast<int>(std::max({a.y, b.y, c.y})) + 2});
            for (int y = top; y < bottom; ++y)
                for (int x = left; x < right; ++x)
                {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const std::array<float, 3> share = {Edge(b, c, px, py) / area, Edge(c, a, px, py) / area,
                        Edge(a, b, px, py) / area};
                    bool inside = true;
                    for (int k = 0; k < 3; ++k)
                        inside = inside && (share[k] > 0 || (share[k] == 0 && owns[k]));
                    if (!inside)
                        continue;
                    std::array<float, 4> colour{};
                    ImVec2 uv;
                    for (int k = 0; k < 3; ++k)
                    {
                        for (int n = 0; n < 4; ++n)
                            colour[n] += share[k] * static_cast<float>((corners[k].col >> (8 * n)) & 255) / 255.0f;
                        uv.x += share[k] * corners[k].uv.x;
                        uv.y += share[k] * corners[k].uv.y;
                    }
                    if (texture && texture->Pixels)
                    {
                        const auto sampled = Sample(*texture, uv.x, uv.y);
                        for (int n = 0; n < 4; ++n)
                            colour[n] *= sampled[n];
                    }
                    const size_t at = static_cast<size_t>(y) * picture.width + x;
                    if (!picture.alpha.empty())
                        picture.alpha[at] += (1 - picture.alpha[at]) * colour[3];
                    float* pixel = &picture.pixels[at * 3];
                    for (int n = 0; n < 3; ++n)
                        pixel[n] += (colour[n] - pixel[n]) * colour[3];
                }
        }

        float Random(int x, int y, uint32_t seed)
        {
            uint32_t value = static_cast<uint32_t>(x) * 0x9E3779B1u ^ static_cast<uint32_t>(y) * 0x85EBCA77u ^ seed;
            value = (value ^ value >> 15) * 0x2C1B3C6Du;
            value = (value ^ value >> 12) * 0x297A2D39u;
            return static_cast<float>(value ^ value >> 15) / 4294967296.0f;
        }

        // From -1 to 1, one random point every `cell` pixels and smooth between.
        float Noise(float x, float y, float cell, uint32_t seed)
        {
            const float column = std::floor(x / cell);
            const float row = std::floor(y / cell);
            const float across = x / cell - column;
            const float down = y / cell - row;
            const int c = static_cast<int>(column);
            const int r = static_cast<int>(row);
            const float above = std::lerp(Random(c, r, seed), Random(c + 1, r, seed), across);
            const float below = std::lerp(Random(c, r + 1, seed), Random(c + 1, r + 1, seed), across);
            return std::lerp(above, below, down) * 2 - 1;
        }
    }

    Picture Backdrop(const std::string& kind, int width, int height)
    {
        Picture picture{width, height, {}, {}};
        picture.pixels.assign(static_cast<size_t>(width) * height * 3, 0.16f);
        if (kind.empty())
            return picture;

        // A sky with four rows of hills, bright and busy or dark, which is what text over a game has to stand up to.
        const bool day = kind == "day";
        const Colour high = day ? Colour{118, 164, 210} : Colour{10, 14, 24};
        const Colour low = day ? Colour{232, 226, 205} : Colour{44, 50, 66};
        const std::array<Colour, 4> hills = day ? std::array<Colour, 4>{{{150, 165, 170}, {112, 130, 120}, {92, 104, 70}, {128, 116, 78}}}
                                                : std::array<Colour, 4>{{{30, 36, 48}, {22, 27, 34}, {16, 19, 22}, {24, 21, 18}}};
        const Colour sun = {150, 142, 120};

        std::vector<std::array<float, 4>> ridges(static_cast<size_t>(width));
        for (int x = 0; x < width; ++x)
            for (int i = 0; i < 4; ++i)
            {
                const float across = static_cast<float>(x) / static_cast<float>(width);
                float wave = 0;
                for (int k = 0; k < 7; ++k)
                    wave += std::sin(across * static_cast<float>(3 + 5 * k) * (1 + 0.3f * static_cast<float>(i)) + Random(i, k, 3) * 6) /
                            (static_cast<float>(k) + 1.5f);
                ridges[x][i] = 0.36f + 0.15f * static_cast<float>(i) + wave * (0.05f - 0.006f * static_cast<float>(i)) +
                               Noise(static_cast<float>(x), 0, 9, 11 + i) * (0.01f + 0.006f * static_cast<float>(i));
            }
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const float across = static_cast<float>(x) / static_cast<float>(width);
                const float down = static_cast<float>(y) / static_cast<float>(height);
                const float rough = 1 + (Noise(static_cast<float>(x), static_cast<float>(y), 6, 21) * 0.23f +
                                            Noise(static_cast<float>(x), static_cast<float>(y), 2, 22) * 0.15f) *
                                            (0.4f + down);
                const float glare = std::hypot((across - 0.82f) * static_cast<float>(width) / static_cast<float>(height), down - 0.16f) * 5;
                const float sky = std::pow(std::min(down * 1.9f, 1.0f), 1.2f);
                for (int n = 0; n < 3; ++n)
                {
                    float value = std::lerp(high[n], low[n], sky);
                    for (int i = 0; i < 4; ++i)
                        if (down > ridges[x][i])
                            value = hills[i][n] * (1 - 0.35f * std::clamp((down - 0.36f - 0.15f * static_cast<float>(i)) * 2, 0.0f, 1.0f));
                    value *= rough;
                    if (day)
                        value += std::exp(-glare * glare) * sun[n];
                    picture.pixels[(static_cast<size_t>(y) * width + x) * 3 + n] = std::clamp(value / 255.0f, 0.0f, 1.0f);
                }
            }
        return picture;
    }

    Picture Clear(int width, int height)
    {
        const size_t count = static_cast<size_t>(width) * height;
        return {width, height, std::vector<float>(count * 3), std::vector<float>(count)};
    }

    void Rasterise(const ImDrawData* data, Picture& picture)
    {
        for (const ImDrawList* list : data->CmdLists)
            for (const ImDrawCmd& command : list->CmdBuffer)
            {
                if (command.UserCallback)
                    continue;
                for (unsigned int i = 0; i + 2 < command.ElemCount; i += 3)
                {
                    std::array<ImDrawVert, 3> corners;
                    for (unsigned int k = 0; k < 3; ++k)
                    {
                        const ImDrawIdx index = list->IdxBuffer[static_cast<int>(command.IdxOffset + i + k)];
                        corners[k] = list->VtxBuffer[static_cast<int>(command.VtxOffset + index)];
                    }
                    Triangle(corners, command.ClipRect, command.TexRef._TexData, picture);
                }
            }
    }

    bool Save(const Picture& picture, const std::filesystem::path& file)
    {
        std::vector<unsigned char> pixels(static_cast<size_t>(picture.width) * picture.height * 4, 255);
        const auto byte = [](float value) { return static_cast<unsigned char>(std::clamp(value, 0.0f, 1.0f) * 255 + 0.5f); };
        for (size_t i = 0; i < pixels.size() / 4; ++i)
        {
            // Over nothing the colours come out already multiplied by their alpha, and a PNG wants them without.
            const float alpha = picture.alpha.empty() ? 1.0f : picture.alpha[i];
            for (size_t n = 0; n < 3; ++n)
                pixels[i * 4 + 2 - n] = alpha > 0 ? byte(picture.pixels[i * 3 + n] / alpha) : 0;
            pixels[i * 4 + 3] = byte(alpha);
        }
        return sandbox::png::Save(pixels, picture.width, picture.height, file);
    }
}
