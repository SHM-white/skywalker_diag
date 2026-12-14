#pragma once

#include <QQuick3DGeometry>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class ChassisGeometry : public QQuick3DGeometry {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool detailed READ detailed WRITE setDetailed NOTIFY geometryChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY geometryChanged)
    Q_PROPERTY(QVariantList anchors READ anchors NOTIFY geometryChanged)

public:
    explicit ChassisGeometry(QQuick3DObject *parent = nullptr);
    bool detailed() const { return m_detailed; }
    void setDetailed(bool detailed);
    bool ready() const { return m_ready; }
    QVariantList anchors() const { return m_anchors; }

signals:
    void geometryChanged();

private:
    void load();
    bool m_detailed = false;
    bool m_ready = false;
    QVariantList m_anchors;
};
