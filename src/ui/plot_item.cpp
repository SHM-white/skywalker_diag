#include "plot_item.h"

#include <QFontMetricsF>
#include <QHoverEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {
const QColor background("#0b141f");
const QColor grid("#1e3041");
const QColor axis("#8297ac");

struct Range {
    double low;
    double high;
};

Range scaleFor(const Trace &t, int first, int end)
{
    if (!t.style.automatic)
        return {t.style.low, t.style.high};
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (int i = first; i < end; ++i) {
        const auto v = t.history.at(i).value;
        if (std::isfinite(v)) {
            low = std::min(low, v);
            high = std::max(high, v);
        }
    }
    if (!std::isfinite(low))
        return {-1, 1};
    const auto pad = high > low ? 0.10 * (high - low) : std::max(0.5, std::abs(high) * 0.05);
    return {low - pad, high + pad};
}

QString label(double value)
{
    return QString::number(value, 'g', 4);
}

// Keep first, last, and both extrema of each horizontal pixel in time order.
// A discontinuity flushes the column even if it occurs inside the same pixel.
struct Column {
    int x = 0;
    int first = -1;
    int last = -1;
    int bottom = -1;
    int top = -1;
};

void drawSeries(QPainter &p, const Trace &t, const QRectF &area, Range range,
                qint64 left, qint64 span, int first, int end, bool focused)
{
    if (end <= first)
        return;
    const auto &history = t.history;
    const double sx = area.width() / double(span);
    const auto mapX = [&](int i) {
        return area.left() + double(history.at(i).timeUs - left) * sx;
    };
    const auto mapY = [&](int i) {
        const double norm = (history.at(i).value - range.low) / (range.high - range.low);
        return area.bottom() - std::clamp(norm, -2.0, 3.0) * area.height();
    };

    QPainterPath line;
    line.reserve(std::min(end - first, int(area.width() * 4) + 8));
    Column col;
    bool penUp = true;
    QPointF lastPoint;
    const auto flush = [&] {
        if (col.first < 0)
            return;
        std::array<int, 4> indices{col.first, std::min(col.bottom, col.top),
                                  std::max(col.bottom, col.top), col.last};
        int previous = -1;
        for (int i : indices) {
            if (i == previous)
                continue;
            previous = i;
            const QPointF point(mapX(i), mapY(i));
            if (penUp) {
                line.moveTo(point);
                penUp = false;
            } else {
                if (t.channel.type == sl::Type::Bool)
                    line.lineTo(point.x(), lastPoint.y());
                line.lineTo(point);
            }
            lastPoint = point;
        }
        col.first = -1;
    };

    for (int i = first; i < end; ++i) {
        const auto &sample = history.at(i);
        const int column = int(std::floor(mapX(i)));
        if (sample.gap || col.x != column)
            flush();
        if (sample.gap)
            penUp = true;
        if (!std::isfinite(sample.value))
            continue;
        if (col.first < 0) {
            col = {column, i, i, i, i};
        } else {
            col.last = i;
            if (sample.value < history.at(col.bottom).value)
                col.bottom = i;
            if (sample.value > history.at(col.top).value)
                col.top = i;
        }
    }
    flush();

    p.save();
    p.setClipRect(area.adjusted(-1, -1, 1, 1), Qt::IntersectClip);
    p.setRenderHint(QPainter::Antialiasing);
    QColor color = t.style.color;
    if (!focused)
        color.setAlpha(190);
    p.setPen(QPen(color, focused ? 1.8 : 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(line);
    if (!penUp && area.contains(lastPoint)) {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(lastPoint, 2.6, 2.6);
    }
    p.restore();
}

QString timeLabel(qint64 us)
{
    const auto ms = std::max<qint64>(0, us / 1000);
    return QStringLiteral("%1:%2.%3")
        .arg(ms / 60000, 2, 10, QLatin1Char('0'))
        .arg((ms / 1000) % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

void drawCursor(QPainter &p, const Trace &trace, qint64 at, const QPointF &pointer, const QRectF &bounds)
{
    const auto &history = trace.history;
    int i = history.lowerBound(at);
    if (i == history.count() || history.at(i).timeUs > at)
        --i;
    QString value = QStringLiteral("—");
    if (i >= 0) {
        const auto &point = history.at(i);
        if (std::isfinite(point.value))
            value = QString::number(point.value, 'g', 7) + QStringLiteral(" ") + trace.channel.unit;
        else
            value = QStringLiteral("无效");
    }
    const auto tipWidth = std::min(224.0, bounds.width() - 8.0);
    if (tipWidth < 90 || bounds.height() < 62)
        return;
    const auto x = pointer.x() + tipWidth + 14.0 > bounds.right()
        ? std::max(bounds.left(), pointer.x() - tipWidth - 12.0) : pointer.x() + 12.0;
    const auto y = std::clamp(pointer.y() - 28, bounds.top() + 1, bounds.bottom() - 58);
    QRectF box(x, y, tipWidth, 56);
    p.setPen(QColor("#42586c"));
    p.setBrush(QColor(20, 33, 48, 245));
    p.drawRoundedRect(box, 6, 6);
    const QFontMetricsF fm(p.font());
    p.setPen(trace.style.color);
    p.drawText(box.adjusted(10, 5, -8, -28), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(trace.channel.name, Qt::ElideRight, tipWidth - 18));
    p.setPen(QColor("#f2f6fd"));
    p.drawText(box.adjusted(10, 27, -8, -5), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(timeLabel(at) + QStringLiteral("   ") + value, Qt::ElideRight, tipWidth - 18));
}
}

PlotItem::PlotItem(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAcceptHoverEvents(true);
    setOpaquePainting(true);
    setFillColor(background);
    connect(this, &PlotItem::scaleChanged, this, [this] { update(); });
    connect(this, &QQuickItem::visibleChanged, this, [this] {
        if (isVisible())
            update();
    });
}

void PlotItem::setCatalog(CatalogModel *model)
{
    if (m_catalog == model)
        return;
    disconnect(m_updates);
    m_catalog = model;
    if (model) {
        m_updates = connect(model, &CatalogModel::frameChanged, this, [this] {
            if (isVisible())
                update();
        });
    }
    emit catalogChanged();
    update();
}

void PlotItem::setSeconds(int value)
{
    if (value != m_seconds && ViewConfig::validSeconds(value)) {
        m_seconds = value;
        emit scaleChanged();
    }
}

void PlotItem::setStacked(bool value)
{
    if (m_stacked != value) {
        m_stacked = value;
        emit scaleChanged();
    }
}

void PlotItem::setVerticalOffset(qreal value)
{
    if (m_offset != value) {
        m_offset = value;
        emit scaleChanged();
    }
}

void PlotItem::setFocusRow(int row)
{
    if (m_focus != row) {
        m_focus = row;
        emit scaleChanged();
    }
}

void PlotItem::setReplay(bool value)
{
    if (m_replay != value) {
        m_replay = value;
        emit scaleChanged();
    }
}

void PlotItem::hoverMoveEvent(QHoverEvent *event)
{
    m_hover = event->position();
    update();
}

void PlotItem::hoverLeaveEvent(QHoverEvent *)
{
    m_hover = {-1, -1};
    update();
}

void PlotItem::paint(QPainter *painter)
{
    // QQuickPaintedItem synchronizes paint with the GUI thread. Only this
    // thread reads the ring here. I/O never calls a model or painter method.
    QPainter &p = *painter;
    const auto *model = m_catalog.data();
    if (!model || width() < 150 || height() < 85)
        return;
    QFont font = p.font();
    font.setPixelSize(11);
    p.setFont(font);
    const auto &rows = model->activeRows();
    const int count = model->visibleCount();
    const QRectF bounds(0, 0, width(), height());
    const QRectF graph = bounds.adjusted(m_stacked ? 122 : 68, 10, -18, -28);
    const qint64 span = qint64(m_seconds) * 1'000'000;
    const qint64 right = model->nowUs();
    const qint64 left = right - span;
    const int ticks = graph.width() > 720 && m_seconds >= 5 ? 10
        : (graph.width() >= 375 ? 5 : 2);
    const double step = graph.width() / ticks;

    for (int i = 0; i <= ticks; ++i) {
        const double x = graph.left() + i * step;
        p.setPen(grid);
        p.drawLine(QPointF(x, graph.top()), QPointF(x, graph.bottom()));
        const qint64 time = left + span * i / ticks;
        QString text;
        if (m_replay && time >= 0)
            text = QString::number(double(time) / 1e6, 'f', 1) + QStringLiteral(" s");
        else if (!m_replay)
            text = QString::number(double(time - right) / 1e6, 'g', 4) + QStringLiteral(" s");
        const auto dx = i == ticks ? -53.0 : -32.0;
        p.setPen(axis);
        p.drawText(QRectF(x + dx, graph.bottom() + 4, 64, 20),
                   (i == ticks ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignVCenter, text);
    }

    int primary = -1;
    for (const int row : rows) {
        if (model->trace(row).style.visible && (primary < 0 || row == m_focus))
            primary = row;
    }
    const auto trackHeight = m_stacked && count ? std::max(88.0, graph.height() / count) : graph.height();
    const auto trackRect = [&](int at) {
        if (!m_stacked)
            return graph;
        const double top = graph.top() + at * trackHeight - m_offset;
        return QRectF(graph.left(), top + 7, graph.width(), trackHeight - 14);
    };
    int track = 0;
    int cursorRow = m_stacked ? -1 : primary;
    p.save();
    p.setClipRect(QRectF(0, graph.top() - 6, width(), graph.height() + 10));
    if (!m_stacked) {
        for (int i = 0; i <= 4; ++i) {
            const auto y = graph.top() + graph.height() * i / 4;
            p.setPen(i == 2 ? QColor("#2c4155") : grid);
            p.drawLine(QPointF(graph.left(), y), QPointF(graph.right(), y));
        }
    }
    for (const int row : rows) {
        const auto &t = model->trace(row);
        if (!t.style.visible)
            continue;
        const auto area = trackRect(track++);
        if (!area.intersects(graph))
            continue;
        const auto &samples = t.history;
        const int first = samples.lowerBound(left);
        const int end = samples.lowerBound(right + 1);
        const Range range = scaleFor(t, first, end);
        if (m_stacked) {
            if (area.contains(m_hover))
                cursorRow = row;
            p.setPen(grid);
            p.drawLine(QPointF(area.left(), area.center().y()), QPointF(area.right(), area.center().y()));
            p.drawLine(QPointF(8, area.bottom() + 7), QPointF(area.right(), area.bottom() + 7));
            p.setPen(t.style.color);
            const auto name = QFontMetricsF(font).elidedText(t.channel.name, Qt::ElideMiddle, 108);
            p.drawText(QRectF(8, area.center().y() - 10, 108, 20), Qt::AlignVCenter | Qt::AlignLeft, name);
            p.setPen(axis);
            p.drawText(QRectF(8, area.top(), 104, 17), Qt::AlignVCenter | Qt::AlignRight, label(range.high));
            p.drawText(QRectF(8, area.bottom() - 17, 104, 17), Qt::AlignVCenter | Qt::AlignRight, label(range.low));
        } else if (row == primary) {
            p.setPen(t.style.color);
            for (int i = 0; i <= 4; ++i) {
                const auto y = area.top() + area.height() * i / 4;
                p.drawText(QRectF(0, y - 8, 60, 16), Qt::AlignRight | Qt::AlignVCenter,
                           label(range.high - i * (range.high - range.low) / 4.0));
            }
        }
        drawSeries(p, t, area, range, left, span, first, end, m_stacked || row == primary);
    }
    p.restore();
    if (cursorRow >= 0 && graph.contains(m_hover)) {
        const auto x = m_hover.x();
        p.setPen(QPen(QColor("#91aabb"), 1, Qt::DashLine));
        p.drawLine(QPointF(x, graph.top()), QPointF(x, graph.bottom()));
        const auto time = left + qint64((x - graph.left()) / graph.width() * double(span));
        if (time >= 0)
            drawCursor(p, model->trace(cursorRow), time, m_hover, bounds);
    }
}
