#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace xt::scan
{
    // IDA style, with ?? for any byte. Searches the exe's .text only. More than one hit is a miss.

    // Where the pattern matches, when it matches exactly once. `matches` gets how many times it did, for the log.
    // Nothing is logged here, so the caller can name what it looked for.
    std::optional<uintptr_t> Find(std::string_view pattern, int* matches = nullptr);

    // For code that loads a global through a rip-relative operand. Code touching a global shows up
    // many times, so any number of hits is fine as long as they all point at the same address.
    std::optional<uintptr_t> Global(std::string_view name, std::string_view pattern, int dispOffset, int length);

    // Target of the rip-relative operand at `at + offset` in an instruction `length` bytes long.
    uintptr_t Rip(uintptr_t at, int offset, int length);

    // A UTF-16 string with its terminating zero, anywhere in the exe. Empty when missing or found twice.
    std::optional<uintptr_t> WideString(std::wstring_view text);

    // Every rip-relative LEA in .text that loads this address.
    std::vector<uintptr_t> LeasTo(uintptr_t target);

    // The first match of the pattern between `from` and `from + window`, which must lie in .text.
    std::optional<uintptr_t> Near(uintptr_t from, size_t window, std::string_view pattern);

    bool InText(uintptr_t address);
    uintptr_t ImageBase();
}
