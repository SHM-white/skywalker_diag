#include "parameter_model.h"

#include <utility>

ParameterModel::ParameterModel(QObject *parent) : QAbstractListModel(parent)
{
}

int ParameterModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QHash<int, QByteArray> ParameterModel::roleNames() const
{
    return {{KeyRole, "keyName"}, {IndexRole, "paramIndex"}, {StableRole, "stableId"},
            {TypeRole, "valueType"}, {WritableRole, "writable"}, {CurrentRole, "currentText"},
            {InputRole, "inputText"}, {MinimumRole, "lowerText"}, {MaximumRole, "upperText"},
            {DefaultRole, "defaultText"}, {ProblemRole, "inputProblem"}, {DirtyRole, "modified"}};
}

QVariant ParameterModel::data(const QModelIndex &idx, int role) const
{
    if (!idx.isValid() || idx.row() < 0 || idx.row() >= count())
        return {};
    const auto &row = m_rows.at(idx.row());
    const auto &p = row.parameter;
    switch (role) {
    case KeyRole: return p.name;
    case IndexRole: return int(p.index);
    case StableRole: return m_ids.contains(p.index) ? sl::hex32(m_ids.value(p.index)) : QStringLiteral("—");
    case TypeRole: return sl::typeText(p.type);
    case WritableRole: return p.registered && row.loaded;
    case CurrentRole: return row.loaded ? sl::numberText(p.type, row.current) : QStringLiteral("—");
    case InputRole: return row.input;
    case MinimumRole: return sl::numberText(p.type, p.minimum);
    case MaximumRole: return sl::numberText(p.type, p.maximum);
    case DefaultRole: return sl::numberText(p.type, p.initial);
    case ProblemRole: return row.problem;
    case DirtyRole: return row.dirty;
    default: return {};
    }
}

ParameterModel::Entry ParameterModel::entry(int row) const
{
    if (row < 0 || row >= count())
        return {};
    const auto &r = m_rows.at(row);
    const auto &p = r.parameter;
    return {p, m_ids.value(p.index), m_ids.contains(p.index), r.loaded, r.current,
            r.input, r.problem, r.dirty};
}

int ParameterModel::findByName(const QString &name) const
{
    for (int i = 0; i < count(); ++i)
        if (m_rows.at(i).parameter.name == name)
            return i;
    return -1;
}

void ParameterModel::populate(const sl::Parameters &parameters)
{
    beginResetModel();
    m_rows.clear();
    m_lookup.clear();
    m_ids.clear();
    for (const auto &parameter : parameters) {
        Row row;
        row.parameter = parameter;
        m_lookup.insert(parameter.index, count());
        m_rows.append(row);
    }
    endResetModel();
    calculate();
}

void ParameterModel::setStableIds(const sl::StableIds &ids)
{
    m_ids = ids;
    if (count())
        emit dataChanged(index(0), index(count() - 1), {StableRole});
}

void ParameterModel::setValues(const sl::Values &values, bool preserveEdits)
{
    for (const auto &value : values) {
        const int rowIndex = m_lookup.value(value.index, -1);
        if (rowIndex < 0)
            continue;
        auto &row = m_rows[rowIndex];
        if (row.parameter.type != value.type)
            continue;
        row.loaded = true;
        row.current = value.value;
    }
    if (!preserveEdits || !dirtyCount()) {
        revert();
        return;
    }
    // A remote refresh must not discard edits made before or during the read.
    for (auto &row : m_rows) {
        if (row.dirty) {
            row.dirty = !row.problem.isEmpty() || row.proposed != row.current;
        } else if (row.loaded) {
            row.input = sl::numberText(row.parameter.type, row.current);
            row.proposed = row.current;
        }
    }
    emit dataChanged(index(0), index(count() - 1));
    calculate();
}

void ParameterModel::calculate()
{
    m_dirtyCount = 0;
    m_validation.clear();
    m_modeWarning = false;
    for (const auto &row : std::as_const(m_rows)) {
        if (!row.dirty)
            continue;
        ++m_dirtyCount;
        if (!row.problem.isEmpty() && m_validation.isEmpty())
            m_validation = row.parameter.name + QStringLiteral(" · ") + row.problem;
        if (row.parameter.name == QStringLiteral("diag.mode") && row.proposed != 3)
            m_modeWarning = true;
    }
    if (m_dirtyCount > sl::MaxWriteItems)
        m_validation = QStringLiteral("单批最多写入 %1 项").arg(sl::MaxWriteItems);
    emit summaryChanged();
}

void ParameterModel::edit(int rowIndex, const QString &text)
{
    if (rowIndex < 0 || rowIndex >= count())
        return;
    auto &row = m_rows[rowIndex];
    const auto &p = row.parameter;
    if (!row.loaded || !p.registered || row.input == text)
        return;
    row.input = text;
    row.problem.clear();
    double value = 0;
    if (!sl::parseNumber(text, p.type, value))
        row.problem = QStringLiteral("请输入有效的 %1 数值").arg(sl::typeText(p.type));
    else if (value < p.minimum || value > p.maximum)
        row.problem = QStringLiteral("允许范围 %1 至 %2")
            .arg(sl::numberText(p.type, p.minimum), sl::numberText(p.type, p.maximum));
    row.proposed = value;
    row.dirty = !row.problem.isEmpty() || value != row.current;
    emit dataChanged(index(rowIndex), index(rowIndex), {InputRole, ProblemRole, DirtyRole});
    calculate();
}

void ParameterModel::useDefault(int row)
{
    if (row < 0 || row >= count())
        return;
    const auto &p = m_rows.at(row).parameter;
    edit(row, sl::numberText(p.type, p.initial));
}

void ParameterModel::revert()
{
    for (auto &row : m_rows) {
        row.input = row.loaded ? sl::numberText(row.parameter.type, row.current) : QString();
        row.proposed = row.current;
        row.problem.clear();
        row.dirty = false;
    }
    if (count())
        emit dataChanged(index(0), index(count() - 1));
    calculate();
}

sl::Values ParameterModel::changes() const
{
    sl::Values result;
    if (!canWrite())
        return result;
    for (const auto &row : m_rows)
        if (row.dirty)
            result.append(sl::Value{row.parameter.index, row.parameter.type, row.proposed});
    return result;
}
