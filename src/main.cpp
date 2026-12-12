#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <cstdlib>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SkyWalker"));
    QCoreApplication::setApplicationName(QStringLiteral("SkyWalkerDiag"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("SkyWalker 诊断台"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(EXIT_FAILURE); }, Qt::QueuedConnection);
    engine.loadFromModule("SkyWalker.Diag", "Main");
    return app.exec();
}
