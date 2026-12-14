#include "chassis_geometry.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QVector3D>
#include <limits>
#include <cstring>

ChassisGeometry::ChassisGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent)
{
    load();
}

void ChassisGeometry::setDetailed(bool detailed)
{
    if (m_detailed == detailed)
        return;
    m_detailed = detailed;
    load();
}

void ChassisGeometry::load()
{
    constexpr qsizetype stride = 6 * sizeof(float);
    const auto prefix = QStringLiteral(":/chassis/") + (m_detailed ? QStringLiteral("cad") : QStringLiteral("lite"));
    QFile mesh(prefix + QStringLiteral(".meshbin"));
    QFile points(prefix + QStringLiteral(".json"));
    clear();
    m_ready = false;
    m_anchors.clear();
    if (mesh.open(QIODevice::ReadOnly) && points.open(QIODevice::ReadOnly)) {
        const auto bytes = mesh.readAll();
        const auto anchors = QJsonDocument::fromJson(points.readAll()).array();
        if (!bytes.isEmpty() && bytes.size() % (3 * stride) == 0 && anchors.size() == 14) {
            const float extreme = std::numeric_limits<float>::max();
            QVector3D lo(extreme, extreme, extreme), hi(-extreme, -extreme, -extreme);
            for (qsizetype i = 0; i < bytes.size(); i += stride) {
                float xyz[3];
                std::memcpy(xyz, bytes.constData() + i, sizeof xyz);
                for (int axis = 0; axis < 3; ++axis) {
                    lo[axis] = qMin(lo[axis], xyz[axis]);
                    hi[axis] = qMax(hi[axis], xyz[axis]);
                }
            }
            for (const auto &value : anchors) {
                const auto row = value.toArray();
                m_anchors.append(QVariant::fromValue(QVector3D(row.at(0).toDouble(), row.at(1).toDouble(), row.at(2).toDouble())));
            }
            setStride(stride);
            setBounds(lo, hi);
            setPrimitiveType(PrimitiveType::Triangles);
            addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
            addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
            setVertexData(bytes);
            m_ready = true;
        }
    }
    update();
    emit geometryChanged();
}
