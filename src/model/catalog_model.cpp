#include "catalog_model.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

void History::reset(int rate)
{
    m_head = 0;
    m_limit = size_t(std::clamp(rate, 5, sl::MaxRate)) * 61 + 64;
    m_points.clear();
    if (m_points.capacity() > m_limit * 2)
        std::vector<Point>().swap(m_points);
}

void History::append(Point point)
{
    if (m_points.size() < m_limit) {
        m_points.push_back(point);
    } else if (m_limit) {
        m_points[m_head] = point;
        m_head = (m_head + 1) % m_limit;
    }
}

int History::lowerBound(qint64 timeUs) const
{
    int first = 0;
    int last = count();
    while (first < last) {
        const int mid = first + (last - first) / 2;
        if (at(mid).timeUs < timeUs)
            first = mid + 1;
        else
            last = mid;
    }
    return first;
}

CatalogModel::CatalogModel(QObject *parent)
    : QAbstractListModel(parent), m_proxy(new QSortFilterProxyModel(this))
{
    m_proxy->setSourceModel(this);
    m_proxy->setFilterRole(ActiveRole);
    m_proxy->setFilterRegularExpression(QRegularExpression(QStringLiteral("^1$")));
    m_valuesTimer.start();
}

int CatalogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : rowCountValue();
}

QHash<int, QByteArray> CatalogModel::roleNames() const
{
    return {
        {SourceRowRole, "sourceRow"}, {SourceIndexRole, "sourceIndex"}, {NameRole, "channelName"},
        {UnitRole, "unitText"}, {TypeRole, "typeText"}, {MaxHzRole, "maxHz"},
        {SelectedRole, "chosen"}, {RateRole, "rateHz"}, {ActiveRole, "running"},
        {ActiveHzRole, "activeHz"}, {ColorRole, "traceColor"}, {AutomaticRole, "autoRange"},
        {LowRole, "rangeLow"}, {HighRole, "rangeHigh"}, {VisibleRole, "traceVisible"},
        {ValueRole, "valueText"}, {ValidRole, "validNow"}, {SequenceRole, "sampleSequence"},
        {SampleTimeRole, "sampleTime"}, {HasSampleRole, "hasSample"}
    };
}

QVariant CatalogModel::data(const QModelIndex &idx, int role) const
{
    if (!idx.isValid() || !validRow(idx.row()))
        return {};
    const auto &t = trace(idx.row());
    const auto &c = t.channel;
    switch (role) {
    case SourceRowRole: return idx.row();
    case SourceIndexRole: return int(c.index);
    case NameRole: return c.name;
    case UnitRole: return c.unit;
    case TypeRole: return sl::typeText(c.type);
    case MaxHzRole: return int(c.maxHz);
    case SelectedRole: return t.style.selected;
    case RateRole: return t.style.rate;
    case ActiveRole: return int(t.active);
    case ActiveHzRole: return int(c.currentHz);
    case ColorRole: return t.style.color;
    case AutomaticRole: return t.style.automatic;
    case LowRole: return t.style.low;
    case HighRole: return t.style.high;
    case VisibleRole: return t.style.visible;
    case HasSampleRole: return t.present;
    case ValidRole: return t.present && t.latest.valid;
    case SequenceRole: return t.present ? QString::number(t.latest.sequence) : QStringLiteral("—");
    case SampleTimeRole: return t.present ? QString::number(t.latest.sampleUs) : QStringLiteral("—");
    case ValueRole:
        if (!t.present)
            return QStringLiteral("—");
        if (!t.latest.valid)
            return QStringLiteral("无效");
        if (c.type == sl::Type::Bool)
            return t.latest.value != 0 ? QStringLiteral("真") : QStringLiteral("假");
        if (c.type == sl::Type::Float)
            return QString::number(t.latest.value, 'g', 6);
        return sl::numberText(c.type, t.latest.value);
    default: return {};
    }
}

void CatalogModel::resetTrace(Trace &t)
{
    t.present = false;
    t.latest = {};
    const auto rate = m_replay ? t.channel.maxHz : t.channel.currentHz;
    t.history.reset(rate);
}

void CatalogModel::setDefaults(Trace &t, int row, const TraceStyles &styles)
{
    const auto &c = t.channel;
    TraceStyle style;
    style.color = ViewConfig::palette(row);
    style.selected = c.currentHz > 0;
    style.rate = c.currentHz ? c.currentHz : std::clamp(int(c.maxHz / 5) * 5, 5, 100);
    if (c.type == sl::Type::Bool) {
        style.automatic = false;
        style.low = -0.2;
        style.high = 1.2;
    }
    if (styles.contains(c.name))
        style = styles.value(c.name);
    if (m_replay)
        style.selected = true;
    t.style = style;
}

