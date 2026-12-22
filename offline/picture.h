#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct ImDrawData;

namespace offline
{
    // A frame drawn on the CPU, red, green and blue from 0 to 1.
    struct Picture
    {
        int width = 0;
        int height = 0;
        std::vector<float> pixels;
    };

    // What's behind the menu: "day", "night" or empty for plain grey. The same picture every time.
    Picture Backdrop(const std::string& kind, int width, int height);
    void Rasterise(const ImDrawData* data, Picture& picture);
    bool Save(const Picture& picture, const std::filesystem::path& file);
}
