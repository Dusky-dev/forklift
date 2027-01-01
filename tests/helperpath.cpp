// SPDX-License-Identifier: GPL-3.0-or-later
#include "transaction.hpp"

#include <QCoreApplication>

using Qt::StringLiterals::operator""_s;

QString Transaction::helperPath() {
    return qEnvironmentVariable("FORKLIFT_TEST_HELPER", u"/missing"_s);
}

QString Transaction::makepkgPath() {
    return QCoreApplication::applicationDirPath() + u"/forklift-scan"_s;
}
