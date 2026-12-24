#pragma once

// Reads the INI file. No game types in here, so it can be tested without Fallout 4.

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <istream>
#include <string>
#include <string_view>
#include <vector>

namespace SilentRadioFix
{
	struct Settings
	{
		bool                     fix{ true };
		std::size_t              maxAttempts{ 3 };
		std::vector<std::string> ignore;
		std::vector<std::string> alwaysOn{ "RadioInstituteQuest", "RadioDiamondCity", "DLC04RadioQuest", "AtomicRadioQuest" };
		std::vector<std::string> problems;  // lines that were not understood, for the log
	};

	[[nodiscard]] inline std::string_view Trim(std::string_view a_text) noexcept
	{
		constexpr std::string_view blank = " \t\r\n";
		const auto                 first = a_text.find_first_not_of(blank);
		if (first == std::string_view::npos)
			return {};
		return a_text.substr(first, a_text.find_last_not_of(blank) - first + 1);
	}

	[[nodiscard]] inline bool SameText(std::string_view a_left, std::string_view a_right) noexcept
	{
		return std::ranges::equal(a_left, a_right, [](unsigned char a_l, unsigned char a_r) { return std::tolower(a_l) == std::tolower(a_r); });
	}

	[[nodiscard]] inline std::vector<std::string> SplitNames(std::string_view a_value)
	{
		std::vector<std::string> names;
		for (std::size_t from = 0; from <= a_value.size();) {
			const auto comma = std::min(a_value.find(',', from), a_value.size());
			if (const auto name = Trim(a_value.substr(from, comma - from)); !name.empty())
				names.emplace_back(name);
			from = comma + 1;
		}
		return names;
	}

	[[nodiscard]] inline Settings ReadSettings(std::istream& a_file)
	{
		Settings    result;
		std::string raw;
		for (bool first = true; std::getline(a_file, raw); first = false) {
			std::string_view line = raw;
			if (first && line.starts_with("\xEF\xBB\xBF"))
				line.remove_prefix(3);
			line = Trim(line.substr(0, line.find(';')));
			if (line.empty() || line.front() == '[')
				continue;

			const auto equals = line.find('=');
			const auto key = Trim(line.substr(0, equals));
			const auto value = equals == std::string_view::npos ? std::string_view{} : Trim(line.substr(equals + 1));

			if (SameText(key, "Mode")) {
				// Someone who edits this line is probably turning repairs off, so a typo does that too.
				result.fix = SameText(value, "fix");
				if (!result.fix && !SameText(value, "log"))
					result.problems.emplace_back(line);
			} else if (SameText(key, "MaxAttempts")) {
				std::size_t number = 0;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
				if (error == std::errc{} && end == value.data() + value.size() && number <= 10)
					result.maxAttempts = number;
				else
					result.problems.emplace_back(line);
			} else if (SameText(key, "Ignore")) {
				result.ignore = SplitNames(value);
			} else if (SameText(key, "AlwaysOn")) {
				result.alwaysOn = SplitNames(value);
			} else {
				result.problems.emplace_back(line);
			}
		}
		return result;
	}

	[[nodiscard]] inline bool Lists(const std::vector<std::string>& a_names, std::string_view a_questName) noexcept
	{
		return std::ranges::any_of(a_names, [&](const auto& a_name) { return SameText(a_name, a_questName); });
	}

	[[nodiscard]] inline bool MayRepair(const Settings& a_settings, std::string_view a_questName) noexcept
	{
		return a_settings.fix && !Lists(a_settings.ignore, a_questName);
	}
}
