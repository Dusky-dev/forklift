// SPDX-License-Identifier: GPL-3.0-or-later
//
// Adapted from qView-eog (https://github.com/Dusky-dev/qView-eog), src/kdecoration.
//
// The optional module that hosts the user's KDecoration3 window decoration for the title bar
// (see decorationhost.hpp). Modelled on KWin's own decoration preview (kcms/decoration's
// PreviewBridge, PreviewClient and PreviewSettings) and its DecorationBridge for the settings.

#include "decorationhost.hpp"

#include <KDecoration3/DecoratedWindow>
#include <KDecoration3/Decoration>
#include <KDecoration3/DecorationButton>
#include <KDecoration3/DecorationSettings>
#include <KDecoration3/Private/DecoratedWindowPrivate>
#include <KDecoration3/Private/DecorationBridge>
#include <KDecoration3/Private/DecorationSettingsPrivate>
#include <KPluginFactory>
#include <KPluginMetaData>

#include <QApplication>
#include <QEvent>
#include <QHoverEvent>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>

#include <cmath>
#include <memory>

using namespace KDecoration3;

namespace {

const QString pluginNamespace = QStringLiteral("org.kde.kdecoration3");

DecorationButtonType buttonType(QChar code) {
    switch (code.unicode()) {
    case 'I':
        return DecorationButtonType::Minimize;
    case 'A':
        return DecorationButtonType::Maximize;
    default:
        return DecorationButtonType::Close;
    }
}

QList<DecorationButtonType> buttonTypes(const QString& codes) {
    QList<DecorationButtonType> types;
    for (const QChar code : codes)
        if (QStringLiteral("IAX").contains(code))
            types << buttonType(code);
    return types;
}

// KWin's stringToSize (decorations/settings.cpp): an unknown name is Normal.
BorderSize borderSize(const QString& name) {
    static const QHash<QString, BorderSize> sizes = {
        {QStringLiteral("None"), BorderSize::None},
        {QStringLiteral("NoSides"), BorderSize::NoSides},
        {QStringLiteral("Tiny"), BorderSize::Tiny},
        {QStringLiteral("Normal"), BorderSize::Normal},
        {QStringLiteral("Large"), BorderSize::Large},
        {QStringLiteral("VeryLarge"), BorderSize::VeryLarge},
        {QStringLiteral("Huge"), BorderSize::Huge},
        {QStringLiteral("VeryHuge"), BorderSize::VeryHuge},
        {QStringLiteral("Oversized"), BorderSize::Oversized},
    };
    return sizes.value(name, BorderSize::Normal);
}

struct WindowState {
    qreal width    = 400;
    bool active    = true;
    bool maximized = false;
    qreal scale    = 1;
};

class Window : public QObject, public DecoratedWindowPrivateV4 {
 public:
    Window(DecoratedWindow* window, Decoration* decoration, const DecorationColors& colors,
        const WindowState& state, DecorationHost* host)
      : QObject(decoration),
        DecoratedWindowPrivateV4(window, decoration),
        colors(colors),
        state(state),
        host(host) {
    }

