// Small helpers for the asset-server client's asynchronous call chains
// (internal to src/gh).
#pragma once

#include "GhError.h"

#include <QObject>
#include <QPointer>

#include <functional>
#include <memory>

namespace obc::gh::async {

// Wraps a callback so that it is dropped once `ctx` is gone.
template<typename... Args>
std::function<void(Args...)> guard(QObject *ctx, std::function<void(Args...)> cb)
{
    if (!ctx)
        return cb;
    QPointer<QObject> p(ctx);
    return [p, cb](Args... a) {
        if (p && cb)
            cb(a...);
    };
}

using Next = std::function<void(const GhError &)>;

// Runs step(0, next), step(1, next), … step(n - 1, next) one after another;
// each step calls next(error) once. Stops at the first error; done(error) at
// the end. No reference cycles: the state lives only in pending continuations.
struct SequenceState {
    int n = 0;
    std::function<void(int, Next)> step;
    Next done;
};

inline void runSequence(const std::shared_ptr<SequenceState> &st, int i)
{
    if (i >= st->n) {
        st->done({});
        return;
    }
    st->step(i, [st, i](const GhError &e) {
        if (e)
            st->done(e);
        else
            runSequence(st, i + 1);
    });
}

inline void sequence(int n, std::function<void(int, Next)> step, Next done)
{
    auto st = std::make_shared<SequenceState>();
    st->n = n;
    st->step = std::move(step);
    st->done = std::move(done);
    runSequence(st, 0);
}

// Runs step(0, more), step(1, more), … until a step calls more(error) or
// more({}, false), or `limit` steps ran (then done gets a protocol error).
using More = std::function<void(const GhError &, bool more)>;

struct RepeatState {
    int limit = 0;
    std::function<void(int, More)> step;
    Next done;
};

inline void runRepeat(const std::shared_ptr<RepeatState> &st, int i)
{
    if (i >= st->limit) {
        st->done(GhError::protocol(QStringLiteral("iteration did not end after %1 steps").arg(st->limit)));
        return;
    }
    st->step(i, [st, i](const GhError &e, bool more) {
        if (e || !more)
            st->done(e);
        else
            runRepeat(st, i + 1);
    });
}

inline void repeat(std::function<void(int, More)> step, Next done, int limit = 100000)
{
    auto st = std::make_shared<RepeatState>();
    st->limit = limit;
    st->step = std::move(step);
    st->done = std::move(done);
    runRepeat(st, 0);
}

// Runs the stages in order (each calls its Next once); stops at the first error.
inline void stages(QList<std::function<void(Next)>> list, Next done)
{
    auto l = std::make_shared<QList<std::function<void(Next)>>>(std::move(list));
    sequence(int(l->size()), [l](int i, Next next) { (*l)[i](std::move(next)); }, std::move(done));
}

} // namespace obc::gh::async
