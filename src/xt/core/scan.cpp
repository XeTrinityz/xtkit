#include "xt/core/scan.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <windows.h>

#include "xt/core/log.h"

namespace xt::scan
{
    namespace
    {
        struct Range
        {
            const uint8_t* begin = nullptr;
            const uint8_t* end = nullptr;
        };

        std::atomic<int> needed = 0;
        std::atomic<int> missed = 0;
        std::mutex missLock;
        std::vector<std::string> misses;

        void Miss(std::string_view what)
        {
            std::scoped_lock guard(missLock);
            misses.emplace_back(what);
            ++missed;
        }

        // One of the exe's sections by name, or an empty range.
        Range Section(const char* name)
        {
            const auto base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
            const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            const auto* section = IMAGE_FIRST_SECTION(nt);
            for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
                if (std::strncmp(reinterpret_cast<const char*>(section->Name), name, IMAGE_SIZEOF_SHORT_NAME) == 0)
                    return Range{base + section->VirtualAddress,
                        base + section->VirtualAddress + section->Misc.VirtualSize};
            return Range{};
        }

        const Range& Text()
        {
            static const Range range = Section(".text");
            return range;
        }

        Range Image()
        {
            const auto base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
            const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            return Range{base, base + nt->OptionalHeader.SizeOfImage};
        }

        bool Matches(const uint8_t* at, const std::vector<int>& bytes)
        {
            for (size_t i = 0; i < bytes.size(); ++i)
                if (bytes[i] >= 0 && at[i] != bytes[i])
                    return false;
            return true;
        }

        // -1 is a wildcard.
        std::vector<int> Parse(std::string_view pattern)
        {
            std::vector<int> bytes;
            for (size_t i = 0; i < pattern.size();)
            {
                if (pattern[i] == ' ')
                {
                    ++i;
                    continue;
                }
                if (pattern[i] == '?')
                {
                    bytes.push_back(-1);
                    while (i < pattern.size() && pattern[i] == '?')
                        ++i;
                    continue;
                }
                bytes.push_back(std::stoi(std::string(pattern.substr(i, 2)), nullptr, 16));
                i += 2;
            }
            return bytes;
        }

        std::vector<uintptr_t> All(std::string_view pattern)
        {
            std::vector<uintptr_t> hits;
            const auto bytes = Parse(pattern);
            const auto& text = Text();
            if (bytes.empty() || bytes[0] < 0 || !text.begin)
                return hits;

            const auto first = static_cast<uint8_t>(bytes[0]);
            const auto last = text.end - bytes.size();
            for (auto at = text.begin; at <= last;)
            {
                at = static_cast<const uint8_t*>(std::memchr(at, first, last - at + 1));
                if (!at)
                    break;

                bool match = true;
                for (size_t i = 1; i < bytes.size(); ++i)
                    if (bytes[i] >= 0 && at[i] != bytes[i])
                    {
                        match = false;
                        break;
                    }
                if (match)
                    hits.push_back(reinterpret_cast<uintptr_t>(at));
                ++at;
            }
            return hits;
        }
    }

    std::optional<uintptr_t> Find(std::string_view pattern, int* matches)
    {
        const auto hits = All(pattern);
        if (matches)
            *matches = static_cast<int>(hits.size());
        if (hits.size() != 1)
            return std::nullopt;
        return hits[0];
    }

