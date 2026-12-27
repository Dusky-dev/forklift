// SPDX-License-Identifier: GPL-3.0-or-later
#include "frameeffects.hpp"
#include "kwinconfig.hpp"
#include "systemtitlebar.hpp"
#include "themecatalog.hpp"

#include <QPalette>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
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
        qputenv("XDG_CURRENT_DESKTOP", "test");
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
        qputenv("XDG_CONFIG_DIRS", m_config.path().toUtf8());
        QCoreApplication::setOrganizationName(u"test"_s);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        qmlRegisterTypesAndRevisions<ThemeEntry, ThemeCatalog, FrameEffects, SystemTitleBar>("CachyOS.PackageInstaller", 1);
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

    // the frame lies above the dialogs, which must not keep the wheel from them
    void wheelInDialog() {
        QQmlEngine engine;
        const auto window = show(engine);
        QVERIFY(window);
        auto* popup = window->property("dialog").value<QObject*>();
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::wheelEvent(window.get(), QPointF(300, 200), QPoint(0, -120));
        QCOMPARE(window->property("dialogWheels").toInt(), 1);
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

    void kwinrc() {
        const auto defaults = kwinconfig::decoration({});
        QCOMPARE(defaults.library, u"org.kde.breeze"_s);
        QCOMPARE(defaults.buttonsLeft, QString());
        QCOMPARE(defaults.buttonsRight, u"IAX"_s);
        QVERIFY(defaults.borderSizeAuto);

        const QTemporaryDir dir;
        const auto write = [&dir](const QString& name, const QByteArray& text) {
            QFile file(dir.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() ? file.fileName() : QString();
        };
        // the user's file wins, what it leaves out comes from the global theme's
        const auto user   = write(u"user"_s, "[Other][org.kde.kdecoration2]\nlibrary=wrong\n[org.kde.kdecoration2]\n"
                                             "ButtonsOnLeft=XMA\n#theme=comment\n[Windows]\ntheme=wrong\n");
        const auto theme  = write(u"theme"_s, "[org.kde.kdecoration2]\nlibrary=org.kde.kwin.aurorae\ntheme=__aurorae__svg__A\n"
                                              "ButtonsOnLeft=M\nButtonsOnRight=HIAX\nBorderSizeAuto=false\nBorderSize=Tiny\n");
        const auto config = kwinconfig::decoration({user, theme});
        QCOMPARE(config.library, u"org.kde.kwin.aurorae"_s);
        QCOMPARE(config.theme, u"__aurorae__svg__A"_s);
        QCOMPARE(config.buttonsLeft, u"XA"_s);
        QCOMPARE(config.buttonsRight, u"I"_s);
        QCOMPARE(config.borderSize, u"Tiny"_s);
        QVERIFY(!config.borderSizeAuto);
    }

    void systemColors() {
        QPalette palette;
        palette.setColor(QPalette::Window, Qt::green);
        QCOMPARE(kwinconfig::colors({}, palette).activeBar, QColor(Qt::green));

        const QTemporaryDir dir;
        QFile file(dir.filePath(u"kdeglobals"_s));
        const auto colors = [&](const QByteArray& text) {
            const bool written = file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
            file.close();
            return written ? kwinconfig::colors({file.fileName()}, palette) : DecorationColors();
        };
        const auto header = colors("[Colors:Header]\nBackgroundNormal=1,2,3\nForegroundNormal=#040506\n"
                                   "[Colors:Header][Inactive]\nBackgroundNormal=7,8,9,10\nForegroundNormal=300,0,0\n"
                                   "ForegroundNegative=11,12,13\n[WM]\nactiveBackground=9,9,9\n");
        QCOMPARE(header.activeBar, QColor(1, 2, 3));
        QCOMPARE(header.activeText, QColor(4, 5, 6));
        QCOMPARE(header.inactiveBar, QColor(7, 8, 9, 10));
        // not a colour, so the active one
        QCOMPARE(header.inactiveText, QColor(4, 5, 6));
        QCOMPARE(header.warning, QColor(11, 12, 13));

        const auto wm = colors("[WM]\nactiveBackground=1,2,3\nactiveForeground=4,5,6\nframe=7,8,9\n");
        QCOMPARE(wm.activeBar, QColor(1, 2, 3));
        QCOMPARE(wm.inactiveBar, QColor(1, 2, 3));
        QCOMPARE(wm.inactiveFrame, QColor(7, 8, 9));

        QCOMPARE(kwinconfig::readable(Qt::yellow, Qt::black), QColor(Qt::yellow));
        QCOMPARE(kwinconfig::readable(QColor(35, 38, 41), QColor(68, 68, 68)), QColor(Qt::white));
        QCOMPARE(kwinconfig::readable(Qt::yellow, Qt::white), QColor(Qt::black));
    }

    // The bar follows the theme of the app until the setting says otherwise, also on Plasma.
    void followSetting() {
        qputenv("XDG_CURRENT_DESKTOP", "KDE");
        const auto restore = qScopeGuard([] { qputenv("XDG_CURRENT_DESKTOP", "test"); });
        QQmlEngine engine;
        const auto window = show(engine);
        QVERIFY(window);
        const auto* bar = window->findChild<SystemTitleBar*>(u"systemTitleBar"_s);
        QVERIFY(bar);
        QVERIFY(!bar->follow());
        QCOMPARE(bar->barColor(), bar->parentItem()->property("color").value<QColor>());
        // the app's own buttons only where there are none of the decoration
        QCOMPARE(find(window->contentItem(), u"closeButton"_s)->isVisible(), !bar->decorated());
    }

    // Breeze itself, in the module that is part of the app. Its buttons are used with the colours of
    // the system and with those of the theme.
    void decoration_data() {
        QTest::addColumn<bool>("follow");
        QTest::newRow("system colours") << true;
        QTest::newRow("theme colours") << false;
    }

    void decoration() {
        QFETCH(bool, follow);
        qputenv("XDG_CURRENT_DESKTOP", "KDE");
        const auto restore = qScopeGuard([] { qputenv("XDG_CURRENT_DESKTOP", "test"); });
        QSettings().setValue(u"appearance/titleBarFollowsSystem"_s, follow);
        const auto unset = qScopeGuard([] { QSettings().remove(u"appearance/titleBarFollowsSystem"_s); });
        QQmlEngine engine;
        const auto window = show(engine);
        QVERIFY(window);
        auto* buttons = window->findChild<SystemTitleBar*>(u"systemTitleBar"_s);
        QVERIFY(buttons);
        const auto themeColor = buttons->parentItem()->property("color").value<QColor>();
        QCOMPARE(buttons->barColor(), follow ? QGuiApplication::palette().color(QPalette::Active, QPalette::Window) : themeColor);
        if (!buttons->decorated()) {
            QSKIP("Breeze or the module for it is not installed");
        }
        QCOMPARE(buttons->leftSpace(), 0.0);
        const qreal space = buttons->rightSpace();
        QVERIFY(space > 50 && space < 200);
        QVERIFY(!buttons->contains({300, 16}));
        QVERIFY(buttons->contains({599, 0}));
        if (!follow) {
            // the decoration paints no background of its own over that of the theme
            QTRY_COMPARE(window->grabWindow().pixelColor(300, 8), themeColor);
        }
        QVERIFY(QMetaObject::invokeMethod(window->property("dialog").value<QObject*>(), "open"));
        QTRY_VERIFY(window->property("dialog").value<QObject*>()->property("opened").toBool());

        const auto press = [&](qreal fromRight) {
            const QPoint point(qRound(600 - fromRight), 16);
            QTest::mouseMove(window.get(), point - QPoint(0, 4));
            QTest::mouseMove(window.get(), point);
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, point);
        };
        press(space / 2);
        QTRY_COMPARE(window->visibility(), QWindow::Maximized);
        window->showNormal();
        QTRY_COMPARE(window->width(), 600);
        const QSignalSpy closing(window.get(), SIGNAL(closing(QQuickCloseEvent*)));
        press(8);
        QTRY_COMPARE(closing.size(), 1);
        press(space - 6);
        QTRY_COMPARE(window->visibility(), QWindow::Minimized);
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
                property int dialogWheels: 0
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
                    contentItem: Item {
                        implicitHeight: 100
                        WheelHandler { onWheel: ++root.dialogWheels }
                    }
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

    // The buttons come from a Repeater, so they are no QObject children of the window.
    static QQuickItem* find(QQuickItem* parent, const QString& name) {
        if (parent->objectName() == name) {
            return parent;
        }
        for (auto* child : parent->childItems()) {
            if (auto* item = find(child, name)) {
                return item;
            }
        }
        return nullptr;
    }

    static void click(QQuickWindow& window, const QString& name) {
        const auto* item = find(window.contentItem(), name);
        QVERIFY(item);
        QTest::mouseClick(&window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
    }

    QTemporaryDir m_config;
};

QTEST_MAIN(TestWindowFrame)
#include "test_windowframe.moc"
