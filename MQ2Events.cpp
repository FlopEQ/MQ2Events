// MQ2Events
// ini driven events plugin
//
// commands:
//    /event <load|delete <name>|enable <name>|disable <name>|settrigger <name> <trigger text>|setcommand <name> <command text>|setcooldown <name> <seconds>|list>
//
// variables:
//    EventArg1  these are set acording to last event triggered and correspond to #1# .. #9#
//    EventArg2  these are not cleared so you can have one event use #9# and once set it will stay set until another #9# is encountered.
//    EventArg3
//    EventArg4
//    EventArg5
//    EventArg6
//    EventArg7
//    EventArg8
//    EventArg9
//
// ini file: MQ2Events_CharacterName.ini
// [eventname]
// trigger=trigger text
// command=command to execute when triggered
// cooldown=seconds before this event can trigger again
//
// ini example entries
// [enrage]
// trigger=|${Target.DisplayName}| has become ENRAGED#2#
// command=/attack off
//
// [relaytell]
// trigger=#1# tells you, #2#
// command=/tell relaytargetname ${EventArg1} told me, '${EventArg2.Mid[2,${Math.Calc[${EventArg2.Length}-2]}]}'
//
// [group]
// trigger=#1#To join the group, click on the 'FOLLOW' option, or 'DISBAND' to cancel.#2#
// command=/timed ${Math.Calc[3+${Math.Rand[4]}].Int}s /keypress ctrl+i
//
// [raid]
// trigger=#1#To join the raid click the accept button in the raid window or type /raidaccept.#2#
// command=/timed ${Math.Calc[3+${Math.Rand[4]}].Int}s /raidaccept
//
//

#include <algorithm>
#include <cctype>
#include <map>
#include <queue>

#include <mq/Plugin.h>

PreSetup("MQ2Events");
PLUGIN_VERSION(2.3);

static void LoadMyEvents();
static void LoadMyEvents(std::string_view name);
static void DeleteTrigger(std::string_view name);

constexpr auto MY_MAX_STRING = 25;
constexpr int NUM_EVENT_ARGS = 9;

static char TriggerVar[NUM_EVENT_ARGS][MAX_STRING] = { 0 };

Blech* pEventsEvent = nullptr;
bool InitOnce = true;
bool DEBUGGING = false;
bool EventCommandReady = false;
bool EventsActive = false;
bool ShuttingDown = false;
std::string EventCommandBuffer;
std::queue<std::string> EventCommandQueue;
std::string LastFedLine;
uint64_t LastFedLineTime = 0;
uint64_t NextFeedToken = 1;
uint64_t CurrentFeedToken = 0;
std::string CurrentFedLine;
unsigned int eventID;

struct EventTrigger
{
	std::string name;
	std::string trigger;
	std::string standalonePhrase;
	std::string standalonePrefix;
	bool generatedVariant = false;
	uint64_t lastQueuedToken = 0;

	EventTrigger(std::string&& name, std::string&& trigger, bool generatedVariant = false,
		std::string&& standalonePhrase = {}, std::string&& standalonePrefix = {})
		: name(std::move(name))
		, trigger(std::move(trigger))
		, standalonePhrase(std::move(standalonePhrase))
		, standalonePrefix(std::move(standalonePrefix))
		, generatedVariant(generatedVariant)
	{
	}
};
std::map<int, EventTrigger> s_eventTriggers;
std::map<std::string, uint64_t> s_eventLastQueuedByName;
std::map<std::string, uint64_t> s_eventLastQueuedTimeByName;

static bool TriggerPassesValidation(const EventTrigger& trigger);

static uint64_t GetEventCooldownMs(const std::string& name)
{
	const int cooldownSeconds = GetPrivateProfileInt(name, "cooldown", 0, INIFileName);
	return cooldownSeconds > 0 ? static_cast<uint64_t>(cooldownSeconds) * 1000 : 0;
}

static void ClearCommandQueue()
{
	std::queue<std::string> empty;
	std::swap(EventCommandQueue, empty);
	EventCommandReady = false;
	EventCommandBuffer.clear();
}