    std::optional<uintptr_t> WideString(std::wstring_view text)
    {
        std::vector<uint8_t> bytes(reinterpret_cast<const uint8_t*>(text.data()),
            reinterpret_cast<const uint8_t*>(text.data() + text.size()));
        bytes.insert(bytes.end(), {0, 0});
        // Walk the sections, since the gaps between them aren't mapped.
        const auto image = Image();
        const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image.begin);
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image.begin + dos->e_lfanew);
        const auto* section = IMAGE_FIRST_SECTION(nt);
        std::optional<uintptr_t> found;
        for (WORD s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++section)
        {
            const auto begin = image.begin + section->VirtualAddress;
            const auto size = std::min<size_t>(section->Misc.VirtualSize, section->SizeOfRawData);
            if (size < bytes.size() || !(section->Characteristics & IMAGE_SCN_MEM_READ))
                continue;
            const auto last = begin + size - bytes.size();
            // UTF-16 strings are 2-byte aligned.
            for (auto at = begin; at <= last; at += 2)
                if (at[0] == bytes[0] && std::memcmp(at, bytes.data(), bytes.size()) == 0)
                {
                    if (found)
                        return std::nullopt;
                    found = reinterpret_cast<uintptr_t>(at);
                }
        }
        return found;
    }

    std::vector<uintptr_t> LeasTo(uintptr_t target)
    {
        std::vector<uintptr_t> hits;
        const auto& text = Text();
        if (!text.begin)
            return hits;
        // REX.W or REX.WR, 8D, then a modrm with mod 00 and rm 101 for rip-relative.
        for (auto at = text.begin; at + 7 <= text.end; ++at)
        {
            if ((at[0] != 0x48 && at[0] != 0x4C) || at[1] != 0x8D || (at[2] & 0xC7) != 0x05)
                continue;
            const auto address = reinterpret_cast<uintptr_t>(at);
            if (Rip(address, 3, 7) == target)
                hits.push_back(address);
        }
        return hits;
    }

    std::optional<uintptr_t> Near(uintptr_t from, size_t window, std::string_view pattern)
    {
        const auto bytes = Parse(pattern);
        const auto& text = Text();
        const auto begin = reinterpret_cast<const uint8_t*>(from);
        if (bytes.empty() || begin < text.begin)
            return std::nullopt;
        const auto end = std::min(begin + window, text.end - bytes.size());
        for (auto at = begin; at <= end; ++at)
            if (Matches(at, bytes))
                return reinterpret_cast<uintptr_t>(at);
        return std::nullopt;
    }

    uintptr_t ImageBase()
    {
        return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    }

    bool InText(uintptr_t address)
    {
        const auto& text = Text();
        return address >= reinterpret_cast<uintptr_t>(text.begin) && address < reinterpret_cast<uintptr_t>(text.end);
    }

    uintptr_t Rip(uintptr_t at, int offset, int length)
    {
        int32_t displacement;
        std::memcpy(&displacement, reinterpret_cast<const void*>(at + offset), sizeof(displacement));
        return at + length + displacement;
    }

    std::optional<uintptr_t> Global(std::string_view name, std::string_view pattern, int dispOffset, int length)
    {
        const auto hits = All(pattern);
        if (hits.empty())
        {
            log::Error("scan {} missed", name);
            return std::nullopt;
        }

        const auto target = Rip(hits[0], dispOffset, length);
        for (const auto hit : hits)
            if (Rip(hit, dispOffset, length) != target)
            {
                log::Error("scan {} ambiguous", name);
                return std::nullopt;
            }

        log::Info("scan {} at +{:#x} ({} hits)", name, target - ImageBase(), hits.size());
        return target;
    }

    std::optional<uintptr_t> Need(std::string_view what, std::string_view pattern, std::string_view loss)
    {
        ++needed;
        int matches = 0;
        const auto found = Find(pattern, &matches);
        if (found)
            return found;
        Miss(what);
        if (matches == 0)
            log::Warn("scan: {} not found, {}", what, loss);
        else
            log::Warn("scan: {} matched {} times, {}", what, matches, loss);
        return std::nullopt;
    }

    std::optional<uintptr_t> NeedGlobal(std::string_view what, std::string_view pattern, int dispOffset, int length,
        std::string_view loss)
    {
        ++needed;
        const auto hits = All(pattern);
        std::optional<uintptr_t> target;
        if (!hits.empty())
        {
            target = Rip(hits[0], dispOffset, length);
            for (const auto hit : hits)
                if (Rip(hit, dispOffset, length) != *target)
                {
                    target.reset();
                    break;
                }
        }
        if (target)
            return target;
        Miss(what);
        if (hits.empty())
            log::Warn("scan: {} not found, {}", what, loss);
        else
            log::Warn("scan: {} names more than one address, {}", what, loss);
        return std::nullopt;
    }

    std::vector<uintptr_t> Pointers(uintptr_t value)
    {
        std::vector<uintptr_t> found;
        const Range data = Section(".rdata");
        for (auto at = data.begin; at && at + sizeof(value) <= data.end; at += sizeof(value))
            if (std::memcmp(at, &value, sizeof(value)) == 0)
                found.push_back(reinterpret_cast<uintptr_t>(at));
        return found;
    }

    Tally Needed()
    {
        return {needed.load(), missed.load()};
    }

    bool Missed(std::string_view what)
    {
        if (missed.load(std::memory_order_relaxed) == 0)
            return false;
        std::scoped_lock guard(missLock);
        return std::find(misses.begin(), misses.end(), what) != misses.end();
    }
}
