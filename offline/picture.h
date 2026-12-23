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
        // How much of each pixel is covered. Empty for a picture with something behind it everywhere.
        std::vector<float> alpha;
    };

    // What's behind the menu: "day", "night" or empty for plain grey. The same picture every time.
    Picture Backdrop(const std::string& kind, int width, int height);
    // Nothing behind the menu at all. What's drawn on it keeps its own alpha.
    Picture Clear(int width, int height);
    void Rasterise(const ImDrawData* data, Picture& picture);
    bool Save(const Picture& picture, const std::filesystem::path& file);
}
