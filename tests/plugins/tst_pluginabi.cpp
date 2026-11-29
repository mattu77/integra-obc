// The ABI headers (specs/plugins/sdk/testing.md SKT A1, A2): compiled as C99,
// C++17 and C++20 with the layout of sdk/abi-layout.json checked at compile
// time (abi_check.c, abi_check17.cpp, this file); the C++ layer's callback
// detection at run time.
#include <obc/plugin.hpp>

#include <cstddef>

#include "abi_asserts.h"

#include <QTest>

extern "C" int obc_abi_check_c(void);
int obc_abi_check_cpp17();

class TstPluginAbi : public QObject
{
    Q_OBJECT

private slots:
    void compiled()
    {
        QCOMPARE(obc_abi_check_c(), 2);
        QCOMPARE(obc_abi_check_cpp17(), 1);
        QCOMPARE(__cplusplus >= 202002L, true);
    }

    void strings()
    {
        const OBCStr s = obc::str("abc");
        QCOMPARE(obc::view(s), std::string_view("abc"));
        QCOMPARE(obc::view(OBCStr{nullptr, 0}), std::string_view());
    }
};

QTEST_MAIN(TstPluginAbi)
#include "tst_pluginabi.moc"