void CatalogModel::populate(const sl::Channels &channels, const TraceStyles &styles, bool replay)
{
    beginResetModel();
    m_replay = replay;
    m_rows.clear();
    m_rows.reserve(size_t(channels.size()));
    m_byIndex.clear();
    m_valuesDirty = false;
    m_nowUs = 0;
    for (const auto &c : channels) {
        const int row = rowCountValue();
        m_byIndex.insert(c.index, row);
        Trace t;
        t.channel = c;
        t.active = m_replay || c.currentHz != 0;
        setDefaults(t, row, styles);
        resetTrace(t);
        m_rows.push_back(std::move(t));
    }
    endResetModel();
    recalculate();
    emit frameChanged();
}

void CatalogModel::applyStyles(const TraceStyles &styles)
{
    for (int row = 0; row < rowCountValue(); ++row)
        setDefaults(m_rows[size_t(row)], row, styles);
    if (rowCountValue())
        emit dataChanged(index(0), index(rowCountValue() - 1));
    recalculate();
    emit frameChanged();
}

void CatalogModel::collectStyles(TraceStyles &styles, bool appearanceOnly) const
{
    for (const auto &t : m_rows) {
        auto s = t.style;
        if (appearanceOnly) {
            const auto original = styles.value(t.channel.name);
            s.rate = original.rate;
            s.selected = original.selected;
        }
        styles.insert(t.channel.name, s);
    }
}

void CatalogModel::setActual(const sl::Rates &rates)
{
    if (m_replay)
        return;
    for (auto &t : m_rows) {
        const auto hz = rates.value(t.channel.index);
        if (hz != t.channel.currentHz) {
            t.channel.currentHz = hz;
            t.active = hz > 0;
            resetTrace(t);
        }
    }
    if (rowCountValue())
        emit dataChanged(index(0), index(rowCountValue() - 1));
    recalculate();
    emit frameChanged();
}

sl::Rates CatalogModel::desiredRates() const
{
    sl::Rates rates;
    for (const auto &t : m_rows)
        if (t.style.selected)
            rates.insert(t.channel.index, quint16(t.style.rate));
    return rates;
}

void CatalogModel::recalculate()
{
    m_selected = m_total = m_activeTotal = m_visible = 0;
    qint64 itemBytes = 0;
    m_pending = false;
    m_rateError.clear();
    m_activeRows.clear();
    for (int row = 0; row < rowCountValue(); ++row) {
        const auto &t = trace(row);
        if (t.active) {
            m_activeRows.append(row);
            m_activeTotal += t.channel.currentHz;
            if (t.style.visible)
                ++m_visible;
        }
        if (t.style.selected) {
            ++m_selected;
            m_total += t.style.rate;
            itemBytes += qint64(16 + sl::valueSize(t.channel.type)) * t.style.rate;
            if (!m_replay && !sl::validRate(t.style.rate, t.channel.maxHz) && m_rateError.isEmpty())
                m_rateError = QStringLiteral("%1 的目标频率超出设备范围").arg(t.channel.name);
        }
        if (!m_replay && (t.style.selected ? t.style.rate : 0) != t.channel.currentHz)
            m_pending = true;
    }
    // Best-case packing: 16 items, one COBS code, two delimiters, frame
    // header + CRC, and the DATA_V2 header. Each UART 8N1 byte costs 10 bits.
    const qint64 frames = (m_total + sl::MaxSamples - 1) / sl::MaxSamples;
    m_minimumBitRate = int(std::min<qint64>(std::numeric_limits<int>::max(),
                                           10 * (itemBytes + 35 * frames)));
    if (!m_replay && m_selected > sl::MaxSubscriptionItems)
        m_rateError = QStringLiteral("一个订阅批次最多 118 路");
    else if (!m_replay && m_total > sl::TotalRate)
        m_rateError = QStringLiteral("合计超过 8000 标量/秒");
    emit summaryChanged();
}