static void EventsDebug(PlayerClient*, const char* Cmd)
{
	char zParm[MAX_STRING];
	GetArg(zParm, Cmd, 1);

	if (zParm[0] == 0) {
		DEBUGGING = !DEBUGGING;
	}
	else if (!_strnicmp(zParm, "on", 2)) {
		DEBUGGING = true;
	}
	else if (!_strnicmp(zParm, "off", 2)) {
		DEBUGGING = false;
	}
	else {
		DEBUGGING = !DEBUGGING;
	}

	WriteChatf("\arMQ2Events\ax::\amDEBUGGING is now %s\ax.", DEBUGGING ? "\aoON" : "\agOFF");
}

static unsigned int CALLBACK MQ2DataVariableLookup(char * VarName, char * Value, size_t ValueLen)
{
	if (!Value || ValueLen == 0)
		return 0;

	strncpy_s(Value, ValueLen, VarName ? VarName : "", _TRUNCATE);
	if (!pLocalPC)
		return static_cast<unsigned int>(strlen(Value));
	return static_cast<unsigned int>(strlen(ParseMacroParameter(Value, ValueLen)));
}

static void Update_INIFileName()
{
	if (pLocalPC && gGameState == GAMESTATE_INGAME)
	{
		sprintf_s(INIFileName, "%s\\MQ2Events_%s.ini", gPathConfig, pLocalPC->Name);

		if (_FileExists(INIFileName))
			return;
	}
	
	sprintf_s(INIFileName, "%s\\MQ2Events.ini", gPathConfig);
}

