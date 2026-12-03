#pragma once

#include <optional>
#include <string>
#include <unordered_map>

namespace Haki
{

// Launch options of this process: `--name value`, `--name=value`, or a bare `--flag` (value "").
// Lets several game instances started from the same build differ, e.g. `Engine --player 2`.
class CommandLine
{
public:
    static void Set(int argc, const char *const argv[]);
    // The value of --name, or nothing when it was not passed.
    static std::optional<std::string> Get(const std::string &name);
    static void Clear();

private:
    static std::unordered_map<std::string, std::string> &Options();
};

} // namespace Haki
