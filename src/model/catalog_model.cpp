#include "catalog_model.h"
#include "protocol/telemetry_quality.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
quint64 sampleTime(quint64 sampleUs, qint64 elapsedUs)
{
    return sampleUs ? sampleUs : quint64(std::max<qint64>(0, elapsedUs));
}

bool recordInterval(ChannelQuality &q, const sl::Sample &s, double hz, double gapFactor)
{
    const qint64 dtUs = q.prevSampleUs && s.sampleUs > q.prevSampleUs
        ? qint64(s.sampleUs - q.prevSampleUs) : s.elapsedUs - q.prevElapsedUs;
    if (dtUs <= 0)
        return false;

    constexpr size_t window = 512;
    if (q.intervalsUs.size() < window) {
        q.intervalsUs.push_back(dtUs);
    } else {
        q.intervalsUs[q.head] = dtUs;
        q.head = (q.head + 1) % window;
    }
    q.intervalsDirty = true;
    q.maxIntervalMs = std::max(q.maxIntervalMs, double(dtUs) / 1000.0);
    if (!q.validIntervals)
        q.firstSampleUs = sampleTime(q.prevSampleUs, q.prevElapsedUs);
    ++q.validIntervals;
    q.lastSampleUs = sampleTime(s.sampleUs, s.elapsedUs);
    q.effectiveHz = q.lastSampleUs > q.firstSampleUs
        ? double(q.validIntervals) * 1e6 / double(q.lastSampleUs - q.firstSampleUs) : 0.0;
    const bool gap = hz > 0 && gapFactor > 0 && double(dtUs) > (1'000'000.0 / hz) * gapFactor;
    if (gap)
        ++q.timeGapCount;
    return gap;
}

QString expandAlias(const QString &token)
{
    const QString lower = token.toLower();
    if (lower == QStringLiteral("云台"))
        return QStringLiteral("gimbal|bigyaw|dual_yaw");
    if (lower == QStringLiteral("底盘"))
        return QStringLiteral("chassis|carrier");
    if (lower == QStringLiteral("舵轮"))
        return QStringLiteral("swerve|steer|wheel|drive");
    if (lower == QStringLiteral("电机"))
        return QStringLiteral("motor");
    if (lower == QStringLiteral("发射") || lower == QStringLiteral("拨盘") || lower == QStringLiteral("摩擦轮"))
        return QStringLiteral("shooter|fric|dial");
    if (lower == QStringLiteral("视觉"))
        return QStringLiteral("vision");
    if (lower == QStringLiteral("陀螺仪"))
        return QStringLiteral("imu|head_imu");
    if (lower == QStringLiteral("大yaw"))
        return QStringLiteral("bigyaw");
    if (lower == QStringLiteral("双yaw"))
        return QStringLiteral("dual_yaw");
    if (lower == QStringLiteral("链路"))
        return QStringLiteral("link|peer");
    return lower;
}

int defaultRateFor(const sl::Channel &c)
{
    const int maxValid = int(c.maxHz / 5) * 5;
    if (maxValid < 5)
        return 5;
    const QString name = c.name.toLower();
    int desired = 50;
    // Low-frequency status / fault / temperature / link counters -> 10 Hz
    if (c.type == sl::Type::Bool
        || name.startsWith(QStringLiteral("link."))
        || name.endsWith(QStringLiteral(".mode"))
        || name.endsWith(QStringLiteral(".state"))
        || name.endsWith(QStringLiteral(".source"))
        || name.endsWith(QStringLiteral(".reason"))
        || name.endsWith(QStringLiteral(".error"))
        || name.endsWith(QStringLiteral(".online"))
        || name.endsWith(QStringLiteral("_temp"))
        || name.endsWith(QStringLiteral(".temp"))) {
        desired = 10;
    } else if (name.endsWith(QStringLiteral(".dt_us"))
               || name.endsWith(QStringLiteral(".flags"))
               || name.endsWith(QStringLiteral(".events"))
               || name.startsWith(QStringLiteral("vision."))) {
        // Timing / bitmask / vision status -> 20 Hz
        desired = 20;
    } else if (name == QStringLiteral("gimbal.yaw_angle")
               || name == QStringLiteral("gimbal.yaw_target")
               || name == QStringLiteral("gimbal.yaw_rate")
               || name == QStringLiteral("gimbal.pitch_angle")
               || name == QStringLiteral("gimbal.pitch_target")
               || name == QStringLiteral("gimbal.pitch_rate")
               || name == QStringLiteral("gimbal.yaw_effort")
               || name == QStringLiteral("gimbal.pitch_effort")
               || name == QStringLiteral("motor.yaw_current")
               || name == QStringLiteral("motor.pitch_torque")) {
        // Core closed-loop control signals -> 100 Hz
        desired = 100;
    } else {
        // Secondary inner-loop / velocity / bigyaw / dual_yaw / carrier / imu / shooter -> 50 Hz
        desired = 50;
    }
    return std::clamp(desired, 5, maxValid);
}

