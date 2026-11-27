#include <QGuiApplication>
#include <QtTest>

#include "testregistry.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    int failures = 0;
    for (const auto &make : testRegistry()) {
        QObject *test = make();
        failures += QTest::qExec(test, argc, argv);
        delete test;
    }
    return failures ? 1 : 0;
}
