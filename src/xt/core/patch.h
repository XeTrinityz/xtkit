#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace xt::patch
{
    // Writes over the game's code. The caller makes sure nothing is running those bytes.
    void Write(uint8_t* at, const uint8_t* bytes, size_t size);

    // A few bytes of the game's code swapped for the mod's own while a feature is on. The owner puts the game's bytes
    // back with Apply(false) before the mod unloads.
    class Patch
    {
    public:
        // Finds the pattern in the game's code, where it must match once. The patch replaces `bytes.size()` bytes at
        // `offset` from the match. `loss` says in the log what stops working on a miss.
        bool Find(std::string_view name, std::string_view pattern, ptrdiff_t offset, std::vector<uint8_t> bytes,
            std::string_view loss);

        // Whether Find found it.
        bool Found() const;

        // Any thread. Writes the mod's bytes or the game's own. Before Find, it's remembered and applied once found.
        void Apply(bool on);

    private:
        uint8_t* at = nullptr;
        std::vector<uint8_t> original;
        std::vector<uint8_t> replacement;
        std::atomic<bool> applied = false;
        std::atomic<bool> wanted = false;
    };
}
