// SPDX-License-Identifier: GPL-3.0-or-later
#include "systemtitlebar.hpp"
#include "kwinconfig.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPluginLoader>
#include <QQuickWindow>

#include <algorithm>  // for clamp, max
#include <cmath>      // for floor

using namespace Qt::StringLiterals;

namespace {

std::unique_ptr<DecorationHost> createHost() {
    // for a decoration that misbehaves in here
    if (qEnvironmentVariableIsSet("PI_NO_DECORATION")) {
        return nullptr;
    }
    for (const auto& dir : {QCoreApplication::applicationDirPath(), QStringLiteral(PI_MODULE_DIR)}) {
        const auto path = QDir(dir).filePath(u"cachyos-pi-kdecoration.so"_s);
        if (!QFileInfo::exists(path)) {
            continue;
        }
        QPluginLoader loader(path);
        if (const auto* factory = qobject_cast<DecorationHostFactory*>(loader.instance())) {
            return std::unique_ptr<DecorationHost>(factory->create());
        }
        // expected after an update of Plasma, until this app is rebuilt
        qWarning().noquote() << "Not using the window decoration:" << loader.errorString();
    }
    return nullptr;
}

}  // namespace

SystemTitleBar::SystemTitleBar(QQuickItem* parent) : QQuickPaintedItem(parent) {
    m_config.buttonsRight = u"IAX"_s;
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    connect(this, &SystemTitleBar::windowStateChanged, this, &SystemTitleBar::updateWindow);
    connect(this, &SystemTitleBar::windowStateChanged, this, &SystemTitleBar::colorsChanged);
    connect(this, &SystemTitleBar::themeChanged, this, &SystemTitleBar::reloadColors);
}

void SystemTitleBar::componentComplete() {
    QQuickPaintedItem::componentComplete();
    load();
}

void SystemTitleBar::setWanted(bool wanted) {
    if (wanted != m_wanted) {
        m_wanted = wanted;
        if (isComponentComplete()) {
            load();
        }
        emit wantedChanged();
    }
}

void SystemTitleBar::setFollow(bool follow) {
    if (follow != m_follow) {
        m_follow = follow;
        if (isComponentComplete()) {
            load();
        }
        emit followChanged();
    }
}

void SystemTitleBar::reloadColors() {
    if (m_follow) {
        m_colors = kwinconfig::colors(kwinconfig::isPlasma() ? kwinconfig::files(u"kdeglobals"_s) : QStringList(), QGuiApplication::palette());
    } else {
        m_colors = {
            .activeBar     = m_themeBar,
            .activeText    = m_themeText,
            .activeFrame   = m_themeBar,
            .inactiveBar   = m_themeBar,
            .inactiveText  = m_themeInactiveText,
            .inactiveFrame = m_themeBar,
            .warning       = m_themeWarning,
        };
    }
    if (m_host) {
        m_host->setColors(m_colors);
        repaint();
    }
    emit colorsChanged();
}

QColor SystemTitleBar::textColor() const {
    const auto& text = m_active ? m_colors.activeText : m_colors.inactiveText;
    // a bar that lets most of the background through has no colour to compare with
    return m_host && m_titleBackground.alpha() > 127 ? kwinconfig::readable(text, m_titleBackground) : text;
}

void SystemTitleBar::load() {
    m_host.reset();
    m_image           = {};
    m_titleBackground = QColor(Qt::transparent);
    m_config          = {};
    m_cornerRadius    = defaultRadius;
    const bool plasma = m_wanted && kwinconfig::isPlasma();
    if (plasma) {
        m_config = kwinconfig::decoration(kwinconfig::files(u"kwinrc"_s));
    } else {
        m_config.buttonsRight = u"IAX"_s;
    }
    reloadColors();
    if (auto host = plasma ? createHost() : nullptr;
        host && host->load(m_config, m_colors, QFontDatabase::systemFont(QFontDatabase::TitleFont), true)) {
        m_host = std::move(host);
        // the corners of a theme's bar stay as they are
        m_cornerRadius          = m_follow ? m_host->cornerRadius() : defaultRadius;
        m_host->repaintNeeded   = [this] { repaint(); };
        m_host->geometryChanged = [this] {
            setImplicitHeight(m_host->height());
            repaint();
            emit spaceChanged();
        };
        m_host->closeRequested          = [this] { emit closeRequested(); };
        m_host->minimizeRequested       = [this] { emit minimizeRequested(); };
        m_host->maximizeToggleRequested = [this] { emit maximizeToggleRequested(); };
    }
    setImplicitHeight(m_host ? m_host->height() : 0);
    updateWindow();
    update();
    emit decorationChanged();
    emit spaceChanged();
}

qreal SystemTitleBar::leftSpace() const {
    return m_host ? m_host->leftButtons().right() : 0;
}

