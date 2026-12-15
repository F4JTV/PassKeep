// Merge rule of the local network sync, shared by both sides so that they reach the same result.
//
// Each entry, live or deleted, is a record: the time of its last change (modification, or deletion
// for a tombstone), whether it is deleted, and a keyed digest of its content. Between two records
// of the same entry, the most recent change wins; at the same millisecond a deletion wins, then the
// greater digest, so that both devices always pick the same one.
#pragma once

#include <QByteArray>
#include <QString>

namespace SyncMerge {

struct Record
{
    QString id;
    qint64 time = 0;        // ms since 1970, UTC
    bool deleted = false;
    QByteArray digest;      // 16 bytes

    bool operator==(const Record &other) const
    {
        return id == other.id && time == other.time && deleted == other.deleted && digest == other.digest;
    }
};

// > 0 if a wins, < 0 if b wins, 0 if they are the same record.
int compare(const Record &a, const Record &b);

} // namespace SyncMerge