    bool isActive() const override { return state.active; }
    // The bar draws the title itself, between its own controls.
    QString caption() const override { return QString(); }
    bool isOnAllDesktops() const override { return false; }
    bool isShaded() const override { return false; }
    QIcon icon() const override { return QApplication::windowIcon(); }
    bool isMaximized() const override { return state.maximized; }
    bool isMaximizedHorizontally() const override { return state.maximized; }
    bool isMaximizedVertically() const override { return state.maximized; }
    bool isKeepAbove() const override { return false; }
    bool isKeepBelow() const override { return false; }
    bool isCloseable() const override { return true; }
    bool isMaximizeable() const override { return true; }
    bool isMinimizeable() const override { return true; }
    bool providesContextHelp() const override { return false; }
    bool isModal() const override { return false; }
    bool isShadeable() const override { return false; }
    bool isMoveable() const override { return true; }
    bool isResizeable() const override { return true; }
    qreal width() const override { return state.width; }
    // Only the top border is used; a height keeps the decoration's sums sensible.
    qreal height() const override { return 400; }
    QSizeF size() const override { return {width(), height()}; }
    QPalette palette() const override { return QApplication::palette(); }
    QColor color(ColorGroup group, ColorRole role) const override {
        const bool active = group == ColorGroup::Active;
        switch (role) {
        case ColorRole::Frame:
            return active ? colors.activeFrame : colors.inactiveFrame;
        case ColorRole::TitleBar:
            return active ? colors.activeBar : colors.inactiveBar;
        case ColorRole::Foreground:
            if (group == ColorGroup::Warning) {
                return colors.warning;
            }
            return active ? colors.activeText : colors.inactiveText;
        }
        return {};
    }
    Qt::Edges adjacentScreenEdges() const override { return {}; }
    qreal scale() const override { return state.scale; }
    qreal nextScale() const override { return state.scale; }
    void requestShowToolTip(const QString&) override { }
    void requestHideToolTip() override { }
    void requestClose() override { call(host->closeRequested); }
    void requestToggleMaximization(Qt::MouseButtons) override {
        call(host->maximizeToggleRequested);
    }
    void requestMinimize() override { call(host->minimizeRequested); }
    void requestContextHelp() override { }
    void requestToggleOnAllDesktops() override { }
    void requestToggleShade() override { }
    void requestToggleKeepAbove() override { }
    void requestToggleKeepBelow() override { }
    void requestShowWindowMenu(const QRect&) override { }
    QString windowClass() const override { return QStringLiteral("cachyos-pi"); }
    bool hasApplicationMenu() const override { return false; }
    bool isApplicationMenuActive() const override { return false; }
    void showApplicationMenu(int) override { }
    void requestShowApplicationMenu(const QRect&, int) override { }
    QString applicationMenuServiceName() const override { return QString(); }
    QString applicationMenuObjectPath() const override { return QString(); }
    void popup(const Positioner&, QMenu*) override { }
    bool isExcludedFromCapture() const override { return false; }
    void requestToggleExcludeFromCapture() override { }

 private:
    // After the button's own handling: the request may close the window.
    static void call(const std::function<void()>& function) {
        if (function)
            QMetaObject::invokeMethod(qApp, [function]() { function(); }, Qt::QueuedConnection);
    }

    const DecorationColors& colors;
    const WindowState& state;
    DecorationHost* host;
};

class Settings : public DecorationSettingsPrivateV2 {
 public:
    Settings(DecorationSettings* settings, const DecorationConfig& config, BorderSize size,
        const QFont& titleFont, bool alpha)
      : DecorationSettingsPrivateV2(settings),
        config(config),
        size(size),
        titleFont(titleFont),
        alpha(alpha) {
    }

    bool isOnAllDesktopsAvailable() const override { return false; }
    bool isAlphaChannelSupported() const override { return alpha; }
    bool isCloseOnDoubleClickOnMenu() const override { return false; }
    QList<DecorationButtonType> decorationButtonsLeft() const override {
        return buttonTypes(config.buttonsLeft);
    }
    QList<DecorationButtonType> decorationButtonsRight() const override {
        return buttonTypes(config.buttonsRight);
    }
    BorderSize borderSize() const override { return size; }
    QFont font() const override { return titleFont; }
    bool isAlwaysShowExcludeFromCapture() const override { return false; }

 private:
    const DecorationConfig& config;
    BorderSize size;
    QFont titleFont;
    bool alpha;
};

class Bridge : public DecorationBridge {
 public:
    Bridge(const DecorationConfig& config, const DecorationColors& colors, const WindowState& state,
        DecorationHost* host, BorderSize size, const QFont& titleFont, bool alpha)
      : config(config),
        colors(colors),
        state(state),
        host(host),
        size(size),
        titleFont(titleFont),
        alpha(alpha) {
    }

    std::unique_ptr<DecoratedWindowPrivate> createClient(DecoratedWindow* window,
        Decoration* decoration) override {
        return std::make_unique<Window>(window, decoration, colors, state, host);
    }
    std::unique_ptr<DecorationSettingsPrivate> settings(DecorationSettings* parent) override {
        return std::make_unique<Settings>(parent, config, size, titleFont, alpha);
    }

