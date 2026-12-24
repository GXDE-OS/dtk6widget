/*
 * Copyright (C) 2026 CharOfString <markus_verify@126.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 * ----------------------------------------------------------------------------
 * This class is exported from deepin-menu.
 */

#include <QMenu>
#include <QAction>
#include <QWindow>
#include <QSurfaceFormat>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QStyleFactory>
#include <QStyleOption>
#include <QApplication>
#include <QTimer>
#include <QPointer>
#include <QDebug>

#include <DGuiApplicationHelper>

#include "dmenueffect.h"
#include "dkwinblur.h"
#include "dmenuwayland.h"

DWIDGET_BEGIN_NAMESPACE

DGUI_USE_NAMESPACE

namespace {

const int kRadius = 8;

bool menuDebug() {
    static const bool on = qEnvironmentVariableIsSet("DTK_MENU_DEBUG");
    return on;
}

bool menuBlurEnabled() {
    return qgetenv("DTK_MENU_BLUR") != "0";
}

qreal menuAlpha() {
    bool ok = false;
    const double v = qEnvironmentVariable("DTK_MENU_ALPHA").toDouble(&ok);
    return ok ? v : 0.45;
}

bool menuBlurActive() {
    return menuBlurEnabled() && DKWinBlurManager::instance()->isValid();
}

QPainterPath menuPanelPath(const QWidget* widget) {
    QPainterPath path;
    path.addRoundedRect(widget->rect().adjusted(1, 1, -1, -1), kRadius, kRadius);
    return path;
}

bool isWaylandPlatform() {
    return DGuiApplicationHelper::testAttribute(
        DGuiApplicationHelper::IsWaylandPlatform);
}

QStyle* menuBaseStyle() {
    QStyle* base = QStyleFactory::create(QStringLiteral("dlight2"));
    if (!base) {
        base = QStyleFactory::create(QStringLiteral("dlight"));
    }
    return base;
}

QRegion roundedRegion(const QRect& rect, int radius) {
    if (radius <= 0 || rect.isEmpty()) {
        return QRegion(rect);
    }

    QRegion region(rect.adjusted(radius, 0, -radius, 0));
    region += QRegion(rect.adjusted(0, radius, 0, -radius));

    const int d = radius * 2;
    region += QRegion(rect.x(), rect.y(), d, d, QRegion::Ellipse)
        & QRect(rect.x(), rect.y(), radius, radius);
    region += QRegion(rect.right() - d + 1, rect.y(), d, d, QRegion::Ellipse)
        & QRect(rect.right() - radius + 1, rect.y(), radius, radius);
    region += QRegion(rect.x(), rect.bottom() - d + 1, d, d, QRegion::Ellipse)
        & QRect(rect.x(), rect.bottom() - radius + 1, radius, radius);
    region += QRegion(rect.right() - d + 1, rect.bottom() - d + 1, d, d,
        QRegion::Ellipse)
        & QRect(rect.right() - radius + 1, rect.bottom() - radius + 1,
            radius, radius);
    return region;
}

const char* kInstalledProperty = "_dtk_menu_effect_installed";

QMenu* parentMenuOf(QMenu* menu) {
    if (!menu) {
        return nullptr;
    }

    if (QMenu* pm = qobject_cast<QMenu*>(menu->parentWidget())) {
        return pm;
    }

    if (QAction* act = menu->menuAction()) {
        const auto objects = act->associatedObjects();
        for (QObject* obj : objects) {
            if (QMenu* pm = qobject_cast<QMenu*>(obj)) {
                return pm;
            }
        }
    }

    return nullptr;
}

}  // namespace

DMenuProxyStyle::DMenuProxyStyle(QStyle* baseStyle) : QProxyStyle(baseStyle) {}