QList<QStringList> parseFilterGroups(const QString &text)
{
    QList<QStringList> groups;
    const auto terms = text.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (const auto &rawTerm : terms) {
        const auto parts = rawTerm.split(QRegularExpression(QStringLiteral("[|,，]")), Qt::SkipEmptyParts);
        QStringList alternatives;
        for (const auto &part : parts) {
            const auto expanded = expandAlias(part.trimmed());
            const auto expandedParts = expanded.split(QLatin1Char('|'), Qt::SkipEmptyParts);
            for (const auto &item : expandedParts) {
                if (!alternatives.contains(item))
                    alternatives.append(item);
            }
        }
        if (!alternatives.isEmpty())
            groups.append(std::move(alternatives));
    }
    return groups;
}

class CatalogFilterProxy final : public QSortFilterProxyModel {
public:
    explicit CatalogFilterProxy(CatalogModel *model)
        : QSortFilterProxyModel(model), m_model(model)
    {
        setSourceModel(model);
    }

    void refresh()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        beginFilterChange();
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &) const override
    {
        return m_model->matchesFilter(sourceRow);
    }

private:
    CatalogModel *m_model;
};
} // namespace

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

int History::lowerBound(qint64 timeUs, bool useDeviceTime) const
{
    int first = 0;
    int last = count();
    while (first < last) {
        const int mid = first + (last - first) / 2;
        const auto &p = at(mid);
        if ((useDeviceTime ? p.deviceTimeUs : p.timeUs) < timeUs)
            first = mid + 1;
        else
            last = mid;
    }
    return first;
}

CatalogModel::CatalogModel(QObject *parent)
    : QAbstractListModel(parent), m_proxy(new QSortFilterProxyModel(this)),
      m_filterProxy(new CatalogFilterProxy(this))
{
    m_proxy->setSourceModel(this);
    m_proxy->setFilterRole(ActiveRole);
    m_proxy->setFilterRegularExpression(QRegularExpression(QStringLiteral("^1$")));
    m_valuesTimer.start();
}

void CatalogModel::setFilterText(const QString &text)
{
    if (m_filterText == text)
        return;
    m_filterText = text;
    m_filterGroups = parseFilterGroups(text);
    static_cast<CatalogFilterProxy *>(m_filterProxy)->refresh();
    recalculate();
}

