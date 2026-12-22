// SPDX-License-Identifier: GPL-3.0-or-later
#include "frameeffects.hpp"
#include "themecatalog.hpp"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>

#include <memory>  // for unique_ptr

using namespace Qt::StringLiterals;

class TestWindowFrame : public QObject {
    Q_OBJECT

 private slots:
    void initTestCase() {
        QVERIFY(m_config.isValid());
        QCoreApplication::setOrganizationName(u"test"_s);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        qmlRegisterTypesAndRevisions<ThemeEntry, ThemeCatalog, FrameEffects>("CachyOS.PackageInstaller", 1);
    }

    // The bar has to work while a modal dialog covers the content: one is open during a transaction.
    void bar_data() {
        QTest::addColumn<bool>("dialog");
        QTest::newRow("plain") << false;
        QTest::newRow("under a modal dialog") << true;
    }

    void bar() {
        QFETCH(bool, dialog);
        QQmlEngine engine;
        const auto window = show(engine);
        QVERIFY(window);
        auto* popup = window->property("dialog").value<QObject*>();
        QVERIFY(popup);
        if (dialog) {
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY(popup->property("opened").toBool());
        }

        click(*window, u"maximizeButton"_s);
        QTRY_COMPARE(window->visibility(), QWindow::Maximized);
        click(*window, u"maximizeButton"_s);
        QTRY_COMPARE(window->visibility(), QWindow::Windowed);

        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, QPoint(100, 16));
        QTRY_COMPARE(window->visibility(), QWindow::Maximized);
        // too far apart in time and place for the clicks above to count
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseDClick(window.get(), Qt::LeftButton, {}, QPoint(200, 16));
        QTRY_COMPARE(window->visibility(), QWindow::Windowed);

        QTest::mouseClick(window.get(), Qt::LeftButton, {}, QPoint(300, 200));
        QCOMPARE(window->property("contentClicks").toInt(), dialog ? 0 : 1);

        click(*window, u"minimizeButton"_s);
        QTRY_COMPARE(window->visibility(), QWindow::Minimized);
        window->showNormal();

        const QSignalSpy closing(window.get(), SIGNAL(closing(QQuickCloseEvent*)));
        click(*window, u"closeButton"_s);
        QCOMPARE(closing.size(), 1);
        QCOMPARE(popup->property("opened").toBool(), dialog);
    }

    void edges_data() {
        QTest::addColumn<QPointF>("point");
        QTest::addColumn<int>("edges");
        // in a window of 600 x 400
        QTest::newRow("top") << QPointF{300, 0} << int{Qt::TopEdge};
        QTest::newRow("bottom") << QPointF{300, 399} << int{Qt::BottomEdge};
        QTest::newRow("left") << QPointF{4, 200} << int{Qt::LeftEdge};
        QTest::newRow("right") << QPointF{595, 200} << int{Qt::RightEdge};
        QTest::newRow("top left, along the top") << QPointF{15, 0} << int{Qt::TopEdge | Qt::LeftEdge};
        QTest::newRow("top left, along the side") << QPointF{0, 15} << int{Qt::TopEdge | Qt::LeftEdge};
        QTest::newRow("past the corner") << QPointF{16, 0} << int{Qt::TopEdge};
        QTest::newRow("bottom right") << QPointF{599, 399} << int{Qt::BottomEdge | Qt::RightEdge};
        QTest::newRow("top right") << QPointF{599, 0} << int{Qt::TopEdge | Qt::RightEdge};
        QTest::newRow("bottom left") << QPointF{0, 399} << int{Qt::BottomEdge | Qt::LeftEdge};
        QTest::newRow("inside") << QPointF{5, 200} << 0;
    }

    void edges() {
        QFETCH(QPointF, point);
        QFETCH(int, edges);
        QQmlEngine engine;
        const auto window = show(engine);
        QVERIFY(window);
        auto* frame = window->property("frame").value<QObject*>();
        QVERIFY(frame);
        int result = -1;
        QVERIFY(QMetaObject::invokeMethod(frame, "edgesAt", qReturnArg(result), point.x(), point.y()));
        QCOMPARE(result, edges);
    }

    void setting() {
        for (const bool system : {true, false}) {
            QSettings().setValue(u"appearance/systemTitleBar"_s, system);
            QQmlEngine engine;
            const auto window = show(engine);
            QVERIFY(window);
            QCOMPARE(window->flags().testFlag(Qt::FramelessWindowHint), !system);
            QCOMPARE(window->property("contentTop").toReal(), system ? 0.0 : 32.0);
        }
    }

    void shadow() {
        // a window of 11 px in the middle, so its edges are at 24 and 34
        const auto image = frameeffects::shadowImage(24, 110, 5, 5);
        QCOMPARE(image.size(), QSize(59, 59));
        const auto alpha = [&image](int x, int y) { return qAlpha(image.pixel(x, y)); };
        QCOMPARE(alpha(29, 29), 110);
        QCOMPARE(alpha(24, 29), 110);
        QCOMPARE(alpha(29, 34), 110);
        QCOMPARE(alpha(0, 29), 0);
        QCOMPARE(alpha(0, 0), 0);
        QVERIFY(alpha(20, 29) > alpha(10, 29));
        QVERIFY(alpha(10, 29) > alpha(2, 29));
        // the rounded corner lets some of the shadow through
        QVERIFY(alpha(24, 24) < 110);
        QCOMPARE(alpha(20, 29), alpha(38, 29));
        QCOMPARE(alpha(20, 29), alpha(29, 20));
    }

 private:
    static std::unique_ptr<QQuickWindow> show(QQmlEngine& engine) {
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic as Basic
            import CachyOS.PackageInstaller
            Basic.ApplicationWindow {
                id: root
                property alias dialog: dialog
                property alias frame: frame
                property int contentClicks: 0
                readonly property real contentTop: contentItem.y
                width: 600
                height: 400
                visible: true
                flags: Look.ownTitleBar ? Qt.Window | Qt.FramelessWindowHint : Qt.Window
                header: Item { implicitHeight: frame.titleBarHeight }
                onClosing: close => close.accepted = false
                MouseArea { anchors.fill: parent; onClicked: ++root.contentClicks }
                WindowFrame { id: frame; window: root }
                Dialog {
                    id: dialog
                    closePolicy: Basic.Popup.NoAutoClose
                    contentItem: Item { implicitHeight: 100 }
                }
            }
        )",
            {});
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow*>(component.create()));
        if (!window) {
            qWarning().noquote() << component.errorString();
        } else if (!QTest::qWaitForWindowExposed(window.get())) {
            window.reset();
        }
        return window;
    }

    static void click(QQuickWindow& window, const QString& name) {
        const auto* item = window.findChild<QQuickItem*>(name);
        QVERIFY(item);
        QTest::mouseClick(&window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
    }

    QTemporaryDir m_config;
};

QTEST_MAIN(TestWindowFrame)
#include "test_windowframe.moc"
