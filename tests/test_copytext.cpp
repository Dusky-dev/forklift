// SPDX-License-Identifier: GPL-3.0-or-later
#include "themecatalog.hpp"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTest>

#include <memory>  // for unique_ptr

using namespace Qt::StringLiterals;

namespace {

constexpr auto kScene = R"(
import QtQuick
import CachyOS.PackageInstaller

Window {
    id: window
    width: 400
    height: 300
    visible: true
    property int clicks: 0
    property alias scrolled: page.contentY

    Flickable {
        id: page
        anchors.fill: parent
        contentHeight: 900

        // like a finding of the script check, which is clicked to go to its line
        Rectangle {
            width: 400
            height: 60
            CopyText { onTapped: window.clicks += 1; objectName: "text"; width: 400; height: 60; text: "one two three four five six" }
        }
        // like the title of a details page
        CopyLine {
            objectName: "line"
            y: 100
            width: 120
            text: "/usr/share/a/rather/long/path/that/does/not/fit"
            onTapped: window.clicks += 1
        }
        CopyProse { objectName: "prose"; y: 200; width: 400; plain: "a <b>bold</b> &amp; <img src='x'>\n  second  line" }
    }
}
)";

}  // namespace

class TestCopyText : public QObject {
    Q_OBJECT

 private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName(u"test"_s);
        QStandardPaths::setTestModeEnabled(true);
        qmlRegisterTypesAndRevisions<ThemeEntry, ThemeCatalog>("CachyOS.PackageInstaller", 1);
    }

    void init() {
        m_engine = std::make_unique<QQmlEngine>();
        QQmlComponent component(m_engine.get());
        component.setData(kScene, QUrl(u"qrc:/test.qml"_s));
        m_window.reset(qobject_cast<QQuickWindow*>(component.create()));
        QVERIFY2(m_window, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    void cleanup() {
        m_window.reset();
        m_engine.reset();
    }

    void dragSelects_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("y");
        QTest::newRow("text") << u"text"_s << 8;
        QTest::newRow("line") << u"line"_s << 108;
        QTest::newRow("prose") << u"prose"_s << 208;
    }

    // A drag selects, and neither scrolls the page nor counts as a click on what the text is in.
    void dragSelects() {
        QFETCH(QString, name);
        QFETCH(int, y);
        drag({4, y}, {90, y});
        QVERIFY(!editor(name)->property("selectedText").toString().isEmpty());
        QCOMPARE(m_window->property("clicks").toInt(), 0);
        QCOMPARE(m_window->property("scrolled").toReal(), 0);
    }

    void clickIsTold() {
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, {20, 8});
        QCOMPARE(m_window->property("clicks").toInt(), 1);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, {20, 108});
        QCOMPARE(m_window->property("clicks").toInt(), 2);
    }

    void cutOffUntilClicked() {
        auto* line = m_window->findChild<QQuickItem*>(u"line"_s);
        QVERIFY(line);
        QCOMPARE(line->property("whole").toBool(), false);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, {20, 108});
        QCOMPARE(line->property("whole").toBool(), true);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, {20, 8});
        QCOMPARE(line->property("whole").toBool(), false);
        line->setWidth(line->implicitWidth());
        QCOMPARE(line->property("whole").toBool(), true);
    }

    void proseIsNoMarkup() {
        auto* prose = editor(u"prose"_s);
        QString text;
        QVERIFY(QMetaObject::invokeMethod(prose, "getText", Q_RETURN_ARG(QString, text), Q_ARG(int, 0), Q_ARG(int, 1000)));
        text.replace(QChar::LineSeparator, u'\n').replace(QChar::ParagraphSeparator, u'\n');
        QCOMPARE(text, u"a <b>bold</b> &amp; <img src='x'>\n  second  line"_s);
    }

 private:
    /// what has the selection: the item itself, or the input inside a CopyLine
    [[nodiscard]] QQuickItem* editor(const QString& name) const {
        auto* item = m_window->findChild<QQuickItem*>(name);
        return item->property("selectedText").isValid() ? item : item->childItems().constFirst();
    }

    void drag(QPoint from, QPoint to) const {
        QTest::mousePress(m_window.get(), Qt::LeftButton, {}, from);
        for (int step = 1; step <= 5; ++step) {
            QTest::mouseMove(m_window.get(), from + (to - from) * step / 5, 10);
        }
        QTest::mouseRelease(m_window.get(), Qt::LeftButton, {}, to);
    }

    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<QQuickWindow> m_window;
};

QTEST_MAIN(TestCopyText)
#include "test_copytext.moc"
