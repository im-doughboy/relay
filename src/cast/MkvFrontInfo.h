#pragma once

#include <QByteArray>
#include <QtGlobal>

// Some MKV files (HandBrake / libavformat writing for a stream) keep their
// Info element, the duration and timestamp scale, at the very end, after
// the cues, with only the SeekHead at the front pointing to it. LG TVs'
// player reads the front only: it guessed a length of a few seconds for a
// 96-minute movie and couldn't seek or resume in it.
//
// The fix is made while the file passes through the relay, without changing
// its size or any position in it: the Info element is written over the
// padding (a Void element) that such files keep between the tracks and the
// first cluster, and the rest of that padding stays a smaller Void. The
// SeekHead, which has its own CRC-32, is left as it is.
namespace MkvFrontInfo {

struct Plan {
    bool needed = false;
    qint64 infoAt = -1;      // where the Info element is (from the file's start)
    qint64 voidAt = -1;      // the padding in front that it's copied over
    qint64 voidSize = 0;     // the padding's whole length, header included
};

// From the first bytes of the file (up to its first cluster): whether the
// Info element is behind the first cluster and fits in a Void in front.
Plan plan(const QByteArray &head);

// What goes at plan.voidAt (exactly plan.voidSize bytes) given the bytes
// read at plan.infoAt; empty when they don't start with an Info element or
// it doesn't fit.
QByteArray patch(const Plan &plan, const QByteArray &atInfo);

// Writes the patch into a chunk of the stream that starts at chunkStart.
void apply(QByteArray &chunk, qint64 chunkStart, qint64 patchAt, const QByteArray &patchBytes);

} // namespace MkvFrontInfo