static void EventCommand(PlayerClient*, const char* szLine)
{
	char Arg1[MAX_STRING];
	char Arg2[MAX_STRING];

	GetArg(Arg1, szLine, 1, false);
	GetArg(Arg2, szLine, 2, false);
	const char* Arg3 = GetNextArg(szLine, 2);

	if (ci_equals(Arg1, "on"))
	{
		if (InitOnce)
		{
			LoadMyEvents();
			InitOnce = false;
		}

		WriteChatColor("MQ2Events::Events enabled", USERCOLOR_TELL);
		EventsActive = true;
		return;
	}
	else if (ci_equals(Arg1, "off"))
	{
		WriteChatColor("MQ2Events::Events disabled", USERCOLOR_TELL);
		EventsActive = false;
		ClearCommandQueue();
		return;
	}
	else if (ci_equals(Arg1, "load"))
	{
		WriteChatColor("MQ2Events::Reloading INI", USERCOLOR_TELL);
		LoadMyEvents();
		InitOnce = false;
	}
	else if (ci_equals(Arg1, "add"))
	{
		if (strlen(Arg2) >= MY_MAX_STRING)
		{
			WriteChatf("Event name too long. Must be < %d characters.", MY_MAX_STRING);
			return;
		}

		WriteChatColorf("MQ2Events::Adding [%s]", USERCOLOR_TELL, Arg2);

		WritePrivateProfileString(Arg2, "trigger", "", INIFileName);
		WritePrivateProfileString(Arg2, "command", "", INIFileName);
		WritePrivateProfileString(Arg2, "cooldown", "0", INIFileName);
		DeleteTrigger(Arg2); // Overwrote any existing trigger, so remove until new values exist
	}
	else if (!_strnicmp(Arg1, "delete", 6))
	{
		if (strlen(Arg2) >= MY_MAX_STRING)
		{
			WriteChatf("Event name too long. Must be < %d characters.", MY_MAX_STRING);
			return;
		}

		WriteChatColorf("MQ2Events::Deleting [%s]", USERCOLOR_TELL, Arg2);

		WritePrivateProfileString(Arg2, nullptr, nullptr, INIFileName);
		DeleteTrigger(Arg2);
	}
	else if (ci_equals(Arg1, "enable") || ci_equals(Arg1, "disable"))
	{
		if (strlen(Arg2) >= MY_MAX_STRING)
		{
			WriteChatf("Event name too long. Must be < %d characters.", MY_MAX_STRING);
			return;
		}

		if (!Arg2[0])
		{
			WriteChatColor("MQ2Events::Usage: /event enable|disable <name>", CONCOLOR_YELLOW);
			return;
		}

		const bool enabled = ci_equals(Arg1, "enable");
		WritePrivateProfileString(Arg2, "enabled", enabled ? "1" : "0", INIFileName);
		if (enabled)
			LoadMyEvents(Arg2);
		else
			DeleteTrigger(Arg2);

		WriteChatColorf("MQ2Events::[%s] %s", USERCOLOR_TELL, Arg2, enabled ? "enabled" : "disabled");
	}
	else if (ci_equals(Arg1, "settrigger"))
	{
		if (strlen(Arg2) >= MY_MAX_STRING)
		{
			WriteChatf("Event name too long. Must be < %d characters.", MY_MAX_STRING);
			return;
		}
	
		WriteChatColorf("MQ2Events::Setting [%s] Trigger == %s", USERCOLOR_TELL, Arg2, Arg3);

		WritePrivateProfileString(Arg2, "trigger", Arg3, INIFileName);
		LoadMyEvents(Arg2);
	}
	else if (ci_equals(Arg1, "setcommand"))
	{
		if (strlen(Arg2) >= MY_MAX_STRING)
		{
			WriteChatf("Event name too long. Must be < %d characters.", MY_MAX_STRING);
			return;
		}

		WriteChatColorf("MQ2Events::Setting [%s] Command == %s", USERCOLOR_TELL, Arg2, Arg3);

		WritePrivateProfileString(Arg2, "command", Arg3, INIFileName);
		LoadMyEvents(Arg2);
	}
	else if (ci_equals(Arg1, "setcooldown"))
	{
		if (strlen(Arg2) >= MY_MAX_STRING)
		{
			WriteChatf("Event name too long. Must be < %d characters.", MY_MAX_STRING);
			return;
		}

		if (!Arg2[0] || !Arg3[0])
		{
			WriteChatColor("MQ2Events::Usage: /event setcooldown <name> <seconds>", CONCOLOR_YELLOW);
			return;
		}

		const int cooldownSeconds = std::max(0, GetIntFromString(Arg3, 0));
		WriteChatColorf("MQ2Events::Setting [%s] Cooldown == %d seconds", USERCOLOR_TELL, Arg2, cooldownSeconds);

		WritePrivateProfileInt(Arg2, "cooldown", cooldownSeconds, INIFileName);
	}
	else if (ci_equals(Arg1, "list"))
	{
		int count = 1;

		WriteChatColorf("MQ2Events::INI: %s", USERCOLOR_TELL, INIFileName);
		WriteChatColorf("MQ2Events::Global events are %s", USERCOLOR_TELL, EventsActive ? "ON" : "OFF");
		for (const auto& [_, trigger] : s_eventTriggers)
		{
			if (trigger.generatedVariant)
				continue;
			const int cooldownSeconds = GetPrivateProfileInt(trigger.name, "cooldown", 0, INIFileName);
			if (cooldownSeconds > 0)
				WriteChatColorf("MQ2Events::Trigger %u--%s == %s cooldown=%d", USERCOLOR_TELL, count++, trigger.name.c_str(), trigger.trigger.c_str(), cooldownSeconds);
			else
				WriteChatColorf("MQ2Events::Trigger %u--%s == %s", USERCOLOR_TELL, count++, trigger.name.c_str(), trigger.trigger.c_str());
		}
		if (count == 1)
			WriteChatColor("MQ2Events::No active triggers are loaded.", USERCOLOR_TELL);
	}
	else
	{
		WriteChatColor("MQ2Events::Usage: /event <off|on|load|delete <name>|enable <name>|disable <name>|settrigger <name> <trigger text>|setcommand <name> <command text>|setcooldown <name> <seconds>|list>", CONCOLOR_YELLOW);
		WriteChatColor("MQ2Events::Adds Variables ${EventArg1..9} that correspond with #1#..#9# in trigger text", CONCOLOR_YELLOW);
		WriteChatColor("MQ2Events::Example: event = enrage", CONCOLOR_YELLOW);
		WriteChatColor("MQ2Events::Example: triggertext = |${Target.DisplayName}| has become ENRAGED#2#", CONCOLOR_YELLOW);
		WriteChatColor("MQ2Events::Example: commandtext = /attack off", CONCOLOR_YELLOW);
		WriteChatColor("MQ2Events::Example: cooldown = 10", CONCOLOR_YELLOW);
	}
}

