// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_dmx_library: a DMX library's fixture patches against the 512 channels of each universe and
// against the library's own ports, which decide which universes it sends and receives at all.

#include "Dmx/McpDmx.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

#if MCP_HAS_DMX
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "Library/DMXLibrary.h"
#endif

namespace McpDmx
{
#if MCP_HAS_DMX
TArray<McpDmxPatch::FPatch> ReadPatches(const UDMXLibrary& Library)
{
	TArray<McpDmxPatch::FPatch> Out;
	for (const UDMXEntityFixturePatch* Patch : Library.GetEntitiesTypeCast<UDMXEntityFixturePatch>())
	{
		const bool bUsable = Patch->GetFixtureType() && Patch->GetActiveMode() && Patch->GetChannelSpan() > 0;
		Out.Add({Patch->GetDisplayName(), Patch->GetUniverseID(), bUsable ? Patch->GetStartingChannel() : 0, bUsable ? Patch->GetChannelSpan() : 0, !bUsable});
	}
	return Out;
}

TSharedPtr<FJsonObject> Verify(const UDMXLibrary& Library)
{
	using McpFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	const TArray<UDMXEntityFixturePatch*> Entities = Library.GetEntitiesTypeCast<UDMXEntityFixturePatch>();
	const TArray<McpDmxPatch::FPatch> Patches = ReadPatches(Library);
	TArray<FString> NoType, BadMode, Overlap, PastEnd, Unreachable, Unused, PastSpan;
	TSet<const UDMXEntityFixtureType*> Used;
	const TSet<int32> PortUniverses = Library.GetAllLocalUniversesIDsInPorts();
	for (int32 Index = 0; Index < Entities.Num(); ++Index)
	{
		const UDMXEntityFixturePatch& Patch = *Entities[Index];
		Used.Add(Patch.GetFixtureType());
		if (!Patch.GetFixtureType())
		{
			NoType.Add(Patch.GetDisplayName());
		}
		else if (Patches[Index].bUnusable)
		{
			BadMode.Add(FString::Printf(TEXT("%s (mode %d of %d)"), *Patch.GetDisplayName(), Patch.GetActiveModeIndex(), Patch.GetFixtureType()->Modes.Num()));
		}
		else if (!PortUniverses.IsEmpty() && !PortUniverses.Contains(Patch.GetUniverseID()))
		{
			Unreachable.Add(FString::Printf(TEXT("%s (universe %d)"), *Patch.GetDisplayName(), Patch.GetUniverseID()));
		}
	}
	for (const McpDmxPatch::FClash& Clash : McpDmxPatch::Check(Patches))
	{
		if (Clash.B == INDEX_NONE)
		{
			PastEnd.Add(FString::Printf(TEXT("%s (universe %d, %d channels past 512)"), *Patches[Clash.A].Name, Clash.Universe, Clash.Channels));
		}
		else
		{
			Overlap.Add(FString::Printf(TEXT("%s and %s (universe %d, channels %d-%d)"), *Patches[Clash.A].Name, *Patches[Clash.B].Name, Clash.Universe,
				Clash.FirstChannel, Clash.FirstChannel + Clash.Channels - 1));
		}
	}
	const TArray<UDMXEntityFixtureType*> Types = Library.GetEntitiesTypeCast<UDMXEntityFixtureType>();
	for (const UDMXEntityFixtureType* Type : Types)
	{
		if (!Used.Contains(Type))
		{
			Unused.Add(Type->GetDisplayName());
		}
		for (const FDMXFixtureMode& Mode : Type->Modes)
		{
			for (const FDMXFixtureFunction& Function : Mode.Functions)
			{
				if (!Mode.bAutoChannelSpan && Function.GetLastChannel() > Mode.ChannelSpan)
				{
					PastSpan.Add(FString::Printf(TEXT("%s / %s / %s"), *Type->GetDisplayName(), *Mode.ModeName, *Function.FunctionName));
				}
			}
		}
	}
	// One row per universe: how full it is and the largest run of free channels left.
	TMap<int32, TArray<FIntPoint>> ByUniverse;
	for (const McpDmxPatch::FPatch& Patch : Patches)
	{
		if (Patch.Address > 0)
		{
			ByUniverse.FindOrAdd(Patch.Universe).Add(FIntPoint(Patch.Address, FMath::Min(Patch.Address + Patch.Footprint, McpDmxPatch::UniverseChannels + 1)));
		}
	}
	ByUniverse.KeySort(TLess<int32>());
	for (TPair<int32, TArray<FIntPoint>>& Pair : ByUniverse)
	{
		Pair.Value.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X < B.X; });
		int32 Next = 1, Filled = 0, Gap = 0;
		for (const FIntPoint& Range : Pair.Value)
		{
			Gap = FMath::Max(Gap, Range.X - Next);
			Filled += FMath::Max(0, Range.Y - FMath::Max(Range.X, Next));
			Next = FMath::Max(Next, Range.Y);
		}
		Gap = FMath::Max(Gap, McpDmxPatch::UniverseChannels + 1 - Next);
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("universe"), Pair.Key);
		Row->SetNumberField(TEXT("patches"), Pair.Value.Num());
		Row->SetNumberField(TEXT("channelsUsed"), Filled);
		Row->SetNumberField(TEXT("largestGap"), Gap);
		Row->SetBoolField(TEXT("inPorts"), PortUniverses.IsEmpty() || PortUniverses.Contains(Pair.Key));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Finding(Problems, TEXT("no_fixture_type"), NoType.Num(), TEXT("Patches with no fixture type: they have no channels and drive nothing."), NoType);
	Finding(Problems, TEXT("bad_mode"), BadMode.Num(), TEXT("Patches whose active mode is missing or has no channels."), BadMode);
	Finding(Problems, TEXT("overlap"), Overlap.Num(), TEXT("Patches sharing channels in one universe: one console value drives both fixtures."), Overlap);
	Finding(Problems, TEXT("past_end"), PastEnd.Num(), TEXT("Patches running past channel 512: their last functions are never sent."), PastEnd);
	Finding(Problems, TEXT("unreachable"), Unreachable.Num(), TEXT("Patches in a universe none of the library's ports send or receive."), Unreachable);
	Finding(Notes, TEXT("no_ports"), Entities.Num() > 0 && PortUniverses.IsEmpty() ? 1 : 0,
		TEXT("The library uses no DMX port, so nothing it patches is sent or received until ports are added (Project Settings, DMX)."));
	Finding(Notes, TEXT("unused_fixture_type"), Unused.Num(), TEXT("Fixture types no patch uses."), Unused);
	Finding(Notes, TEXT("functions_past_span"), PastSpan.Num(), TEXT("Functions past their mode's fixed channel span: they are ignored."), PastSpan);

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("library"), Library.GetPathName());
	Out->SetNumberField(TEXT("fixtureTypes"), Types.Num());
	Out->SetNumberField(TEXT("patches"), Entities.Num());
	Out->SetNumberField(TEXT("universes"), Rows.Num());
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}

bool HandleVerifyDmxLibrary(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("libraryPath"));
	const UDMXLibrary* Library = Cast<UDMXLibrary>(McpHandlerUtils::ResolveObjectFromPath(Path));
	if (!Library)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No DMX library at '%s'."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(*Library);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d patches in %d universes; %s."), *Library->GetName(),
		static_cast<int32>(Result->GetNumberField(TEXT("patches"))), static_cast<int32>(Result->GetNumberField(TEXT("universes"))), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
#else
bool HandleVerifyDmxLibrary(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's DMX plugin lacks the API EngineWire's DMX bridge is written against (fixture patches created in a library), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif
} // namespace McpDmx
