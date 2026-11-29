#include "DbHql.h"

#include "DbStore.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>
#include <memory>

namespace obc::db {

namespace {

// --- tokens ------------------------------------------------------------------

struct Token {
    enum Type { Ident, Str, Uuid, Num, Word, Punct, End } type = End;
    QByteArray text; // ident / string content / upper-case word / punct char
    QByteArray raw;  // a word as written (a bare column name, `... AND Level = 820`)
    GhUuid uuid;
    qint64 num = 0;
};

bool tokenize(const QByteArray &s, QList<Token> *out, QString *error)
{
    int i = 0;
    const int n = int(s.size());
    while (i < n) {
        const char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }
        Token t;
        if (c == '[') {
            const int e = int(s.indexOf(']', i + 1));
            if (e < 0) {
                *error = QStringLiteral("unterminated [");
                return false;
            }
            t.type = Token::Ident;
            t.text = s.mid(i + 1, e - i - 1);
            i = e + 1;
        } else if (c == '\'') {
            QByteArray v;
            int j = i + 1;
            bool closed = false;
            while (j < n) {
                if (s[j] == '\'') {
                    if (j + 1 < n && s[j + 1] == '\'') {
                        v += '\'';
                        j += 2;
                        continue;
                    }
                    closed = true;
                    ++j;
                    break;
                }
                v += s[j++];
            }
            if (!closed) {
                *error = QStringLiteral("unterminated string");
                return false;
            }
            t.type = Token::Str;
            t.text = v;
            i = j;
        } else if (c == '{' || (c == '<' && i + 37 < n && s[i + 9] == '-')) {
            const char close = c == '{' ? '}' : '>';
            int e = int(s.indexOf(close, i + 1));
            // "{<…>}" form
            if (c == '{' && i + 1 < n && s[i + 1] == '<')
                e = int(s.indexOf('}', i + 1));
            if (e < 0) {
                *error = QStringLiteral("unterminated id");
                return false;
            }
            bool ok = false;
            t.uuid = GhUuid::parse(QString::fromLatin1(s.mid(i + 1, e - i - 1)), &ok);
            if (!ok) {
                *error = QStringLiteral("bad id %1").arg(QString::fromLatin1(s.mid(i, e - i + 1)));
                return false;
            }
            t.type = Token::Uuid;
            i = e + 1;
        } else if ((c >= '0' && c <= '9') || (c == '-' && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9')) {
            int j = i + 1;
            while (j < n && s[j] >= '0' && s[j] <= '9')
                ++j;
            t.type = Token::Num;
            t.num = s.mid(i, j - i).toLongLong();
            t.text = s.mid(i, j - i);
            i = j;
        } else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') {
            int j = i + 1;
            while (j < n && ((s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= 'a' && s[j] <= 'z') || s[j] == '_'
                             || (s[j] >= '0' && s[j] <= '9')))
                ++j;
            t.type = Token::Word;
            t.raw = s.mid(i, j - i);
            t.text = t.raw.toUpper();
            i = j;
        } else if (QByteArrayView("(),=*.;$#").contains(c)) {
            t.type = Token::Punct;
            t.text = QByteArray(1, c);
            ++i;
        } else {
            *error = QStringLiteral("unexpected character '%1'").arg(QLatin1Char(c));
            return false;
        }
        out->append(t);
    }
    out->append(Token{});
    return true;
}

// --- AST ---------------------------------------------------------------------

struct Value {
    enum Kind { Int, Str, Uuid, Null, Now } kind = Null;
    qint64 i = 0;
    QByteArray s;
    GhUuid u;
};

struct Cond {
    QByteArray column;
    enum Op { Eq, Like, Is } op = Eq;
    Value v;
};

struct Stmt {
    enum Kind { Select, Count, Insert, Update, Delete, Get, Del, Set, Lock, Unlock, Rep, TreeNode } kind = Select;
    QByteArray table;
    QList<QByteArray> columns; // select list (empty = *), insert columns, update columns
    QList<Value> values;       // insert values, update values
    QList<Cond> where;
    QByteArray orderBy;
    bool desc = false;
    GhUuid rowId, colId;
    Value setValue;
    std::shared_ptr<Stmt> inner; // COUNT / REP
};

class Parser
{
public:
    explicit Parser(QList<Token> t) : m_t(std::move(t)) {}
    QString error;

