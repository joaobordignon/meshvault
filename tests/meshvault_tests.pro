QT += core gui gui-private qml quick quickcontrols2 quick3d concurrent dbus network testlib
CONFIG += c++17 testcase
TARGET = meshvault_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += $$files(../src/*.h) testregistry.h
SOURCES += $$files(*.cpp) $$files(../src/*.cpp)
SOURCES -= ../src/main.cpp
RESOURCES += ../src/resources.qrc
