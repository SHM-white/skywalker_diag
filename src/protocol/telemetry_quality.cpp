#include "telemetry_quality.h"

#include <algorithm>
#include <cmath>

namespace sl {
void EventSequenceTracker::reset()
{
    *this = {};
}

void EventSequenceTracker::observe(quint32 seq)
{
    ++events;
    if (!hasLast) {
        hasLast = true;
        firstSeq = lastSeq = seq;
        return;
    }
    const quint32 diff = seq - lastSeq;
    if (diff == 0) {
        ++duplicates;
    } else if (diff >= 0x80000000u) {
        ++outOfOrder;
    } else {
        gaps += quint64(diff - 1);
        lastSeq = seq;
    }
}

quint64 EventSequenceTracker::expectedSpan() const
{
    return hasLast ? events + gaps - duplicates - outOfOrder : 0;
}

double EventSequenceTracker::gapRatio() const
{
    const quint64 span = expectedSpan();
    return span ? double(gaps) / double(span) : 0.0;
}

IntervalStats computeIntervalStats(const std::vector<qint64> &intervalsUs,
                                   double expectedHz, double gapFactor)
{
    IntervalStats stats;
    std::vector<double> sortedMs;
    sortedMs.reserve(intervalsUs.size());
    const bool checkGaps = expectedHz > 0 && gapFactor > 0;
    const double thresholdUs = checkGaps ? (1'000'000.0 / expectedHz) * gapFactor : 0;
    double sumSquaredDeviations = 0;
    for (const auto us : intervalsUs) {
        if (us <= 0)
            continue;
        if (checkGaps && double(us) > thresholdUs)
            ++stats.timeGapCount;
        const double ms = double(us) / 1000.0;
        sortedMs.push_back(ms);
        ++stats.count;
        const double delta = ms - stats.meanMs;
        stats.meanMs += delta / double(stats.count);
        sumSquaredDeviations += delta * (ms - stats.meanMs);
    }
    if (!stats.count)
        return stats;

    std::sort(sortedMs.begin(), sortedMs.end());
    const auto percentile = [&](double fraction) {
        const double pos = fraction * double(stats.count - 1);
        const auto i = size_t(pos);
        return sortedMs[i] + (pos - i) * (sortedMs[size_t(std::ceil(pos))] - sortedMs[i]);
    };
    stats.jitterMs = std::sqrt(sumSquaredDeviations / double(stats.count));
    stats.p95Ms = percentile(0.95);
    stats.p99Ms = percentile(0.99);
    stats.maxMs = sortedMs.back();
    return stats;
}
} // namespace sl
