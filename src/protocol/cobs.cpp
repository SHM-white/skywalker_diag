#include "cobs.h"

namespace sl {
QByteArray cobsEncode(QByteArrayView raw)
{
    QByteArray out;
    out.reserve(raw.size() + raw.size() / 254 + 1);
    qsizetype codeAt = 0;
    quint8 code = 1;
    out.append(char(0));
    for (char byte : raw) {
        if (byte != 0) {
            out.append(byte);
            if (++code != 0xff)
                continue;
        }
        out[codeAt] = char(code);
        codeAt = out.size();
        out.append(char(0));
        code = 1;
    }
    out[codeAt] = char(code);
    return out;
}

bool cobsDecode(QByteArrayView block, QByteArray &raw)
{
    if (block.isEmpty() || block.contains(char(0)))
        return false;
    QByteArray out;
    out.reserve(block.size());
    qsizetype at = 0;
    while (at < block.size()) {
        const auto code = quint8(block[at++]);
        const qsizetype run = code - 1;
        if (run > block.size() - at)
            return false;
        out.append(block.data() + at, run);
        at += run;
        if (code != 0xff && at < block.size())
            out.append(char(0));
    }
    raw.swap(out);
    return true;
}
} // namespace sl
