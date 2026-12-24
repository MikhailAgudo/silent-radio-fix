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
	{  // no file or an empty one: log only
		const auto s = Read("");
		CHECK(!s.fix); CHECK(s.maxAttempts == 3); CHECK(s.only.size() == 2); CHECK(s.problems.empty());
		CHECK(!MayRepair(s, "RadioInstituteQuest"));
	}
	{  // fix mode repairs the listed stations and no others
		const auto s = Read("\xEF\xBB\xBF[General]\r\nmode = FIX ; comment\r\nMaxAttempts=2\r\n[Stations]\r\nOnly= RadioInstituteQuest , atomicradioquest,\r\n");
		CHECK(s.fix); CHECK(s.maxAttempts == 2); CHECK(s.only.size() == 2); CHECK(s.problems.empty());
		CHECK(MayRepair(s, "RadioInstituteQuest")); CHECK(MayRepair(s, "AtomicRadioQuest"));
		CHECK(!MayRepair(s, "RadioDiamondCity")); CHECK(!MayRepair(s, ""));
	}
	{  // an empty list repairs nothing
		const auto s = Read("Mode=fix\nOnly=\n");
		CHECK(s.only.empty()); CHECK(!MayRepair(s, "RadioInstituteQuest")); CHECK(!MayRepair(s, ""));
	}
	{  // anything unclear stays on the safe default and is reported
		const auto s = Read("Mode=fixx\nMaxAttempts=lots\nMaxAttempts=-1\nMaxAttempts=99\nBanana\n");
		CHECK(!s.fix); CHECK(s.maxAttempts == 3); CHECK(s.problems.size() == 5);
	}
	{  // the INI that ships with the mod is log only and has no mistakes
		CHECK(a_count == 2);
		std::ifstream file(a_count == 2 ? a_args[1] : "");
		CHECK(file.good());
		const auto s = ReadSettings(file);
		CHECK(!s.fix); CHECK(s.maxAttempts == 3); CHECK(s.problems.empty());
		CHECK(s.only == Settings{}.only);
	}
	return Report("settings");
}
