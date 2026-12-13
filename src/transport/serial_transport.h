#pragma once

#include "transport.h"

#include <QStringList>
#ifndef Q_OS_ANDROID
#include <QSerialPort>
#endif

class SerialTransport final : public Transport {
    Q_OBJECT
public:
    explicit SerialTransport(const QString &port, int baud, QObject *parent = nullptr);
    ~SerialTransport() override;
    static QStringList ports();
    bool open(QString &error) override;
    void close() override;
    bool write(const QByteArray &wire) override;

private:
#ifndef Q_OS_ANDROID
    QSerialPort *m_port;
#else
    qint64 m_handle = 0;
#endif
    QString m_name;
    int m_baud;
    bool m_online = false;
};
