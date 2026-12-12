#pragma once

#include <QByteArrayView>

namespace sl {
quint32 crc32(QByteArrayView bytes);
} // namespace sl
