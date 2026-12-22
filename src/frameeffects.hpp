// SPDX-License-Identifier: GPL-3.0-or-later
//
// Adapted from QVWindowPlatform of qView-eog (https://github.com/Dusky-dev/qView-eog).
#pragma once

#include <QImage>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

namespace frameeffects {

/// The look of the shadow, from which its tiles are cut: a black square of
/// 2 * (reach + overlap) + 1 px that fades out from the edge of the window in its middle.
/// That one is 2 * overlap + 1 px wide with corners of `cornerRadius`, so that the shadow
/// also shows in the rounded corners.
[[nodiscard]] auto shadowImage(int reach, int alpha, int overlap, qreal cornerRadius) -> QImage;

}  // namespace frameeffects

/// What only the window manager can add to a frameless window: its menu and a shadow (KWin).
/// Each part is optional at build time, and does nothing where the desktop lacks it.
class FrameEffects : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QWindow* window READ window WRITE setWindow NOTIFY windowChanged FINAL)
    Q_PROPERTY(bool shadow READ shadow WRITE setShadow NOTIFY shadowChanged FINAL)
    Q_PROPERTY(qreal cornerRadius READ cornerRadius WRITE setCornerRadius NOTIFY cornerRadiusChanged FINAL)

 public:
    using QObject::QObject;

    [[nodiscard]] QWindow* window() const { return m_window; }
    void setWindow(QWindow* window);
    [[nodiscard]] bool shadow() const { return m_shadow; }
    void setShadow(bool shadow);
    [[nodiscard]] qreal cornerRadius() const { return m_cornerRadius; }
    void setCornerRadius(qreal radius);

    /// Opens the window manager's menu at this point of the window. Has to be called while a
    /// press is handled: Wayland asks for the input event that wants the menu.
    Q_INVOKABLE bool showWindowMenu(QPointF position);

 signals:
    void windowChanged();
    void shadowChanged();
    void cornerRadiusChanged();

 private:
    void scheduleUpdate();
    void updateShadow();

    QPointer<QWindow> m_window;
    QObject* m_tiles       = nullptr;
    qreal m_tilesRadius    = 0;
    qreal m_cornerRadius   = 0;
    bool m_shadow          = false;
    bool m_updateScheduled = false;
};
