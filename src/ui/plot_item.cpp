#include "plot_item.h"

#include <QFontMetricsF>
#include <QHoverEvent>
#include <QImage>
#include <QPainter>
#include <QQuickWindow>
#include <QSGClipNode>
#include <QSGFlatColorMaterial>
#include <QSGGeometryNode>
#include <QSGSimpleTextureNode>
#include <QSGVertexColorMaterial>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <QtMath>

namespace {
const QColor background("#0b141f");
const QColor axis("#8297ac");

using Vertex = QSGGeometry::ColoredPoint2D;
using Vertices = std::vector<Vertex>;

struct Color {
    uchar r, g, b, a;

    Vertex at(double x, double y) const { return {float(x), float(y), r, g, b, a}; }
};

constexpr Color grid{0x1e, 0x30, 0x41, 255};
constexpr Color centerLine{0x2c, 0x41, 0x55, 255};

class Batch : public QSGGeometryNode {
public:
    Batch()
    {
        m_geometry.setDrawingMode(QSGGeometry::DrawTriangles);
        setGeometry(&m_geometry);
        setMaterial(&m_material);
    }

    void uploadRange(const Vertex *data, int count)
    {
        // Qt 6.5–6.8 tie vertex count to allocation. Leave a little room for
        // fluctuating sample counts and collapse unused triangles to a point.
        const int capacity = m_geometry.vertexCount();
        if (count == 0) {
            if (capacity != 0) {
                m_geometry.allocate(0);
                markDirty(DirtyGeometry);
            }
            return;
        }
        if (count > capacity || count < capacity - capacity / 8)
            m_geometry.allocate(count + (count / 96) * 6);
        auto *out = m_geometry.vertexDataAsColoredPoint2D();
        std::copy(data, data + count, out);
        std::fill(out + count, out + m_geometry.vertexCount(), Vertex{});
        markDirty(DirtyGeometry);
    }

    void upload()
    {
        uploadRange(vertices.data(), int(vertices.size()));
        vertices.clear();
    }

    Vertices vertices;

private:
    QSGGeometry m_geometry{QSGGeometry::defaultAttributes_ColoredPoint2D(), 0, 0,
                           QSGGeometry::UnsignedIntType};
    QSGVertexColorMaterial m_material;
};

class TraceBatches : public QSGNode {
public:
    // Keep every QSGGeometryNode strictly under 65,535 vertices so Qt Quick's
    // 16-bit indexed batch renderer never truncates high-density multi-trace plots.
    // Multiple of 18 (quad = 6 verts, marker = 18 verts) so no primitive is split.
    static constexpr int MaxChunkVertices = 54000;

    void upload()
    {
        const int total = int(vertices.size());
        int chunkIndex = 0;
        for (int offset = 0; offset < total; offset += MaxChunkVertices) {
            const int chunk = std::min(MaxChunkVertices, total - offset);
            if (chunkIndex >= int(m_batches.size())) {
                auto *batch = new Batch;
                appendChildNode(batch);
                m_batches.push_back(batch);
            }
            m_batches[size_t(chunkIndex)]->uploadRange(vertices.data() + offset, chunk);
            ++chunkIndex;
        }
        for (int i = chunkIndex; i < int(m_batches.size()); ++i)
            m_batches[size_t(i)]->uploadRange(nullptr, 0);
        vertices.clear();
    }

    Vertices vertices;

private:
    std::vector<Batch *> m_batches;
};

void initRect(QSGBasicGeometryNode *node)
{
    auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 4);
    geometry->setDrawingMode(QSGGeometry::DrawTriangleStrip);
    node->setGeometry(geometry);
    node->setFlag(QSGNode::OwnsGeometry);
}

void updateRect(QSGBasicGeometryNode *node, const QRectF &rect)
{
    QSGGeometry::updateRectGeometry(node->geometry(), rect);
    node->markDirty(QSGNode::DirtyGeometry);
}

