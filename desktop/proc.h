// Running another program and reading what it prints: curl for the web, and the system's way
// of showing a notification. No console window flashes up on Windows.
#pragma once
#include <string>
#include <vector>

namespace proc {
bool available();  // false in the browser build
// Runs args[0] with the rest as its arguments (no shell); what it printed goes in out.
// Returns its exit code, or -1 if it couldn't start.
int run(const std::vector<std::string> &args, std::string &out);
std::string tempPath(const char *suffix);  // a new file name in the temp folder
}  // namespace proc