void CatalogModel::append(const sl::Samples &samples)
{
    for (const auto &s : samples) {
        const int row = m_byIndex.value(s.index, -1);
        if (!validRow(row))
            continue;
        auto &t = m_rows[size_t(row)];
        if (!t.active || s.type != t.channel.type)
            continue;
        const bool gap = !s.valid || !t.present || !t.latest.valid
            || quint32(s.sequence - t.latest.sequence) != 1u;
        t.history.append({s.elapsedUs, s.valid ? s.value : std::numeric_limits<double>::quiet_NaN(), gap});
        t.latest = s;
        t.present = true;
        m_valuesDirty = true;
    }
}

void CatalogModel::advance(qint64 timeUs, bool forceValues)
{
    m_nowUs = timeUs;
    if (m_valuesDirty && (forceValues || m_valuesTimer.elapsed() >= 100))
        notifyValues();
    if (activeCount())
        emit frameChanged();
}

void CatalogModel::notifyValues()
{
    m_valuesTimer.restart();
    m_valuesDirty = false;
    if (!m_activeRows.isEmpty())
        emit dataChanged(index(m_activeRows.constFirst()), index(m_activeRows.constLast()),
                         {ValueRole, ValidRole, SequenceRole, SampleTimeRole, HasSampleRole});
}

void CatalogModel::clearHistory()
{
    m_nowUs = 0;
    for (auto &t : m_rows)
        resetTrace(t);
    notifyValues();
    emit frameChanged();
}

void CatalogModel::changed(int row, const QList<int> &roles)
{
    emit dataChanged(index(row), index(row), roles);
    recalculate();
    emit preferencesChanged();
    emit frameChanged();
}

void CatalogModel::choose(int row, bool selected)
{
    if (m_replay || !validRow(row))
        return;
    auto &t = m_rows[size_t(row)];
    if (selected && t.channel.maxHz < 5) {
        emit problem(QStringLiteral("该变量没有可用的订阅频率"));
        return;
    }
    t.style.selected = selected;
    changed(row, {SelectedRole});
}

bool CatalogModel::changeRate(int row, const QString &text)
{
    if (m_replay || !validRow(row))
        return false;
    auto &t = m_rows[size_t(row)];
    bool ok = false;
    const auto rate = text.trimmed().toInt(&ok);
    if (!ok || !sl::validRate(rate, t.channel.maxHz)) {
        emit problem(QStringLiteral("频率须为 5 的倍数，范围 5 至 %1 Hz")
                     .arg(std::min<int>(sl::MaxRate, t.channel.maxHz)));
        return false;
    }
    t.style.rate = rate;
    changed(row, {RateRole});
    return true;
}

void CatalogModel::preset(int count)
{
    if (m_replay)
        return;
    int chosen = 0;
    for (auto &t : m_rows) {
        t.style.selected = t.channel.maxHz >= 5 && (count < 0 || chosen < count);
        if (t.style.selected) {
            ++chosen;
            t.style.rate = std::min(100, int(t.channel.maxHz / 5) * 5);
            t.style.visible = true;
        }
    }
    if (rowCountValue())
        emit dataChanged(index(0), index(rowCountValue() - 1), {SelectedRole, RateRole, VisibleRole});
    recalculate();
    emit preferencesChanged();
    emit frameChanged();
}

QVariantMap CatalogModel::settings(int row) const
{
    if (!validRow(row))
        return {};
    const auto &t = trace(row);
    return {{"name", t.channel.name}, {"color", t.style.color.name()}, {"automatic", t.style.automatic},
            {"low", QString::number(t.style.low, 'g', 12)}, {"high", QString::number(t.style.high, 'g', 12)},
            {"unit", t.channel.unit}, {"maxHz", int(t.channel.maxHz)}};
}

bool CatalogModel::setStyle(int row, const QString &color, bool automatic,
                            const QString &low, const QString &high)
{
    if (!validRow(row))
        return false;
    auto &style = m_rows[size_t(row)].style;
    const QColor next(color);
    bool lowOk = false, highOk = false;
    const double bottom = low.trimmed().toDouble(&lowOk);
    const double top = high.trimmed().toDouble(&highOk);
    if (!next.isValid() || next.alpha() != 255)
        return false;
    if (!automatic && (!lowOk || !highOk || !ViewConfig::validRange(bottom, top)))
        return false;
    style.color = next;
    style.automatic = automatic;
    if (!automatic) {
        style.low = bottom;
        style.high = top;
    }
    changed(row, {ColorRole, AutomaticRole, LowRole, HighRole});
    return true;
}

void CatalogModel::toggleTrace(int row)
{
    if (!validRow(row))
        return;
    auto &style = m_rows[size_t(row)].style;
    style.visible = !style.visible;
    changed(row, {VisibleRole});
}