struct PlotNode : QSGNode {
    QSGGeometryNode *back = new QSGGeometryNode;
    Batch *lines = new Batch;
    QSGClipNode *clip = new QSGClipNode;
    TraceBatches *traces = new TraceBatches;
    QSGSimpleTextureNode *overlay = nullptr;
    QRectF bounds;

    PlotNode()
    {
        initRect(back);
        auto *material = new QSGFlatColorMaterial;
        material->setColor(background);
        back->setMaterial(material);
        back->setFlag(OwnsMaterial);
        appendChildNode(back);
        appendChildNode(lines);
        initRect(clip);
        clip->setIsRectangular(true);
        clip->appendChildNode(traces);
        appendChildNode(clip);
    }

    void setOverlay(QSGTexture *texture)
    {
        if (!overlay) {
            overlay = new QSGSimpleTextureNode;
            overlay->setOwnsTexture(true);
            overlay->setFiltering(QSGTexture::Linear);
            appendChildNode(overlay);
        }
        overlay->setTexture(texture);
        overlay->setRect(bounds);
    }
};

struct Range {
    double low;
    double high;
};

struct Column {
    int x = 0;
    int first = -1;
    int last = -1;
    int bottom = -1;
    int top = -1;
    double minimum = 0;
    double maximum = 0;

    void flush(std::vector<int> &indices)
    {
        if (first < 0)
            return;
        // The extrema can occur in either order and coincide with the endpoints.
        indices.push_back(first);
        for (int i : {std::min(bottom, top), std::max(bottom, top), last}) {
            if (indices.back() != i)
                indices.push_back(i);
        }
        first = -1;
    }
};

Range decimate(const Trace &t, const QRectF &area, qint64 left, qint64 right,
               double sx, bool useDeviceTime, std::vector<int> &indices)
{
    const auto &samples = t.history;
    const int first = samples.lowerBound(left, useDeviceTime);
    const int end = samples.lowerBound(right + 1, useDeviceTime);
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    indices.clear();
    Column col;
    for (int i = first; i < end; ++i) {
        const auto &sample = samples.at(i);
        const qint64 tUs = useDeviceTime ? sample.deviceTimeUs : sample.timeUs;
        const int x = int(std::floor(area.left() + double(tUs - left) * sx));
        const bool valid = std::isfinite(sample.value);
        const bool gap = sample.gap || !valid;
        if (gap || x != col.x)
            col.flush(indices);
        if (gap && !indices.empty() && indices.back() != -1)
            indices.push_back(-1);

        if (!valid)
            continue;
        const double value = sample.value;
        if (t.style.automatic) {
            low = std::min(low, value);
            high = std::max(high, value);
        }
        if (col.first < 0) {
            col = {x, i, i, i, i, value, value};
            continue;
        }
        col.last = i;
        if (value < col.minimum) {
            col.minimum = value;
            col.bottom = i;
        }
        if (value > col.maximum) {
            col.maximum = value;
            col.top = i;
        }
    }
    col.flush(indices);

    if (!t.style.automatic)
        return {t.style.low, t.style.high};
    if (!std::isfinite(low))
        return {-1, 1};
    const double pad = high > low ? 0.10 * (high - low) : std::max(0.5, std::abs(high) * 0.05);
    return {low - pad, high + pad};
}

void quad(Vertices &out, Vertex a, Vertex b, Vertex c, Vertex d)
{
    out.insert(out.end(), {a, b, c, c, b, d});
}

void horizontal(Vertices &out, double left, double right, double y, Color color)
{
    quad(out, color.at(left, y - 0.5), color.at(left, y + 0.5),
         color.at(right, y - 0.5), color.at(right, y + 0.5));
}

