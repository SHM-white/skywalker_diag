#include "client.h"

#include <QDateTime>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <utility>

namespace sl {
namespace {
constexpr int RetryAfterMs = 450;
constexpr int TimeoutMs = 1000;
constexpr int QosPeriodMs = 2000;
constexpr int PageLimit = 16;

QString requestName(const Frame &frame)
{
    return QStringLiteral("请求 %1/%2 · #%3").arg(frame.service).arg(frame.message).arg(frame.sequence);
}

QString statusError(Status status)
{
    return QStringLiteral("%1 (0x%2)").arg(statusText(status))
        .arg(quint16(status), 4, 16, QLatin1Char('0'));
}

int sumRates(const Rates &rates)
{
    int total = 0;
    for (const auto rate : rates)
        total += rate;
    return total;
}
}

struct Client::Pages {
    Listing kind = Listing::Catalog;
    quint16 cursor = 0;
    quint16 total = 0;
    quint32 hash = 0;
    QSet<quint16> cursors;
    QSet<quint16> indexes;
    QSet<QString> names;
    Channels channels;
    Parameters parameters;
    StableIds ids;
};

Client::Client(QObject *parent)
    : QObject(parent), m_tick(new QTimer(this)),
      m_nextSequence(quint32(QDateTime::currentMSecsSinceEpoch()))
{
    m_tick->setInterval(25);
    m_tick->setTimerType(Qt::PreciseTimer);
    connect(m_tick, &QTimer::timeout, this, &Client::checkDeadline);
}

void Client::start()
{
    stop();
    m_decoder.reset();
    m_stats = {};
    m_clock.start();
    m_hostStartUs = QDateTime::currentMSecsSinceEpoch() * 1000;
    m_qosMisses = 0;
    m_nextQos = 0;
    m_active = true;
    m_tick->start();
    handshake();
}

void Client::stop()
{
    m_tick->stop();
    m_active = m_live = m_changingRates = m_editing = m_readAfterWrite = m_haveSchema = false;
    m_pending.clear();
    m_queue.clear();
    m_sequences.clear();
    m_channels.clear();
    m_rates.clear();
    m_parameters.clear();
    m_readable.clear();
    m_readBuffer.clear();
    m_reconcileError.clear();
    m_catalogHash = m_layoutHash = 0;
    // Keep the sequence counter across reopens, including within a device cache window.
}

LinkStats Client::stats() const
{
    LinkStats result = m_stats;
    result.decoder = m_decoder.stats();
    return result;
}

void Client::failLink(const QString &reason)
{
    if (m_active) {
        stop();
        emit linkFailure(reason);
    }
}

void Client::enqueue(quint8 service, quint8 message, const QByteArray &payload, Callback callback)
{
    if (!m_active)
        return;
    Request req;
    req.frame = Frame{Kind::Request, 0, service, message, ++m_nextSequence, payload};
    req.callback = std::move(callback);
    if (payload.size() > MaxPayload || m_queue.size() >= 32) {
        Reply result;
        result.error = QStringLiteral("请求过大或队列已满");
        req.callback(result);
        return;
    }
    m_queue.enqueue(std::move(req));
    dispatch();
}

void Client::dispatch()
{
    // The negotiated device subset has a single TX slot.
    if (!m_active || !m_pending.isEmpty() || m_queue.isEmpty())
        return;
    auto req = m_queue.dequeue();
    req.deadline = m_clock.elapsed() + RetryAfterMs;
    const auto wire = encodeFrame(req.frame);
    const quint32 sequence = req.frame.sequence;
    m_pending.insert(sequence, std::move(req));
    emit transmit(wire);
}

void Client::checkDeadline()
{
    const auto now = m_clock.elapsed();
    if (!m_pending.isEmpty()) {
        auto &req = m_pending.begin().value();
        if (now < req.deadline)
            return;
        if (!req.accepted && !req.retried) {
            req.retried = true;
            req.deadline += TimeoutMs - RetryAfterMs;
            ++m_stats.retries;
            const auto wire = encodeFrame(req.frame);
            emit transmit(wire);
            return;
        }
        ++m_stats.timeouts;
        Reply reply;
        reply.error = requestName(req.frame) + (req.accepted
            ? QStringLiteral(" 等待最终响应超时（1 秒）") : QStringLiteral(" 超时（已同序号重试）"));
        if (req.accepted)
            emit notice(reply.error, true);
        finish(req.frame.sequence, reply);
    } else if (m_live && m_queue.isEmpty() && now >= m_nextQos) {
        m_nextQos = now + QosPeriodMs;
        fetchQos();
    }
}

void Client::finish(quint32 sequence, const Reply &reply)
{
    // No references into the pending table may survive the callback.
    const auto req = m_pending.take(sequence);
    if (req.callback)
        req.callback(reply);
    dispatch();
}

void Client::receive(const QByteArray &bytes)
{
    if (!m_active)
        return;
    const auto frames = m_decoder.feed(bytes);
    for (const auto &frame : frames) {
        if (!m_active)
            break;
        if (frame.kind == Kind::Event) {
            if (frame.service == Telemetry::Id && frame.message == Telemetry::Data)
                eventData(frame);
        } else if (frame.kind == Kind::Response) {
            response(frame);
        }
    }
}

void Client::response(const Frame &frame)
{
    auto it = m_pending.find(frame.sequence);
    if (it == m_pending.end() || it->frame.service != frame.service
        || it->frame.message != frame.message) {
        ++m_stats.unmatched;
        return;
    }
    Reader r(frame.payload);
    const auto status = Status(r.u16());
    if (status == Status::Accepted) {
        if (!it->accepted) {
            it->accepted = true;
            it->deadline = m_clock.elapsed() + TimeoutMs;
        }
        return;
    }
    Reply reply;
    reply.status = status;
    reply.more = (frame.flags & More) != 0;
    reply.body = r.bytes(r.left());
    const bool paged = (frame.service == Config::Id && (frame.message == Config::Schema
                        || frame.message == Config::StableIds))
        || (frame.service == Telemetry::Id && frame.message == Telemetry::List);
    if (status != Status::Ok)
        reply.error = statusError(status);
    else if (reply.more && !paged)
        reply.error = QStringLiteral("非分页响应带有 MORE 标志");
    finish(frame.sequence, reply);
}

void Client::eventData(const Frame &frame)
{
    if (!m_live)
        return;
    Samples samples;
    quint32 hash = 0;
    quint64 encodeUs = 0;
    if (frame.flags || !readData(frame.payload, hash, encodeUs, samples)) {
        ++m_stats.badPayloads;
        return;
    }
    if (hash != m_catalogHash) {
        failLink(QStringLiteral("变量目录哈希发生变化，重新握手"));
        return;
    }
    for (const auto &s : std::as_const(samples)) {
        const auto it = m_channels.constFind(s.index);
        if (it == m_channels.cend() || it->type != s.type) {
            ++m_stats.badPayloads;
            return;
        }
    }

    ++m_stats.events;
    const qint64 elapsed = elapsedUs();
    for (auto &s : samples) {
        s.elapsedUs = elapsed;
        s.hostUs = m_hostStartUs + elapsed;
        if (!s.valid)
            ++m_stats.invalid;
        m_sequences.insert(s.index, s.sequence);
    }
    if (!samples.isEmpty())
        emit samplesReceived(samples);
}

void Client::handshake()
{
    enqueue(System::Id, System::Hello, {}, [this](const Reply &reply) {
        if (!reply.ok()) {
            failLink(QStringLiteral("握手失败 · ") + reply.error);
            return;
        }
        Reader r(reply.body);
        HelloInfo info;
        info.version = r.u8();
        info.qosCount = r.u8();
        info.maxPayload = r.u16();
        info.caps = r.u32();
        info.txSlots = r.u8();
        info.requestCache = r.u8();
        info.options = r.u16();
        if (!r.done() || info.version != Version || info.maxPayload != MaxPayload || !info.txSlots) {
            failLink(QStringLiteral("HELLO 响应与 SirinLink V2 不兼容"));
            return;
        }
        emit helloReady(info);
        list(Listing::Catalog);
    });
}

void Client::fetchQos()
{
    enqueue(System::Id, System::QosGet, {}, [this](const Reply &reply) {
        if (reply.ok() && reply.body.size() >= 16) {
            Reader r(reply.body);
            m_stats.qos = Qos{r.u32(), r.u32(), r.u32(), r.u32()};
            m_qosMisses = 0;
        } else if (reply.status == Status::UnsupportedMessage) {
            // A device under development may still be missing the counters.
            m_qosMisses = 0;
        } else if (++m_qosMisses >= 3) {
            failLink(QStringLiteral("连续三次未收到有效的链路计数"));
        }
    });
}

void Client::resetQos()
{
    if (!m_live)
        return;
    enqueue(System::Id, System::QosReset, {}, [this](const Reply &reply) {
        if (!reply.ok() || !reply.body.isEmpty()) {
            emit notice(QStringLiteral("清零失败 · ") + reply.error, true);
            return;
        }
        m_stats.qos = {};
        m_nextQos = 0;
        emit notice(QStringLiteral("已清零设备 QoS 计数"), false);
    });
}

void Client::echo(const QByteArray &data)
{
    if (!m_live)
        return;
    if (data.size() > MaxPayload - 2) {
        emit notice(QStringLiteral("回显内容最多 478 字节"), true);
        return;
    }
    enqueue(System::Id, System::Echo, data, [this, data](const Reply &reply) {
        if (!reply.ok() || reply.body != data)
            emit notice(QStringLiteral("回显不匹配 · ") + reply.error, true);
        else
            emit notice(QStringLiteral("回显一致 · %1 字节").arg(data.size()), false);
    });
}

void Client::fetchIdentity()
{
    enqueue(Config::Id, Config::Identity, {}, [this](const Reply &reply) {
        Reader r(reply.body);
        Identity id;
        id.version = r.u8();
        const auto valid = r.u8();
        id.valid = valid == 1;
        id.storageStatus = r.u16();
        id.revision = r.u32();
        id.serial = r.bytes(20);
        if (reply.ok() && r.done() && id.version == 1 && valid <= 1)
            emit identityReady(id);
        else
            emit notice(QStringLiteral("无法读取设备标识 · ") + reply.error, true);
    });
}

void Client::fetchState()
{
    enqueue(Config::Id, Config::State, {}, [this](const Reply &reply) {
        Reader r(reply.body);
        ConfigState s;
        s.version = r.u8();
        s.flags = r.u8();
        s.compatibility = r.u16();
        s.application = r.u32();
        s.generation = r.u32();
        s.savedGeneration = r.u32();
        s.storageRevision = r.u32();
        s.lastLoad = r.u16();
        s.lastSave = r.u16();
        s.loaded = r.u16();
        s.defaulted = r.u16();
        s.ignored = r.u16();
        s.count = r.u16();
        if (reply.ok() && r.done() && s.version == 1)
            emit stateReady(s);
        else
            emit notice(QStringLiteral("无法读取配置状态 · ") + reply.error, true);
    });
}

void Client::list(Listing kind)
{
    auto pages = std::make_shared<Pages>();
    pages->kind = kind;
    nextPage(pages);
}

void Client::nextPage(const std::shared_ptr<Pages> &pages)
{
    const bool catalog = pages->kind == Listing::Catalog || pages->kind == Listing::Reconcile;
    const quint8 service = catalog ? Telemetry::Id : Config::Id;
    const quint8 message = catalog ? quint8(Telemetry::List)
        : quint8(pages->kind == Listing::Schema ? Config::Schema : Config::StableIds);
    Writer request;
    request.u16(pages->cursor).u8(PageLimit);
    enqueue(service, message, request.data, [this, pages, catalog](const Reply &reply) {
        auto &p = *pages;
        if (!reply.ok()) {
            listError(p.kind, reply.error);
            return;
        }
        Reader r(reply.body);
        const auto hash = r.u32();
        const auto total = r.u16();
        const auto next = r.u16();
        const auto count = r.u8();
        if (p.cursors.isEmpty()) {
            p.hash = hash;
            p.total = total;
        }
        p.cursors.insert(p.cursor);
        r.require(hash == p.hash && total == p.total && count <= PageLimit
                  && p.indexes.size() + count <= total && reply.more == (next != EndCursor)
                  && (!reply.more || (count && !p.cursors.contains(next))));
        for (int i = 0; i < count && r.ok(); ++i) {
            quint16 index = 0;
            QString name;
            if (catalog) {
                const auto entry = readChannel(r);
                index = entry.index;
                name = entry.name;
                p.channels.append(entry);
            } else if (p.kind == Listing::Schema) {
                const auto entry = readParameter(r);
                index = entry.index;
                name = entry.name;
                p.parameters.append(entry);
            } else {
                index = r.u16();
                const auto id = r.u32();
                r.require(m_parameters.contains(index));
                p.ids.insert(index, id);
            }
            r.require(!p.indexes.contains(index));
            p.indexes.insert(index);
            if (!name.isEmpty()) {
                r.require(!p.names.contains(name));
                p.names.insert(name);
            }
        }
        if (!r.done() || (!reply.more && p.indexes.size() != total)
            || (reply.more && p.indexes.size() >= total)) {
            listError(p.kind, QStringLiteral("分页数据不一致、重复或被截断"));
        } else if (reply.more) {
            p.cursor = next;
            nextPage(pages);
        } else {
            listed(p);
        }
    });
}

void Client::listError(Listing kind, const QString &message)
{
    if (kind == Listing::Catalog || kind == Listing::Reconcile)
        failLink(QStringLiteral("变量目录读取失败 · ") + message);
    else if (kind == Listing::Schema)
        finishParameters(false, QStringLiteral("参数目录读取失败 · ") + message);
    else
        emit notice(QStringLiteral("参数稳定标识不可用 · ") + message, true);
}

void Client::listed(const Pages &p)
{
    if (p.kind == Listing::Catalog || p.kind == Listing::Reconcile) {
        Rates actual;
        for (const auto &c : p.channels) {
            if (c.currentHz)
                actual.insert(c.index, c.currentHz);
        }
        if (p.kind == Listing::Reconcile) {
            if (p.hash != m_catalogHash || p.total != m_channels.size()) {
                failLink(QStringLiteral("订阅状态变化，重新读取目录"));
                return;
            }
            updateRates(actual);
            finishRates(false, m_reconcileError + QStringLiteral("，已重新读取实际订阅"));
            return;
        }
        m_catalogHash = p.hash;
        for (const auto &c : p.channels)
            m_channels.insert(c.index, c);
        m_rates = actual;
        m_live = true;
        emit catalogReady(p.hash, p.channels);
        fetchIdentity();
        fetchState();
        list(Listing::Schema);
    } else if (p.kind == Listing::Schema) {
        m_layoutHash = p.hash;
        for (const auto &entry : p.parameters) {
            m_parameters.insert(entry.index, entry);
            if (entry.registered)
                m_readable.append(entry.index);
        }
        m_haveSchema = true;
        emit schemaReady(p.hash, p.parameters);
        readParameters();
        if (!p.parameters.isEmpty())
            list(Listing::StableIds);
    } else if (p.hash == m_layoutHash && p.ids.size() == m_parameters.size()) {
        emit idsReady(p.ids);
    } else {
        listError(p.kind, QStringLiteral("稳定标识与参数目录不匹配"));
    }
}

void Client::setRates(const Rates &target)
{
    if (!m_live || m_changingRates) {
        emit notice(QStringLiteral("请等待连接或上一次订阅完成"), true);
        return;
    }
    m_changingRates = true;
    if (target.size() > MaxSubscriptionItems || sumRates(target) > TotalRate) {
        finishRates(false, QStringLiteral("单次最多 118 路，合计不能超过 8000 标量/秒"));
        return;
    }
    for (auto it = target.cbegin(); it != target.cend(); ++it) {
        if (!validRate(it.value(), m_channels.value(it.key()).maxHz)) {
            finishRates(false, QStringLiteral("订阅频率或变量索引无效"));
            return;
        }
    }

    QList<quint16> removed;
    Rates kept = m_rates;
    for (auto it = m_rates.cbegin(); it != m_rates.cend(); ++it) {
        if (!target.contains(it.key())) {
            removed.append(it.key());
            kept.remove(it.key());
        }
    }
    if (!target.isEmpty() && removed.isEmpty()) {
        subscribe(target);
        return;
    }

    const bool all = target.isEmpty() || removed.size() > (MaxPayload - 5) / 2;
    Writer w;
    w.u32(m_catalogHash);
    if (all) {
        kept.clear();
    } else {
        w.u8(quint8(removed.size()));
        for (const auto index : std::as_const(removed))
            w.u16(index);
    }
    enqueue(Telemetry::Id, all ? Telemetry::CancelAll : Telemetry::Cancel, w.data,
            [this, target, kept](const Reply &reply) {
        if (!reply.ok()) {
            uncertainRates(QStringLiteral("取消订阅失败 · ") + reply.error);
            return;
        }
        Reader r(reply.body);
        const auto hash = r.u32();
        const auto count = r.u8();
        const auto rate = r.u16();
        if (!r.done() || hash != m_catalogHash || count != kept.size() || rate != sumRates(kept)) {
            uncertainRates(QStringLiteral("取消订阅回执与请求不一致"));
            return;
        }
        updateRates(kept);
        if (target.isEmpty())
            finishRates(true, QStringLiteral("已取消全部订阅"));
        else
            subscribe(target);
    });
}

void Client::subscribe(const Rates &target)
{
    Writer w;
    w.u32(m_catalogHash).u8(quint8(target.size()));
    for (auto it = target.cbegin(); it != target.cend(); ++it)
        w.u16(it.key()).u16(it.value());
    enqueue(Telemetry::Id, Telemetry::Subscribe, w.data, [this, target](const Reply &reply) {
        if (!reply.ok()) {
            uncertainRates(QStringLiteral("订阅失败 · ") + reply.error);
            return;
        }
        Reader r(reply.body);
        const auto hash = r.u32();
        const auto count = r.u8();
        const auto rate = r.u16();
        if (!r.done() || hash != m_catalogHash || count != target.size() || rate != sumRates(target)) {
            uncertainRates(QStringLiteral("订阅回执与请求不一致"));
            return;
        }
        updateRates(target);
        finishRates(true, QStringLiteral("已订阅 %1 路 · %2 标量/秒").arg(count).arg(rate));
    });
}

void Client::updateRates(const Rates &target)
{
    for (auto it = m_channels.cbegin(); it != m_channels.cend(); ++it) {
        if (m_rates.value(it.key()) != target.value(it.key()))
            m_sequences.remove(it.key());
    }
    m_rates = target;
}

void Client::uncertainRates(const QString &message)
{
    // A CANCEL may already have succeeded even when a later SUBSCRIBE failed.
    m_reconcileError = message;
    list(Listing::Reconcile);
}

void Client::finishRates(bool ok, const QString &message)
{
    m_changingRates = false;
    emit ratesDone(m_rates, ok, message);
}

void Client::readParameters()
{
    if (!m_live || m_editing)
        return;
    if (!m_haveSchema) {
        list(Listing::Schema);
        return;
    }
    m_editing = true;
    m_readAfterWrite = false;
    m_readBuffer.clear();
    readChunk(0);
}

void Client::readChunk(qsizetype start)
{
    if (start >= m_readable.size()) {
        emit valuesReady(m_readBuffer);
        finishParameters(true, m_readAfterWrite ? QStringLiteral("参数已写入并回读")
                                               : QStringLiteral("已读取设备参数"));
        return;
    }
    const auto indexes = m_readable.mid(start, MaxReadItems);
    Writer w;
    w.u8(quint8(indexes.size()));
    for (const auto index : indexes)
        w.u16(index);
    enqueue(Config::Id, Config::Read, w.data, [this, start, indexes](const Reply &reply) {
        if (!reply.ok()) {
            finishParameters(false, (m_readAfterWrite ? QStringLiteral("已写入，回读失败 · ")
                                                      : QStringLiteral("读取失败 · ")) + reply.error);
            return;
        }
        Reader r(reply.body);
        const auto hash = r.u32();
        const auto count = r.u8();
        r.require(hash == m_layoutHash && count == indexes.size());
        QSet<quint16> seen;
        for (int i = 0; i < count && r.ok(); ++i) {
            const auto item = r.item();
            r.require(indexes.contains(item.index) && !seen.contains(item.index)
                      && m_parameters.value(item.index).type == item.type);
            seen.insert(item.index);
            m_readBuffer.append(item);
        }
        if (!r.done()) {
            finishParameters(false, QStringLiteral("参数回读格式或布局哈希不符，请重新连接"));
            return;
        }
        readChunk(start + indexes.size());
    });
}

void Client::writeParameters(const Values &values)
{
    if (!m_live || m_editing)
        return;
    m_editing = true;
    if (!m_haveSchema || values.isEmpty() || values.size() > MaxWriteItems) {
        finishParameters(false, QStringLiteral("写入批次为空、过大或缺少参数目录"));
        return;
    }

    Writer w;
    w.u32(m_layoutHash).u8(quint8(values.size()));
    QSet<quint16> seen;
    for (const auto &item : values) {
        const auto p = m_parameters.value(item.index);
        if (!p.registered || item.type != p.type || !std::isfinite(item.value)
            || item.value < p.minimum || item.value > p.maximum || seen.contains(item.index)
            || (item.type != Type::Float && std::trunc(item.value) != item.value)) {
            finishParameters(false, QStringLiteral("参数类型、索引或范围错误，未发送"));
            return;
        }
        w.item(item);
        seen.insert(item.index);
    }
    enqueue(Config::Id, Config::Write, w.data, [this, values](const Reply &reply) {
        Reader r(reply.body);
        const auto hash = r.u32();
        const auto count = r.u8();
        const auto failed = r.u8();
        const auto result = r.u8();
        const auto reserved = r.u8();
        if (!reply.ok() || !r.done() || hash != m_layoutHash || count != values.size()
            || failed != 0xff || result != 0 || reserved != 0) {
            QString reason = reply.ok() ? QStringLiteral("回执无效或设备拒绝批次") : reply.error;
            if (r.done() && failed < values.size())
                reason += QStringLiteral(" · %1").arg(m_parameters.value(values.at(failed).index).name);
            if (r.done() && result)
                reason += QStringLiteral(" · 状态 %1").arg(result);
            finishParameters(false, QStringLiteral("写入未确认 · ") + reason);
            return;
        }
        for (const auto &item : values) {
            if (item.value == 3 || m_parameters.value(item.index).name != QStringLiteral("diag.mode"))
                continue;
            QString mode = QString::number(item.value);
            if (item.value == 0)
                mode = QStringLiteral("vofa");
            else if (item.value == 1)
                mode = QStringLiteral("log");
            else if (item.value == 2)
                mode = QStringLiteral("off");
            const auto message = QStringLiteral("已切换到 %1，SirinLink 会话结束").arg(mode);
            emit notice(message, false);
            emit sessionEnded(message);
            return;
        }
        m_readBuffer.clear();
        m_readAfterWrite = true;
        readChunk(0);
        fetchState();
    });
}

void Client::finishParameters(bool ok, const QString &message)
{
    m_editing = false;
    m_readAfterWrite = false;
    m_readBuffer.clear();
    emit parametersDone(ok, message);
}
} // namespace sl
