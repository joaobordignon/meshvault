#pragma once

// Headless commands so agents can drive meshvault (pattern: Hype's cli.cpp).
// Owned by the library worker (agy).
//   meshvault info <file> [--json]        stats for one mesh
//   meshvault scan [dir...] [--json]      scan dirs (default: configured), update index
//   meshvault list [query] [--json]       print the indexed library
//   meshvault skill install               install the bundled agent skill
//   meshvault open [file] / no args       GUI (returns -1 here)
// Exit 0/1, errors on stderr.

// Returns the process exit code, or -1 when the GUI should start.
// Called before QGuiApplication exists; creates its own QCoreApplication
// with QT_QPA_PLATFORM=offscreen when it handles a command.
int runCli(int argc, char *argv[]);
