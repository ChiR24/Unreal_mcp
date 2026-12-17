#include "Domains/ConsoleCommand/McpConsolePrivate.h"

#include "Domains/ConsoleCommand/McpConsolePolicy.generated.h"
#include "Misc/CString.h"
#include "Misc/Parse.h"

namespace ConsoleCommandSecurity
{
bool ForwardedCommand(const FString& Command, FString& OutForwarded)
{
	// The engine finds an exec function by its whole first word (UObject::CallFunctionByNameWithArguments).
	const TCHAR* Rest = *Command;
	FString Name;
	if (!FParse::Token(Rest, Name, true))
	{
		return false;
	}
	for (const McpGeneratedConsoleCommandPolicy::FForwarder& Each : McpGeneratedConsoleCommandPolicy::FORWARDERS)
	{
		if (!Name.Equals(Each.Name, ESearchCase::IgnoreCase))
		{
			continue;
		}
		FString Word;
		for (int32 Index = 0; Index < Each.Args; ++Index)
		{
			FParse::Token(Rest, Word, true);
		}
		// Its last text parameter takes the rest of the line as it stands, or the one word (quotes taken off) that is
		// all there is: what the engine hands on.
		const TCHAR* Remaining = Rest;
		FParse::Token(Rest, Word, true);
		OutForwarded = FCString::Strcmp(Rest, TEXT("")) == 0 ? Word : FString(Remaining).TrimStart();
		return true;
	}
	return false;
}

bool IsBlockedCommand(const FString& Command)
{
	// ServerExec py ... runs py: a command another one hands on is held to the same rules, and a command that nests more
	// forwarders than MAX_FORWARDS is refused, so the check (which also runs before a request is queued) stays bounded.
	FString Each = Command;
	for (int32 Forwards = 0;; ++Forwards)
	{
		if (IsBlockedAlone(Each))
		{
			return true;
		}
		FString Next;
		if (!ForwardedCommand(Each, Next))
		{
			return false;
		}
		if (Forwards == McpGeneratedConsoleCommandPolicy::MAX_FORWARDS)
		{
			return true;
		}
		Each = MoveTemp(Next);
	}
}
}