void segment(Vertices &out, QPointF a, QPointF b, double top, double bottom,
             float halfWidth, Color color)
{
    // Clip the centerline before expansion, including segments crossing both edges.
    if (a.y() > b.y())
        std::swap(a, b);
    if (b.y() < top || a.y() > bottom)
        return;
    if (a.y() < top || b.y() > bottom) {
        const double slope = (b.x() - a.x()) / (b.y() - a.y());
        if (a.y() < top)
            a = QPointF(a.x() + (top - a.y()) * slope, top);
        if (b.y() > bottom)
            b = QPointF(b.x() + (bottom - b.y()) * slope, bottom);
    }

    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double length = std::sqrt(dx * dx + dy * dy);
    if (length == 0)
        return;
    const double scale = halfWidth / length;
    const double nx = -dy * scale;
    const double ny = dx * scale;
    quad(out, color.at(a.x() + nx, a.y() + ny), color.at(a.x() - nx, a.y() - ny),
         color.at(b.x() + nx, b.y() + ny), color.at(b.x() - nx, b.y() - ny));
}

void marker(Vertices &out, const QPointF &point, Color color)
{
    constexpr float r = 2.6f;
    constexpr float h = r * 0.8660254f;
    constexpr std::array<QPointF, 7> rim{{
        {r, 0}, {r / 2, h}, {-r / 2, h}, {-r, 0}, {-r / 2, -h}, {r / 2, -h}, {r, 0}
    }};
    const auto center = color.at(point.x(), point.y());
    for (int i = 0; i < 6; ++i) {
        const auto a = point + rim[i];
        const auto b = point + rim[i + 1];
        out.insert(out.end(), {center, color.at(a.x(), a.y()), color.at(b.x(), b.y())});
    }
}

void appendTrace(Vertices &out, const Trace &t, const QRectF &area, Range range,
                 qint64 left, double sx, bool useDeviceTime, const std::vector<int> &indices, bool focused)
{
    const auto &c = t.style.color;
    const uchar a = focused ? 255 : 190;
    const Color color{uchar(c.red() * a / 255), uchar(c.green() * a / 255),
                      uchar(c.blue() * a / 255), a};
    const float halfWidth = focused ? 0.9f : 0.625f;
    const double sy = area.height() / (range.high - range.low);
    const auto line = [&](QPointF from, QPointF to) {
        segment(out, from, to, area.top() - 1, area.bottom() + 1, halfWidth, color);
    };

    bool penUp = true;
    QPointF lastPoint;
    for (int i : indices) {
        if (i < 0) {
            penUp = true;
            continue;
        }
        const auto &sample = t.history.at(i);
        const qint64 tUs = useDeviceTime ? sample.deviceTimeUs : sample.timeUs;
        const QPointF point(area.left() + double(tUs - left) * sx,
                            area.bottom() - (sample.value - range.low) * sy);
        if (!penUp) {
            if (t.channel.type == sl::Type::Bool) {
                const QPointF corner(point.x(), lastPoint.y());
                line(lastPoint, corner);
                line(corner, point);
            } else {
                line(lastPoint, point);
            }
        }
        lastPoint = point;
        penUp = false;
    }
    if (!penUp && area.contains(lastPoint))
        marker(out, lastPoint, color);
}

QString label(double value)
{
    return QString::number(value, 'g', 4);
}

