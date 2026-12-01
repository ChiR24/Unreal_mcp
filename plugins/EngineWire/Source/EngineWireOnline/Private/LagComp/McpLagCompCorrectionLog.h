// Copyright (c) 2025 EngineWire Contributors
//
// The movement corrections the engine logs with p.NetShowCorrections, the only place CharacterMovement reports one
// without a subclass: "*** Client: Error for <name> at Time=<t> is <cm> ..." in the client that received it, and
// "*** Server: Error for ..." where the server sent it (see McpLagCompCorrections.cpp).

#pragma once

#include "CoreMinimal.h"
#include "Misc/OutputDevice.h"

namespace McpLagComp
{
class FCorrectionLog final : public FOutputDevice
{
public:
	struct FEntry
	{
		bool bClient = false;
		FString Name;
		// Where the client was at the corrected move: which client logged it, when two have a pawn of that name.
		FVector ClientLoc = FVector::ZeroVector;
		// At: seconds since the run started when it was logged; Stamp: the corrected move's client time stamp.
		double Cm = 0.0, At = 0.0, Stamp = -1.0;
	};
	FCriticalSection Lock;
	TArray<FEntry> Entries;
	double Start = 0.0;

	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type, const FName& Category) override
	{
		static const FName Movement(TEXT("LogNetPlayerMovement"));
		if (Category != Movement)
		{
			return;
		}
		const FString Line(Text);
		const bool bClient = Line.StartsWith(TEXT("*** Client: Error for "));
		if (!bClient && !Line.StartsWith(TEXT("*** Server: Error for ")))
		{
			return;
		}
		constexpr int32 NameAt = 22;
		const int32 TimeAt = Line.Find(TEXT(" at Time="), ESearchCase::CaseSensitive, ESearchDir::FromStart, NameAt);
		const int32 SizeAt = TimeAt < 0 ? INDEX_NONE : Line.Find(TEXT(" is "), ESearchCase::CaseSensitive, ESearchDir::FromStart, TimeAt);
		if (SizeAt < 0)
		{
			return;
		}
		// The log may reach devices on its own thread, so the line itself has to say which client: its ClientLoc.
		FVector ClientLoc = FVector::ZeroVector;
		const int32 LocAt = Line.Find(TEXT("ClientLoc("), ESearchCase::CaseSensitive, ESearchDir::FromStart, SizeAt);
		const int32 LocEnd = LocAt < 0 ? INDEX_NONE : Line.Find(TEXT(")"), ESearchCase::CaseSensitive, ESearchDir::FromStart, LocAt);
		if (LocEnd > LocAt)
		{
			ClientLoc.InitFromString(Line.Mid(LocAt + 10, LocEnd - LocAt - 10));
		}
		FScopeLock Guard(&Lock);
		Entries.Add({bClient, Line.Mid(NameAt, TimeAt - NameAt), ClientLoc, FCString::Atod(*Line.Mid(SizeAt + 4)), FPlatformTime::Seconds() - Start,
			FCString::Atod(*Line.Mid(TimeAt + 9, SizeAt - TimeAt - 9))});
	}
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
};
} // namespace McpLagComp
