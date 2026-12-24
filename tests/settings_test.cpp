#include "../src/Settings.h"
#include "check.h"

#include <fstream>
#include <sstream>

using namespace SilentRadioFix;

static Settings Read(const char* a_text)
{
	std::istringstream file(a_text);
	return ReadSettings(file);
}

int main(int a_count, char** a_args)
{
	{  // no file or an empty one: every station is repaired
		const auto s = Read("");
		CHECK(s.fix); CHECK(s.maxAttempts == 3); CHECK(s.ignore.empty()); CHECK(s.alwaysOn.size() == 4); CHECK(s.problems.empty());
		CHECK(MayRepair(s, "RadioInstituteQuest")); CHECK(MayRepair(s, "SomeModdedStation"));
	}
	{  // log mode repairs nothing
		const auto s = Read("Mode=log\n");
		CHECK(!s.fix); CHECK(s.problems.empty()); CHECK(!MayRepair(s, "RadioInstituteQuest"));
	}
	{  // lists, comments, spacing and upper or lower case
		const auto s = Read("\xEF\xBB\xBF[General]\r\nmode = FIX ; comment\r\nMaxAttempts=2\r\n[Stations]\r\nIgnore= BadStation , otherstation,\r\nAlwaysOn=MyRadio\r\n");
		CHECK(s.fix); CHECK(s.maxAttempts == 2); CHECK(s.ignore.size() == 2); CHECK(s.problems.empty());
		CHECK(!MayRepair(s, "badstation")); CHECK(!MayRepair(s, "OtherStation")); CHECK(MayRepair(s, "RadioInstituteQuest"));
		CHECK(Lists(s.alwaysOn, "myradio")); CHECK(!Lists(s.alwaysOn, "RadioInstituteQuest")); CHECK(!Lists(s.alwaysOn, ""));
	}
	{  // an INI left over from 0.2 no longer limits repairs to two stations
		const auto s = Read("Mode=fix\nOnly=RadioInstituteQuest,AtomicRadioQuest\n");
		CHECK(MayRepair(s, "RadioDiamondCity")); CHECK(s.problems.size() == 1);
	}
	{  // an empty list is empty
		CHECK(Read("AlwaysOn=\n").alwaysOn.empty());
	}
	{  // an unclear mode turns repairs off, other unclear values keep the default, and all are reported
		const auto s = Read("Mode=fixx\nMaxAttempts=lots\nMaxAttempts=-1\nMaxAttempts=99\nBanana\n");
		CHECK(!s.fix); CHECK(s.maxAttempts == 3); CHECK(s.problems.size() == 5);
	}
	{  // the INI that ships with the mod matches the built-in defaults and has no mistakes
		CHECK(a_count == 2);
		std::ifstream file(a_count == 2 ? a_args[1] : "");
		CHECK(file.good());
		const auto s = ReadSettings(file);
		CHECK(s.fix); CHECK(s.maxAttempts == 3); CHECK(s.problems.empty());
		CHECK(s.alwaysOn == Settings{}.alwaysOn); CHECK(s.ignore.empty());
	}
	return Report("settings");
}
