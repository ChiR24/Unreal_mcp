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
}
