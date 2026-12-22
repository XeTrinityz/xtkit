#pragma once

#include <filesystem>
#include <vector>

namespace sandbox::png
{
    // Rows from the top, four bytes a pixel, blue first. The thread needs COM.
    bool Save(std::vector<unsigned char>& pixels, int width, int height, const std::filesystem::path& file);
}
