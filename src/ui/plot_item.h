#pragma once

#include "model/catalog_model.h"

#include <QPointer>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

class PlotItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TracePlot)
    Q_PROPERTY(CatalogModel *catalog READ catalog WRITE setCatalog NOTIFY catalogChanged)
    Q_PROPERTY(int seconds READ seconds WRITE setSeconds NOTIFY scaleChanged)
    Q_PROPERTY(bool stacked READ stacked WRITE setStacked NOTIFY scaleChanged)
    Q_PROPERTY(qreal verticalOffset READ verticalOffset WRITE setVerticalOffset NOTIFY scaleChanged)
    Q_PROPERTY(int focusRow READ focusRow WRITE setFocusRow NOTIFY scaleChanged)
    Q_PROPERTY(bool replay READ replay WRITE setReplay NOTIFY scaleChanged)
public:
    explicit PlotItem(QQuickItem *parent = nullptr);
    CatalogModel *catalog() const { return m_catalog.data(); }
    int seconds() const { return m_seconds; }
    bool stacked() const { return m_stacked; }
    qreal verticalOffset() const { return m_offset; }
    int focusRow() const { return m_focus; }
    bool replay() const { return m_replay; }

    void setCatalog(CatalogModel *model);
    void setSeconds(int seconds);
    void setStacked(bool value);
    void setVerticalOffset(qreal offset);
    void setFocusRow(int row);
    void setReplay(bool replay);
    void paint(QPainter *painter) override;

signals:
    void catalogChanged();
    void scaleChanged();

protected:
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;

private:
    QPointer<CatalogModel> m_catalog;
    QMetaObject::Connection m_updates;
    QPointF m_hover{-1, -1};
    int m_seconds = 10;
    bool m_stacked = false;
    qreal m_offset = 0;
    int m_focus = -1;
    bool m_replay = false;
};