    bool parse(Stmt *s)
    {
        if (word("HQL"))
            return parseHql(s) && finish();
        if (word("COUNT")) {
            s->kind = Stmt::Count;
            auto inner = std::make_shared<Stmt>();
            if (!punct('(') || !word("SELECT") || !parseSelect(inner.get()) || !punct(')'))
                return fail("COUNT (SELECT …) expected");
            s->inner = inner;
            s->table = inner->table;
            return finish();
        }
        if (word("SELECT"))
            return parseSelect(s) && finish();
        if (word("INSERT"))
            return parseInsert(s) && finish();
        if (word("UPDATE"))
            return parseUpdate(s) && finish();
        if (word("DELETE"))
            return parseDelete(s) && finish();
        return fail("unknown statement");
    }

private:
    const Token &peek(int k = 0) const { return m_t[std::min<int>(m_pos + k, int(m_t.size()) - 1)]; }
    const Token &next() { return m_t[std::min<int>(m_pos++, int(m_t.size()) - 1)]; }
    bool word(const char *w)
    {
        if (peek().type == Token::Word && peek().text == w) {
            ++m_pos;
            return true;
        }
        return false;
    }
    bool punct(char c)
    {
        if (peek().type == Token::Punct && peek().text.size() == 1 && peek().text[0] == c) {
            ++m_pos;
            return true;
        }
        return false;
    }
    bool fail(const char *why)
    {
        if (error.isEmpty())
            error = QString::fromLatin1(why);
        return false;
    }
    bool finish()
    {
        // The GUI ends some statements with a stray `)` (`… = {id})`, `… = 820 )`,
        // [V live 2026-11-02]); the hub accepts them.
        while (punct(')')) {
        }
        punct(';');
        return peek().type == Token::End || fail("trailing input");
    }
    bool ident(QByteArray *out)
    {
        // A bare word that is not a keyword names a column too: the GUI asks
        // `... WHERE [sys_Alert].[ApplicationID] = {…} AND Level = 820` [V live 2026-11-02].
        static const QList<QByteArray> reserved{"AND", "ASC", "BY", "COUNT", "DEL", "DELETE", "DESC", "FROM", "GET",
                                                "HQL", "INSERT", "INTO", "IS", "LIKE", "LOCK", "ORDER", "REP", "RI",
                                                "ROW", "SELECT", "SET", "SYSTEM", "UNLOCK", "UPDATE", "VALUES", "VIEW",
                                                "WHERE", "NULL", "SYSDATETIME", "OR", "NOT"};
        if (peek().type == Token::Word && !reserved.contains(peek().text)) {
            *out = next().raw;
            return true;
        }
        if (peek().type != Token::Ident)
            return fail("[identifier] expected");
        *out = next().text;
        return true;
    }
    // [T].[C] or [C] -> C
    bool colref(QByteArray *out)
    {
        QByteArray a;
        if (!ident(&a))
            return false;
        if (punct('.')) {
            if (!ident(&a))
                return false;
        }
        *out = a;
        return true;
    }
    bool value(Value *v)
    {
        const Token &t = peek();
        switch (t.type) {
        case Token::Num:
            v->kind = Value::Int;
            v->i = t.num;
            break;
        case Token::Str:
            v->kind = Value::Str;
            v->s = t.text;
            break;
        case Token::Uuid:
            v->kind = Value::Uuid;
            v->u = t.uuid;
            break;
        case Token::Word:
            if (t.text == "NULL")
                v->kind = Value::Null;
            else if (t.text == "SYSDATETIME")
                v->kind = Value::Now;
            else
                return fail("value expected");
            break;
        default:
            return fail("value expected");
        }
        ++m_pos;
        return true;
    }
    bool conds(QList<Cond> *out)
    {
        do {
            Cond c;
            if (!colref(&c.column))
                return false;
            if (punct('='))
                c.op = Cond::Eq;
            else if (word("LIKE"))
                c.op = Cond::Like;
            else if (word("IS"))
                c.op = Cond::Is;
            else
                return fail("= / LIKE / IS expected");
            if (!value(&c.v))
                return false;
            out->append(c);
        } while (word("AND"));
        return true;
    }
    bool parseSelect(Stmt *s)
    {
        s->kind = Stmt::Select;
        if (!punct('*')) {
            do {
                QByteArray c;
                if (!colref(&c))
                    return false;
                s->columns.append(c);
            } while (punct(','));
        }
        if (!word("FROM") || !ident(&s->table))
            return fail("FROM [table] expected");
        if (word("WHERE") && !conds(&s->where))
            return false;
        if (word("ORDER")) {
            if (!word("BY") || !colref(&s->orderBy))
                return fail("ORDER BY [column] expected");
            if (word("DESC"))
                s->desc = true;
            else
                word("ASC");
        }
        return true;
    }
    bool parseInsert(Stmt *s)
    {
        s->kind = Stmt::Insert;
        do {
            QByteArray c;
            if (!colref(&c))
                return false;
            s->columns.append(c);
        } while (punct(','));
        if (!word("INTO") || !ident(&s->table) || !word("VALUES") || !punct('('))
            return fail("INTO [table] VALUES ( expected");
        do {
            Value v;
            if (!value(&v))
                return false;
            s->values.append(v);
        } while (punct(','));
        if (!punct(')'))
            return fail(") expected");
        if (s->values.size() != s->columns.size())
            return fail("column and value counts differ");
        return true;
    }
    bool parseUpdate(Stmt *s)
    {
        s->kind = Stmt::Update;
        if (!ident(&s->table) || !word("SET"))
            return fail("UPDATE [table] SET expected");
        do {
            QByteArray c;
            Value v;
            if (!colref(&c) || !punct('=') || !value(&v))
                return fail("[column] = value expected");
            s->columns.append(c);
            s->values.append(v);
        } while (punct(','));
        if (word("WHERE") && !conds(&s->where))
            return false;
        return true;
    }
    bool parseDelete(Stmt *s)
    {
        s->kind = Stmt::Delete;
        if (!word("FROM") || !ident(&s->table))
            return fail("DELETE FROM [table] expected");
        if (word("WHERE") && !conds(&s->where))
            return false;
        return true;
    }
    bool rowUuid(GhUuid *out)
    {
        if (peek().type != Token::Uuid)
            return fail("{id} expected");
        *out = next().uuid;
        return true;
    }
    bool parseHql(Stmt *s)
    {
        if (word("GET")) {
            if (word("SYSTEM")) {
                s->kind = Stmt::TreeNode;
                if (!word("RI"))
                    return fail("HQL GET SYSTEM RI expected");
                return rowUuid(&s->rowId);
            }
            s->kind = Stmt::Get;
            return rowUuid(&s->rowId);
        }
        if (word("DEL")) {
            s->kind = Stmt::Del;
            return rowUuid(&s->rowId);
        }
        if (word("SET")) {
            s->kind = Stmt::Set;
            return rowUuid(&s->rowId) && punct('.') && rowUuid(&s->colId) && punct('=') && value(&s->setValue);
        }
        if (word("LOCK") || word("UNLOCK")) {
            s->kind = m_t[m_pos - 1].text == "LOCK" ? Stmt::Lock : Stmt::Unlock;
            return (word("ROW") || fail("ROW expected")) && rowUuid(&s->rowId);
        }
        if (word("VIEW")) {
            // HQL VIEW GET [TREE_VALUES_ONLY] FROM [SYSTEM_TREE_NODES] WHERE [SystemID] IS {id}
            s->kind = Stmt::TreeNode;
            QByteArray what, table, col;
            if (!word("GET") || !ident(&what) || !word("FROM") || !ident(&table) || !word("WHERE") || !colref(&col)
                || !word("IS"))
                return fail("HQL VIEW GET [..] FROM [..] WHERE [..] IS {id} expected");
            s->table = table;
            return rowUuid(&s->rowId);
        }
        if (word("REP")) {
            // HQL REP #0#, '', {id} $ INSERT …
            s->kind = Stmt::Rep;
            while (peek().type != Token::End && !(peek().type == Token::Punct && peek().text == "$")) {
                if (peek().type == Token::Uuid)
                    s->rowId = peek().uuid;
                ++m_pos;
            }
            if (!punct('$') || !word("INSERT"))
                return fail("HQL REP … $ INSERT expected");
            auto inner = std::make_shared<Stmt>();
            if (!parseInsert(inner.get()))
                return false;
            s->inner = inner;
            s->table = inner->table;
            return true;
        }
        return fail("unknown HQL statement");
    }

