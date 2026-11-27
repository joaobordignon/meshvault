#pragma once

// Each tests/test_*.cpp registers its QObject test class here, so every
// worker owns its own file and nobody edits a shared list.
//   class MeshLoaderTests : public QObject { Q_OBJECT private slots: ... };
//   REGISTER_TEST(MeshLoaderTests)
//   #include "test_meshloader.moc"

#include <QObject>
#include <functional>
#include <vector>

inline std::vector<std::function<QObject *()>> &testRegistry() {
    static std::vector<std::function<QObject *()>> r;
    return r;
}

#define REGISTER_TEST(Class) \
    static const bool registered_##Class = [] { testRegistry().push_back([] { return new Class; }); return true; }();
