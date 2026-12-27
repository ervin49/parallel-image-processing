#pragma once

// Runs the headless benchmark sweep selected by the "--benchmark" argument.
// Returns a process exit code: 0 on success, 1 on output failure, 2 on bad arguments.
int runBenchmarkCli(int argc, char** argv);
