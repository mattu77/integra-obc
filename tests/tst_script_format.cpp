// obcscript value formatting (specs/script/language.md VL§5.3, gate A17):
// the three rules F-CSTR (%.18g), F-CAT (%.4f, true/false, "(x, y, z)") and
// the map serialization, the MSVC spellings of NaN and infinity, the C
// conversions, independent of the process locale.
#include "script/Format.h"
#include "script/Value.h"

#include <QRandomGenerator>
#include <QTest>

#include <clocale>
#include <cmath>
#include <cstring>
#include <limits>

using namespace obc::vs;

class TestScriptFormat : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        // A decimal-comma locale must not leak into the formats.
        std::setlocale(LC_ALL, "pl_PL.UTF-8");
    }

    void cstr()
    {
        QCOMPARE(fcstr(1.0 / 3.0), QByteArray("0.333333333333333315"));   // f02
        QCOMPARE(fcstr(1e20), QByteArray("1e+20"));                        // f04
        QCOMPARE(fcstr(-2.5e-7), QByteArray("-2.49999999999999989e-07"));  // f06
        QCOMPARE(fcstr(-0.0), QByteArray("-0"));                           // f25
        QCOMPARE(fcstr(Value::fromInt(42)), QByteArray("42"));
        QCOMPARE(fcstr(Value::fromBool(true)), QByteArray("1"));
        QCOMPARE(fcstr(Value::fromVertex(1, 0.5f, -2)), QByteArray("1_0.5_-2"));
    }

    void cat()
    {
        QCOMPARE(fcat(2.0), QByteArray("2.0000"));                         // f07
        QCOMPARE(fcat(123456.789), QByteArray("123456.7890"));             // c51
        QCOMPARE(fcat(-0.00001), QByteArray("-0.0000"));                   // c50
        QCOMPARE(fcat(Value::fromBool(false)), QByteArray("false"));
        QCOMPARE(fcat(Value::fromVertex(1, 2, 3)), QByteArray("(1, 2, 3)"));
    }

    void specials()
    {
        // VL§5.3: the engine's C runtime spellings (q08).
        QCOMPARE(fcat(std::sqrt(-8.0)), QByteArray("-nan(ind)"));
        QCOMPARE(fcat(-std::numeric_limits<double>::infinity()), QByteArray("-inf"));
        QCOMPARE(fcat(std::numeric_limits<double>::infinity()), QByteArray("inf"));
        QCOMPARE(fcstr(indefinite()), QByteArray("-nan(ind)"));
    }

    void conversions()
    {
        QCOMPARE(cAtoi("  -12abc"), -12);
        QCOMPARE(cAtoi("x1"), 0);
        QCOMPARE(cStrtod("2.5e1xyz"), 25.0);
        QCOMPARE(cStrtod("1,5"), 1.0); // C locale: the comma ends the number
        QCOMPARE(truncToInt(-2.7), -2);
        QCOMPARE(truncToInt(3e10), std::numeric_limits<qint32>::min());
        QCOMPARE(truncToInt(std::nan("")), std::numeric_limits<qint32>::min());
    }

    void maps()
    {
        // VC§6: characters outside [A-Za-z0-9.+-] as $HH.
        QCOMPARE(mapSerialize(Value::fromString("a b|c")), QByteArray("a$20b$7Cc"));
        QCOMPARE(mapUnescape("a$20b$7Cc"), QByteArray("a b|c"));
        QCOMPARE(mapSerialize(Value::fromInt(-5)), QByteArray("-5"));
    }

    void fastPathEqualsPrintf()
    {
        // fcstr / fcat use std::to_chars; they must equal C printf exactly.
        QRandomGenerator rng(7);
        for (int i = 0; i < 200000; ++i) {
            double d;
            switch (i % 4) {
            case 0: d = rng.generateDouble() * 1000.0 - 500.0; break;
            case 1: d = std::ldexp(rng.generateDouble(), int(rng.bounded(600)) - 300); break;
            case 2: d = double(qint32(rng.generate())) / 100.0; break;
            default: {
                quint64 bits = rng.generate64();
                std::memcpy(&d, &bits, 8);
                if (!std::isfinite(d))
                    continue;
            }
            }
            QCOMPARE(fcstr(d), cformat("%.18g", d));
            if (std::fabs(d) < 1e200)
                QCOMPARE(fcat(d), cformat("%.4f", d));
        }
    }

    void printfFormats()
    {
        QCOMPARE(cformat("%.2f", 3.14159), QByteArray("3.14"));
        QCOMPARE(cformat("%e", 1234.5), QByteArray("1.234500e+03"));
    }
};

QTEST_GUILESS_MAIN(TestScriptFormat)
#include "tst_script_format.moc"