void CALLBACK MyEvent(unsigned int ID, void*, PBLECHVALUE pValues)
{
	if (!EventsActive)
		return;

	if (DEBUGGING)
		WriteChatf("MQ2Events::MyEvent(): ID=%u", ID);

	while (pValues)
	{
		if (DEBUGGING)
			WriteChatf("MQ2Events::MyEvent(): Processing pValues, Name='%s', Value='%s'", pValues->Name.c_str(), pValues->Value.c_str());

		int varNum = GetIntFromString(pValues->Name, 0) - 1;
		if (varNum >= 0 && varNum < NUM_EVENT_ARGS)
		{
			strcpy_s(TriggerVar[varNum], pValues->Value.c_str());
			StripTextLinks(TriggerVar[varNum]);
		}

		pValues = pValues->pNext;
	}

	auto iter = s_eventTriggers.find(ID);
	if (iter != s_eventTriggers.end())
	{
		if (DEBUGGING)
			WriteChatf("MQ2Events::MyEvent(): Found ID %u, setting event ready!", ID);

		if (iter->second.lastQueuedToken == CurrentFeedToken)
		{
			if (DEBUGGING)
				WriteChatf("MQ2Events::MyEvent(): Event [%s] already queued for this chat line.", iter->second.name.c_str());
			return;
		}
		auto queuedByName = s_eventLastQueuedByName.find(iter->second.name);
		if (queuedByName != s_eventLastQueuedByName.end() && queuedByName->second == CurrentFeedToken)
		{
			if (DEBUGGING)
				WriteChatf("MQ2Events::MyEvent(): Event name [%s] already queued for this chat line.", iter->second.name.c_str());
			return;
		}

		if (!TriggerPassesValidation(iter->second))
		{
			if (DEBUGGING)
				WriteChatf("MQ2Events::MyEvent(): Event [%s] matched generated trigger but failed standalone phrase validation.", iter->second.name.c_str());
			return;
		}

		const uint64_t cooldownMs = GetEventCooldownMs(iter->second.name);
		if (cooldownMs > 0)
		{
			const uint64_t now = MQGetTickCount64();
			auto lastQueuedTime = s_eventLastQueuedTimeByName.find(iter->second.name);
			if (lastQueuedTime != s_eventLastQueuedTimeByName.end() && now - lastQueuedTime->second < cooldownMs)
			{
				if (DEBUGGING)
				{
					const uint64_t remainingMs = cooldownMs - (now - lastQueuedTime->second);
					WriteChatf("MQ2Events::MyEvent(): Event [%s] is on cooldown for %llu more ms.", iter->second.name.c_str(), static_cast<unsigned long long>(remainingMs));
				}
				return;
			}
		}

		EventCommandBuffer = GetPrivateProfileString(iter->second.name, "command", "", INIFileName);
		if (!EventCommandBuffer.empty())
		{
			iter->second.lastQueuedToken = CurrentFeedToken;
			s_eventLastQueuedByName[iter->second.name] = CurrentFeedToken;
			s_eventLastQueuedTimeByName[iter->second.name] = MQGetTickCount64();
			EventCommandQueue.push(EventCommandBuffer);
			EventCommandReady = true;
		}
	}
}

static void ClearTriggers()
{
	s_eventTriggers.clear();
	s_eventLastQueuedByName.clear();
	s_eventLastQueuedTimeByName.clear();

	if (pEventsEvent)
	{
		pEventsEvent->Reset();
	}
}

