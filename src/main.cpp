// meshvault — a local library and viewer for 3D print files (STL, 3MF, OBJ).

#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "cli.h"
#include "launcher.h"
#include "vault.h"
#include "aitagger.h"
#include "library.h"
#include "meshgeometry.h"
#include "theme.h"
#include "thumbnailer.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // Headless commands run without a display, so agents and scripts can use them.
    const int cliCode = runCli(argc, argv);
    if (cliCode >= 0)
        return cliCode;

    QGuiApplication app(argc, argv);
    app.setApplicationName("meshvault");
    app.setApplicationVersion("0.2.0");

    // Matches the window to meshvault.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("meshvault");
    app.setWindowIcon(QIcon::fromTheme("meshvault"));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Library library;
    Launcher launcher;
    Vault vault(&library);
    Tagger tagger(&library, &vault);

    // `meshvault file.stl` and `meshvault open file.stl` both open that file.
    QString initialFile;
    const QStringList args = app.arguments().mid(1);
    for (const QString &arg : args)
        if (arg != "open" && !arg.startsWith('-')) {
            initialFile = QFileInfo(arg).absoluteFilePath();
            break;
        }

    qmlRegisterType<MeshGeometry>("MeshVault", 1, 0, "MeshGeometry");

    QQmlApplicationEngine engine;
    engine.addImageProvider("thumbs", new ThumbnailProvider);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("library", &library);
    engine.rootContext()->setContextProperty("launcher", &launcher);
    engine.rootContext()->setContextProperty("vault", &vault);
    engine.rootContext()->setContextProperty("tagger", &tagger);
    engine.rootContext()->setContextProperty("initialFile", initialFile);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // Development aid for QA and the README screenshot: grab the window after
    // the scene settles, save it, and quit. Not used in normal runs.
    const QString shot = qEnvironmentVariable("MESHVAULT_SCREENSHOT");
    if (!shot.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        const int delay = qEnvironmentVariableIntValue("MESHVAULT_SCREENSHOT_DELAY");
        QTimer::singleShot(delay > 0 ? delay : 2500, &app, [window, shot] {
            if (window)
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