    QList<Token> m_t;
    int m_pos = 0;
};

// --- values and cells ----------------------------------------------------------

quint32 nowSecs()
{
    return quint32(QDateTime::currentSecsSinceEpoch());
}

DbCell encodeValue(const DbHqlColumn &col, const Value &v)
{
    DbCell c;
    if (v.kind == Value::Null)
        return c;
    c.isNull = false;
    switch (col.type) {
    case 1: {
        const qint64 i = v.kind == Value::Int ? v.i : v.kind == Value::Str ? v.s.toLongLong() : 0;
        const int w = col.width == 2 ? 2 : 4;
        c.bytes.resize(w);
        if (w == 2)
            qToLittleEndian<qint16>(qint16(i), c.bytes.data());
        else
            qToLittleEndian<qint32>(qint32(i), c.bytes.data());
        break;
    }
    case 6: {
        GhUuid u = v.u;
        if (v.kind == Value::Str)
            u = GhUuid::parse(QString::fromLatin1(v.s));
        c.bytes = u.wire();
        break;
    }
    case 7: {
        const quint32 t = v.kind == Value::Now ? nowSecs() : quint32(v.kind == Value::Int ? v.i : v.s.toLongLong());
        c.bytes.resize(4);
        qToLittleEndian<quint32>(t, c.bytes.data());
        break;
    }
    default:
        c.bytes = v.kind == Value::Str    ? v.s
                  : v.kind == Value::Int  ? QByteArray::number(v.i)
                  : v.kind == Value::Uuid ? v.u.toEngineString().toLatin1()
                  : v.kind == Value::Now  ? QByteArray::number(nowSecs())
                                          : QByteArray();
        break;
    }
    return c;
}

qint64 cellInt(const DbCell &c)
{
    switch (c.bytes.size()) {
    case 1:
        return qint8(c.bytes[0]);
    case 2:
        return qFromLittleEndian<qint16>(c.bytes.constData());
    case 4:
        return qFromLittleEndian<qint32>(c.bytes.constData());
    case 8:
        return qFromLittleEndian<qint64>(c.bytes.constData());
    default:
        return 0;
    }
}

bool likeMatch(const QByteArray &text, const QByteArray &pattern)
{
    QString re;
    for (char ch : pattern) {
        if (ch == '*' || ch == '%')
            re += QStringLiteral(".*");
        else if (ch == '?' || ch == '_')
            re += u'.';
        else
            re += QRegularExpression::escape(QString(QLatin1Char(ch)));
    }
    return QRegularExpression(QStringLiteral("^%1$").arg(re), QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption)
        .match(QString::fromLatin1(text))
        .hasMatch();
}

bool cellMatches(const DbHqlColumn &col, const DbCell &cell, const Cond &cond)
{
    if (cond.v.kind == Value::Null)
        return cell.isNull;
    if (cell.isNull)
        return false;
    if (cond.op == Cond::Like)
        return likeMatch(cell.bytes, cond.v.s);
    switch (col.type) {
    case 1:
    case 7:
        return cellInt(cell) == (cond.v.kind == Value::Int ? cond.v.i : cond.v.s.toLongLong());
    case 6:
        return cell.bytes == encodeValue(col, cond.v).bytes;
    default:
        return cell.bytes == encodeValue(col, cond.v).bytes;
    }
}

int compareCells(const DbHqlColumn &col, const DbCell &a, const DbCell &b)
{
    if (a.isNull || b.isNull)
        return int(b.isNull) - int(a.isNull);
    if (col.type == 1 || col.type == 7) {
        const qint64 x = cellInt(a), y = cellInt(b);
        return x < y ? -1 : x > y ? 1 : 0;
    }
    return a.bytes < b.bytes ? -1 : a.bytes > b.bytes ? 1 : 0;
}

void putU32(QByteArray &b, quint32 v)
{
    char x[4];
    qToLittleEndian<quint32>(v, x);
    b.append(x, 4);
}

DbHqlRow treeNodeRow(const DbStore &store, const DbHqlTable &t, const GhUuid &id, bool *found)
{
    DbHqlRow r;
    r.tableId = t.id;
    r.rowId = id;
    const DbNode n = store.node(id);
    *found = n.valid();
    if (!n.valid())
        return r;
    auto intCell = [](qint64 v, int w) {
        DbCell c;
        c.isNull = false;
        c.bytes.resize(w);
        if (w == 2)
            qToLittleEndian<qint16>(qint16(v), c.bytes.data());
        else
            qToLittleEndian<quint32>(quint32(v), c.bytes.data());
        return c;
    };
    DbCell idc;
    idc.isNull = false;
    idc.bytes = n.id.wire();
    DbCell name;
    name.isNull = false;
    name.bytes = n.name;
    r.cells = {idc, name, intCell(n.type, 2), intCell(n.owner, 2), intCell(n.access, 2), intCell(n.created, 4),
               intCell(n.modified, 4)};
    return r;
}

} // namespace

