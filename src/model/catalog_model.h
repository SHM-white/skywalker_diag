#pragma once

#include "protocol/messages.h"
#include "view_config.h"

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QHash>
#include <QSortFilterProxyModel>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <vector>

class History {
public:
    struct Point {
        qint64 timeUs;
        double value;
        bool gap;
    };

    void reset(int rate);
    void append(Point point);
    int count() const { return int(m_points.size()); }
    const Point &at(int i) const { return m_points[(m_head + i) % m_points.size()]; }
    int lowerBound(qint64 timeUs) const;

private:
    std::vector<Point> m_points;
    size_t m_head = 0;
    size_t m_limit = 0;
};

struct Trace {
    sl::Channel channel;
    TraceStyle style;
    History history;
    sl::Sample latest;
    bool present = false;
    bool active = false;
};

class CatalogModel : public QAbstractListModel {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(int count READ rowCountValue NOTIFY summaryChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY summaryChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY summaryChanged)
    Q_PROPERTY(int visibleCount READ visibleCount NOTIFY summaryChanged)
    Q_PROPERTY(int totalRate READ totalRate NOTIFY summaryChanged)
    Q_PROPERTY(int minimumBitRate READ minimumBitRate NOTIFY summaryChanged)
    Q_PROPERTY(int activeRate READ activeRate NOTIFY summaryChanged)
    Q_PROPERTY(bool pendingChanges READ pendingChanges NOTIFY summaryChanged)
    Q_PROPERTY(QString rateError READ rateError NOTIFY summaryChanged)
    Q_PROPERTY(QAbstractItemModel *activeModel READ activeModel CONSTANT)
    Q_PROPERTY(QAbstractItemModel *filteredModel READ filteredModel CONSTANT)
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterChanged)
    Q_PROPERTY(int filteredCount READ filteredCount NOTIFY filterChanged)
    Q_PROPERTY(int filteredSelectableCount READ filteredSelectableCount NOTIFY filterChanged)
    Q_PROPERTY(int filteredSelectedCount READ filteredSelectedCount NOTIFY filterChanged)
public:
    enum Role {
        SourceRowRole = Qt::UserRole + 1, SourceIndexRole, NameRole, UnitRole, TypeRole, MaxHzRole,
        SelectedRole, RateRole, ActiveRole, ActiveHzRole, ColorRole, AutomaticRole, LowRole, HighRole,
        VisibleRole, ValueRole, ValidRole, SequenceRole, SampleTimeRole, HasSampleRole
    };

    explicit CatalogModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int rowCountValue() const { return int(m_rows.size()); }
    int selectedCount() const { return m_selected; }
    int activeCount() const { return int(m_activeRows.size()); }
    int visibleCount() const { return m_visible; }
    int totalRate() const { return m_total; }
    int minimumBitRate() const { return m_minimumBitRate; }
    int activeRate() const { return m_activeTotal; }
    bool pendingChanges() const { return m_pending; }
    QString rateError() const { return m_rateError; }
    QAbstractItemModel *activeModel() const { return m_proxy; }
    QAbstractItemModel *filteredModel() const { return m_filterProxy; }
    QString filterText() const { return m_filterText; }
    void setFilterText(const QString &text);
    int filteredCount() const { return m_filteredCount; }
    int filteredSelectableCount() const { return m_filteredSelectableCount; }
    int filteredSelectedCount() const { return m_filteredSelectedCount; }
    bool matchesFilter(int row) const;

    void populate(const sl::Channels &channels, const TraceStyles &styles, bool replay = false);
    void applyStyles(const TraceStyles &styles);
    void collectStyles(TraceStyles &styles, bool appearanceOnly = false) const;
    void setActual(const sl::Rates &rates);
    sl::Rates desiredRates() const;
    void append(const sl::Samples &samples);
    void advance(qint64 timeUs, bool forceValues = false);
    void clearHistory();

    Q_INVOKABLE void choose(int row, bool selected);
    Q_INVOKABLE bool changeRate(int row, const QString &text);
    Q_INVOKABLE void preset(int count);
    Q_INVOKABLE void applyDefaultRates();
    Q_INVOKABLE void setFilteredSelected(bool selected);
    Q_INVOKABLE void toggleFilteredSelected();
    Q_INVOKABLE void selectOnlyFiltered();
    Q_INVOKABLE QVariantMap settings(int row) const;
    Q_INVOKABLE bool setStyle(int row, const QString &color, bool automatic,
                              const QString &low, const QString &high);
    Q_INVOKABLE void toggleTrace(int row);
    Q_INVOKABLE void setAllTracesVisible(bool visible);

    // PlotItem consumes these only during Qt Quick's synchronized paint phase.
    const Trace &trace(int row) const { return m_rows.at(size_t(row)); }
    const QList<int> &activeRows() const { return m_activeRows; }
    qint64 nowUs() const { return m_nowUs; }

signals:
    void summaryChanged();
    void filterChanged();
    void preferencesChanged();
    void problem(const QString &message);
    void frameChanged();

private:
    bool validRow(int row) const { return row >= 0 && row < rowCountValue(); }
    void recalculate();
    void changed(int row, const QList<int> &roles);
    void setDefaults(Trace &trace, int row, const TraceStyles &styles);
    void resetTrace(Trace &trace);
    void notifyValues();

    QSortFilterProxyModel *m_proxy;
    QSortFilterProxyModel *m_filterProxy;
    QString m_filterText;
    QList<QStringList> m_filterGroups;
    int m_filteredCount = 0;
    int m_filteredSelectableCount = 0;
    int m_filteredSelectedCount = 0;
    std::vector<Trace> m_rows;
    QHash<quint16, int> m_byIndex;
    QList<int> m_activeRows;
    QElapsedTimer m_valuesTimer;
    qint64 m_nowUs = 0;
    int m_selected = 0;
    int m_total = 0;
    int m_minimumBitRate = 0;
    int m_activeTotal = 0;
    int m_visible = 0;
    bool m_pending = false;
    bool m_replay = false;
    bool m_valuesDirty = false;
    QString m_rateError;
};
