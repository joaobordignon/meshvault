QT += core gui gui-private qml quick quickcontrols2 quick3d concurrent dbus network

CONFIG += c++17 release
TARGET = meshvault
TEMPLATE = app

HEADERS += \
    src/meshloader.h \
    src/meshgeometry.h \
    src/library.h \
    src/thumbnailer.h \
    src/searchquery.h \
    src/launcher.h \
    src/cli.h \
    src/fileops.h \
    src/trash.h \
    src/journal.h \
    src/exporter.h \
    src/vault.h \
    src/aitagger.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/meshloader.cpp \
    src/meshgeometry.cpp \
    src/library.cpp \
    src/thumbnailer.cpp \
    src/searchquery.cpp \
    src/launcher.cpp \
    src/cli.cpp \
    src/fileops.cpp \
    src/trash.cpp \
    src/journal.cpp \
    src/exporter.cpp \
    src/vault.cpp \
    src/aitagger.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