// --- result blobs (P§10.1, G§8) ----------------------------------------------------

QByteArray HqlResult::headerBlob() const
{
    // P§10.1 [V live 2026-11-02]: the first u32 is the result code (100 = no
    // rows), the u32 after the flag byte the number of rows in the whole result;
    // the client reads exactly that many rows and asks again until it has them.
    QByteArray b;
    putU32(b, rows.isEmpty() ? 100 : 0);
    b.append(char(1));
    putU32(b, quint32(rows.size()));
    putU32(b, quint32(columns.size()));
    b.append(char(1));
    b.append(char(rowIdFlag));
    b.append(char(0));
    b.append(table.id.wire());
    putU32(b, quint32(table.name.size()));
    b.append(table.name);
    for (int c : columns) {
        const DbHqlColumn &col = table.columns[c];
        b.append(col.id.wire());
        putU32(b, quint32(col.type));
        putU32(b, quint32(col.name.size()));
        b.append(col.name);
    }
    return b;
}

QByteArray HqlResult::takeRows(int maxBytes, int *count)
{
    QByteArray b;
    int n = 0;
    while (nextRow < rows.size()) {
        QByteArray r;
        const DbHqlRow &row = rows[nextRow];
        for (int c : columns) {
            r.append(row.rowId.wire());
            const DbCell cell = row.cells.value(c);
            if (cell.isNull) {
                putU32(r, 0xFFFFFFFFu);
            } else {
                putU32(r, quint32(cell.bytes.size()));
                r.append(char(1));
                r.append(cell.bytes);
            }
        }
        if (n > 0 && b.size() + r.size() > maxBytes)
            break;
        b += r;
        ++n;
        ++nextRow;
    }
    *count = n;
    return b;
}

