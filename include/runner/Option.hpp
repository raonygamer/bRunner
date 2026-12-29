#pragma once

#include <algorithm>
#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace runner
{
    /// One long option in a bootstrap or runtime command line.
    ///
    /// @tparam State Configuration updated by the setter.
    template <class State>
    struct Option
    {
        /// Validates and stores a value, returning a diagnostic on failure.
        using Setter = std::function<std::optional<std::string>(State&, std::string_view)>;

        std::string_view Name;        ///< Option spelling without the leading dashes.
        std::string_view Value;       ///< Placeholder for help, empty for a switch.
        std::string_view Description; ///< Help text.
        Setter Set;                   ///< Applies the validated value.

        /// @param value Text following the equals sign.
        /// @return The requested state or no value for an unknown spelling.
        static std::optional<bool> ReadSwitch(std::string_view value) noexcept
        {
            if (value == "1" || value == "on" || value == "true" || value == "yes")
                return true;
            if (value == "0" || value == "off" || value == "false" || value == "no")
                return false;
            return std::nullopt;
        }

        /// @param field Boolean member of the parsed state.
        /// @return Setter accepting the same boolean spellings on every command line.
        static Setter SwitchOf(bool State::* field)
        {
            return [field](State& state, std::string_view value) -> std::optional<std::string>
            {
                const auto on = ReadSwitch(value);
                if (!on)
                    return std::format("expects on or off, got {}", value);
                state.*field = *on;
                return std::nullopt;
            };
        }

        /// Parses a single --name=value or --switch. Unknown options can be passed to a runtime.
        ///
        /// @param table Available options.
        /// @param argument Original argument including the two dashes.
        /// @param state Destination configuration.
        /// @return True if handled, false for an unknown option, or a diagnostic for invalid input.
        static std::expected<bool, std::string> Apply(std::span<const Option> table, std::string_view argument, State& state)
        {
            if (!argument.starts_with("--"))
                return false;
            const auto body = argument.substr(2);
            const auto equals = body.find('=');
            const auto name = body.substr(0, equals);
            const auto option = std::ranges::find(table, name, &Option::Name);
            if (option == table.end())
                return false;
            if (equals == std::string_view::npos && !option->Value.empty())
                return std::unexpected(std::format("--{} needs a value: --{}={}", name, name, option->Value));
            const std::string_view value = equals == std::string_view::npos ? "on" : body.substr(equals + 1);
            if (auto error = option->Set(state, value))
                return std::unexpected(std::format("--{} {}", name, *error));
            return true;
        }

        /// @param table Available options in display order.
        /// @return Formatted help for this table.
        static std::string Usage(std::span<const Option> table)
        {
            std::string text;
            for (const auto& option : table)
            {
                const auto spelling = option.Value.empty() ? std::format("--{}", option.Name) : std::format("--{}={}", option.Name, option.Value);
                text += std::format("  {}\n      {}\n", spelling, option.Description);
            }
            return text;
        }
    };
}