static void DeleteTrigger(std::string_view name)
{
	if (!pEventsEvent)
		return;

	for (auto iter = s_eventTriggers.begin(); iter != s_eventTriggers.end();)
	{
		if (ci_equals(iter->second.name, name))
		{
			pEventsEvent->RemoveEvent(iter->first);
			iter = s_eventTriggers.erase(iter);
		}
		else
		{
			++iter;
		}
	}
}

static std::string LowerCopy(std::string_view text)
{
	std::string result{ text };
	std::transform(result.begin(), result.end(), result.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return result;
}

static std::string EventLineKey(const char* line)
{
	char key[MAX_STRING] = { 0 };
	strncpy_s(key, line ? line : "", _TRUNCATE);
	StripTextLinks(key);

	std::string result;
	result.reserve(strlen(key));
	for (const char* c = key; *c; ++c)
	{
		if (*c == '\a')
		{
			++c;
			if (*c == '-')
				++c;
			continue;
		}
		result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*c))));
	}
	return result;
}

static bool CanUseCaseInsensitiveVariant(const std::string& trigger)
{
	return trigger.find("${") == std::string::npos
		&& trigger.find('|') == std::string::npos;
}

static bool IsTokenChar(char c)
{
	const unsigned char ch = static_cast<unsigned char>(c);
	return std::isalnum(ch) || ch == '_';
}

static bool HasNumberedEventArg(std::string_view trigger)
{
	for (int i = 1; i <= NUM_EVENT_ARGS; ++i)
	{
		const char argToken[] = { '#', static_cast<char>('0' + i), '#', 0 };
		if (trigger.find(argToken) != std::string_view::npos)
			return true;
	}

	return false;
}

static bool HasTokenChar(std::string_view text)
{
	return std::any_of(text.begin(), text.end(), IsTokenChar);
}

static bool FindStandalonePhraseAfterPrefix(std::string_view line, std::string_view prefix, std::string_view phrase)
{
	if (prefix.empty() || phrase.empty())
		return true;

	const std::string lowerLine = LowerCopy(line);
	const std::string lowerPrefix = LowerCopy(prefix);
	const std::string lowerPhrase = LowerCopy(phrase);

	const size_t prefixPos = lowerLine.find(lowerPrefix);
	if (prefixPos == std::string::npos)
		return false;

	size_t pos = prefixPos + lowerPrefix.length();
	while ((pos = lowerLine.find(lowerPhrase, pos)) != std::string::npos)
	{
		const size_t afterPos = pos + lowerPhrase.length();
		const bool leftBoundary = pos == 0 || !IsTokenChar(lowerLine[pos - 1]);
		const bool rightBoundary = afterPos >= lowerLine.length() || !IsTokenChar(lowerLine[afterPos]);

		if (leftBoundary && rightBoundary)
			return true;

		++pos;
	}

	return false;
}

static bool TriggerPassesValidation(const EventTrigger& trigger)
{
	if (trigger.standalonePhrase.empty())
		return true;

	return FindStandalonePhraseAfterPrefix(CurrentFedLine, trigger.standalonePrefix, trigger.standalonePhrase);
}

static bool BuildQuotedChatPhraseVariant(const std::string& trigger, std::string& variant, std::string& phrase, std::string& prefix)
{
	if (!CanUseCaseInsensitiveVariant(trigger) || HasNumberedEventArg(trigger))
		return false;

	constexpr std::string_view oocMarker = "says out of character, '";
	const std::string lowerTrigger = LowerCopy(trigger);
	const size_t markerPos = lowerTrigger.find(oocMarker);
	if (markerPos == std::string::npos)
		return false;

	const size_t phraseStart = markerPos + oocMarker.length();
	if (phraseStart >= trigger.length() || trigger.compare(phraseStart, 3, "#*#") == 0)
		return false;

	const size_t wildcardPos = trigger.find("#*#", phraseStart);
	if (wildcardPos == std::string::npos || wildcardPos + 3 != trigger.length())
		return false;

	if (trigger.find('#', phraseStart) != wildcardPos)
		return false;

	phrase = trigger.substr(phraseStart, wildcardPos - phraseStart);
	if (phrase.empty() || !HasTokenChar(phrase))
		return false;

	prefix = std::string(oocMarker);
	variant = trigger.substr(0, phraseStart);
	variant += "#*#";
	variant += trigger.substr(phraseStart);
	return variant != trigger;
}

