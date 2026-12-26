#include "model/quality_report.h"
#include "ui/app_controller.h"
#include <QColor>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QStyleHints>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
int analyze(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    const bool write = args.size() == 4 && args.last() == QStringLiteral("--write");
    if ((args.size() != 3 && !write) || args.at(1) != QStringLiteral("--analyze")
        || args.at(2).isEmpty() || args.at(2) == QStringLiteral("--write")) {
        std::fputs("Usage: skywalker_diag --analyze <dir_or_csv> [--write]\n", stderr);
        return 1;
    }
    const QString path = args.at(2);
    const auto report = recording::analyzeRecording(path);
    const auto json = QJsonDocument(report).toJson(QJsonDocument::Indented);
    if (std::fwrite(json.constData(), 1, size_t(json.size()), stdout) != size_t(json.size())
        || std::fflush(stdout) != 0 || report.contains("error"))
        return 1;
    if (write) {
        const QFileInfo input(path);
        const auto directory = input.isDir() ? input.absoluteFilePath() : input.absolutePath();
        QString error;
        if (!recording::saveQualityReport(directory, report, &error)) {
            std::fprintf(stderr, "%s\n", qUtf8Printable(error));
            return 1;
        }
    }
    return 0;
}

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
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--analyze") == 0)
            return analyze(argc, argv);

    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SkyWalker"));
    QCoreApplication::setApplicationName(QStringLiteral("SkyWalkerDiag"));
    QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption("mcp", "Enable the localhost MCP server."));
    parser.addOption(QCommandLineOption("mcp-port", "Enable MCP on this port (1024-65535).", "port"));
    parser.addOption(QCommandLineOption("mcp-allow-write", "Allow MCP control and parameter writes."));
    parser.process(app);
    AppController::McpStartupOptions opts;
    if (parser.isSet("mcp-port")) {
        opts.port = parser.value("mcp-port").toInt();
        if (opts.port < 1024 || opts.port > 65535) {
            qCritical("--mcp-port must be an integer from 1024 to 65535");
            return EXIT_FAILURE;
        }
        opts.hasPort = true;
    }
    opts.hasEnabled = opts.enabled = parser.isSet("mcp") || opts.hasPort;
    opts.hasAllowWrite = opts.allowWrite = parser.isSet("mcp-allow-write");
    AppController::setStartupMcpOptions(opts);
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
