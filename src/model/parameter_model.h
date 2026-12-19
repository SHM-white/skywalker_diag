#pragma once

#include "protocol/messages.h"

#include <QAbstractListModel>
#include <QHash>
#include <QtQml/qqmlregistration.h>

class ParameterModel : public QAbstractListModel {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(int count READ count NOTIFY summaryChanged)
    Q_PROPERTY(int dirtyCount READ dirtyCount NOTIFY summaryChanged)
    Q_PROPERTY(bool canWrite READ canWrite NOTIFY summaryChanged)
    Q_PROPERTY(QString validation READ validation NOTIFY summaryChanged)
    Q_PROPERTY(bool modeWarning READ modeWarning NOTIFY summaryChanged)
public:
    enum Role {
        KeyRole = Qt::UserRole + 1, IndexRole, StableRole, TypeRole, WritableRole,
        CurrentRole, InputRole, MinimumRole, MaximumRole, DefaultRole, ProblemRole, DirtyRole
    };
    explicit ParameterModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QHash<int, QByteArray> roleNames() const override;
    QVariant data(const QModelIndex &index, int role) const override;
    int count() const { return int(m_rows.size()); }
    int dirtyCount() const { return m_dirtyCount; }
    bool canWrite() const { return m_dirtyCount > 0 && m_validation.isEmpty(); }
    QString validation() const { return m_validation; }
    bool modeWarning() const { return m_modeWarning; }

    struct Entry {
        sl::Parameter parameter;
        quint32 stableId = 0;
        bool hasStableId = false;
        bool loaded = false;
        double current = 0;
        QString input;
        QString problem;
        bool dirty = false;
    };
    Entry entry(int row) const;
    int findByName(const QString &name) const;

    void populate(const sl::Parameters &parameters);
    void setStableIds(const sl::StableIds &ids);
    void setValues(const sl::Values &values, bool preserveEdits = false);
    sl::Values changes() const;

    Q_INVOKABLE void edit(int row, const QString &text);
    Q_INVOKABLE void useDefault(int row);
    Q_INVOKABLE void revert();

signals:
    void summaryChanged();

private:
    struct Row {
        sl::Parameter parameter;
        bool loaded = false;
        double current = 0;
        QString input;
        double proposed = 0;
        QString problem;
        bool dirty = false;
    };
    void calculate();

    QList<Row> m_rows;
    QHash<quint16, int> m_lookup;
    sl::StableIds m_ids;
    int m_dirtyCount = 0;
    bool m_modeWarning = false;
    QString m_validation;
};
