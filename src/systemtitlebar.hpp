// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "decorationhost.hpp"

#include <QImage>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

#include <memory>  // for unique_ptr

/// The window buttons of a title bar as the system has them, painted by the decoration chosen
/// in Plasma. With `follow` the decoration paints the background too, in the colours of the
/// system; without it the buttons take the theme's colours and lie on the bar below. Only the
/// buttons take the mouse; the rest is for that bar.
class SystemTitleBar : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    /// Loads the decoration; without it this item is empty.
    Q_PROPERTY(bool wanted READ wanted WRITE setWanted NOTIFY wantedChanged FINAL)
    /// The colours and the background of the system, not those below.
    Q_PROPERTY(bool follow READ follow WRITE setFollow NOTIFY followChanged FINAL)
    Q_PROPERTY(QColor themeBar MEMBER m_themeBar NOTIFY themeChanged FINAL)
    Q_PROPERTY(QColor themeText MEMBER m_themeText NOTIFY themeChanged FINAL)
    Q_PROPERTY(QColor themeInactiveText MEMBER m_themeInactiveText NOTIFY themeChanged FINAL)
    Q_PROPERTY(QColor themeWarning MEMBER m_themeWarning NOTIFY themeChanged FINAL)
    Q_PROPERTY(bool active MEMBER m_active NOTIFY windowStateChanged FINAL)
    Q_PROPERTY(bool maximized MEMBER m_maximized NOTIFY windowStateChanged FINAL)

    /// A decoration paints the buttons. If not, the bar needs buttons of its own.
    Q_PROPERTY(bool decorated READ decorated NOTIFY decorationChanged FINAL)
    /// The order of the buttons in KWin's letters: I minimises, A maximises, X closes.
    Q_PROPERTY(QString leftOrder READ leftOrder NOTIFY decorationChanged FINAL)
    Q_PROPERTY(QString rightOrder READ rightOrder NOTIFY decorationChanged FINAL)
    Q_PROPERTY(qreal cornerRadius READ cornerRadius NOTIFY decorationChanged FINAL)
    /// How much of the bar the buttons take up at each end.
    Q_PROPERTY(qreal leftSpace READ leftSpace NOTIFY spaceChanged FINAL)
    Q_PROPERTY(qreal rightSpace READ rightSpace NOTIFY spaceChanged FINAL)
    Q_PROPERTY(QColor barColor READ barColor NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor textColor READ textColor NOTIFY colorsChanged FINAL)
    Q_PROPERTY(QColor warningColor READ warningColor NOTIFY colorsChanged FINAL)

 public:
    explicit SystemTitleBar(QQuickItem* parent = nullptr);

    [[nodiscard]] bool wanted() const { return m_wanted; }
    void setWanted(bool wanted);
    [[nodiscard]] bool follow() const { return m_follow; }
    void setFollow(bool follow);
    [[nodiscard]] bool decorated() const { return m_host != nullptr; }
    [[nodiscard]] QString leftOrder() const { return m_config.buttonsLeft; }
    [[nodiscard]] QString rightOrder() const { return m_config.buttonsRight; }
    [[nodiscard]] qreal cornerRadius() const { return m_cornerRadius; }
    [[nodiscard]] qreal leftSpace() const;
    [[nodiscard]] qreal rightSpace() const;
    [[nodiscard]] QColor barColor() const { return m_active ? m_colors.activeBar : m_colors.inactiveBar; }
    [[nodiscard]] QColor textColor() const;
    [[nodiscard]] QColor warningColor() const { return m_colors.warning; }

    /// Reads the colours again after they have changed.
    Q_INVOKABLE void reloadColors();

    [[nodiscard]] bool contains(const QPointF& point) const override;
    void paint(QPainter* painter) override;

 signals:
    void wantedChanged();
    void followChanged();
    void themeChanged();
    void decorationChanged();
    void spaceChanged();
    void windowStateChanged();
    void colorsChanged();
    void closeRequested();
    void minimizeRequested();
    void maximizeToggleRequested();

 protected:
    void componentComplete() override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    void updatePolish() override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

 private:
    void load();
    void repaint();
    void updateWindow();
    void hover(QEvent::Type type, const QHoverEvent& event);
    void mouse(QEvent::Type type, const QMouseEvent& event);
    [[nodiscard]] qreal top() const;
    [[nodiscard]] QPointF toHost(QPointF point) const;

    DecorationConfig m_config;
    DecorationColors m_colors;
    std::unique_ptr<DecorationHost> m_host;
    QColor m_themeBar;
    QColor m_themeText;
    QColor m_themeInactiveText;
    QColor m_themeWarning;
    // painted in the main thread, where the decoration lives, and shown by the render thread
    QImage m_image;
    /// what the decoration painted behind the title
    QColor m_titleBackground;
    // the radius of Breeze, for a bar without a decoration
    static constexpr qreal defaultRadius = 5;
    qreal m_cornerRadius                 = defaultRadius;
    bool m_wanted                        = true;
    bool m_follow                        = false;
    bool m_active                        = true;
    bool m_maximized                     = false;
};
