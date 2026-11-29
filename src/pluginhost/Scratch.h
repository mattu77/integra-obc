// Per-callback temporary memory (SKA§4 CORE.scratch): a per-thread bump arena,
// reset when the outermost plugin callback of the thread returns. No
// allocation once warm.
#pragma once

#include <cstddef>

namespace obc::pluginhost {

class Scratch
{
public:
    static void *allocate(size_t bytes, size_t align);
    // Around every callback the host makes (nesting allowed).
    static void enter();
    static void leave();
};

// Around a callback. Hot callbacks (execute, shade, adjust_*: once per frame per
// instance) are reported to an observer when one is installed (the allocation
// counter of SKT A11).
struct CallScope {
    using Observer = void (*)(bool enter);
    static Observer observer;
    explicit CallScope(bool hot = false) : m_hot(hot && observer)
    {
        Scratch::enter();
        if (m_hot)
            observer(true);
    }
    ~CallScope()
    {
        if (m_hot)
            observer(false);
        Scratch::leave();
    }
    CallScope(const CallScope &) = delete;
    CallScope &operator=(const CallScope &) = delete;

private:
    bool m_hot;
};

} // namespace obc::pluginhost
