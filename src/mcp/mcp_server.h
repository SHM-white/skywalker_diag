#pragma once

#include <QHash>
#include <QJsonObject>
#include <QTcpServer>

class AppController;
class QTimer;

class McpServer final : public QObject {
    Q_OBJECT
public:
    explicit McpServer(AppController *controller, QObject *parent = nullptr);
    ~McpServer() override;

    bool start(quint16 port);
    void stop();
    bool isRunning() const;
    quint16 port() const { return m_port; }
    QString url() const;
    QString statusText() const { return m_status; }
    int requestCount() const { return m_requestCount; }

signals:
    void stateChanged();

private:
    struct Request {
        enum Phase { Headers, Fixed, ChunkSize, ChunkData, Trailers } phase = Headers;
        QByteArray method, path, body;
        QHash<QByteArray, QByteArray> headers;
        int headerBytes = 0;
        int length = 0;
        bool close = false;
        QByteArray protocol = "2025-03-26";
        QByteArray session;
        QJsonValue id;
    };
    struct Conn {
        QTimer *idle = nullptr;
        bool pending = false;
        Request request;
    };

    void acceptConnections();
    void receive(QTcpSocket *socket);
    void dispatch(QTcpSocket *socket, Request &request);
    void respond(QTcpSocket *socket, int status, const QByteArray &body = {});
    void result(QTcpSocket *socket, const QJsonObject &value);
    void rpcError(QTcpSocket *socket, int code, const QString &message, int status = 200);
    void toolResult(QTcpSocket *socket, const QJsonObject &value, bool error = false);
    void callTool(QTcpSocket *socket, const QJsonObject &params);
    void awaitCompletion(QTcpSocket *socket, const QString &tool);
    QJsonObject snapshot(const QString &tool, const QJsonObject &args = {}) const;

    AppController *m_controller;
    QTcpServer m_server;
    QHash<QTcpSocket *, Conn> m_connections;
    QHash<QByteArray, QByteArray> m_sessions;
    QList<QByteArray> m_sessionOrder;
    quint16 m_port = 0;
    QString m_status = QStringLiteral("未启用");
    int m_requestCount = 0;
};