 private:
    const DecorationConfig& config;
    const DecorationColors& colors;
    const WindowState& state;
    DecorationHost* host;
    BorderSize size;
    QFont titleFont;
    bool alpha;
};

class Host : public DecorationHost {
 public:
    ~Host() override {
        delete decoration;
        delete bridge;
    }

    bool load(const DecorationConfig& newConfig, const DecorationColors& newColors,
        const QFont& titleFont, bool alpha) override {
        config          = newConfig;
        colors          = newColors;
        QString library = config.library.isEmpty() ? QStringLiteral("org.kde.breeze") : config.library;
        // KWin runs an Aurorae SVG theme on the newer engine (migrateAuroraeTheme), which
        // draws from the same theme files and, unlike the QML one, has button objects.
        if (library == QLatin1String("org.kde.kwin.aurorae")
            && config.theme.startsWith(QLatin1String("__aurorae__svg__")))
            library = QStringLiteral("org.kde.kwin.aurorae.v2");

        const auto offers = KPluginMetaData::findPlugins(pluginNamespace);
        KPluginMetaData found;
        for (const KPluginMetaData& offer : offers)
            if (offer.pluginId() == library)
                found = offer;
        if (!found.isValid())
            return false;
        KPluginFactory* factory = KPluginFactory::loadFactory(found).plugin;
        if (!factory)
            return false;

        // KWin's: the plugin's recommended size when the size is automatic, else Normal.
        BorderSize size = borderSize(config.borderSize);
        if (config.borderSizeAuto)
            size = borderSize(found.rawData()
                    .value(pluginNamespace)
                    .toObject()
                    .value(QStringLiteral("recommendedBorderSize"))
                    .toString());

        bridge = new Bridge(config, colors, state, this, size, titleFont, alpha);
        QVariantMap args(
            {{QStringLiteral("bridge"), QVariant::fromValue<DecorationBridge*>(bridge)}});
        if (!config.theme.isEmpty())
            args.insert(QStringLiteral("theme"), config.theme);
        decoration = factory->create<Decoration>(nullptr, QVariantList({args}));
        if (!decoration)
            return false;
        settings = std::make_shared<DecorationSettings>(bridge);
        decoration->setSettings(settings);
        decoration->create();
        if (!decoration->init())
            return false;
        decoration->apply(decoration->nextState()->clone());
        QObject::connect(decoration, &Decoration::nextStateChanged, decoration,
            [this](std::shared_ptr<DecorationState> next) {
                decoration->apply(next->clone());
            });
        QObject::connect(decoration, &Decoration::damaged, decoration, [this]() {
            if (repaintNeeded)
                repaintNeeded();
        });
        QObject::connect(decoration, &Decoration::bordersChanged, decoration,
            [this]() { notifyGeometry(); });
        for (DecorationButton* button : decoration->findChildren<DecorationButton*>())
            QObject::connect(button, &DecorationButton::geometryChanged, decoration,
                [this]() { notifyGeometry(); });
        return !buttons().isEmpty() && height() > 0;
    }

    void setColors(const DecorationColors& newColors) override {
        colors = newColors;
        if (decoration)
            Q_EMIT decoration->window()->paletteChanged(QApplication::palette());
    }

    void setWindow(qreal width, bool active, bool maximized, qreal devicePixelRatio) override {
        if (!decoration)
            return;
        DecoratedWindow* window = decoration->window();
        if (width != state.width) {
            state.width = width;
            Q_EMIT window->widthChanged(width);
            Q_EMIT window->sizeChanged(QSizeF(width, 400));
        }
        if (active != state.active) {
            state.active = active;
            Q_EMIT window->activeChanged(active);
        }
        if (maximized != state.maximized) {
            state.maximized = maximized;
            Q_EMIT window->maximizedHorizontallyChanged(maximized);
            Q_EMIT window->maximizedVerticallyChanged(maximized);
            Q_EMIT window->maximizedChanged(maximized);
        }
        if (devicePixelRatio != state.scale) {
            state.scale = devicePixelRatio;
            Q_EMIT window->scaleChanged();
            Q_EMIT window->nextScaleChanged();
        }
    }

    qreal height() const override { return decoration ? decoration->borderTop() : 0; }

