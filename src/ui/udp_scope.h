#pragma once
#include "model/catalog_model.h"
#include <QElapsedTimer>
#include <QTimer>
#include <QUdpSocket>

class UdpScope : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(CatalogModel *catalog READ catalog CONSTANT)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY statusChanged)
public:
    explicit UdpScope(QObject *parent = nullptr);
    CatalogModel *catalog() { return &m_catalog; }
    QString status() const { return m_status; }
    bool listening() const { return m_socket.state() == QAbstractSocket::BoundState; }
    Q_INVOKABLE void start(int port);
    Q_INVOKABLE void stop();
signals:
    void statusChanged();
private:
    void drain();
    QUdpSocket m_socket;
    QTimer m_timer;
    QElapsedTimer m_clock;
    CatalogModel m_catalog;
    QHash<QString, quint16> m_channels;
    QString m_status;
    quint32 m_sequence = 0;
};
