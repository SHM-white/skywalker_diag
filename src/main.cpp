#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QStyleHints>
#include <cstdlib>

namespace {
QPalette darkPalette()
{
    const QColor text("#edf4fc");
    const QColor raised("#18293a");
    const QColor subtle("#849ab0");
    const QColor disabled("#60758a");

    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#111e2d"));
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, QColor("#0a1521"));
    palette.setColor(QPalette::AlternateBase, QColor("#0e1926"));
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, raised);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::BrightText, text);
    palette.setColor(QPalette::Light, raised);
    palette.setColor(QPalette::Midlight, QColor("#21374a"));
    palette.setColor(QPalette::Mid, QColor("#273a4c"));
    palette.setColor(QPalette::Dark, subtle);
    palette.setColor(QPalette::Shadow, QColor("#050a10"));
    palette.setColor(QPalette::Highlight, QColor("#45dfbf"));
    palette.setColor(QPalette::HighlightedText, QColor("#042923"));
    palette.setColor(QPalette::PlaceholderText, subtle);
    palette.setColor(QPalette::ToolTipBase, raised);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Link, QColor("#73b4ff"));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    return palette;
}
} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SkyWalker"));
    QCoreApplication::setApplicationName(QStringLiteral("SkyWalkerDiag"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("SkyWalker 诊断台"));
    QQuickStyle::setStyle(QStringLiteral("Fusion"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    app.styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    app.setPalette(darkPalette());

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(EXIT_FAILURE); }, Qt::QueuedConnection);
    engine.loadFromModule("SkyWalker.Diag", "Main");
    return app.exec();
}