void DMenuProxyStyle::drawPrimitive(PrimitiveElement element,
        const QStyleOption* option, QPainter* painter,
        const QWidget* widget) const {
    if (element == PE_PanelMenu) {
        drawMenuDecoration(option, painter, widget);
        return;
    }

    if (element == PE_FrameMenu) {
        return;
    }

    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void DMenuProxyStyle::drawControl(ControlElement element,
        const QStyleOption* option, QPainter* painter,
        const QWidget* widget) const {
    // QMenu::paintEvent 在绘制 PE_PanelMenu 后会用 setClipRegion(ReplaceClip)
    // 重置裁剪区，因此菜单项（含悬浮高亮条）需要再次裁剪到圆角面板内，
    // 避免高亮条超出圆角菜单边界。
    if (widget && (element == CE_MenuItem || element == CE_MenuScroller
            || element == CE_MenuVMargin || element == CE_MenuHMargin
            || element == CE_MenuEmptyArea)) {
        painter->save();
        painter->setClipPath(menuPanelPath(widget), Qt::IntersectClip);
        QProxyStyle::drawControl(element, option, painter, widget);
        painter->restore();
        return;
    }

    QProxyStyle::drawControl(element, option, painter, widget);
}

// Non treeland: draw the style manually
void DMenuProxyStyle::drawMenuDecoration(const QStyleOption* option,
        QPainter* painter, const QWidget* widget) const {
    Q_UNUSED(option)

    if (!widget) {
        return;
    }

    const QPainterPath bgPath = menuPanelPath(widget);

    painter->setRenderHint(QPainter::Antialiasing);
    painter->save();
    painter->setCompositionMode(QPainter::CompositionMode_Source);
    painter->fillRect(widget->rect(), Qt::transparent);
    painter->restore();

    const bool blurOn = menuBlurActive();
    QColor bgColor = widget->palette().color(QPalette::Window);
    if (blurOn)
        bgColor.setAlphaF(menuAlpha());
    painter->fillPath(bgPath, bgColor);
    painter->strokePath(bgPath, QPen(QColor(0, 0, 0, 20), 1));
}

void DMenuEffect::install(QMenu* menu) {
    if (!menu || !isWaylandPlatform()) {
        return;
    }

    if (menu->property(kInstalledProperty).toBool()) {
        return;
    }

    menu->setProperty(kInstalledProperty, true);

    menu->setAttribute(Qt::WA_TranslucentBackground);
    DMenuWayland::setMenuLayerRole(menu);
    if (QWindow* win = menu->windowHandle()) {
        QSurfaceFormat fmt = win->requestedFormat();
        if (fmt.alphaBufferSize() <= 0) {
            fmt.setAlphaBufferSize(8);
            win->setFormat(fmt);
        }
    }

    // 不预留透明阴影边距：Wayland 下合成器只模糊菜单本体区域，
    // 预留边距会露出未模糊的一圈透明边框。
    menu->setContentsMargins(0, 0, 0, 0);

    QStyle* base = menuBaseStyle();
    if (!base) {
        return;
    }
    DMenuProxyStyle* proxy = new DMenuProxyStyle(base);
    proxy->setParent(menu);
    menu->setStyle(proxy);

    new DMenuEffect(menu);
}

DMenuEffect::DMenuEffect(QMenu* menu) : QObject(menu), m_menu(menu) {
    m_menu->installEventFilter(this);
}

bool DMenuEffect::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_menu) {
        switch (event->type()) {
        case QEvent::Show:
            alignPanelToAnchor();
            QTimer::singleShot(0, this, [this]() {
                if (m_menu)
                    m_menu->update();
                placeMenu();
                updateBlur();
            });
            break;
        case QEvent::Move:
            maybeFlipSubmenu();
            QTimer::singleShot(0, this, [this]() { updateBlur(); });
            break;
        case QEvent::Resize:
            QTimer::singleShot(0, this, [this]() { updateBlur(); });
            break;
        case QEvent::Hide:
            clearBlur();
            break;
        default:
            break;
        }
    }

    return QObject::eventFilter(watched, event);
}

void DMenuEffect::setupLayerShell() {}

