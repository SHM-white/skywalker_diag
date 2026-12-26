#pragma once

#include <QtGlobal>
#include <cstddef>
#include <vector>

namespace sl {
struct EventSequenceTracker {
    bool hasLast = false;
    quint32 firstSeq = 0;
    quint32 lastSeq = 0;
    quint64 events = 0;
    quint64 gaps = 0;
    quint64 duplicates = 0;
    quint64 outOfOrder = 0;

    void reset();
    void observe(quint32 seq);
    quint64 expectedSpan() const;
    double gapRatio() const;
};

struct IntervalStats {
    size_t count = 0;
    double meanMs = 0.0;
    double jitterMs = 0.0;
    double p95Ms = 0.0;
    double p99Ms = 0.0;
    double maxMs = 0.0;
    quint64 timeGapCount = 0;
};

IntervalStats computeIntervalStats(const std::vector<qint64> &intervalsUs,
                                   double expectedHz, double gapFactor);
} // namespace sl