static void RegisterTriggerVariant(const std::string& name, const std::string& trigger, bool generatedVariant,
	const std::string& standalonePhrase = {}, const std::string& standalonePrefix = {})
{
	if (!pEventsEvent || name.length() >= MY_MAX_STRING || trigger.empty())
		return;

	unsigned int id = pEventsEvent->AddEvent(trigger.c_str(), MyEvent, nullptr);

	s_eventTriggers.emplace(std::piecewise_construct,
		std::forward_as_tuple(id),
		std::forward_as_tuple(std::string(name), std::string(trigger), generatedVariant,
			std::string(standalonePhrase), std::string(standalonePrefix)));
}

static void RegisterQuotedChatPhraseVariant(const std::string& name, const std::string& trigger)
{
	std::string variant;
	std::string phrase;
	std::string prefix;
	if (BuildQuotedChatPhraseVariant(trigger, variant, phrase, prefix))
		RegisterTriggerVariant(name, variant, true, phrase, prefix);
}

static void AddTrigger(std::string&& name, std::string&& trigger)
{
	if (!pEventsEvent || name.length() >= MY_MAX_STRING || trigger.empty())
		return;

	RegisterTriggerVariant(name, trigger, false);
	RegisterQuotedChatPhraseVariant(name, trigger);

	if (CanUseCaseInsensitiveVariant(trigger))
	{
		std::string lowerTrigger = LowerCopy(trigger);
		if (lowerTrigger != trigger)
		{
			RegisterTriggerVariant(name, lowerTrigger, true);
			RegisterQuotedChatPhraseVariant(name, lowerTrigger);
		}
	}
}

static void LoadMyEvents()
{
	ClearTriggers();

	std::vector<std::string> sectionNames = GetPrivateProfileSections(INIFileName);
	for (auto&& sectionName : sectionNames)
	{
		if (sectionName.length() >= MY_MAX_STRING)
		{
			WriteChatf("Event name \ar%s \axtoo long. Must be < %d characters.", sectionName.c_str(), MY_MAX_STRING);
		}
		else if (!ci_equals(sectionName, "Settings"))
		{
			if (GetPrivateProfileInt(sectionName, "enabled", 1, INIFileName) == 0)
				continue;

			std::string trigger = GetPrivateProfileString(sectionName, "trigger", "", INIFileName);
			if (!trigger.empty())
			{
				AddTrigger(std::move(sectionName), std::move(trigger));
			}
		}
	}
}

static void LoadMyEvents(std::string_view name)
{
	// Load a single event
	DeleteTrigger(name);

	std::string eventName{ name };
	if (GetPrivateProfileInt(eventName, "enabled", 1, INIFileName) == 0)
		return;

	std::string trigger = GetPrivateProfileString(eventName, "trigger", "", INIFileName);

	if (!trigger.empty())
	{
		AddTrigger(std::move(eventName), std::move(trigger));
	}
}

static void FeedEventLine(const char* line, const char* source)
{
	if (ShuttingDown || !EventsActive || !pEventsEvent || !line || !line[0] || gGameState != GAMESTATE_INGAME)
		return;

	char szLine[MAX_STRING] = { 0 };
	strncpy_s(szLine, line, _TRUNCATE);

	const std::string lineKey = EventLineKey(szLine);
	const uint64_t now = MQGetTickCount64();
	if (LastFedLine == lineKey && now - LastFedLineTime < 500)
	{
		if (DEBUGGING)
			WriteChatf("MQ2Events::%s: skipped duplicate '%s'", source, szLine);
		return;
	}

	LastFedLine = lineKey;
	LastFedLineTime = now;
	CurrentFeedToken = NextFeedToken++;

	if (DEBUGGING)
		WriteChatf("MQ2Events::%s: Feed '%s'", source, szLine);

	CurrentFedLine = szLine;
	pEventsEvent->Feed(szLine);

	std::string lowerLine = LowerCopy(szLine);
	if (lowerLine != szLine)
	{
		char lowerBuffer[MAX_STRING] = { 0 };
		strncpy_s(lowerBuffer, lowerLine.c_str(), _TRUNCATE);
		if (DEBUGGING)
			WriteChatf("MQ2Events::%s: Feed lowercase variant '%s'", source, lowerBuffer);
		CurrentFedLine = lowerBuffer;
		pEventsEvent->Feed(lowerBuffer);
	}
}

