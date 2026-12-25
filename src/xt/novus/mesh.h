#pragma once

#include <imgui.h>

#include <array>
#include <cstdint>
#include <cstring>

// Keeps the vertices a draw added to a list, and adds them again for as long as everything the draw is made from stays
// the same. A glyph or a gradient costs far more to work out than to copy. Render thread only.
namespace xt::novus::mesh {

// The draws that are kept.
inline constexpr uint32_t kGlyph = 1;
inline constexpr uint32_t kRadial = 2;
inline constexpr uint32_t kGlass = 3;
inline constexpr uint32_t kPin = 4;

// Everything a draw is made from. Two draws with equal keys must add the same vertices, so each thing the draw reads
// goes in, down to where it is on the screen.
class Key {
public:
    // Starts with what the list brings. That's its edge softness, its flags, and where the atlas keeps the white pixel
    // and its lines.
    // `kind` keeps one sort of draw apart from another.
    Key(const ImDrawList* dl, uint32_t kind);

    Key& operator<<(uint32_t value) {
        if (count < words.size()) words[count] = value;
        ++count;
        return *this;
    }
    Key& operator<<(int value) { return *this << static_cast<uint32_t>(value); }
    Key& operator<<(float value) {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        return *this << bits;
    }
    Key& operator<<(ImVec2 value) { return *this << value.x << value.y; }

    // False for one with more in it than fits, which is never kept.
    [[nodiscard]] bool Fits() const { return count <= words.size(); }
    [[nodiscard]] uint64_t Hash() const;
    [[nodiscard]] bool operator==(const Key& other) const {
        return count == other.count && std::memcmp(words.data(), other.words.data(), count * sizeof(uint32_t)) == 0;
    }

private:
    std::array<uint32_t, 48> words;
    size_t count = 0;
};

// Around a draw. Adds the kept vertices when there are any, and otherwise keeps what the caller draws before it goes.
//     if (const mesh::Kept kept(dl, key); !kept) Draw(dl);
class Kept {
public:
    Kept(ImDrawList* dl, const Key& key);
    ~Kept();
    Kept(const Kept&) = delete;
    Kept& operator=(const Kept&) = delete;

    // True when the vertices are on the list already.
    explicit operator bool() const { return replayed; }

private:
    ImDrawList* dl;
    const Key& key;
    uint64_t hash = 0;
    bool replayed = false;
    bool record = false;
    int firstVertex = 0;
    int firstIndex = 0;
    int commands = 0;
    unsigned int base = 0;
    unsigned int offset = 0;
};

}  // namespace xt::novus::mesh
