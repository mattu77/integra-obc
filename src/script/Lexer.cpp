#include "Lexer.h"

#include "Format.h"

#include <QHash>

namespace obc::vs {

namespace {

bool isLetter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

const QHash<QByteArray, Tok> &keywords()
{
    static const QHash<QByteArray, Tok> k = {
        {"and", Tok::And}, {"or", Tok::Or}, {"xor", Tok::Xor}, {"not", Tok::Not}, {"mod", Tok::Mod}, {"cross", Tok::Cross},
        {"eqv", Tok::Eqv}, {"imp", Tok::Imp}, {"dim", Tok::Dim}, {"as", Tok::As}, {"byval", Tok::ByVal}, {"byref", Tok::ByRef},
        {"sub", Tok::Sub}, {"function", Tok::Function}, {"end", Tok::End}, {"exit", Tok::Exit}, {"structure", Tok::Structure},
        {"if", Tok::If}, {"then", Tok::Then}, {"else", Tok::Else}, {"elseif", Tok::ElseIf}, {"endif", Tok::EndIf},
        {"select", Tok::Select}, {"case", Tok::Case}, {"is", Tok::Is}, {"to", Tok::To}, {"step", Tok::Step}, {"for", Tok::For},
        {"each", Tok::Each}, {"in", Tok::In}, {"next", Tok::Next}, {"do", Tok::Do}, {"loop", Tok::Loop}, {"while", Tok::While},
        {"until", Tok::Until}, {"true", Tok::True}, {"false", Tok::False}, {"null", Tok::Null},
    };
    return k;
}

// The second word of a two-word keyword (VL§2.1).
Tok combine(Tok first, const QByteArray &second)
{
    switch (first) {
    case Tok::End:
        if (second == "if")
            return Tok::EndIf2;
        if (second == "sub")
            return Tok::EndSub;
        if (second == "function")
            return Tok::EndFunction;
        if (second == "select")
            return Tok::EndSelect;
        if (second == "structure")
            return Tok::EndStructure;
        break;
    case Tok::Exit:
        if (second == "sub")
            return Tok::ExitSub;
        if (second == "function")
            return Tok::ExitFunction;
        if (second == "for")
            return Tok::ExitFor;
        if (second == "do")
            return Tok::ExitDo;
        if (second == "select")
            return Tok::ExitSelect;
        break;
    case Tok::Case:
        if (second == "else")
            return Tok::CaseElse;
        break;
    case Tok::For:
        if (second == "each")
            return Tok::ForEach;
        break;
    case Tok::Select:
        if (second == "case")
            return Tok::SelectCase;
        break;
    default:
        break;
    }
    return Tok::Eof;
}

} // namespace

bool Token::isWord() const
{
    return kind == Tok::Ident || kind >= Tok::And;
}

const char *tokenSpelling(Tok t)
{
    switch (t) {
    case Tok::EndSub:
        return "End Sub";
    case Tok::EndFunction:
        return "End Function";
    case Tok::EndIf2:
        return "End If";
    case Tok::EndSelect:
        return "End Select";
    case Tok::EndStructure:
        return "End Structure";
    default:
        return "";
    }
}

Lexer::Lexer(const QByteArray &source)
    : m_src(source)
{
}

void Lexer::advance()
{
    if (m_i < m_src.size() && m_src[m_i] == '\n') {
        ++m_pos.line;
        m_pos.col = 1;
    } else {
        ++m_pos.col;
    }
    ++m_i;
}

void Lexer::fail(const char *message) const
{
    throw CompileError{message, m_pos};
}

char Lexer::peekChar() const
{
    int i = m_i;
    while (i < m_src.size() && (m_src[i] == ' ' || m_src[i] == '\t' || m_src[i] == '\r'))
        ++i;
    return at(i);
}

Token Lexer::next()
{
    // Whitespace and comments.
    for (;;) {
        const char c = at(m_i);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
            advance();
        } else if (c == '\'') {
            while (m_i < m_src.size() && m_src[m_i] != '\n')
                advance();
        } else {
            break;
        }
    }
    Token t;
    t.start = m_pos;
    t.offset = m_i;
    auto finish = [&](Tok k) {
        t.kind = k;
        t.end = m_pos;
        t.length = m_i - t.offset;
        return t;
    };
    if (m_i >= m_src.size())
        return finish(Tok::Eof);
    const char c = m_src[m_i];
    if (c == '\n') {
        advance();
        return finish(Tok::Newline);
    }
    if (isLetter(c)) {
        while (isLetter(at(m_i)) || isDigit(at(m_i)))
            advance();
        t.text = m_src.mid(t.offset, m_i - t.offset);
        const QByteArray lower = t.text.toLower();
        if (lower == "rem") { // Rem: a comment to the end of the line (VL§1)
            while (m_i < m_src.size() && m_src[m_i] != '\n')
                advance();
            return next();
        }
        const Tok kw = keywords().value(lower, Tok::Ident);
        if (kw == Tok::End || kw == Tok::Exit || kw == Tok::Case || kw == Tok::For || kw == Tok::Select) {
            // Two-word keywords: any blanks between the words on the same line.
            int j = m_i;
            while (at(j) == ' ' || at(j) == '\t')
                ++j;
            if (j > m_i && isLetter(at(j))) {
                int k = j;
                while (isLetter(at(k)) || isDigit(at(k)))
                    ++k;
                const Tok two = combine(kw, m_src.mid(j, k - j).toLower());
                if (two != Tok::Eof) {
                    while (m_i < k)
                        advance();
                    t.text = m_src.mid(t.offset, m_i - t.offset);
                    return finish(two);
                }
            }
        }
        return finish(kw);
    }
    if (isDigit(c) || (c == '.' && isDigit(at(m_i + 1)))) {
        bool real = false;
        while (isDigit(at(m_i)))
            advance();
        if (at(m_i) == '.' && isDigit(at(m_i + 1))) {
            real = true;
            advance();
            while (isDigit(at(m_i)))
                advance();
        }
        if ((at(m_i) == 'e' || at(m_i) == 'E')
            && (isDigit(at(m_i + 1)) || ((at(m_i + 1) == '+' || at(m_i + 1) == '-') && isDigit(at(m_i + 2))))) {
            real = true;
            advance();
            if (at(m_i) == '+' || at(m_i) == '-')
                advance();
            while (isDigit(at(m_i)))
                advance();
        }
        if (isLetter(at(m_i)))
            fail("Invalid number format.");
        const QByteArray text = m_src.mid(t.offset, m_i - t.offset);
        if (real) {
            t.dval = cStrtod(text);
            return finish(Tok::Double);
        }
        qint64 v = 0;
        for (char d : text) {
            v = v * 10 + (d - '0');
            if (v > 2147483647)
                v = 2147483647; // VL§2.2: saturates
        }
        t.ival = v;
        return finish(Tok::Int);
    }
    if (c == '"') {
        advance();
        QByteArray s;
        for (;;) {
            if (m_i >= m_src.size())
                fail("Unterminated string literal.");
            const char d = m_src[m_i];
            if (d == '"') {
                advance();
                break;
            }
            if (d == '\\' && m_i + 1 < m_src.size()) {
                advance();
                const char e = m_src[m_i];
                s += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                advance();
                continue;
            }
            s += d;
            advance();
        }
        t.text = s;
        return finish(Tok::String);
    }
    // Operators.
    const char n = at(m_i + 1);
    auto op = [&](int len, Tok k) {
        for (int i = 0; i < len; ++i)
            advance();
        return finish(k);
    };
    switch (c) {
    case '+':
        return n == '=' ? op(2, Tok::PlusEq) : op(1, Tok::Plus);
    case '-':
        return n == '=' ? op(2, Tok::MinusEq) : op(1, Tok::Minus);
    case '*':
        return n == '=' ? op(2, Tok::StarEq) : op(1, Tok::Star);
    case '/':
        return n == '=' ? op(2, Tok::SlashEq) : op(1, Tok::Slash);
    case '\\':
        return n == '=' ? op(2, Tok::BackslashEq) : op(1, Tok::Backslash);
    case '^':
        return n == '=' ? op(2, Tok::CaretEq) : op(1, Tok::Caret);
    case '&':
        if (n == 'H' || n == 'h') {
            advance();
            fail("invalid operator"); // &H hex literals do not exist (VL§2.2)
        }
        return n == '=' ? op(2, Tok::AmpEq) : op(1, Tok::Amp);
    case '=':
        return n == '=' ? op(2, Tok::EqEq) : op(1, Tok::Eq);
    case '<':
        if (n == '<')
            return at(m_i + 2) == '=' ? op(3, Tok::ShlEq) : op(2, Tok::Shl);
        if (n == '=')
            return op(2, Tok::Le);
        if (n == '>')
            return op(2, Tok::Ne);
        return op(1, Tok::Lt);
    case '>':
        if (n == '>')
            return at(m_i + 2) == '=' ? op(3, Tok::ShrEq) : op(2, Tok::Shr);
        if (n == '=')
            return op(2, Tok::Ge);
        return op(1, Tok::Gt);
    case '(':
        return op(1, Tok::LParen);
    case ')':
        return op(1, Tok::RParen);
    case '[':
        return op(1, Tok::LBracket);
    case ']':
        return op(1, Tok::RBracket);
    case ',':
        return op(1, Tok::Comma);
    case '.':
        return op(1, Tok::Dot);
    default:
        t.text = QByteArray(1, c);
        return op(1, Tok::Unknown);
    }
}

} // namespace obc::vs