QString timeLabel(qint64 us)
{
    const auto ms = std::max<qint64>(0, us / 1000);
    return QStringLiteral("%1:%2.%3")
        .arg(ms / 60000, 2, 10, QLatin1Char('0'))
        .arg((ms / 1000) % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

void drawCursor(QPainter &p, const Trace &trace, qint64 at, bool useDeviceTime,
                const QPointF &pointer, const QRectF &bounds)
{
    const auto &history = trace.history;
    int i = history.lowerBound(at, useDeviceTime);
    if (i == history.count()) {
        --i;
    } else {
        const auto &sample = history.at(i);
        if ((useDeviceTime ? sample.deviceTimeUs : sample.timeUs) > at)
            --i;
    }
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

void drawTimeLabel(QPainter &p, double x, double bottom, qint64 time, qint64 right,
                   bool replay, bool last)
{
    QString text;
    if (replay && time >= 0)
        text = QString::number(double(time) / 1e6, 'f', 1) + QStringLiteral(" s");
    else if (!replay)
        text = QString::number(double(time - right) / 1e6, 'g', 4) + QStringLiteral(" s");
    p.setPen(axis);
    p.drawText(QRectF(x - (last ? 53 : 32), bottom + 4, 64, 20),
               (last ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignVCenter, text);
}

void drawTrackLabels(QPainter &p, const Trace &t, const QRectF &area, Range range)
{
    p.setPen(t.style.color);
    const auto name = QFontMetricsF(p.font()).elidedText(t.channel.name, Qt::ElideMiddle, 108);
    p.drawText(QRectF(8, area.center().y() - 10, 108, 20), Qt::AlignVCenter | Qt::AlignLeft, name);
    p.setPen(axis);
    p.drawText(QRectF(8, area.top(), 104, 17), Qt::AlignVCenter | Qt::AlignRight, label(range.high));
    p.drawText(QRectF(8, area.bottom() - 17, 104, 17), Qt::AlignVCenter | Qt::AlignRight, label(range.low));
}

void drawAxisLabels(QPainter &p, const QColor &color, const QRectF &area, Range range)
{
    p.setPen(color);
    for (int i = 0; i <= 4; ++i) {
        const double y = area.top() + area.height() * i / 4;
        p.drawText(QRectF(0, y - 8, 60, 16), Qt::AlignRight | Qt::AlignVCenter,
                   label(range.high - i * (range.high - range.low) / 4.0));
    }
}
}

PlotItem::PlotItem(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setAcceptHoverEvents(true);
    connect(this, &PlotItem::scaleChanged, this, &PlotItem::invalidateOverlay);
    connect(this, &PlotItem::catalogChanged, this, &PlotItem::invalidateOverlay);
    connect(this, &QQuickItem::visibleChanged, this, &PlotItem::invalidateOverlay);
}

void PlotItem::invalidateOverlay()
{
    m_overlayDirty = true;
    if (isVisible())
        update();
}

void PlotItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    invalidateOverlay();
}

void PlotItem::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged)
        invalidateOverlay();
}

