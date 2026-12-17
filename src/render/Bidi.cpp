#include "Bidi.h"

#include <QChar>

#include <algorithm>

namespace obc::render {

namespace {

// The bidirectional character types of UAX #9 §3.2.
enum Type : quint8 { L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON, LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI };

Type typeOf(uint c)
{
    switch (QChar::direction(char32_t(c))) {
    case QChar::DirL: return L;
    case QChar::DirR: return R;
    case QChar::DirAL: return AL;
    case QChar::DirEN: return EN;
    case QChar::DirES: return ES;
    case QChar::DirET: return ET;
    case QChar::DirAN: return AN;
    case QChar::DirCS: return CS;
    case QChar::DirNSM: return NSM;
    case QChar::DirBN: return BN;
    case QChar::DirB: return B;
    case QChar::DirS: return S;
    case QChar::DirWS: return WS;
    case QChar::DirON: return ON;
    case QChar::DirLRE: return LRE;
    case QChar::DirLRO: return LRO;
    case QChar::DirRLE: return RLE;
    case QChar::DirRLO: return RLO;
    case QChar::DirPDF: return PDF;
    case QChar::DirLRI: return LRI;
    case QChar::DirRLI: return RLI;
    case QChar::DirFSI: return FSI;
    case QChar::DirPDI: return PDI;
    }
    return ON;
}

bool isIsolateInitiator(Type t)
{
    return t == LRI || t == RLI || t == FSI;
}
bool isNeutral(Type t) // NI of UAX #9
{
    return t == B || t == S || t == WS || t == ON || isIsolateInitiator(t) || t == PDI;
}
// What rule X9 takes out of the text.
bool isRemoved(Type t)
{
    return t == BN || t == LRE || t == LRO || t == RLE || t == RLO || t == PDF;
}
// N0–N2: a number counts as right to left.
Type strongOf(Type t)
{
    return t == L ? L : (t == R || t == EN || t == AN) ? R : ON;
}

// BD14–BD16 on Qt's data: an opening bracket is a character of the class "open punctuation"
// that has a mirror image of the class "close punctuation"; the pair is named by the closer.
uint closerOfOpening(uint c)
{
    if (QChar::category(char32_t(c)) != QChar::Punctuation_Open || !QChar::hasMirrored(char32_t(c)))
        return 0;
    const uint m = QChar::mirroredChar(char32_t(c));
    return QChar::category(char32_t(m)) == QChar::Punctuation_Close ? m : 0;
}
bool isClosing(uint c)
{
    return QChar::category(char32_t(c)) == QChar::Punctuation_Close && QChar::hasMirrored(char32_t(c));
}

constexpr int kMaxDepth = 125;

// Rules W1–W7, N0–N2 and I1–I2 on one isolating run sequence: `seq` holds the indices of its
// characters, `type` and `level` are the line's.
void resolveSequence(const QList<int> &seq, const QList<uint> &text, const QList<Type> &original, QList<Type> &type, QList<quint8> &level, Type sos,
                     Type eos)
{
    const qsizetype n = seq.size();
    if (n == 0)
        return;
    const Type e = (level[seq[0]] & 1) ? R : L; // the embedding direction
    // W1
    for (qsizetype i = 0; i < n; ++i)
        if (type[seq[i]] == NSM) {
            const Type before = i == 0 ? sos : type[seq[i - 1]];
            type[seq[i]] = (isIsolateInitiator(before) || before == PDI) ? ON : before;
        }
    // W2, W3
    {
        Type strong = sos;
        for (qsizetype i = 0; i < n; ++i) {
            Type &t = type[seq[i]];
            if (t == L || t == R || t == AL)
                strong = t;
            else if (t == EN && strong == AL)
                t = AN;
        }
        for (qsizetype i = 0; i < n; ++i)
            if (type[seq[i]] == AL)
                type[seq[i]] = R;
    }
    // W4
    for (qsizetype i = 1; i + 1 < n; ++i) {
        Type &t = type[seq[i]];
        const Type a = type[seq[i - 1]], b = type[seq[i + 1]];
        if (t == ES && a == EN && b == EN)
            t = EN;
        else if (t == CS && a == b && (a == EN || a == AN))
            t = a;
    }
    // W5
    for (qsizetype i = 0; i < n;) {
        if (type[seq[i]] != ET) {
            ++i;
            continue;
        }
        qsizetype j = i;
        while (j < n && type[seq[j]] == ET)
            ++j;
        if ((i > 0 && type[seq[i - 1]] == EN) || (j < n && type[seq[j]] == EN))
            for (qsizetype k = i; k < j; ++k)
                type[seq[k]] = EN;
        i = j;
    }
    // W6
    for (qsizetype i = 0; i < n; ++i) {
        Type &t = type[seq[i]];
        if (t == ES || t == ET || t == CS)
            t = ON;
    }
    // W7
    {
        Type strong = sos;
        for (qsizetype i = 0; i < n; ++i) {
            Type &t = type[seq[i]];
            if (t == L || t == R)
                strong = t;
            else if (t == EN && strong == L)
                t = L;
        }
    }
    // N0: bracket pairs.
    {
        struct Open {
            uint closer;
            qsizetype at;
        };
        QList<Open> stack;
        QList<std::pair<qsizetype, qsizetype>> pairs;
        for (qsizetype i = 0; i < n; ++i) {
            if (type[seq[i]] != ON)
                continue;
            const uint c = text[seq[i]];
            if (const uint closer = closerOfOpening(c)) {
                if (stack.size() >= 63)
                    break;
                stack.append({closer, i});
            } else if (isClosing(c)) {
                for (qsizetype k = stack.size() - 1; k >= 0; --k)
                    if (stack[k].closer == c) {
                        pairs.append({stack[k].at, i});
                        stack.resize(k);
                        break;
                    }
            }
        }
        std::sort(pairs.begin(), pairs.end());
        for (const auto &[open, close] : std::as_const(pairs)) {
            bool same = false, opposite = false;
            for (qsizetype i = open + 1; i < close; ++i) {
                const Type s = strongOf(type[seq[i]]);
                if (s == e)
                    same = true;
                else if (s != ON)
                    opposite = true;
            }
            Type to = ON;
            if (same) {
                to = e;
            } else if (opposite) {
                Type before = sos;
                for (qsizetype i = open - 1; i >= 0; --i)
                    if (const Type s = strongOf(type[seq[i]]); s != ON) {
                        before = s;
                        break;
                    }
                to = before != e ? before : e;
            }
            if (to == ON)
                continue;
            for (const qsizetype at : {open, close}) {
                type[seq[at]] = to;
                for (qsizetype i = at + 1; i < n && original[seq[i]] == NSM; ++i)
                    type[seq[i]] = to;
            }
        }
    }
    // N1, N2
    for (qsizetype i = 0; i < n;) {
        if (!isNeutral(type[seq[i]])) {
            ++i;
            continue;
        }
        qsizetype j = i;
        while (j < n && isNeutral(type[seq[j]]))
            ++j;
        const Type before = i == 0 ? sos : strongOf(type[seq[i - 1]]), after = j == n ? eos : strongOf(type[seq[j]]);
        const Type to = (before == after && before != ON) ? before : e;
        for (qsizetype k = i; k < j; ++k)
            type[seq[k]] = to;
        i = j;
    }
    // I1, I2
    for (qsizetype i = 0; i < n; ++i) {
        const Type t = type[seq[i]];
        quint8 &lv = level[seq[i]];
        if (lv & 1) {
            if (t == L || t == EN || t == AN)
                ++lv;
        } else if (t == R) {
            ++lv;
        } else if (t == AN || t == EN) {
            lv += 2;
        }
    }
}

} // namespace

bool bidiNeeded(const QList<uint> &line)
{
    for (const uint c : line) {
        if (c < 0x590) // no right-to-left character lies below the Hebrew block
            continue;
        switch (QChar::direction(char32_t(c))) {
        case QChar::DirR:
        case QChar::DirAL:
        case QChar::DirAN:
        case QChar::DirRLE:
        case QChar::DirRLO:
        case QChar::DirRLI:
        case QChar::DirFSI:
            return true;
        default:
            break;
        }
    }
    return false;
}

QList<quint8> bidiLevels(const QList<uint> &line, bool rightToLeft)
{
    const qsizetype n = line.size();
    const quint8 paragraph = rightToLeft ? 1 : 0;
    QList<quint8> level(n, paragraph);
    if (n == 0)
        return level;
    QList<Type> original(n);
    for (qsizetype i = 0; i < n; ++i)
        original[i] = typeOf(line[i]);
    QList<Type> type = original;

    // X1–X8: the explicit levels. `match`: the PDI that closes an isolate initiator.
    struct Status {
        quint8 level;
        Type override; // ON: none
        bool isolate;
    };
    QList<Status> stack{{paragraph, ON, false}};
    QList<qsizetype> match(n, -1), openIsolates;
    int overflowIsolates = 0, overflowEmbeddings = 0, validIsolates = 0;
    const auto next = [&](bool odd) {
        const int cur = stack.last().level;
        return odd ? ((cur + 1) | 1) : ((cur + 2) & ~1);
    };
    for (qsizetype i = 0; i < n; ++i) {
        Type t = original[i];
        switch (t) {
        case RLE:
        case LRE:
        case RLO:
        case LRO: {
            level[i] = stack.last().level;
            const int to = next(t == RLE || t == RLO);
            if (to <= kMaxDepth && !overflowIsolates && !overflowEmbeddings)
                stack.append({quint8(to), t == RLO ? R : t == LRO ? L : ON, false});
            else if (!overflowIsolates)
                ++overflowEmbeddings;
            break;
        }
        case RLI:
        case LRI:
        case FSI: {
            level[i] = stack.last().level;
            if (stack.last().override != ON)
                type[i] = stack.last().override;
            if (t == FSI) {
                // The first strong character up to the matching PDI, isolates inside skipped.
                t = LRI;
                int depth = 0;
                for (qsizetype k = i + 1; k < n; ++k) {
                    const Type x = original[k];
                    if (isIsolateInitiator(x)) {
                        ++depth;
                    } else if (x == PDI) {
                        if (depth == 0)
                            break;
                        --depth;
                    } else if (depth == 0 && (x == L || x == R || x == AL)) {
                        t = x == L ? LRI : RLI;
                        break;
                    }
                }
            }
            const int to = next(t == RLI);
            if (to <= kMaxDepth && !overflowIsolates && !overflowEmbeddings) {
                ++validIsolates;
                stack.append({quint8(to), ON, true});
                openIsolates.append(i);
            } else {
                ++overflowIsolates;
            }
            break;
        }
        case PDI:
            if (overflowIsolates) {
                --overflowIsolates;
            } else if (validIsolates) {
                overflowEmbeddings = 0;
                while (!stack.last().isolate)
                    stack.removeLast();
                stack.removeLast();
                --validIsolates;
                match[openIsolates.takeLast()] = i;
            }
            level[i] = stack.last().level;
            if (stack.last().override != ON)
                type[i] = stack.last().override;
            break;
        case PDF:
            level[i] = stack.last().level;
            if (overflowIsolates) {
            } else if (overflowEmbeddings) {
                --overflowEmbeddings;
            } else if (!stack.last().isolate && stack.size() >= 2) {
                stack.removeLast();
            }
            break;
        case B:
            level[i] = paragraph;
            break;
        case BN:
            level[i] = stack.last().level;
            break;
        default:
            level[i] = stack.last().level;
            if (stack.last().override != ON)
                type[i] = stack.last().override;
            break;
        }
    }

    // X9: the characters the rules do not see; X10: level runs and isolating run sequences.
    QList<int> kept;
    kept.reserve(n);
    for (qsizetype i = 0; i < n; ++i)
        if (!isRemoved(original[i]))
            kept.append(int(i));
    struct Run {
        qsizetype first, end; // in `kept`
    };
    QList<Run> runs;
    for (qsizetype i = 0; i < kept.size();) {
        qsizetype j = i + 1;
        while (j < kept.size() && level[kept[j]] == level[kept[i]])
            ++j;
        runs.append({i, j});
        i = j;
    }
    QList<qsizetype> runStartingAt(n, -1); // by the character index of the run's first character
    for (qsizetype r = 0; r < runs.size(); ++r)
        runStartingAt[kept[runs[r].first]] = r;
    QList<bool> taken(runs.size(), false);
    const QList<quint8> explicitLevel = level;
    for (qsizetype r = 0; r < runs.size(); ++r) {
        if (taken[r])
            continue;
        QList<int> seq;
        qsizetype cur = r;
        for (;;) {
            taken[cur] = true;
            for (qsizetype k = runs[cur].first; k < runs[cur].end; ++k)
                seq.append(kept[k]);
            const int last = seq.last();
            const qsizetype pdi = isIsolateInitiator(original[last]) ? match[last] : -1;
            const qsizetype follow = pdi >= 0 ? runStartingAt[pdi] : -1;
            if (follow < 0 || taken[follow])
                break;
            cur = follow;
        }
        // sos and eos: the higher of the levels on each side of the boundary.
        const int own = explicitLevel[seq.first()];
        int before = paragraph, after = paragraph;
        for (qsizetype k = seq.first() - 1; k >= 0; --k)
            if (!isRemoved(original[k])) {
                before = explicitLevel[k];
                break;
            }
        if (!(isIsolateInitiator(original[seq.last()]) && match[seq.last()] < 0))
            for (qsizetype k = seq.last() + 1; k < n; ++k)
                if (!isRemoved(original[k])) {
                    after = explicitLevel[k];
                    break;
                }
        const Type sos = (std::max(own, before) & 1) ? R : L, eos = (std::max(own, after) & 1) ? R : L;
        resolveSequence(seq, line, original, type, level, sos, eos);
    }
    // The removed characters take the level of the character before them.
    for (qsizetype i = 0; i < n; ++i)
        if (isRemoved(original[i]))
            level[i] = i > 0 ? level[i - 1] : paragraph;
    // L1: separators, and the white space before them and at the end of the line, at the
    // paragraph level.
    bool trailing = true;
    for (qsizetype i = n - 1; i >= 0; --i) {
        const Type t = original[i];
        if (t == S || t == B) {
            level[i] = paragraph;
            trailing = true;
        } else if (trailing && (t == WS || isIsolateInitiator(t) || t == PDI || isRemoved(t))) {
            level[i] = paragraph;
        } else {
            trailing = false;
        }
    }
    return level;
}

QList<int> bidiVisualOrder(const QList<quint8> &levels)
{
    const qsizetype n = levels.size();
    QList<int> order(n);
    quint8 highest = 0, lowestOdd = 255;
    for (qsizetype i = 0; i < n; ++i) {
        order[i] = int(i);
        highest = std::max(highest, levels[i]);
        if (levels[i] & 1)
            lowestOdd = std::min(lowestOdd, levels[i]);
    }
    for (int lv = highest; lv >= int(lowestOdd); --lv)
        for (qsizetype i = 0; i < n;) {
            if (levels[order[i]] < lv) {
                ++i;
                continue;
            }
            qsizetype j = i;
            while (j < n && levels[order[j]] >= lv)
                ++j;
            std::reverse(order.begin() + i, order.begin() + j);
            i = j;
        }
    return order;
}

} // namespace obc::render
