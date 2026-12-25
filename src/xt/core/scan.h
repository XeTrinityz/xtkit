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

    // Find, with a warning in the log on a miss. `what` names the thing looked for and `loss` says what stops working
    // without it, like "scan: weapon dirt not found, Always Clean won't work".
    std::optional<uintptr_t> Need(std::string_view what, std::string_view pattern, std::string_view loss);

    // Global, with the same warning in place of its own lines.
    std::optional<uintptr_t> NeedGlobal(std::string_view what, std::string_view pattern, int dispOffset, int length,
        std::string_view loss);

    // Every 8-byte slot in the exe's .rdata that holds `value`, like each vtable that lists a function.
    std::vector<uintptr_t> Pointers(uintptr_t value);

    // How many Need and NeedGlobal calls there were so far and how many of them missed, for a line in the log once a
    // mod has looked for everything.
    struct Tally
    {
        int needed = 0;
        int missed = 0;
    };
    Tally Needed();

    // Whether a Need or NeedGlobal for `what` missed, so a row that depends on it can lock. Any thread, and cheap while
    // nothing has missed.
    bool Missed(std::string_view what);

    bool InText(uintptr_t address);
    uintptr_t ImageBase();
}