bool CatalogModel::matchesFilter(int row) const
{
    if (!validRow(row))
        return false;
    if (m_filterGroups.isEmpty())
        return true;
    const auto &c = trace(row).channel;
    const QString name = c.name.toLower();
    const QString unit = c.unit.toLower();
    for (const auto &alternatives : m_filterGroups) {
        bool matched = false;
        for (const auto &needle : alternatives) {
            if (name.contains(needle) || unit.contains(needle)) {
                matched = true;
                break;
            }
        }
        if (!matched)
            return false;
    }
    return true;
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
        {SampleTimeRole, "sampleTime"}, {HasSampleRole, "hasSample"},
        {EffectiveHzRole, "effectiveHz"}, {JitterMsRole, "jitterMs"}, {P95MsRole, "p95Ms"},
        {P99MsRole, "p99Ms"}, {MaxGapMsRole, "maxGapMs"}, {TimeGapCountRole, "timeGapCount"}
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
    case EffectiveHzRole: return t.quality.effectiveHz;
    case JitterMsRole: return t.quality.jitterMs;
    case P95MsRole: return t.quality.p95Ms;
    case P99MsRole: return t.quality.p99Ms;
    case MaxGapMsRole: return t.quality.maxIntervalMs;
    case TimeGapCountRole: return t.quality.timeGapCount;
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
    t.quality = {};
    const auto rate = m_replay ? t.channel.maxHz : t.channel.currentHz;
    t.history.reset(rate);
}

void CatalogModel::setDefaults(Trace &t, int row, const TraceStyles &styles)
{
    const auto &c = t.channel;
    TraceStyle style;
    style.color = ViewConfig::palette(row);
    style.selected = c.currentHz > 0;
    style.rate = c.currentHz ? c.currentHz : defaultRateFor(c);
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
    m_hasDeviceOrigin = false;
    m_deviceOriginUs = m_deviceNowUs = 0;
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
    m_filteredCount = m_filteredSelectableCount = m_filteredSelectedCount = 0;
    qint64 itemBytes = 0;
    m_pending = false;
    m_rateError.clear();
    m_activeRows.clear();
    for (int row = 0; row < rowCountValue(); ++row) {
        const auto &t = trace(row);
        if (matchesFilter(row)) {
            ++m_filteredCount;
            if (t.channel.maxHz >= 5) {
                ++m_filteredSelectableCount;
                if (t.style.selected)
                    ++m_filteredSelectedCount;
            }
        }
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
    emit filterChanged();
}

void CatalogModel::setUseDeviceTime(bool enabled)
{
    if (m_useDeviceTime == enabled)
        return;
    m_useDeviceTime = enabled;
    emit timebaseChanged();
    emit frameChanged();
}

void CatalogModel::setGapFactor(double factor)
{
    if (!std::isfinite(factor) || factor < 0 || factor == m_gapFactor)
        return;
    m_gapFactor = factor;
    emit gapFactorChanged();
}

void CatalogModel::resetQualityBaselines()
{
    for (auto &t : m_rows) {
        t.quality.baselineReset = true;
        t.quality.hasPrevValid = false;
    }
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
        if (!m_hasDeviceOrigin && s.sampleUs) {
            m_deviceOriginUs = qint64(s.sampleUs);
            m_hasDeviceOrigin = true;
        }
        auto &q = t.quality;
        const qint64 rawDeviceUs = s.sampleUs ? qint64(s.sampleUs) - m_deviceOriginUs : s.elapsedUs;
        const bool deviceJumpBack = t.present && rawDeviceUs < q.lastDeviceTimeUs;
        const qint64 deviceTimeUs = deviceJumpBack ? q.lastDeviceTimeUs : rawDeviceUs;
        m_deviceNowUs = std::max(m_deviceNowUs, deviceTimeUs);

        bool timeGap = false;
        if (s.valid && !q.baselineReset && q.hasPrevValid && !deviceJumpBack)
            timeGap = recordInterval(q, s, t.channel.currentHz, m_gapFactor);
        const bool gap = !s.valid || !t.present || !t.latest.valid || q.baselineReset
            || deviceJumpBack || timeGap;
        t.history.append({s.elapsedUs, deviceTimeUs,
                          s.valid ? s.value : std::numeric_limits<double>::quiet_NaN(), gap});
        q.lastDeviceTimeUs = deviceTimeUs;
        q.hasPrevValid = s.valid;
        if (s.valid) {
            q.prevSampleUs = s.sampleUs;
            q.prevElapsedUs = s.elapsedUs;
            q.baselineReset = false;
        }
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
    for (int row : std::as_const(m_activeRows)) {
        auto &t = m_rows[size_t(row)];
        auto &q = t.quality;
        if (!q.intervalsDirty)
            continue;
        const auto stats = sl::computeIntervalStats(q.intervalsUs, t.channel.currentHz, m_gapFactor);
        q.jitterMs = stats.jitterMs;
        q.p95Ms = stats.p95Ms;
        q.p99Ms = stats.p99Ms;
        q.intervalsDirty = false;
    }
    if (!m_activeRows.isEmpty())
        emit dataChanged(index(m_activeRows.constFirst()), index(m_activeRows.constLast()),
                         {ValueRole, ValidRole, SequenceRole, SampleTimeRole, HasSampleRole,
                          EffectiveHzRole, JitterMsRole, P95MsRole, P99MsRole, MaxGapMsRole,
                          TimeGapCountRole});
}

void CatalogModel::clearHistory()
{
    m_nowUs = 0;
    m_hasDeviceOrigin = false;
    m_deviceOriginUs = m_deviceNowUs = 0;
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
            t.style.rate = defaultRateFor(t.channel);
            t.style.visible = true;
        }
    }
    if (rowCountValue())
        emit dataChanged(index(0), index(rowCountValue() - 1), {SelectedRole, RateRole, VisibleRole});
    recalculate();
    emit preferencesChanged();
    emit frameChanged();
}

