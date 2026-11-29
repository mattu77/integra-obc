#include "ScreenTransform.h"

#include <QStringList>

#include <cmath>

namespace obc::props::screen {

namespace {

QStringList tokens(const QString &reply)
{
    return reply.simplified().split(u' ', Qt::SkipEmptyParts);
}

QString num(double v)
{
    // Typed values go out as typed ("120"), fractions with up to 6 decimals.
    if (v == std::floor(v) && std::abs(v) < 1e15)
        return QString::number(qint64(v));
    QString s = QString::number(v, 'f', 6);
    while (s.endsWith(u'0'))
        s.chop(1);
    return s;
}

QString fixed(double v)
{
    return QString::number(v, 'f', 6);
}

const char *axisName(int axis)
{
    return axis == 0 ? "X" : "Y";
}

} // namespace

Data parseData(const QString &reply, bool swapPairs)
{
    Data d;
    const QStringList t = tokens(reply);
    if (t.size() < 23)
        return d;
    bool ok = true;
    auto f = [&](int i) {
        bool o = false;
        const double v = t[i].toDouble(&o);
        ok = ok && o;
        return v;
    };
    d.boxX = f(16);
    d.boxY = f(17);
    d.pivotX = f(18);
    d.pivotY = f(19);
    d.status = t[20].toUpper();
    d.width = f(21);
    d.height = f(22);
    if (swapPairs) {
        std::swap(d.boxX, d.pivotX);
        std::swap(d.boxY, d.pivotY);
    }
    static const QStringList known{QStringLiteral("OK"), QStringLiteral("IMAGE"), QStringLiteral("TEXT")};
    d.valid = ok && known.contains(d.status);
    return d;
}

bool parsePositionGet(const QString &reply, double *x, double *y)
{
    const QStringList t = tokens(reply);
    if (t.size() < 3)
        return false;
    bool a = false, b = false;
    const double vx = t[0].toDouble(&a);
    const double vy = t[1].toDouble(&b);
    if (!a || !b || t[2] != QLatin1String("1"))
        return false;
    *x = vx;
    *y = vy;
    return true;
}

bool parseOutputSize(const QString &reply, int *w, int *h)
{
    const QStringList t = tokens(reply);
    if (t.size() < 2)
        return false;
    bool a = false, b = false;
    const double vw = t[0].toDouble(&a);
    const double vh = t[1].toDouble(&b);
    if (!a || !b || vw <= 0 || vh <= 0)
        return false;
    *w = int(std::lround(vw));
    *h = int(std::lround(vh));
    return true;
}

bool pairsSwapped(const QString &dataReply, double getX, double getY)
{
    const Data d = parseData(dataReply);
    if (!d.valid)
        return false;
    auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
    const bool first = near(d.boxX, getX) && near(d.boxY, getY);
    const bool second = near(d.pivotX, getX) && near(d.pivotY, getY);
    return !first && second;
}

int displayValue(double v)
{
    return int(std::lround(v)); // half away from zero
}

bool offPixel(double boxX, double boxY)
{
    return std::abs(boxX - std::round(boxX)) >= 0.001 || std::abs(boxY - std::round(boxY)) >= 0.001;
}

QString positionAxisSet(const QString &obj, int axis, double v, Ref ref)
{
    return QStringLiteral("%1*SCREEN_POSITION*%2 SET %3 %4")
        .arg(obj, QLatin1String(axisName(axis)), num(v),
             ref == Ref::Pivot ? QStringLiteral("USE_AXIS_ORIGIN") : QStringLiteral("DONT_USE_AXIS_ORIGIN"));
}

QString positionAlign(const QString &obj, int axis, QChar letter)
{
    return QStringLiteral("%1*SCREEN_POSITION*%2 SET %3").arg(obj, QLatin1String(axisName(axis)), QString(letter.toUpper()));
}

QString alignToPixel(const QString &obj, double getX, double getY)
{
    return QStringLiteral("%1*SCREEN_POSITION SET %2 %3 DONT_USE_AXIS_ORIGIN")
        .arg(obj, fixed(std::trunc(getX)), fixed(std::trunc(getY)));
}

QString positionGet(const QString &obj)
{
    return obj + QStringLiteral("*SCREEN_POSITION GET");
}

QString sizeAxisSet(const QString &obj, int axis, double v)
{
    return QStringLiteral("%1*SCREEN_SIZE*%2 SET %3").arg(obj, QLatin1String(axisName(axis)), num(v));
}

QString scaleToScreen(const QString &obj, int w, int h)
{
    return QStringLiteral("%1*SCREEN_SIZE SET %2 %3").arg(obj, fixed(w), fixed(h));
}

QString scaleToImage(const QString &obj)
{
    return obj + QStringLiteral("*SCREEN_SIZE RESET");
}

QString faceCamera(const QString &obj)
{
    return obj + QStringLiteral("*ROTATION FACE_CAMERA");
}

QString centerToCamera(const QString &obj)
{
    return obj + QStringLiteral("*POSITION CENTER_TO_CAMERA");
}

QString dataGet(const QString &obj)
{
    return obj + QStringLiteral("*DATA GET 1 0");
}

} // namespace obc::props::screen
