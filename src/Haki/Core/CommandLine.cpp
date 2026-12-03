#include "Haki/Core/CommandLine.h"

namespace Haki
{

std::unordered_map<std::string, std::string> &CommandLine::Options()
{
    static std::unordered_map<std::string, std::string> options;
    return options;
}

void CommandLine::Set(int argc, const char *const argv[])
{
    auto &options = Options();
    options.clear();
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i] ? argv[i] : "";
        if (argument.size() <= 2 || argument.compare(0, 2, "--") != 0)
            continue; // not an option
        const std::string body = argument.substr(2);
        const auto equals = body.find('=');
        if (equals != std::string::npos)
        {
            options[body.substr(0, equals)] = body.substr(equals + 1);
            continue;
        }
        // `--name value`, unless the next argument is another option.
        const bool hasValue = i + 1 < argc && argv[i + 1] && std::string(argv[i + 1]).compare(0, 2, "--") != 0;
        options[body] = hasValue ? argv[++i] : "";
    }
}

std::optional<std::string> CommandLine::Get(const std::string &name)
{
    const auto &options = Options();
    const auto found = options.find(name);
    if (found == options.end())
        return std::nullopt;
    return found->second;
}

void CommandLine::Clear()
{
    Options().clear();
}

} // namespace Haki
