#include "xt/novus/mesh.h"

#include <imgui_internal.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace xt::novus::mesh {
namespace {

// A mesh nothing asked for in this many frames goes.
constexpr int kLinger = 120;
// Past this much, everything the last frames didn't use goes at once.
constexpr size_t kMostBytes = 16u << 20;

struct Entry {
    Key key;
    std::vector<ImDrawVert> vertices;
    // From the mesh's first vertex.
    std::vector<ImDrawIdx> indices;
    int used = 0;
};

std::unordered_map<uint64_t, Entry> g_kept;
size_t g_bytes = 0;
// What wasn't kept this frame and the frame before. Only a draw that comes twice running is kept, so one that changes
// every frame, like a glyph mid-fade, costs nothing more than it did.
std::vector<uint64_t> g_missed;
std::vector<uint64_t> g_missedBefore;
int g_frame = -1;

size_t Bytes(const Entry& entry) {
    return entry.vertices.size() * sizeof(ImDrawVert) + entry.indices.size() * sizeof(ImDrawIdx);
}

void NewFrame(int frame) {
    // A new ImGui context counts from the start again, and what the last one kept would never be old enough to go.
    if (frame < g_frame) {
        g_kept.clear();
        g_missed.clear();
        g_bytes = 0;
    }
    g_missedBefore.swap(g_missed);
    g_missed.clear();
    std::ranges::sort(g_missedBefore);
    const int linger = g_bytes > kMostBytes ? 1 : kLinger;
    if (frame % 16 == 0 || linger == 1)
        std::erase_if(g_kept, [&](const auto& each) {
            if (frame - each.second.used <= linger) return false;
            g_bytes -= Bytes(each.second);
            return true;
        });
    g_frame = frame;
}

}  // namespace

Key::Key(const ImDrawList* dl, uint32_t kind) {
    const ImDrawListSharedData* shared = dl->_Data;
    *this << kind << static_cast<uint32_t>(dl->Flags) << dl->_FringeScale << shared->TexUvWhitePixel
          << shared->CircleTessellationMaxError << shared->CurveTessellationMaxError;
    // A new atlas texture moves the white pixel and the lines a thin stroke is drawn with, and it has a new number.
    *this << (shared->FontAtlas && shared->FontAtlas->TexData ? shared->FontAtlas->TexData->UniqueID : 0);
    if (const ImVec4* lines = shared->TexUvLines) *this << lines[1].x << lines[1].y << lines[1].z << lines[1].w;
}

uint64_t Key::Hash() const {
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < count && i < words.size(); ++i) hash = (hash ^ words[i]) * 0x100000001B3ull;
    return hash;
}

Kept::Kept(ImDrawList* list, const Key& from) : dl(list), key(from) {
    if (!key.Fits()) return;
    const int frame = ImGui::GetFrameCount();
    if (frame != g_frame) NewFrame(frame);

    hash = key.Hash();
    if (const auto found = g_kept.find(hash); found != g_kept.end()) {
        Entry& entry = found->second;
        // Another draw with the same hash. It's left to be drawn each time.
        if (!(entry.key == key)) return;
        entry.used = frame;
        const int vertices = static_cast<int>(entry.vertices.size()), indices = static_cast<int>(entry.indices.size());
        dl->PrimReserve(indices, vertices);
        // Read after the reserve, which starts a new command when the list is out of indices.
        const unsigned int first = dl->_VtxCurrentIdx;
        std::memcpy(dl->_VtxWritePtr, entry.vertices.data(), entry.vertices.size() * sizeof(ImDrawVert));
        for (int i = 0; i < indices; ++i)
            dl->_IdxWritePtr[i] = static_cast<ImDrawIdx>(first + entry.indices[static_cast<size_t>(i)]);
        dl->_VtxWritePtr += vertices;
        dl->_IdxWritePtr += indices;
        dl->_VtxCurrentIdx += static_cast<unsigned int>(vertices);
        replayed = true;
        return;
    }
    if (!std::ranges::binary_search(g_missedBefore, hash)) {
        g_missed.push_back(hash);
        return;
    }
    record = true;
    firstVertex = dl->VtxBuffer.Size;
    firstIndex = dl->IdxBuffer.Size;
    commands = dl->CmdBuffer.Size;
    base = dl->_VtxCurrentIdx;
    offset = dl->_CmdHeader.VtxOffset;
}

Kept::~Kept() {
    if (!record) return;
    // A draw that ran the list out of indices is in two commands, and its indices don't count from one place.
    if (dl->CmdBuffer.Size != commands || dl->_CmdHeader.VtxOffset != offset) return;
    Entry entry{key, {}, {}, g_frame};
    entry.vertices.assign(dl->VtxBuffer.Data + firstVertex, dl->VtxBuffer.Data + dl->VtxBuffer.Size);
    entry.indices.reserve(static_cast<size_t>(dl->IdxBuffer.Size - firstIndex));
    for (int i = firstIndex; i < dl->IdxBuffer.Size; ++i)
        entry.indices.push_back(static_cast<ImDrawIdx>(dl->IdxBuffer[i] - base));
    g_bytes += Bytes(entry);
    g_kept.insert_or_assign(hash, std::move(entry));
}

}  // namespace xt::novus::mesh