static bool dataTriggerVar1(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[0];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar2(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[1];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar3(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[2];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar4(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[3];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar5(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[4];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar6(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[5];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar7(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[6];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar8(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[7];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

static bool dataTriggerVar9(const char* szIndex, MQTypeVar& Ret)
{
	Ret.Ptr = TriggerVar[8];
	Ret.Type = mq::datatypes::pStringType;
	return true;
}

PLUGIN_API void InitializePlugin()
{
	ShuttingDown = false;
	EventsActive = false;
	ClearCommandQueue();

	pEventsEvent = new Blech('#', '|', MQ2DataVariableLookup);

	AddCommand("/event", EventCommand);
	AddCommand("/eventdebug", EventsDebug);
	AddMQ2Data("EventArg1", dataTriggerVar1);
	AddMQ2Data("EventArg2", dataTriggerVar2);
	AddMQ2Data("EventArg3", dataTriggerVar3);
	AddMQ2Data("EventArg4", dataTriggerVar4);
	AddMQ2Data("EventArg5", dataTriggerVar5);
	AddMQ2Data("EventArg6", dataTriggerVar6);
	AddMQ2Data("EventArg7", dataTriggerVar7);
	AddMQ2Data("EventArg8", dataTriggerVar8);
	AddMQ2Data("EventArg9", dataTriggerVar9);

	Update_INIFileName();

	if (gGameState == GAMESTATE_INGAME)
	{
		LoadMyEvents();
		InitOnce = false;
	}

	WriteChatColor("MQ2Events::Loaded disabled. Use /event on to enable events.", USERCOLOR_TELL);
}

PLUGIN_API void ShutdownPlugin()
{
	ShuttingDown = true;
	EventsActive = false;
	ClearCommandQueue();

	ClearTriggers();

	RemoveCommand("/event");
	RemoveCommand("/eventdebug");
	RemoveMQ2Data("EventArg1");
	RemoveMQ2Data("EventArg2");
	RemoveMQ2Data("EventArg3");
	RemoveMQ2Data("EventArg4");
	RemoveMQ2Data("EventArg5");
	RemoveMQ2Data("EventArg6");
	RemoveMQ2Data("EventArg7");
	RemoveMQ2Data("EventArg8");
	RemoveMQ2Data("EventArg9");

	delete pEventsEvent;
	pEventsEvent = nullptr;
}

// This is called every time MQ pulses
PLUGIN_API void OnPulse()
{
	if (!ShuttingDown && EventCommandReady && gGameState == GAMESTATE_INGAME && EventsActive)
	{
		while (!EventCommandQueue.empty())
		{
			std::string command = std::move(EventCommandQueue.front());
			EventCommandQueue.pop();
			EzCommand(command.c_str());
		}
		EventCommandReady = false;
		EventCommandBuffer.clear();
	}
}

PLUGIN_API void SetGameState(DWORD GameState)
{
	Update_INIFileName();

	if (ShuttingDown)
		return;

	if (GameState == GAMESTATE_INGAME && InitOnce)
	{
		LoadMyEvents();
		InitOnce = false;
	}

	if (GameState == GAMESTATE_CHARSELECT)
	{
		ClearTriggers();
		ClearCommandQueue();
		InitOnce = true;
	}
}

PLUGIN_API DWORD OnIncomingChat(const char* Line, DWORD Color)
{
	FeedEventLine(Line, "OnIncomingChat");
	return 0;
}

PLUGIN_API void OnWriteChatColor(const char* Line, int Color, int Filter)
{
	FeedEventLine(Line, "OnWriteChatColor");
}