void DMenuEffect::alignPanelToAnchor() {
    if (!m_menu)
        return;

    m_flipTried = false;

    const QMargins sm = m_menu->contentsMargins();
    QPoint winPos = m_menu->pos();  // 弹出窗口的 pos() 即全局坐标

    if (QMenu* pm = parentMenuOf(m_menu)) {
        const QMargins pmm = pm->contentsMargins();
        const int parentLeft = pm->mapToGlobal(QPoint(0, 0)).x();
        const bool opensLeft = winPos.x() < parentLeft;

        if (opensLeft) {
            const int parentPanelLeft = parentLeft + pmm.left();
            winPos.setX(parentPanelLeft - m_menu->width() + sm.right());
        } else {
            const int parentPanelRight = parentLeft + pm->width() - pmm.right();
            winPos.setX(parentPanelRight - sm.left());
        }

        // Fix Qt 6.11+ menu gap.
        QRect itemRect;
        const auto acts = pm->actions();
        for (QAction* a : acts) {
            if (a->menu() == m_menu) {
                itemRect = pm->actionGeometry(a);
                break;
            }
        }
        if (itemRect.isValid()) {
            const int left = pmm.left() + sm.right();
            const int right = qMax(left + 1, pm->width() - pmm.right() - sm.left());
            DMenuWayland::setParentAnchorRect(m_menu,
                QRect(left, itemRect.top() - sm.top(), right - left,
                    itemRect.height() + sm.top() + sm.bottom()));
        }
    } else {
        winPos -= QPoint(sm.left(), sm.top());
    }

    // 记在 move() 之前：move() 会同步派发 QEvent::Move，maybeFlipSubmenu() 要靠
    // 「实到位置 vs 请求位置」来判断是不是被合成器拽回来了。
    m_requestedPos = winPos;
    m_menu->move(winPos);
}

void DMenuEffect::maybeFlipSubmenu() {
    if (!m_menu || m_flipTried)
        return;

    QMenu* pm = parentMenuOf(m_menu);
    if (!pm)
        return;

    if (m_menu->pos().x() >= m_requestedPos.x())
        return;

    m_flipTried = true;

    const QMargins sm = m_menu->contentsMargins();
    const QMargins pmm = pm->contentsMargins();
    const int parentPanelLeft = pm->mapToGlobal(QPoint(0, 0)).x() + pmm.left();

    const QPoint flipped(parentPanelLeft - m_menu->width() + sm.right(),
        m_requestedPos.y());

    if (menuDebug()) {
        qDebug() << "(DMenu) Submenu constrained, flipping to parent's left:"
                 << m_requestedPos << "->" << flipped;
    }

    m_requestedPos = flipped;
    m_menu->move(flipped);
}

// From GXDE's fork of Deepin-menu
void DMenuEffect::placeMenu() {
    if (!m_menu || !m_menu->isVisible())
        return;
    if (!DMenuWayland::isLayerShellActive()) {
        // Abort using layer-shell-qt shall be returned now.
        return;
    }

    if (QMenu* pm = qobject_cast<QMenu*>(m_menu->parentWidget())) {
        QRect ar;
        const auto acts = pm->actions();
        for (QAction* a : acts) {
            if (a->menu() == m_menu) {
                ar = pm->actionGeometry(a);
                break;
            }
        }
        const QPoint off(pm->width() - pm->contentsMargins().right(), ar.top());
        DMenuWayland::placeRelativeToWindow(m_menu, off.x(), off.y());
    } else {
        DMenuWayland::placeAtCursor(m_menu, 0);
    }
}

void DMenuEffect::updateBlur() {
    if (!m_menu || !m_menu->isVisible()) {
        return;
    }

    QWindow* window = m_menu->windowHandle();
    if (!window) {
        return;
    }

    if (!menuBlurEnabled()) {
        clearBlur();
        return;
    }

    const QMargins sm = m_menu->contentsMargins();
    const QRect panel(sm.left(), sm.top(),
        m_menu->width() - sm.left() - sm.right(),
        m_menu->height() - sm.top() - sm.bottom());

    if (panel.isEmpty()) {
        return;
    }

    const QRegion region = roundedRegion(panel, kRadius);

    if (menuDebug())
        qDebug() << "(DMenu) Blur updated: " << m_menu->size() << panel;

    DKWinBlurManager::instance()->setBlur(window, region);
}

void DMenuEffect::clearBlur() {
    if (!m_menu) {
        return;
    }

    if (QWindow* window = m_menu->windowHandle()) {
        DKWinBlurManager::instance()->clearBlur(window);
    }
}

DWIDGET_END_NAMESPACE
