#include "MkvFrontInfo.h"

#include <cstring>

namespace {
constexpr quint32 kEbml = 0x1A45DFA3;
constexpr quint32 kSegment = 0x18538067;
constexpr quint32 kSeekHead = 0x114D9B74;
constexpr quint32 kSeek = 0x4DBB;
constexpr quint32 kSeekId = 0x53AB;
constexpr quint32 kSeekPosition = 0x53AC;
constexpr quint32 kInfo = 0x1549A966;
constexpr quint32 kCluster = 0x1F43B675;
constexpr quint32 kVoid = 0xEC;

// An element's ID (with its length marker) and size, read at `at`.
struct Element {
    bool ok = false;
    quint32 id = 0;
    qint64 size = 0;        // -1: unknown (a live Segment)
    qint64 data = 0;        // where its content starts
    qint64 end() const { return size < 0 ? -1 : data + size; }
};

Element read(const QByteArray &b, qint64 at)
{
    Element e;
    const auto byte = [&](qint64 i) { return quint8(b.at(int(i))); };
    if (at < 0 || at >= b.size()) return e;
    // ID: 1 to 4 bytes, the marker bit kept.
    int n = 1;
    for (quint8 m = 0x80; n <= 4 && !(byte(at) & m); m >>= 1) ++n;
    if (n > 4 || at + n > b.size()) return e;
    for (int i = 0; i < n; ++i) e.id = (e.id << 8) | byte(at + i);
    // Size: 1 to 8 bytes, the marker bit dropped; all ones means unknown.
    const qint64 s = at + n;
    if (s >= b.size()) return e;
    int k = 1;
    quint8 m = 0x80;
    for (; k <= 8 && !(byte(s) & m); m >>= 1) ++k;
    if (k > 8 || s + k > b.size()) return e;
    quint64 v = byte(s) & (m - 1);
    bool allOnes = v == quint64(m - 1);
    for (int i = 1; i < k; ++i) {
        v = (v << 8) | byte(s + i);
        allOnes = allOnes && byte(s + i) == 0xFF;
    }
    e.size = allOnes ? -1 : qint64(v);
    e.data = s + k;
    e.ok = true;
    return e;
}

quint64 number(const QByteArray &b, const Element &e)
{
    quint64 v = 0;
    for (qint64 i = 0; i < e.size && i < 8 && e.data + i < b.size(); ++i) v = (v << 8) | quint8(b.at(int(e.data + i)));
    return v;
}

// A Void element of exactly `total` bytes (total >= 2).
QByteArray voidOf(qint64 total)
{
    for (int k = 1; k <= 8; ++k) {
        const qint64 size = total - 1 - k;
        const quint64 limit = (quint64(1) << (7 * k)) - 1;   // all ones means unknown: not allowed
        if (size < 0 || quint64(size) >= limit) continue;
        QByteArray out(int(total), '\0');
        out[0] = char(kVoid);
        quint64 v = quint64(size) | (quint64(1) << (7 * k));   // the length marker
        for (int i = k; i >= 1; --i) { out[i] = char(v & 0xFF); v >>= 8; }
        return out;
    }
    return QByteArray();
}
} // namespace

namespace MkvFrontInfo {

Plan plan(const QByteArray &head)
{
    Plan p;
    const Element ebml = read(head, 0);
    if (!ebml.ok || ebml.id != kEbml || ebml.end() < 0) return p;
    const Element segment = read(head, ebml.end());
    if (!segment.ok || segment.id != kSegment) return p;
    const qint64 base = segment.data;   // SeekHead positions count from here

    qint64 infoPos = -1, firstCluster = -1, bestVoid = -1, bestVoidSize = 0;
    for (qint64 at = segment.data; at < head.size();) {
        const Element e = read(head, at);
        if (!e.ok || e.size < 0) break;
        if (e.id == kCluster) { firstCluster = at; break; }
        if (e.id == kInfo) return p;   // already in front: nothing to do
        if (e.id == kVoid && e.end() - at > bestVoidSize) { bestVoid = at; bestVoidSize = e.end() - at; }
        if (e.id == kSeekHead && e.end() <= head.size()) {
            for (qint64 s = e.data; s < e.end();) {
                const Element seek = read(head, s);
                if (!seek.ok || seek.size < 0) break;
                if (seek.id == kSeek) {
                    quint64 id = 0;
                    qint64 pos = -1;
                    for (qint64 f = seek.data; f < seek.end();) {
                        const Element field = read(head, f);
                        if (!field.ok || field.size < 0) break;
                        if (field.id == kSeekId) id = number(head, field);
                        if (field.id == kSeekPosition) pos = qint64(number(head, field));
                        f = field.end();
                    }
                    if (id == kInfo && pos >= 0) infoPos = base + pos;
                }
                s = seek.end();
            }
        }
        at = e.end();
    }
    if (firstCluster < 0 || infoPos <= firstCluster || bestVoid < 0) return p;
    p.needed = true;
    p.infoAt = infoPos;
    p.voidAt = bestVoid;
    p.voidSize = bestVoidSize;
    return p;
}

QByteArray patch(const Plan &plan, const QByteArray &atInfo)
{
    if (!plan.needed) return QByteArray();
    const Element info = read(atInfo, 0);
    if (!info.ok || info.id != kInfo || info.size < 0 || info.end() > atInfo.size()) return QByteArray();
    const qint64 total = info.end();
    if (total == plan.voidSize) return atInfo.left(int(total));
    const QByteArray rest = total + 2 <= plan.voidSize ? voidOf(plan.voidSize - total) : QByteArray();
    if (rest.isEmpty()) return QByteArray();
    return atInfo.left(int(total)) + rest;
}

void apply(QByteArray &chunk, qint64 chunkStart, qint64 patchAt, const QByteArray &patchBytes)
{
    const qint64 from = qMax(chunkStart, patchAt);
    const qint64 to = qMin(chunkStart + chunk.size(), patchAt + patchBytes.size());
    if (from >= to) return;
    std::memcpy(chunk.data() + (from - chunkStart), patchBytes.constData() + (from - patchAt), size_t(to - from));
}

} // namespace MkvFrontInfo