void PlotItem::setCatalog(CatalogModel *model)
{
    if (m_catalog == model)
        return;
    disconnect(m_updates);
    disconnect(m_summary);
    m_catalog = model;
    if (model) {
        m_summary = connect(model, &CatalogModel::summaryChanged, this, &PlotItem::invalidateOverlay);
        m_updates = connect(model, &CatalogModel::frameChanged, this, [this] {
            if (isVisible())
                update();
        });
    }
    emit catalogChanged();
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
        if (m_stacked)
            m_manualY = false;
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
    if (m_focus != row || m_manualY) {
        m_focus = row;
        m_manualY = false;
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

void PlotItem::setUseDeviceTime(bool enabled)
{
    if (m_useDeviceTime != enabled) {
        m_useDeviceTime = enabled;
        emit scaleChanged();
    }
}

void PlotItem::zoomY(qreal factor, qreal normY)
{
    if (m_stacked || !std::isfinite(factor) || factor <= 0.0)
        return;
    if (!m_manualY) {
        m_manualLow = m_lastLow;
        m_manualHigh = m_lastHigh;
        m_manualY = true;
    }
    const double span = m_manualHigh - m_manualLow;
    if (!(span > 0.0) || !std::isfinite(span))
        return;
    const double clampedNorm = std::clamp(double(normY), 0.0, 1.0);
    const double anchor = m_manualHigh - clampedNorm * span;
    const double nextSpan = std::clamp(span / double(factor), 1e-7, 1e12);
    m_manualHigh = anchor + clampedNorm * nextSpan;
    m_manualLow = m_manualHigh - nextSpan;
    emit scaleChanged();
}

void PlotItem::panY(qreal deltaPixels)
{
    if (m_stacked || !std::isfinite(deltaPixels) || deltaPixels == 0.0)
        return;
    const double graphHeight = std::max(1.0, double(height()) - 38.0);
    if (!m_manualY) {
        m_manualLow = m_lastLow;
        m_manualHigh = m_lastHigh;
        m_manualY = true;
    }
    const double span = m_manualHigh - m_manualLow;
    if (!(span > 0.0) || !std::isfinite(span))
        return;
    const double shift = (double(deltaPixels) / graphHeight) * span;
    m_manualLow += shift;
    m_manualHigh += shift;
    emit scaleChanged();
}

void PlotItem::resetZoom()
{
    if (m_manualY) {
        m_manualY = false;
        emit scaleChanged();
    }
}

void PlotItem::hoverMoveEvent(QHoverEvent *event)
{
    m_hover = event->position();
    invalidateOverlay();
}

void PlotItem::hoverLeaveEvent(QHoverEvent *)
{
    m_hover = {-1, -1};
    invalidateOverlay();
}

QSGNode *PlotItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    // Qt Quick blocks the GUI thread during synchronization. Keep all model
    // reads here and only retain geometry and the overlay texture for rendering.
    auto *root = oldNode ? static_cast<PlotNode *>(oldNode) : new PlotNode;
    const QRectF bounds(0, 0, width(), height());
    if (!oldNode || root->bounds != bounds) {
        root->bounds = bounds;
        updateRect(root->back, bounds);
    }

    const auto *model = m_catalog.data();
    if (!model || width() < 150 || height() < 85) {
        root->lines->upload();
        root->traces->upload();
        if (root->overlay)
            root->overlay->setRect(QRectF());
        m_overlayDirty = true;
        return root;
    }

    const QRectF graph = bounds.adjusted(m_stacked ? 122 : 68, 10, -18, -28);
    const QRectF clipRect = graph.adjusted(-1, -1, 1, 1);
    if (root->clip->clipRect() != clipRect) {
        root->clip->setClipRect(clipRect);
        updateRect(root->clip, clipRect);
    }

    const qreal dpr = std::max(1.0, window()->effectiveDevicePixelRatio());
    const QSize size(qCeil(width() * dpr), qCeil(height() * dpr));
    if (!root->overlay || size != m_overlaySize || dpr != m_overlayDpr)
        m_overlayDirty = true;

    QImage img;
    std::optional<QPainter> painter;
    if (m_overlayDirty || !m_overlayTimer.isValid() || m_overlayTimer.elapsed() >= 100) {
        img = QImage(size, QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(dpr);
        img.fill(Qt::transparent);
        painter.emplace(&img);
        QFont font = painter->font();
        font.setPixelSize(11);
        painter->setFont(font);
    }

    const qint64 span = qint64(m_seconds) * 1'000'000;
    const qint64 right = model->currentTimeUs(m_useDeviceTime);
    const qint64 left = right - span;
    const double sx = graph.width() / double(span);
    const int ticks = graph.width() > 720 && m_seconds >= 5 ? 10
        : (graph.width() >= 375 ? 5 : 2);
    const double step = graph.width() / ticks;
    auto &lines = root->lines->vertices;
    for (int i = 0; i <= ticks; ++i) {
        const double x = graph.left() + i * step;
        quad(lines, grid.at(x - 0.5, graph.top()), grid.at(x + 0.5, graph.top()),
             grid.at(x - 0.5, graph.bottom()), grid.at(x + 0.5, graph.bottom()));
        if (painter)
            drawTimeLabel(*painter, x, graph.bottom(), left + span * i / ticks, right, m_replay, i == ticks);
    }

    const QRectF labelBounds(0, graph.top() - 6, width(), graph.height() + 10);
    if (painter)
        painter->setClipRect(labelBounds);
    if (!m_stacked) {
        for (int i = 0; i <= 4; ++i) {
            const double y = graph.top() + graph.height() * i / 4;
            horizontal(lines, graph.left(), graph.right(), y, i == 2 ? centerLine : grid);
        }
    }

    const auto &rows = model->activeRows();
    const int count = model->visibleCount();
    int primary = -1;
    int firstVisible = -1;
    std::optional<Range> sharedRange;
    if (!m_stacked) {
        for (int row : rows) {
            if (!model->trace(row).style.visible)
                continue;
            if (firstVisible < 0)
                firstVisible = row;
            if (row == m_focus)
                primary = row;
        }
        if (m_manualY) {
            sharedRange = Range{m_manualLow, m_manualHigh};
        } else if (primary >= 0) {
            sharedRange = decimate(model->trace(primary), graph, left, right, sx, m_useDeviceTime, m_indices);
        } else {
            double allLow = std::numeric_limits<double>::infinity();
            double allHigh = -allLow;
            for (int row : rows) {
                const auto &t = model->trace(row);
                if (!t.style.visible)
                    continue;
                const Range r = decimate(t, graph, left, right, sx, m_useDeviceTime, m_indices);
                allLow = std::min(allLow, r.low);
                allHigh = std::max(allHigh, r.high);
            }
            sharedRange = (std::isfinite(allLow) && allHigh > allLow)
                ? Range{allLow, allHigh} : Range{-1.0, 1.0};
        }
        m_lastLow = sharedRange->low;
        m_lastHigh = sharedRange->high;
        if (painter) {
            const QColor axisColor = (!m_manualY && primary >= 0)
                ? model->trace(primary).style.color : axis;
            drawAxisLabels(*painter, axisColor, graph, *sharedRange);
        }
    }

    const double trackHeight = m_stacked && count ? std::max(88.0, graph.height() / count) : graph.height();
    int track = 0;
    int cursorRow = primary >= 0 ? primary : firstVisible;
    for (int row : rows) {
        const auto &t = model->trace(row);
        if (!t.style.visible)
            continue;
        QRectF area = graph;
        if (m_stacked) {
            const double top = graph.top() + track++ * trackHeight - m_offset;
            area = QRectF(graph.left(), top + 7, graph.width(), trackHeight - 14);
            if (!area.intersects(graph))
                continue;
        }

        const Range range = decimate(t, area, left, right, sx, m_useDeviceTime, m_indices);
        const Range plotRange = (!m_stacked && sharedRange) ? *sharedRange : range;
        if (m_stacked) {
            const double center = area.center().y();
            const double divider = area.bottom() + 7;
            if (center >= labelBounds.top() && center <= labelBounds.bottom())
                horizontal(lines, area.left(), area.right(), center, grid);
            if (divider <= labelBounds.bottom())
                horizontal(lines, 8, area.right(), divider, grid);
            if (painter) {
                drawTrackLabels(*painter, t, area, range);
                if (area.contains(m_hover))
                    cursorRow = row;
            }
        }
        appendTrace(root->traces->vertices, t, area, plotRange, left, sx, m_useDeviceTime, m_indices,
                    m_stacked || primary < 0 || row == primary);
    }

    root->lines->upload();
    root->traces->upload();
    if (!painter)
        return root;

    painter->setClipping(false);
    if (cursorRow >= 0 && graph.contains(m_hover)) {
        const double x = m_hover.x();
        painter->setPen(QPen(QColor("#91aabb"), 1, Qt::DashLine));
        painter->drawLine(QPointF(x, graph.top()), QPointF(x, graph.bottom()));
        const auto time = left + qint64((x - graph.left()) / graph.width() * double(span));
        if (time >= 0)
            drawCursor(*painter, model->trace(cursorRow), time, m_useDeviceTime, m_hover, bounds);
    }
    painter->end();
    root->setOverlay(window()->createTextureFromImage(img, QQuickWindow::TextureHasAlphaChannel));
    m_overlaySize = size;
    m_overlayDpr = dpr;
    m_overlayDirty = false;
    m_overlayTimer.start();
    return root;
}
