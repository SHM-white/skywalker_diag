#pragma once

#include <QByteArray>
#include <QByteArrayView>

namespace sl {
// Delimiters belong to the framer and are never part of the COBS block.
QByteArray cobsEncode(QByteArrayView raw);
bool cobsDecode(QByteArrayView block, QByteArray &raw);
} // namespace sl