    qreal cornerRadius() const override {
        if (!decoration)
            return 0;
        // KDecoration3's radius where the decoration sets one (Aurorae doesn't).
        const qreal given = decoration->borderRadius().topLeft();
        if (given > 0)
            return given;
        // Else from its painting: the top left corner, drawn on nothing, is see-through outside
        // a quarter circle, r²(1 - π/4) of it, blended edge included.
        const QSizeF size = decoration->size();
        const int box     = qMin(32, int(qMin(size.width(), size.height()) / 2));
        if (box <= 0)
            return 0;
        QImage image(box, box, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            painter.setClipRect(0, 0, box, box);
            decoration->paint(&painter, QRectF(0, 0, box, box));
        }
        // Clearness against the strip's own alpha, inside the box away from the corner.
        const int inside = qAlpha(image.pixel(box - 1, box - 1));
        if (inside == 0 || qAlpha(image.pixel(0, 0)) > inside / 2)
            return 0;
        qreal clear = 0;
        for (int y = 0; y < box; ++y)
            for (int x = 0; x < box; ++x)
                clear += qMax(0.0, 1 - qAlpha(image.pixel(x, y)) / qreal(inside));
        return std::sqrt(clear / (1 - M_PI / 4));
    }

    void paint(QPainter& painter) override {
        if (!decoration) {
            return;
        }
        painter.save();
        const QRectF strip(0, 0, state.width, decoration->borderTop());
        painter.setClipRect(strip, Qt::IntersectClip);
        // The decoration's coordinates start at its left border.
        painter.translate(-decoration->borderLeft(), 0);
        decoration->paint(&painter, strip.translated(decoration->borderLeft(), 0));
        painter.restore();
    }

    void paintButtons(QPainter& painter) override {
        painter.save();
        painter.translate(-decoration->borderLeft(), 0);
        for (DecorationButton* button : buttons()) {
            painter.save();
            button->paint(&painter, button->geometry());
            painter.restore();
        }
        painter.restore();
    }

    QRectF leftButtons() const override { return group(buttonTypes(config.buttonsLeft)); }
    QRectF rightButtons() const override { return group(buttonTypes(config.buttonsRight)); }

    void sendEvent(QEvent& event) override {
        if (!decoration)
            return;
        // The decoration's coordinates start at its left border.
        const QPointF offset(decoration->borderLeft(), 0);
        if (event.type() == QEvent::HoverEnter || event.type() == QEvent::HoverMove
            || event.type() == QEvent::HoverLeave) {
            auto& hover = static_cast<QHoverEvent&>(event);
            QHoverEvent moved(event.type(), hover.position() + offset, hover.globalPosition(),
                hover.oldPosF() + offset, hover.modifiers());
            QCoreApplication::sendEvent(decoration, &moved);
        } else {
            auto& mouse = static_cast<QMouseEvent&>(event);
            QMouseEvent moved(event.type(), mouse.position() + offset, mouse.globalPosition(),
                mouse.button(), mouse.buttons(), mouse.modifiers());
            QCoreApplication::sendEvent(decoration, &moved);
        }
    }

 private:
    QList<DecorationButton*> buttons() const {
        QList<DecorationButton*> list;
        if (decoration)
            for (DecorationButton* button : decoration->findChildren<DecorationButton*>())
                if (button->isVisible())
                    list << button;
        return list;
    }

    QRectF group(const QList<DecorationButtonType>& types) const {
        QRectF rect;
        for (DecorationButton* button : buttons())
            if (types.contains(button->type()))
                rect = rect.united(button->geometry().translated(-decoration->borderLeft(), 0));
        return rect;
    }

    void notifyGeometry() {
        if (geometryChanged)
            geometryChanged();
    }

    DecorationConfig config;
    DecorationColors colors;
    WindowState state;
    Bridge* bridge = nullptr;
    QPointer<Decoration> decoration;
    std::shared_ptr<DecorationSettings> settings;
};

}  // namespace

class KDecorationHostFactory : public QObject, public DecorationHostFactory {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID DecorationHostFactory_iid)
    Q_INTERFACES(DecorationHostFactory)

 public:
    DecorationHost* create() const override { return new Host; }
};

#include "host.moc"