qreal SystemTitleBar::rightSpace() const {
    const auto buttons = m_host ? m_host->rightButtons() : QRectF();
    return buttons.isEmpty() ? 0 : width() - buttons.left();
}

/// where the decoration's own title bar starts, which is centred in this one
qreal SystemTitleBar::top() const {
    return std::floor((height() - m_host->height()) / 2);
}

// The buttons reach to the edges of the bar, so that a maximised window can be closed from
// the corner of the screen.
bool SystemTitleBar::contains(const QPointF& point) const {
    return m_host && QQuickPaintedItem::contains(point) && (point.x() < leftSpace() || point.x() >= width() - rightSpace());
}

QPointF SystemTitleBar::toHost(QPointF point) const {
    const auto buttons = point.x() < leftSpace() ? m_host->leftButtons() : m_host->rightButtons();
    return {std::clamp(point.x(), buttons.left(), std::max(buttons.left(), buttons.right() - 1)),
        std::clamp(point.y() - top(), buttons.top(), std::max(buttons.top(), buttons.bottom() - 1))};
}

void SystemTitleBar::repaint() {
    polish();
    update();
}

void SystemTitleBar::updateWindow() {
    if (m_host && width() > 0) {
        m_host->setWindow(width(), m_active, m_maximized, window() != nullptr ? window()->effectiveDevicePixelRatio() : 1);
        repaint();
    }
}

void SystemTitleBar::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        updateWindow();
        emit spaceChanged();
    }
}

void SystemTitleBar::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickPaintedItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange) {
        updateWindow();
    }
}

void SystemTitleBar::updatePolish() {
    if (!m_host || window() == nullptr || width() <= 0) {
        return;
    }
    const qreal ratio = window()->effectiveDevicePixelRatio();
    QImage image((size() * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        if (!m_maximized && m_cornerRadius > 0) {
            // The decoration rounds the corners of its borders, which are not shown here.
            painter.setRenderHint(QPainter::Antialiasing);
            QPainterPath shape;
            shape.addRoundedRect(QRectF(0, 0, width(), height() + m_cornerRadius), m_cornerRadius, m_cornerRadius);
            painter.setClipPath(shape);
        }
        painter.translate(0, top());
        if (m_follow) {
            m_host->paint(painter);
        } else {
            m_host->paintButtons(painter);
        }
    }
    m_image = image;

    // A decoration may paint the bar in another colour than the one it was given.
    const qreal middle = (leftSpace() + width() - rightSpace()) / 2;
    const auto pixel   = (QPointF(std::clamp<qreal>(middle, 0, width() - 1), height() / 2) * ratio).toPoint();
    if (const auto background = image.pixelColor(pixel); background != m_titleBackground) {
        m_titleBackground = background;
        emit colorsChanged();
    }
}

void SystemTitleBar::paint(QPainter* painter) {
    if (!m_image.isNull()) {
        painter->drawImage(QPointF(0, 0), m_image);
    }
}

void SystemTitleBar::hover(QEvent::Type type, const QHoverEvent& event) {
    if (m_host) {
        const QPointF point = type == QEvent::HoverLeave ? QPointF(-1, -1) : toHost(event.position());
        QHoverEvent translated(type, point, event.globalPosition(), point, event.modifiers());
        m_host->sendEvent(translated);
    }
}

void SystemTitleBar::hoverEnterEvent(QHoverEvent* event) {
    hover(QEvent::HoverEnter, *event);
    hover(QEvent::HoverMove, *event);
}

void SystemTitleBar::hoverMoveEvent(QHoverEvent* event) {
    hover(QEvent::HoverMove, *event);
}

void SystemTitleBar::hoverLeaveEvent(QHoverEvent* event) {
    hover(QEvent::HoverLeave, *event);
}

void SystemTitleBar::mouse(QEvent::Type type, const QMouseEvent& event) {
    if (m_host) {
        // let go outside, a press does nothing
        const QPointF point = contains(event.position()) ? toHost(event.position()) : QPointF(-1, -1);
        QMouseEvent translated(type, point, event.globalPosition(), event.button(), event.buttons(), event.modifiers());
        m_host->sendEvent(translated);
    }
}

void SystemTitleBar::mousePressEvent(QMouseEvent* event) {
    mouse(QEvent::MouseButtonPress, *event);
}

void SystemTitleBar::mouseMoveEvent(QMouseEvent* event) {
    mouse(QEvent::MouseMove, *event);
}

void SystemTitleBar::mouseReleaseEvent(QMouseEvent* event) {
    mouse(QEvent::MouseButtonRelease, *event);
}

// The second of two quick clicks on a button is a click like the first.
void SystemTitleBar::mouseDoubleClickEvent(QMouseEvent* event) {
    mouse(QEvent::MouseButtonPress, *event);
}