// --- execution -------------------------------------------------------------------

bool parseHqlOnly(const QByteArray &statement, QString *error)
{
    QList<Token> toks;
    QString e;
    if (!tokenize(statement, &toks, &e)) {
        if (error)
            *error = e;
        return false;
    }
    Parser p(toks);
    Stmt s;
    const bool ok = p.parse(&s);
    if (!ok && error)
        *error = p.error;
    return ok;
}

HqlResult executeHql(DbStore &store, const QByteArray &statement, const HqlContext &ctx)
{
    HqlResult res;
    auto error = [&res](int code, const QString &why) {
        res.status = HqlResult::Error;
        res.errorCode = code;
        res.reason = why;
        return res;
    };
    QList<Token> toks;
    QString e;
    if (!tokenize(statement, &toks, &e))
        return error(1, QStringLiteral("Syntax error: %1").arg(e));
    Parser p(toks);
    Stmt s;
    if (!p.parse(&s))
        return error(1, QStringLiteral("Syntax error: %1").arg(p.error));

    auto allColumns = [](const DbHqlTable &t) {
        QList<int> c;
        for (int i = 0; i < t.columns.size(); ++i)
            c.append(i);
        return c;
    };
    auto tableFor = [&](const QByteArray &name, DbHqlTable *t) {
        const auto found = store.hqlTable(name);
        if (!found)
            return false;
        *t = *found;
        return true;
    };
    // P§10.3 access: users see only their own viz_UserSettings rows unless admin.
    auto visible = [&](const DbHqlTable &t, const DbHqlRow &r) {
        if (ctx.admin || t.name != "viz_UserSettings")
            return true;
        const int uc = t.columnIndex("UserID");
        return uc < 0 || cellInt(r.cells.value(uc)) == ctx.userId;
    };
    auto mayWrite = [&](const DbHqlTable &t) {
        if (!t.system)
            return true;
        return ctx.admin || ctx.module.startsWith(QLatin1String("viz"));
    };
    auto filter = [&](const DbHqlTable &t, const QList<Cond> &where, QString *why) -> std::optional<QList<DbHqlRow>> {
        QList<int> idx;
        for (const Cond &c : where) {
            const int i = t.columnIndex(c.column);
            if (i < 0) {
                *why = QStringLiteral("Unknown column %1").arg(QString::fromLatin1(c.column));
                return std::nullopt;
            }
            idx.append(i);
        }
        QList<DbHqlRow> out;
        for (const DbHqlRow &r : store.hqlRows(t.id)) {
            bool ok = visible(t, r);
            for (int k = 0; ok && k < where.size(); ++k)
                ok = cellMatches(t.columns[idx[k]], r.cells.value(idx[k]), where[k]);
            if (ok)
                out.append(r);
        }
        return out;
    };

    switch (s.kind) {
    case Stmt::Select:
    case Stmt::Count: {
        const Stmt &q = s.kind == Stmt::Count ? *s.inner : s;
        DbHqlTable t;
        if (!tableFor(q.table, &t))
            return error(1, QStringLiteral("Syntax error: unknown table %1").arg(QString::fromLatin1(q.table)));
        QString why;
        auto rows = t.virtualTable ? std::optional<QList<DbHqlRow>>(QList<DbHqlRow>{}) : filter(t, q.where, &why);
        if (!rows)
            return error(1, QStringLiteral("Syntax error: %1").arg(why));
        if (!q.orderBy.isEmpty()) {
            const int oc = t.columnIndex(q.orderBy);
            if (oc < 0)
                return error(1, QStringLiteral("Syntax error: unknown column %1").arg(QString::fromLatin1(q.orderBy)));
            std::stable_sort(rows->begin(), rows->end(), [&](const DbHqlRow &a, const DbHqlRow &b) {
                const int c = compareCells(t.columns[oc], a.cells.value(oc), b.cells.value(oc));
                if (c != 0)
                    return q.desc ? c > 0 : c < 0;
                return q.desc ? a.created > b.created : a.created < b.created;
            });
        }
        if (s.kind == Stmt::Count) {
            DbHqlTable ct;
            ct.id = t.id;
            ct.name = t.name;
            ct.columns.append({GhUuid(), "COUNT", 1, 4});
            res.table = ct;
            res.columns = {0};
            DbHqlRow r;
            r.tableId = t.id;
            DbCell c;
            c.isNull = false;
            c.bytes.resize(4);
            qToLittleEndian<qint32>(qint32(rows->size()), c.bytes.data());
            r.cells = {c};
            res.rows = {r};
            res.status = HqlResult::Rows;
            return res;
        }
        res.table = t;
        if (q.columns.isEmpty()) {
            res.columns = allColumns(t);
        } else {
            for (const QByteArray &c : q.columns) {
                const int i = t.columnIndex(c);
                if (i < 0)
                    return error(1, QStringLiteral("Syntax error: unknown column %1").arg(QString::fromLatin1(c)));
                res.columns.append(i);
            }
        }
        res.rows = *rows;
        res.status = rows->isEmpty() ? HqlResult::Empty : HqlResult::Rows;
        return res;
    }
    case Stmt::Insert:
    case Stmt::Rep: {
        const Stmt &q = s.kind == Stmt::Rep ? *s.inner : s;
        DbHqlTable t;
        if (!tableFor(q.table, &t) || t.virtualTable)
            return error(1, QStringLiteral("Syntax error: unknown table %1").arg(QString::fromLatin1(q.table)));
        if (!mayWrite(t))
            return error(2, QStringLiteral("Insufficient access rights"));
        DbHqlRow row;
        row.tableId = t.id;
        row.rowId = GhUuid::createRandom();
        row.cells.resize(t.columns.size());
        QList<bool> given(t.columns.size(), false);
        for (int k = 0; k < q.columns.size(); ++k) {
            const int i = t.columnIndex(q.columns[k]);
            if (i < 0)
                return error(1, QStringLiteral("Syntax error: unknown column %1").arg(QString::fromLatin1(q.columns[k])));
            row.cells[i] = encodeValue(t.columns[i], q.values[k]);
            given[i] = true;
        }
        for (int i = 0; i < t.columns.size(); ++i) {
            if (given[i])
                continue;
            if (t.columns[i].type == 7) // P§10.3: Date/DateTime = now when not given
                row.cells[i] = encodeValue(t.columns[i], Value{Value::Now, 0, {}, {}});
            else if (t.columns[i].name == "UserID")
                row.cells[i] = encodeValue(t.columns[i], Value{Value::Int, ctx.userId, {}, {}});
        }
        if (s.kind == Stmt::Rep && !q.columns.isEmpty()) {
            // Insert-if-absent [I]: a row whose first given column equals the new value.
            const int i = t.columnIndex(q.columns.first());
            for (const DbHqlRow &r : store.hqlRows(t.id))
                if (!r.cells.value(i).isNull && r.cells.value(i).bytes == row.cells[i].bytes)
                    return res; // Empty: nothing inserted
        }
        if (!store.insertHqlRow(row))
            return error(3, QStringLiteral("Cannot insert row"));
        res.events.append({t.id, row.rowId, 13});
        res.table = t;
        res.columns = allColumns(t);
        res.status = HqlResult::Empty;
        return res;
    }
    case Stmt::Update:
    case Stmt::Delete: {
        DbHqlTable t;
        if (!tableFor(s.table, &t) || t.virtualTable)
            return error(1, QStringLiteral("Syntax error: unknown table %1").arg(QString::fromLatin1(s.table)));
        if (!mayWrite(t))
            return error(2, QStringLiteral("Insufficient access rights"));
        QString why;
        auto rows = filter(t, s.where, &why);
        if (!rows)
            return error(1, QStringLiteral("Syntax error: %1").arg(why));
        res.table = t;
        res.columns = allColumns(t);
        for (DbHqlRow r : *rows) {
            if (s.kind == Stmt::Delete) {
                if (store.deleteHqlRow(t.id, r.rowId))
                    res.events.append({t.id, r.rowId, 15});
                continue;
            }
            for (int k = 0; k < s.columns.size(); ++k) {
                const int i = t.columnIndex(s.columns[k]);
                if (i < 0)
                    return error(1, QStringLiteral("Syntax error: unknown column %1").arg(QString::fromLatin1(s.columns[k])));
                r.cells[i] = encodeValue(t.columns[i], s.values[k]);
            }
            if (store.updateHqlRow(r))
                res.events.append({t.id, r.rowId, 14});
        }
        res.status = s.kind == Stmt::Delete && !res.events.isEmpty() ? HqlResult::Deleted : HqlResult::Empty;
        return res;
    }
    case Stmt::Get:
    case Stmt::Del:
    case Stmt::Set:
    case Stmt::Lock:
    case Stmt::Unlock: {
        res.rowIdFlag = 0;
        const auto row = store.hqlRow(s.rowId);
        if (!row)
            return res; // Empty
        const auto t = store.hqlTableById(row->tableId);
        if (!t)
            return res;
        if (!visible(*t, *row))
            return res;
        res.table = *t;
        res.columns = allColumns(*t);
        if (s.kind == Stmt::Get) {
            res.rows = {*row};
            res.status = HqlResult::Rows;
            return res;
        }
        if (!mayWrite(*t) && s.kind != Stmt::Lock && s.kind != Stmt::Unlock)
            return error(2, QStringLiteral("Insufficient access rights"));
        if (s.kind == Stmt::Del) {
            if (store.deleteHqlRow(t->id, row->rowId)) {
                res.events.append({t->id, row->rowId, 15});
                res.status = HqlResult::Deleted;
            }
            return res;
        }
        if (s.kind == Stmt::Set) {
            int ci = -1;
            for (int i = 0; i < t->columns.size(); ++i)
                if (t->columns[i].id == s.colId)
                    ci = i;
            if (ci < 0)
                return error(1, QStringLiteral("Syntax error: unknown column id"));
            DbHqlRow r = *row;
            r.cells[ci] = encodeValue(t->columns[ci], s.setValue);
            if (store.updateHqlRow(r))
                res.events.append({t->id, r.rowId, 14});
            return res;
        }
        store.lockHqlRow(row->rowId, s.kind == Stmt::Lock ? ctx.userId : 0);
        return res;
    }
    case Stmt::TreeNode: {
        res.rowIdFlag = 0;
        DbHqlTable t;
        tableFor("SYSTEM_TREE_NODES", &t);
        res.table = t;
        res.columns = allColumns(t);
        bool found = false;
        const DbHqlRow r = treeNodeRow(store, t, s.rowId, &found);
        if (found) {
            res.rows = {r};
            res.status = HqlResult::Rows;
        }
        return res;
    }
    }
    return error(1, QStringLiteral("Syntax error"));
}

} // namespace obc::db
