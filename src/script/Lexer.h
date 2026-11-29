// The VizScript lexer (language.md VL§1–§2). Tokens carry exact positions:
// compile errors are reported at the position just after the token at which
// they were detected (VL§11.2), so the token boundaries must be the engine's.
#pragma once

#include <QByteArray>

namespace obc::vs {

enum class Tok : quint8 {
    Eof,
    Newline,
    Ident,
    Int,
    Double,
    String,
    Unknown, // a character that starts no token (':' '@' …): "operator expected" where it appears
    // operators and punctuation
    Plus, Minus, Star, Slash, Backslash, Caret, Amp, Eq, EqEq, Ne, Lt, Le, Gt, Ge, Shl, Shr,
    LParen, RParen, LBracket, RBracket, Comma, Dot,
    PlusEq, MinusEq, StarEq, SlashEq, BackslashEq, CaretEq, AmpEq, ShlEq, ShrEq,
    // keywords
    And, Or, Xor, Not, Mod, Cross, Eqv, Imp,
    Dim, As, ByVal, ByRef, Sub, Function, End, Exit, Structure, If, Then, Else, ElseIf, EndIf,
    Select, Case, Is, To, Step, For, Each, In, Next, Do, Loop, While, Until, True, False, Null,
    // two-word keywords (VL§2.1)
    EndIf2, EndSub, EndFunction, EndSelect, EndStructure,
    ExitSub, ExitFunction, ExitFor, ExitDo, ExitSelect,
    CaseElse, ForEach, SelectCase,
};

struct Pos {
    int line = 1; // 1-based
    int col = 1;  // 1-based, a tab is one column
};

struct Token {
    Tok kind = Tok::Eof;
    Pos start, end;    // end = the position just after the token
    int offset = 0, length = 0; // source bytes
    qint64 ival = 0;
    double dval = 0;
    QByteArray text;   // identifiers and keywords as written; string literal contents (unescaped)
    bool isWord() const; // an identifier or a keyword spelled with letters
};

// A compile error (VL§11): message and the 1-based position.
struct CompileError {
    QByteArray message;
    Pos pos;
    bool positioned = true; // "multiple definitions" has no position
};

class Lexer
{
public:
    explicit Lexer(const QByteArray &source);
    // The next token; throws CompileError for lexical errors.
    Token next();
    // The current lexer position (after the last token read).
    Pos position() const { return m_pos; }
    // Saves / restores the state (bounded lookahead).
    struct State {
        int i;
        Pos pos;
    };
    State save() const { return {m_i, m_pos}; }
    void restore(const State &s)
    {
        m_i = s.i;
        m_pos = s.pos;
    }
    // The first non-blank byte after the current position on this line (0 at the end).
    char peekChar() const;
    const QByteArray &source() const { return m_src; }

private:
    void advance();
    char at(int i) const { return i < m_src.size() ? m_src[i] : '\0'; }
    [[noreturn]] void fail(const char *message) const;

    QByteArray m_src;
    int m_i = 0;
    Pos m_pos;
};

const char *tokenSpelling(Tok t); // canonical spelling of keywords ("End Function")

} // namespace obc::vs
