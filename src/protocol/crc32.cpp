#include "crc32.h"

#include <array>

namespace sl {
namespace {
constexpr auto makeTable()
{
    std::array<quint32, 256> table{};
    for (quint32 i = 0; i < 256; ++i) {
        quint32 v = i;
        for (int bit = 0; bit < 8; ++bit)
            v = (v >> 1) ^ ((v & 1u) ? 0xedb88320u : 0u);
        table[i] = v;
    }
    return table;
}
constexpr auto table = makeTable();
}

quint32 crc32(QByteArrayView bytes)
{
    quint32 state = 0xffffffffu;
    for (char byte : bytes)
        state = table[(state ^ quint8(byte)) & 0xffu] ^ (state >> 8);
    return state ^ 0xffffffffu;
}
} // namespace sl
