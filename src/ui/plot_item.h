#pragma once

#include "model/catalog_model.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QQuickItem>
#include <QSize>
#include <QtQml/qqmlregistration.h>
#include <vector>

class PlotItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TracePlot)
    Q_PROPERTY(CatalogModel *catalog READ catalog WRITE setCatalog NOTIFY catalogChanged)
    Q_PROPERTY(int seconds READ seconds WRITE setSeconds NOTIFY scaleChanged)
    Q_PROPERTY(bool stacked READ stacked WRITE setStacked NOTIFY scaleChanged)
    Q_PROPERTY(qreal verticalOffset READ verticalOffset WRITE setVerticalOffset NOTIFY scaleChanged)
    Q_PROPERTY(int focusRow READ focusRow WRITE setFocusRow NOTIFY scaleChanged)
    Q_PROPERTY(bool replay READ replay WRITE setReplay NOTIFY scaleChanged)
    Q_PROPERTY(bool useDeviceTime READ useDeviceTime WRITE setUseDeviceTime NOTIFY scaleChanged)
    Q_PROPERTY(bool customZoom READ customZoom NOTIFY scaleChanged)
public:
    explicit PlotItem(QQuickItem *parent = nullptr);
    CatalogModel *catalog() const { return m_catalog.data(); }
    int seconds() const { return m_seconds; }
    bool stacked() const { return m_stacked; }
    qreal verticalOffset() const { return m_offset; }
    int focusRow() const { return m_focus; }
    bool replay() const { return m_replay; }
    bool useDeviceTime() const { return m_useDeviceTime; }
    bool customZoom() const { return m_manualY; }

    Q_INVOKABLE void zoomY(qreal factor, qreal normY = 0.5);
    Q_INVOKABLE void panY(qreal deltaPixels);
    Q_INVOKABLE void resetZoom();

    void setCatalog(CatalogModel *model);
    void setSeconds(int seconds);
    void setStacked(bool value);
    void setVerticalOffset(qreal offset);
    void setFocusRow(int row);
    void setReplay(bool replay);
    void setUseDeviceTime(bool enabled);

signals:
    void catalogChanged();
    void scaleChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;

private:
    void invalidateOverlay();

    QPointer<CatalogModel> m_catalog;
    QMetaObject::Connection m_updates;
    QMetaObject::Connection m_summary;
    std::vector<int> m_indices;
    QElapsedTimer m_overlayTimer;
    bool m_overlayDirty = true;
    QSize m_overlaySize;
    qreal m_overlayDpr = 0;
    QPointF m_hover{-1, -1};
    int m_seconds = 10;
    bool m_stacked = false;
    qreal m_offset = 0;
    int m_focus = -1;
    bool m_replay = false;
    bool m_useDeviceTime = false;
    bool m_manualY = false;
    double m_manualLow = -1.0;
    double m_manualHigh = 1.0;
    double m_lastLow = -1.0;
    double m_lastHigh = 1.0;
};
