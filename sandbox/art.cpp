#include "art.h"

#include <algorithm>
#include <cmath>

namespace sandbox::art
{
    namespace
    {
        constexpr int Size = 96;

        // A picture from a function that says how solid each point is, with x and y from -1 to 1.
        template <class Shape>
        xt::ui::icons::Image Drawn(int width, int height, Shape shape)
        {
            xt::ui::icons::Image image;
            image.width = width;
            image.height = height;
            image.alpha.resize(static_cast<size_t>(width) * height);
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width) * 2.0f - 1.0f;
                    const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height) * 2.0f - 1.0f;
                    image.alpha[static_cast<size_t>(y) * width + x] =
                        static_cast<unsigned char>(std::clamp(shape(u, v), 0.0f, 1.0f) * 255.0f);
                }
            return image;
        }

        // 1 inside the edge and 0 outside, with a soft pixel between.
        float Inside(float distance)
        {
            return 0.5f - distance * Size / 4.0f;
        }
    }

    xt::ui::icons::Icon At(int index)
    {
        const int count = static_cast<int>(Icon::Count) - xt::ui::icons::FirstFree;
        return static_cast<Icon>(xt::ui::icons::FirstFree + index % count);
    }

    void Load()
    {
        using xt::ui::icons::Add;
        Add(Icon::Disc, Drawn(Size, Size, [](float u, float v) { return Inside(std::hypot(u, v) - 0.9f); }));
        Add(Icon::Ring, Drawn(Size, Size, [](float u, float v) { return Inside(std::abs(std::hypot(u, v) - 0.7f) - 0.18f); }));
        Add(Icon::Diamond, Drawn(Size, Size, [](float u, float v) { return Inside(std::abs(u) + std::abs(v) - 0.95f); }));
        Add(Icon::Wide, Drawn(Size * 2, Size, [](float u, float v) { return Inside(std::max(std::abs(u) - 0.95f, std::abs(v) - 0.6f)); }));

        auto photo = Drawn(Size, Size, [](float u, float v) { return Inside(std::max(std::abs(u), std::abs(v)) - 0.9f); });
        photo.colour.resize(photo.alpha.size() * 3);
        for (int y = 0; y < Size; ++y)
            for (int x = 0; x < Size; ++x)
            {
                unsigned char* pixel = &photo.colour[(static_cast<size_t>(y) * Size + x) * 3];
                pixel[0] = static_cast<unsigned char>(40 + x * 2);
                pixel[1] = static_cast<unsigned char>(200 - y);
                pixel[2] = static_cast<unsigned char>(90 + y);
            }
        Add(Icon::Photo, photo, true);
        xt::ui::icons::Finish();
    }
}
