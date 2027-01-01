// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend.hpp"
#include "firststart.hpp"
#include "graphics.hpp"
#include "iconprovider.hpp"
#include "originaldata.hpp"
#include "terminal/session.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSettings>
#include <QStandardPaths>
#include <QTranslator>

#include <backward.hpp>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace {

/** Set up translations */
void initTranslations(QCoreApplication& app) {
    auto* english    = new QTranslator(&app);
    auto* translator = new QTranslator(&app);
    auto* qt_trans   = new QTranslator(&app);
    if (english->load(u":/i18n/forklift_en.qm"_s)) {
        QCoreApplication::installTranslator(english);
    }
    if (translator->load(QLocale(), u"forklift"_s, u"_"_s, u":/i18n"_s)) {
        QCoreApplication::installTranslator(translator);
    }
    if (qt_trans->load(QLocale(), u"qt"_s, u"_"_s, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        QCoreApplication::installTranslator(qt_trans);
    }
}

}  // namespace

int main(int argc, char** argv) {
    // prints a stack trace on a crash, then re-raises the signal
    const backward::SignalHandling crashHandler;

    // "forklift install gimp" stays in the terminal and needs no display
    QStringList words;
    for (int i = 1; i < argc; ++i) {
        words << QString::fromLocal8Bit(argv[i]);
    }
    const bool interactive = terminal::Console::interactive();
    const bool inTerminal  = terminal::parse(words, interactive).has_value();
    const auto platform = qgetenv("QT_QPA_PLATFORM");
    if (inTerminal) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        argc = 1;  // Qt would take some of the options for its own
        // Qt's warnings are for developers, and would land between the answers
        if (!qEnvironmentVariableIsSet("QT_LOGGING_RULES")) {
            qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& message) {
                if (type == QtCriticalMsg || type == QtFatalMsg) {
                    std::fprintf(stderr, "%s\n", qPrintable(qFormatLogMessage(type, context, message)));
                }
            });
        }
    }

    // QApplication (not QGuiApplication): icon theme lookups go through the platform theme.
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(u"Forklift"_s);
    QCoreApplication::setApplicationName(u"forklift"_s);
    QCoreApplication::setApplicationVersion(QString::fromLatin1(PI_VERSION));
    QGuiApplication::setDesktopFileName(u"forklift"_s);
    QGuiApplication::setWindowIcon(QIcon::fromTheme(u"forklift"_s, QIcon(u":/qt/qml/CachyOS/PackageInstaller/icons/forklift.png"_s)));

    // before anything reads the settings
    originaldata::copyOnce(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation).toStdString(),
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation).toStdString());

    initTranslations(app);

    // read again, as what is wrong with it can be said in the user's language now
    if (const auto command = terminal::parse(words, interactive)) {
        // only meant for this program, not for those it starts
        platform.isNull() ? qunsetenv("QT_QPA_PLATFORM") : qputenv("QT_QPA_PLATFORM", platform);
        return terminal::run(*command);
    }

    // We enforce the custom UI style.
    QQuickStyle::setStyle(u"Basic"_s);
    graphics::selectBackend();

    // before the parts of the app make their folders in the cache
    QSettings settings;
    const bool walkthrough = firststart::pending(settings, QStandardPaths::writableLocation(QStandardPaths::CacheLocation));

    auto* icons = new IconProvider;  // owned by the engine below
    Backend backend(icons);
    backend.setWalkthroughPending(walkthrough);
    // "forklift some.AppImage" offers to add that file
    if (const auto arguments = QCoreApplication::arguments(); arguments.size() > 1 && QFileInfo(arguments.at(1)).isFile()) {
        backend.setStartupFile(QUrl::fromLocalFile(QFileInfo(arguments.at(1)).absoluteFilePath()));
    }

    QQmlApplicationEngine engine;
    engine.addImageProvider(u"pkgicon"_s, icons);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("CachyOS.PackageInstaller", "Main");
    return QApplication::exec();
}
