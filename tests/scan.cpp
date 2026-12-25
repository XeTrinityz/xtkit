#include "xt/core/scan.h"

#include <cstdint>
#include <cstdio>

using namespace xt;

// The scanner only looks in the exe's own code, so the bytes it has to find are put there.
#pragma section(".text")
#define IN_TEXT __declspec(allocate(".text")) extern const uint8_t

IN_TEXT Once[] = {0xC7, 0x5A, 0x19, 0xE3, 0x01, 0x77, 0x02, 0x9D};
IN_TEXT Twice[] = {0xC7, 0x5A, 0x19, 0xE4, 0x01, 0xCC, 0xC7, 0x5A, 0x19, 0xE4, 0x02, 0xCC};
// Two loads of the same address, 27 bytes in, then two of different ones.
IN_TEXT Same[] = {0xC7, 0x5A, 0x19, 0xE5, 0x48, 0x8D, 0x0D, 0x10, 0, 0, 0, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0xC7, 0x5A, 0x19, 0xE5, 0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0xCC};
IN_TEXT Split[] = {0xC7, 0x5A, 0x19, 0xE6, 0x48, 0x8D, 0x0D, 0x10, 0, 0, 0, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0xC7, 0x5A, 0x19, 0xE6, 0x48, 0x8D, 0x0D, 0x10, 0, 0, 0, 0xCC};
IN_TEXT Back[] = {0xE8, 0xFB, 0xFF, 0xFF, 0xFF};

namespace
{
    int failed = 0;

    void Check(bool ok, const char* what)
    {
        if (ok)
            return;
        std::printf("FAIL %s\n", what);
        ++failed;
    }

    uintptr_t At(const uint8_t* bytes)
    {
        return reinterpret_cast<uintptr_t>(bytes);
    }
}

int main()
{
    int matches = -1;
    Check(scan::Find("C7 5A 19 E3 01 77 02 9D", &matches) == At(Once) && matches == 1, "finds a pattern that's there once");
    Check(scan::Find("C7 5A 19 E3 ?? 77 ? 9D") == At(Once), "takes ?? and ? for any byte");
    Check(!scan::Find("C7 5A 19 E3 01 78", &matches) && matches == 0, "a wrong byte is a miss");
    Check(!scan::Find("C7 5A 19 E4", &matches) && matches == 2, "two matches are a miss");
    Check(!scan::Find(""), "an empty pattern is a miss");

    Check(scan::Near(At(Twice) + 1, sizeof(Twice), "C7 5A 19 E4") == At(Twice) + 6, "Near takes the first match after the start");
    Check(!scan::Near(At(Twice) + 1, 4, "C7 5A 19 E4"), "Near stops at the window");

    Check(scan::Global("same", "C7 5A 19 E5 48 8D 0D ?? ?? ?? ??", 7, 11) == At(Same) + 27, "loads of one address agree");
    Check(!scan::Global("split", "C7 5A 19 E6 48 8D 0D ?? ?? ?? ??", 7, 11), "loads of two addresses are a miss");
    Check(scan::Rip(At(Back), 1, 5) == At(Back), "Rip goes backwards");

    Check(!scan::Missed("gone"), "nothing has missed yet");
    Check(!scan::Need("gone", "C7 5A 19 E7", "nothing works"), "Need misses");
    Check(scan::Missed("gone") && !scan::Missed("other"), "a miss is remembered by name");
    Check(scan::Need("once", "C7 5A 19 E3", "nothing works") == At(Once), "Need finds");
    Check(scan::Needed().needed == 2 && scan::Needed().missed == 1, "the tally counts both");

    return failed ? 1 : 0;
}