void CatalogModel::applyDefaultRates()
{
    if (m_replay || !rowCountValue())
        return;
    bool anyChanged = false;
    for (auto &t : m_rows) {
        if (t.channel.maxHz < 5)
            continue;
        const int next = defaultRateFor(t.channel);
        if (t.style.rate != next) {
            t.style.rate = next;
            anyChanged = true;
        }
    }
    if (!anyChanged)
        return;
    emit dataChanged(index(0), index(rowCountValue() - 1), {RateRole});
    recalculate();
    emit preferencesChanged();
    emit frameChanged();
}

void CatalogModel::setFilteredSelected(bool selected)
{
    if (m_replay || !rowCountValue())
        return;
    bool anyChanged = false;
    for (int row = 0; row < rowCountValue(); ++row) {
        if (!matchesFilter(row))
            continue;
        auto &t = m_rows[size_t(row)];
        const bool next = selected && t.channel.maxHz >= 5;
        if (t.style.selected != next) {
            t.style.selected = next;
            anyChanged = true;
        }
        if (next) {
            if (!sl::validRate(t.style.rate, t.channel.maxHz))
                t.style.rate = defaultRateFor(t.channel);
            t.style.visible = true;
        }
    }
    if (!anyChanged)
        return;
    emit dataChanged(index(0), index(rowCountValue() - 1), {SelectedRole, RateRole, VisibleRole});
    recalculate();
    emit preferencesChanged();
    emit frameChanged();
}

void CatalogModel::toggleFilteredSelected()
{
    if (m_replay || m_filteredSelectableCount == 0)
        return;
    setFilteredSelected(m_filteredSelectedCount < m_filteredSelectableCount);
}

void CatalogModel::selectOnlyFiltered()
{
    if (m_replay || !rowCountValue())
        return;
    for (int row = 0; row < rowCountValue(); ++row) {
        auto &t = m_rows[size_t(row)];
        const bool next = matchesFilter(row) && t.channel.maxHz >= 5;
        t.style.selected = next;
        if (next) {
            if (!sl::validRate(t.style.rate, t.channel.maxHz))
                t.style.rate = defaultRateFor(t.channel);
            t.style.visible = true;
        }
    }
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

void CatalogModel::setAllTracesVisible(bool visible)
{
    if (!rowCountValue())
        return;
    bool anyChanged = false;
    for (auto &t : m_rows) {
        if (!t.active)
            continue;
        if (t.style.visible != visible) {
            t.style.visible = visible;
            anyChanged = true;
        }
    }
    if (!anyChanged)
        return;
    emit dataChanged(index(0), index(rowCountValue() - 1), {VisibleRole});
    recalculate();
    emit preferencesChanged();
    emit frameChanged();
}
