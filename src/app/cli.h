#pragma once

namespace aim {

// Runs a command-line command. Returns the process exit code, or -1 when argv holds
// no command and the GUI should start instead.
int runCli(int argc, char** argv);

} // namespace aim
