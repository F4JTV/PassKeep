#include "entrymodel.h"

#include <QLocale>

EntryListModel::EntryListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int EntryListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant EntryListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
        return {};
    const Entry &e = m_entries.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case ServiceRole:
        return e.service;
    case IdRole:
        return e.id;
    case IdentifierRole:
        return e.identifier;
    case IdentifierTypeRole:
        return identifierTypeName(e.identifierType);
    case UrlRole:
        return e.url;
    case HasNotesRole:
        return e.hasNotes();
    case HasTotpRole:
        return e.hasTotp();
    case HasPasswordRole:
        return e.hasPassword;
    case StrengthRole:
        return e.strength;
    case ReusedRole:
        return isReused(e);
    case ModifiedRole:
        return e.modified;
    case InitialRole: {
        for (const QChar c : e.service) {
            if (c.isLetterOrNumber())
                return QString(c).toUpper();
        }
        return QStringLiteral("?");
    }
    case ColorIndexRole:
        return int(qHash(foldForSearch(e.service)) % 8);
    case SearchKeyRole:
        return e.searchKey;
    default:
        return {};
    }
}

QHash<int, QByteArray> EntryListModel::roleNames() const
{
    return {
        {IdRole, "entryId"},
        {ServiceRole, "service"},
        {IdentifierRole, "identifier"},
        {IdentifierTypeRole, "identifierType"},
        {UrlRole, "url"},
        {HasNotesRole, "hasNotes"},
        {HasTotpRole, "hasTotp"},
        {HasPasswordRole, "hasPassword"},
        {StrengthRole, "strength"},
        {ReusedRole, "reused"},
        {ModifiedRole, "modified"},
        {InitialRole, "initial"},
        {ColorIndexRole, "colorIndex"},
    };
}

const Entry *EntryListModel::find(const QString &id) const
{
    const int i = indexOf(id);
    return i >= 0 ? &m_entries.at(i) : nullptr;
}

int EntryListModel::indexOf(const QString &id) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).id == id)
            return i;
    }
    return -1;
}

int EntryListModel::indexOfDuplicate(const QString &service, const QString &identifier, const QString &exceptId) const
{
    const QString key = duplicateKey(service, identifier);
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &e = m_entries.at(i);
        if (e.id != exceptId && duplicateKey(e.service, e.identifier) == key)
            return i;
    }
    return -1;
}

void EntryListModel::reset(QVector<Entry> entries)
{
    beginResetModel();
    m_entries = std::move(entries);
    endResetModel();
    updateAudit();
}

void EntryListModel::clear()
{
    reset({});
}

void EntryListModel::add(const Entry &entry)
{
    const int row = int(m_entries.size());
    beginInsertRows({}, row, row);
    m_entries.append(entry);
    endInsertRows();
    updateAudit();
}

void EntryListModel::replace(int row, const Entry &entry)
{
    if (row < 0 || row >= m_entries.size())
        return;
    m_entries[row] = entry;
    emit dataChanged(index(row), index(row));
    updateAudit();
}

void EntryListModel::remove(int row)
{
    if (row < 0 || row >= m_entries.size())
        return;
    beginRemoveRows({}, row, row);
    m_entries.removeAt(row);
    endRemoveRows();
    updateAudit();
}

bool EntryListModel::isReused(const Entry &entry) const
{
    return !entry.passwordPrint.isEmpty() && m_printCounts.value(entry.passwordPrint) > 1;
}

void EntryListModel::updateAudit()
{
    QHash<QByteArray, int> counts;
    for (const Entry &e : std::as_const(m_entries)) {
        if (!e.passwordPrint.isEmpty())
            ++counts[e.passwordPrint];
    }
    const bool reuseChanged = counts != m_printCounts;
    m_printCounts = counts;
    int weak = 0, reused = 0, totp = 0;
    for (const Entry &e : std::as_const(m_entries)) {
        if (e.hasPassword && e.strength <= 1)
            ++weak;
        if (isReused(e))
            ++reused;
        if (e.hasTotp())
            ++totp;
    }
    if (reuseChanged && !m_entries.isEmpty())
        emit dataChanged(index(0), index(int(m_entries.size()) - 1), {ReusedRole});
    if (weak != m_weak || reused != m_reused || totp != m_totp) {
        m_weak = weak;
        m_reused = reused;
        m_totp = totp;
        emit auditChanged();
    }
}

// --- Filter -------------------------------------------------------------------------------------

EntryFilterModel::EntryFilterModel(EntryListModel *source, QObject *parent)
    : QSortFilterProxyModel(parent)
    , m_collator(QLocale())
{
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
    m_collator.setNumericMode(true);
    setSourceModel(source);
    setDynamicSortFilter(true);
    sort(0);
}

void EntryFilterModel::changeFilter(const std::function<void()> &change)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    change();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    change();
    invalidateFilter();
#endif
}

void EntryFilterModel::setSearch(const QString &search)
{
    if (search == m_search)
        return;
    changeFilter([&] {
        m_search = search;
        m_terms = foldForSearch(search).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    });
    emit searchChanged();
}

void EntryFilterModel::setMode(int mode)
{
    if (mode == m_mode)
        return;
    changeFilter([&] { m_mode = mode; });
    emit modeChanged();
}

bool EntryFilterModel::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const QModelIndex index = sourceModel()->index(row, 0, parent);
    if (m_mode == 1 && (!index.data(EntryListModel::HasPasswordRole).toBool()
                        || index.data(EntryListModel::StrengthRole).toInt() > 1))
        return false;
    if (m_mode == 2 && !index.data(EntryListModel::ReusedRole).toBool())
        return false;
    if (m_terms.isEmpty())
        return true;
    const QString key = index.data(EntryListModel::SearchKeyRole).toString();
    for (const QString &term : m_terms) {
        if (!key.contains(term))
            return false;
    }
    return true;
}

bool EntryFilterModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    const int byService = m_collator.compare(left.data(EntryListModel::ServiceRole).toString(),
                                             right.data(EntryListModel::ServiceRole).toString());
    if (byService != 0)
        return byService < 0;
    return m_collator.compare(left.data(EntryListModel::IdentifierRole).toString(),
                              right.data(EntryListModel::IdentifierRole).toString()) < 0;
}
