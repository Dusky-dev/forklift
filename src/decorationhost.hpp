// SPDX-License-Identifier: GPL-3.0-or-later
//
// Adapted from QVDecorationHost of qView-eog (https://github.com/Dusky-dev/qView-eog).
#pragma once

#include <QColor>
#include <QFont>
#include <QRectF>
#include <QString>
#include <QtPlugin>

#include <functional>

class QEvent;
class QPainter;

/// The colours of a title bar, for the window in use and the others.
struct DecorationColors {
    QColor activeBar;
    QColor activeText;
    QColor activeFrame;
    QColor inactiveBar;
    QColor inactiveText;
    QColor inactiveFrame;
    QColor warning;
};

/// The window decoration chosen in Plasma, as in the group org.kde.kdecoration2 of kwinrc.
struct DecorationConfig {
    QString library;
    QString theme;
    /// the buttons in KWin's letters: I minimises, A maximises, X closes
    QString buttonsLeft;
    QString buttonsRight;
    QString borderSize;
    bool borderSizeAuto = true;
};

/// Runs a KDecoration3 plugin to have it draw our title bar. The interface for
/// that is private and changes with Plasma, so only an optional module (src/kdecoration) links
/// to it. Where that is missing or no longer loads, the title bar has buttons of its own.
class DecorationHost {
 public:
    DecorationHost()                                 = default;
    DecorationHost(const DecorationHost&)            = delete;
    DecorationHost& operator=(const DecorationHost&) = delete;
    virtual ~DecorationHost()                        = default;

    /// False when the decoration cannot be loaded or has no buttons that can be placed here,
    /// like Aurorae themes written in QML.
    virtual bool load(const DecorationConfig& config, const DecorationColors& colors, const QFont& font, bool alpha) = 0;

    virtual void setColors(const DecorationColors& colors)                                   = 0;
    virtual void setWindow(qreal width, bool active, bool maximized, qreal devicePixelRatio) = 0;

    /// The top border of the decoration; the rectangles, events and painting are relative to it.
    [[nodiscard]] virtual qreal height() const        = 0;
    [[nodiscard]] virtual qreal cornerRadius() const  = 0;
    [[nodiscard]] virtual QRectF leftButtons() const  = 0;
    [[nodiscard]] virtual QRectF rightButtons() const = 0;
    /// Paints the title bar with its buttons but without a title.
    virtual void paint(QPainter& painter) = 0;
    /// Paints the buttons alone, for a bar with a background of its own.
    virtual void paintButtons(QPainter& painter) = 0;
    /// Hands a hover or mouse event to the buttons.
    virtual void sendEvent(QEvent& event) = 0;

    std::function<void()> repaintNeeded;
    std::function<void()> geometryChanged;
    std::function<void()> closeRequested;
    std::function<void()> minimizeRequested;
    std::function<void()> maximizeToggleRequested;
};

class DecorationHostFactory {
 public:
    DecorationHostFactory()                                        = default;
    DecorationHostFactory(const DecorationHostFactory&)            = delete;
    DecorationHostFactory& operator=(const DecorationHostFactory&) = delete;
    virtual ~DecorationHostFactory()                               = default;

    [[nodiscard]] virtual DecorationHost* create() const = 0;
};

// Raise the number with each change of the classes above.
#define DecorationHostFactory_iid "io.github.dusky-dev.forklift.DecorationHostFactory/2"
Q_DECLARE_INTERFACE(DecorationHostFactory, DecorationHostFactory_iid)
