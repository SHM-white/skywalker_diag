#pragma once

#include "protocol/messages.h"

namespace recording {
// One line per scalar, with a self-contained channel description. Metadata is
// useful for provenance but is never required to open the CSV independently.
inline constexpr int MaxLineBytes = 4096;
QByteArray header();
QByteArray descriptor(const sl::Channel &c);
void appendRow(QByteArray &out, const sl::Sample &s, qint64 originUs,
               const QByteArray &description);
bool parseRow(const QByteArray &line, sl::Sample &sample, sl::Channel &channel, QString &error);
} // namespace recording
