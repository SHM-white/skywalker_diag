#pragma once

#include "transport.h"

#include <QSerialPort>
#include <QStringList>

class SerialTransport final : public Transport {
    Q_OBJECT
public:
    explicit SerialTransport(const QString &port, int baud, QObject *parent = nullptr);
    static QStringList ports();
    bool open(QString &error) override;
    void close() override;
    bool write(const QByteArray &wire) override;

private:
    QSerialPort *m_port;
    QString m_name;
    int m_baud;
    bool m_online = false;
};
