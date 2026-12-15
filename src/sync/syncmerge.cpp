#include "syncmerge.h"

#include <cstring>

namespace SyncMerge {

int compare(const Record &a, const Record &b)
{
    if (a.time != b.time)
        return a.time > b.time ? 1 : -1;
    if (a.deleted != b.deleted)
        return a.deleted ? 1 : -1;
    const int size = int(qMin(a.digest.size(), b.digest.size()));
    const int c = std::memcmp(a.digest.constData(), b.digest.constData(), size_t(size));
    if (c != 0)
        return c > 0 ? 1 : -1;
    if (a.digest.size() != b.digest.size())
        return a.digest.size() > b.digest.size() ? 1 : -1;
    return 0;
}

} // namespace SyncMerge
