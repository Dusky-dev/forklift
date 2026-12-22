// SPDX-License-Identifier: GPL-3.0-or-later
#include "frameeffects.hpp"

#include <QGuiApplication>

#include <algorithm>  // for max
#include <cmath>      // for abs, ceil, hypot

// The headers of X11 come last: they define macros such as None and Bool.
#ifdef PI_WINDOW_SHADOW
#include <KWindowShadow>
#endif
#ifdef PI_WINDOW_MENU_WAYLAND
#include <qpa/qplatformnativeinterface.h>
#include <wayland-client.h>
#include <xdg-shell-client-protocol.h>
#endif
#ifdef PI_WINDOW_MENU_X11
#include <X11/Xlib.h>
#endif

using namespace Qt::StringLiterals;

namespace frameeffects {

auto shadowImage(int reach, int alpha, int overlap, qreal cornerRadius) -> QImage {
    const int middle  = reach + overlap;
    const int side    = 2 * middle + 1;
    const qreal inner = std::max<qreal>(0, overlap - cornerRadius);
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            // the distance from a rounded box
            const qreal dx       = std::max<qreal>(0, std::abs(x - middle) - inner);
            const qreal dy       = std::max<qreal>(0, std::abs(y - middle) - inner);
            const qreal distance = std::max<qreal>(0, std::hypot(dx, dy) - cornerRadius);
            const qreal strength = distance >= reach ? 0 : 1 - distance / reach;
            image.setPixel(x, y, qRgba(0, 0, 0, qRound(alpha * strength * strength)));
        }
    }
    return image;
}

}  // namespace frameeffects

void FrameEffects::setWindow(QWindow* window) {
    if (window == m_window) {
        return;
    }
    if (m_window) {
        m_window->disconnect(this);
    }
    m_window = window;
    if (window != nullptr) {
        // The shadow belongs to the native surface, which comes and goes with the visibility.
        connect(window, &QWindow::visibleChanged, this, &FrameEffects::scheduleUpdate);
    }
    delete m_tiles;
    m_tiles = nullptr;
    scheduleUpdate();
    emit windowChanged();
}

void FrameEffects::setShadow(bool shadow) {
    if (shadow != m_shadow) {
        m_shadow = shadow;
        scheduleUpdate();
        emit shadowChanged();
    }
}

void FrameEffects::setCornerRadius(qreal radius) {
    if (!qFuzzyCompare(1 + radius, 1 + m_cornerRadius)) {
        m_cornerRadius = radius;
        scheduleUpdate();
        emit cornerRadiusChanged();
    }
}

// Later, because a window that was just shown has no surface yet and the properties change together.
void FrameEffects::scheduleUpdate() {
    if (!m_updateScheduled) {
        m_updateScheduled = true;
        QMetaObject::invokeMethod(this, &FrameEffects::updateShadow, Qt::QueuedConnection);
    }
}

void FrameEffects::updateShadow() {
    m_updateScheduled = false;
#ifdef PI_WINDOW_SHADOW
    const bool wanted = m_shadow && m_window && m_window->isVisible();
    if (!wanted || !qFuzzyCompare(1 + m_tilesRadius, 1 + m_cornerRadius)) {
        delete m_tiles;
        m_tiles = nullptr;
    }
    if (!wanted || m_tiles != nullptr) {
        return;
    }

    // The corner tiles reach under the rounded corners, the edges are strips of 1 px outside the window.
    constexpr int reach = 24;
    constexpr int alpha = 110;
    const int overlap   = static_cast<int>(std::ceil(m_cornerRadius));
    const int corner    = reach + overlap;
    const int far       = corner + overlap + 1;
    const auto image    = frameeffects::shadowImage(reach, alpha, overlap, m_cornerRadius);
    const auto tile     = [&image](int x, int y, int width, int height) {
        auto result = KWindowShadowTile::Ptr::create();
        result->setImage(image.copy(x, y, width, height));
        return result;
    };
    auto* shadow = new KWindowShadow(this);
    shadow->setTopLeftTile(tile(0, 0, corner, corner));
    shadow->setTopTile(tile(corner, 0, 1, reach));
    shadow->setTopRightTile(tile(corner + 1, 0, corner, corner));
    shadow->setRightTile(tile(far, corner, reach, 1));
    shadow->setBottomRightTile(tile(corner + 1, corner + 1, corner, corner));
    shadow->setBottomTile(tile(corner, far, 1, reach));
    shadow->setBottomLeftTile(tile(0, corner + 1, corner, corner));
    shadow->setLeftTile(tile(0, corner, reach, 1));
    shadow->setPadding({reach, reach, reach, reach});
    shadow->setWindow(m_window);
    shadow->create();
    m_tiles       = shadow;
    m_tilesRadius = m_cornerRadius;
#endif
}

bool FrameEffects::showWindowMenu([[maybe_unused]] QPointF position) {
    if (!m_window) {
        return false;
    }
#ifdef PI_WINDOW_MENU_WAYLAND
    if (const auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
        auto* toplevel = static_cast<xdg_toplevel*>(
            QGuiApplication::platformNativeInterface()->nativeResourceForWindow("xdg_toplevel", m_window));
        if (toplevel == nullptr || wayland->lastInputSeat() == nullptr) {
            return false;
        }
        const QPoint point = position.toPoint();
        xdg_toplevel_show_window_menu(toplevel, wayland->lastInputSeat(), wayland->lastInputSerial(), point.x(), point.y());
        return true;
    }
#endif
#ifdef PI_WINDOW_MENU_X11
    if (const auto* x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
        // Like GTK: give up the grab of the pointer, then ask the window manager.
        auto* display      = x11->display();
        const QPoint point = (m_window->mapToGlobal(position) * m_window->devicePixelRatio()).toPoint();
        XUngrabPointer(display, CurrentTime);
        XEvent event{};
        event.xclient.type         = ClientMessage;
        event.xclient.window       = m_window->winId();
        event.xclient.message_type = XInternAtom(display, "_GTK_SHOW_WINDOW_MENU", False);
        event.xclient.format       = 32;
        event.xclient.data.l[1]    = point.x();
        event.xclient.data.l[2]    = point.y();
        XSendEvent(display, DefaultRootWindow(display), False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
        XFlush(display);
        return true;
    }
#endif
    return false;
}
