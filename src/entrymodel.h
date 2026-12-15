// List of the vault entries for the interface (no passwords: they stay sealed), and the sorted
// and filtered view shown by the list page.
#pragma once

#include "entry.h"

#include <QAbstractListModel>
#include <QCollator>
#include <QHash>
#include <QSortFilterProxyModel>
#include <QVector>

#include <functional>

class EntryListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        ServiceRole,
        IdentifierRole,
        IdentifierTypeRole,
        UrlRole,
        HasNotesRole,
        HasTotpRole,
        HasPasswordRole,
        StrengthRole,
        ReusedRole,
        ModifiedRole,
        InitialRole,
        ColorIndexRole,
        SearchKeyRole
    };

    explicit EntryListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    const QVector<Entry> &entries() const { return m_entries; }
    const Entry *find(const QString &id) const;
    int indexOf(const QString &id) const;
    int indexOfDuplicate(const QString &service, const QString &identifier, const QString &exceptId = {}) const;

    void reset(QVector<Entry> entries);
    void clear();
    void add(const Entry &entry);
    void replace(int row, const Entry &entry);
    void remove(int row);

    int weakCount() const { return m_weak; }
    int reusedCount() const { return m_reused; }
    int totpCount() const { return m_totp; }
    bool isReused(const Entry &entry) const;

signals:
    void auditChanged();

private:
    void updateAudit();

    QVector<Entry> m_entries;
    QHash<QByteArray, int> m_printCounts;
    int m_weak = 0;
    int m_reused = 0;
    int m_totp = 0;
};

class EntryFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    // 0: all entries, 1: weak passwords, 2: reused passwords
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY modeChanged)

public:
    explicit EntryFilterModel(EntryListModel *source, QObject *parent = nullptr);

    QString search() const { return m_search; }
    void setSearch(const QString &search);
    int mode() const { return m_mode; }
    void setMode(int mode);

signals:
    void searchChanged();
    void modeChanged();

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    void changeFilter(const std::function<void()> &change);

    QString m_search;
    QStringList m_terms;
    int m_mode = 0;
    QCollator m_collator;
};
