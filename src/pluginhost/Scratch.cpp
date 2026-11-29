#include "Scratch.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace obc::pluginhost {

CallScope::Observer CallScope::observer = nullptr;

namespace {

struct Arena {
    std::vector<std::unique_ptr<unsigned char[]>> blocks;
    std::vector<size_t> sizes;
    size_t block = 0, used = 0;
    int depth = 0;
};

thread_local Arena t_arena;

} // namespace

void *Scratch::allocate(size_t bytes, size_t align)
{
    Arena &a = t_arena;
    if (align == 0 || (align & (align - 1)))
        align = alignof(std::max_align_t);
    for (;;) {
        if (a.block < a.blocks.size()) {
            const uintptr_t base = reinterpret_cast<uintptr_t>(a.blocks[a.block].get());
            const uintptr_t at = (base + a.used + align - 1) & ~uintptr_t(align - 1);
            if (at + bytes <= base + a.sizes[a.block]) {
                a.used = at + bytes - base;
                return reinterpret_cast<void *>(at);
            }
            ++a.block;
            a.used = 0;
            continue;
        }
        const size_t size = std::max<size_t>(64 * 1024, bytes + align);
        a.blocks.push_back(std::make_unique<unsigned char[]>(size));
        a.sizes.push_back(size);
    }
}

void Scratch::enter()
{
    ++t_arena.depth;
}

void Scratch::leave()
{
    Arena &a = t_arena;
    if (--a.depth == 0) {
        a.block = 0;
        a.used = 0;
    }
}

} // namespace obc::pluginhost
