// SPDX-License-Identifier: GPL-3.0-or-later
#include "firststart.hpp"

#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

class TestFirstStart : public QObject {
    Q_OBJECT

 private slots:
    void init() {
        m_dir      = std::make_unique<QTemporaryDir>();
        m_cache    = m_dir->filePath(u"cache"_s);
        m_settings = std::make_unique<QSettings>(m_dir->filePath(u"forklift.conf"_s), QSettings::IniFormat);
    }

    void newUserSeesItUntilFinished() {
        QVERIFY(firststart::pending(*m_settings, m_cache));
        // the first start fills the cache and may change settings before the app is quit
        QVERIFY(QDir().mkpath(m_cache));
        m_settings->setValue(u"flatpak/enabled"_s, true);
        QVERIFY(firststart::pending(*m_settings, m_cache));

        firststart::finish(*m_settings);
        QVERIFY(!firststart::pending(*m_settings, m_cache));
    }

    void finishedWithoutAnyChoiceStaysFinished() {
        QVERIFY(firststart::pending(*m_settings, m_cache));
        firststart::finish(*m_settings);
        QVERIFY(!firststart::pending(*m_settings, m_cache));
    }

    void hiddenFromUserWithSettings() {
        m_settings->setValue(u"aur/enabled"_s, false);
        QVERIFY(!firststart::pending(*m_settings, m_cache));
    }

    void hiddenFromUserWhoNeverChangedASetting() {
        QVERIFY(QDir().mkpath(m_cache));
        QVERIFY(!firststart::pending(*m_settings, m_cache));
        QVERIFY(QDir(m_cache).removeRecursively());
        QVERIFY(!firststart::pending(*m_settings, m_cache));
    }

 private:
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_cache;
    std::unique_ptr<QSettings> m_settings;
};

QTEST_GUILESS_MAIN(TestFirstStart)
#include "test_firststart.moc"
