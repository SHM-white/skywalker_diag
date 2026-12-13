#include "serial_transport.h"

#include <QSerialPortInfo>

SerialTransport::SerialTransport(const QString &port, int baud, QObject *parent)
    : Transport(parent), m_port(new QSerialPort(this)), m_name(port), m_baud(baud)
{
    connect(m_port, &QSerialPort::readyRead, this, [this] {
        const auto bytes = m_port->readAll();
        if (m_online && !bytes.isEmpty())
            emit readyRead(bytes);
    });
    connect(m_port, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError code) {
        if (m_online && code != QSerialPort::NoError) {
            m_online = false;
            emit failed(m_port->errorString());
        }
    });
}

SerialTransport::~SerialTransport() = default;

QStringList SerialTransport::ports()
{
    QStringList names;
    const auto ports = QSerialPortInfo::availablePorts();
    for (const auto &port : ports)
        names.append(port.portName());
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

bool SerialTransport::open(QString &error)
{
    close();
    if (m_name.trimmed().isEmpty() || (m_baud != 115200 && m_baud != 921600)) {
        error = QStringLiteral("请选择串口以及 921600 或 115200 波特率");
        return false;
    }
    m_port->setPortName(m_name);
    if (!m_port->setBaudRate(m_baud) || !m_port->setDataBits(QSerialPort::Data8)
        || !m_port->setParity(QSerialPort::NoParity)
        || !m_port->setStopBits(QSerialPort::OneStop)
        || !m_port->setFlowControl(QSerialPort::NoFlowControl)
        || !m_port->open(QIODevice::ReadWrite)) {
        error = QStringLiteral("%1 · %2").arg(m_name, m_port->errorString());
        close();
        return false;
    }
    m_port->clear();
    m_online = true;
    return true;
}

void SerialTransport::close()
{
    m_online = false;
    if (m_port->isOpen())
        m_port->close();
}

bool SerialTransport::write(const QByteArray &wire)
{
    if (!m_online || wire.isEmpty())
        return false;
    // QSerialPort completes the write asynchronously. A stalled device must
    // not turn its OS / Qt buffers into an unbounded queue.
    if (m_port->bytesToWrite() + wire.size() > 64 * 1024) {
        emit failed(QStringLiteral("串口发送积压"));
        return false;
    }
    return m_port->write(wire) == wire.size();
}
