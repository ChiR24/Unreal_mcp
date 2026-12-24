// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence patch_dmx_fixtures: fixtures are added to a DMX library (made when missing) and given addresses by
// McpDmxPatch's first fit around the patches already there, in the order asked for (solved before anything changes); with repatch, the patches that
// overlap another or run past 512 are taken up and placed again the same way, the sound ones never moved. Then
// verify_dmx_library's checks answer.

#include "Dmx/McpDmx.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_DMX
#include "AssetRegistry/AssetRegistryModule.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "Library/DMXLibrary.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#endif

namespace McpDmx
{
#if MCP_HAS_DMX
namespace
{
struct FRequest
{
	UDMXEntityFixtureType* Type = nullptr;  // null: a generic type of Channels functions, made when the patch is
	int32 Channels = 0;
	int32 Mode = 0;
	FString Name;
};

UDMXEntityFixtureType* FindType(const UDMXLibrary* Library, const FString& Name)
{
	for (UDMXEntityFixtureType* Type : Library ? Library->GetEntitiesTypeCast<UDMXEntityFixtureType>() : TArray<UDMXEntityFixtureType*>())
	{
		if (Type->GetDisplayName().Equals(Name, ESearchCase::IgnoreCase))
		{
			return Type;
		}
	}
	return nullptr;
}

FString GenericName(int32 Channels) { return FString::Printf(TEXT("Generic %dch"), Channels); }

// Some engines make an entity's name unique by mangling it ("Spot 7" became "Spot7_000"): the requested name is put
// back when no other entity of the library holds it, so lookups and reports use the name that was asked for.
void KeepName(UDMXLibrary& Library, UDMXEntity& Entity, const FString& Wanted)
{
	if (Entity.GetDisplayName() == Wanted)
	{
		return;
	}
	for (const UDMXEntity* Other : Library.GetEntities())
	{
		if (Other && Other != &Entity && Other->GetClass() == Entity.GetClass() && Other->GetDisplayName().Equals(Wanted, ESearchCase::IgnoreCase))
		{
			return;
		}
	}
	Entity.SetName(Wanted);
}

// A generic fixture type: one mode of Channels 8-bit functions, made once per library and then reused.
UDMXEntityFixtureType* GenericType(UDMXLibrary& Library, int32 Channels)
{
	if (UDMXEntityFixtureType* Found = FindType(&Library, GenericName(Channels)))
	{
		return Found;
	}
	FDMXEntityFixtureTypeConstructionParams Params;
	Params.ParentDMXLibrary = &Library;
	UDMXEntityFixtureType* Type = UDMXEntityFixtureType::CreateFixtureTypeInLibrary(Params, GenericName(Channels));
	KeepName(Library, *Type, GenericName(Channels));
	const int32 Mode = MCP_DMX_ADD_MODE(Type, FString::Printf(TEXT("%d channel"), Channels));
	for (int32 Each = 0; Each < Channels; ++Each)
	{
		Type->AddFunction(Mode);
	}
	Type->UpdateChannelSpan(Mode);
	return Type;
}

// The most fixtures one call places, over all its entries: 128 universes of single-channel fixtures.
constexpr int32 McpDmxMaxFixtures = 65536;

// One fixtures entry: a type in the library (fixtureType, mode) or a generic one (channels), count of them.
bool ReadRequests(const UDMXLibrary* Library, const TSharedPtr<FJsonObject>& Spec, TArray<FRequest>& Out, FString& OutError)
{
	const FString Named = GetJsonStringField(Spec, TEXT("fixtureType"));
	const int32 Channels = static_cast<int32>(GetJsonNumberField(Spec, TEXT("channels"), 0.0));
	const int32 Count = static_cast<int32>(GetJsonNumberField(Spec, TEXT("count"), 1.0));
	FRequest Request{Named.IsEmpty() ? FindType(Library, GenericName(Channels)) : FindType(Library, Named), Channels,
		static_cast<int32>(GetJsonNumberField(Spec, TEXT("mode"), 0.0))};
	if (!Named.IsEmpty() && !Request.Type)
	{
		OutError = FString::Printf(TEXT("The library has no fixture type '%s'."), *Named);
	}
	else if (Named.IsEmpty() && (Channels < 1 || Channels > McpDmxPatch::UniverseChannels))
	{
		OutError = FString::Printf(TEXT("A fixture needs fixtureType (a type in the library) or channels (1 to 512), not %d."), Channels);
	}
	else if (!Request.Type && Request.Mode != 0)
	{
		// The generic type made for these channels has one mode, so only mode 0 places what was asked.
		OutError = FString::Printf(TEXT("A generic %d-channel fixture has one mode (0), not mode %d."), Channels, Request.Mode);
	}
	else if (Request.Type && !Request.Type->Modes.IsValidIndex(Request.Mode))
	{
		OutError = FString::Printf(TEXT("'%s' has no mode %d (it has %d)."), *Named, Request.Mode, Request.Type->Modes.Num());
	}
	else if (Count < 1 || Count > 4096)
	{
		OutError = FString::Printf(TEXT("count %d: a fixtures entry places 1 to 4096 fixtures."), Count);
	}
	if (!OutError.IsEmpty())
	{
		return false;
	}
	Request.Channels = Request.Type ? Request.Type->Modes[Request.Mode].ChannelSpan : Channels;
	const FString Base = GetJsonStringField(Spec, TEXT("name"), Named.IsEmpty() ? GenericName(Channels) : Named);
	for (int32 Each = 0; Each < Count; ++Each)
	{
		Request.Name = Count > 1 ? FString::Printf(TEXT("%s %d"), *Base, Each + 1) : Base;
		Out.Add(Request);
	}
	return true;
}

// A patch as placed, with the object path that names it (the patch entity's object name is the engine's, not its label).
TSharedPtr<FJsonObject> PlacedRow(const McpDmxPatch::FPatch& Patch, const UDMXEntityFixturePatch& Entity)
{
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("name"), Patch.Name);
	Row->SetStringField(TEXT("objectPath"), Entity.GetPathName());
	Row->SetNumberField(TEXT("universe"), Patch.Universe);
	Row->SetNumberField(TEXT("address"), Patch.Address);
	Row->SetNumberField(TEXT("channels"), Patch.Footprint);
	return Row;
}
} // namespace

bool HandlePatchDmxFixtures(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("libraryPath"));
	if (!FPackageName::IsValidLongPackageName(Path))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("libraryPath '%s' is not a content path like /Game/DMX/DL_Stage."), *Path), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	// Everything is solved before anything is made, so a request that cannot fit changes nothing.
	const bool bExists = FPackageName::DoesPackageExist(Path) || FindPackage(nullptr, *Path);
	UDMXLibrary* Library = bExists ? Cast<UDMXLibrary>(McpHandlerUtils::ResolveObjectFromPath(Path)) : nullptr;
	if (bExists && !Library)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is an asset but not a DMX library."), *Path), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const TArray<UDMXEntityFixturePatch*> Existing = Library ? Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>() : TArray<UDMXEntityFixturePatch*>();
	TArray<McpDmxPatch::FPatch> Patches = Library ? ReadPatches(*Library) : TArray<McpDmxPatch::FPatch>();
	TArray<bool> Moved;
	Moved.Init(false, Patches.Num());
	if (GetJsonBoolField(Payload, TEXT("repatch"), false))
	{
		// In address order: of two that clash, the later moves and the earlier keeps its place; a clash with a patch
		// already moving is gone once it moves, so as few patches move as the order allows.
		for (const McpDmxPatch::FClash& Clash : McpDmxPatch::Check(Patches))
		{
			if (Clash.B == INDEX_NONE || !(Moved[Clash.A] || Moved[Clash.B]))
			{
				Moved[Clash.B == INDEX_NONE ? Clash.A : Clash.B] = true;
			}
		}
		for (int32 Index = 0; Index < Patches.Num(); ++Index)
		{
			Patches[Index].Address = Moved[Index] ? 0 : Patches[Index].Address;
		}
	}
	TArray<FRequest> Requests;
	const TArray<TSharedPtr<FJsonValue>>* Specs = nullptr;
	Payload->TryGetArrayField(TEXT("fixtures"), Specs);
	for (const TSharedPtr<FJsonValue>& Value : Specs ? *Specs : TArray<TSharedPtr<FJsonValue>>())
	{
		FString Error;
		if (!Value->AsObject() || !ReadRequests(Library, Value->AsObject(), Requests, Error) || Requests.Num() > McpDmxMaxFixtures)
		{
			// The entries together place at most McpDmxMaxFixtures (each entry's count was capped, their number was not).
			Bridge.SendAutomationError(Socket, RequestId, !Error.IsEmpty() ? Error : Value->AsObject() ? FString::Printf(TEXT("The fixtures entries place more than %d fixtures in all."), McpDmxMaxFixtures)
				: FString(TEXT("Each fixtures entry is an object.")), TEXT("INVALID_ARGUMENT"));
			return true;
		}
	}
	for (const FRequest& Request : Requests)
	{
		Patches.Add({Request.Name, 1, 0, Request.Channels});
	}
	int32 PortTop = 0;
	for (const int32 Universe : Library ? Library->GetAllLocalUniversesIDsInPorts() : TSet<int32>())
	{
		PortTop = FMath::Max(PortTop, Universe);
	}
	const int32 First = FMath::Max(1, static_cast<int32>(GetJsonNumberField(Payload, TEXT("firstUniverse"), 1.0)));
	const int32 Last = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxUniverse"), PortTop >= First ? PortTop : First + 63));
	FString Error;
	if (!McpDmxPatch::Assign(Patches, First, FMath::Max(First, Last), Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NO_ROOM"));
		return true;
	}

	const bool bMade = !Library;
	// A step for a library that is there. A new one, saved below, is no part of any: undo would leave it dead over its file.
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "PatchDmxFixtures", "Patch DMX Fixtures"), !bMade);
	if (bMade)
	{
		FString NewError, NewCode;
		Library = McpNewObjectInNewPackage<UDMXLibrary>(Path, FName(*FPackageName::GetShortName(Path)), NewError, NewCode);
		if (!Library)
		{
			Bridge.SendAutomationError(Socket, RequestId, NewError, *NewCode);
			return true;
		}
		FAssetRegistryModule::AssetCreated(Library);
	}
	Library->Modify();
	TArray<TSharedPtr<FJsonValue>> PlacedRows, MovedRows;
	for (int32 Index = 0; Index < Existing.Num(); ++Index)
	{
		if (Moved[Index])
		{
			Existing[Index]->Modify();
			Existing[Index]->SetUniverseID(Patches[Index].Universe);
			Existing[Index]->SetStartingChannel(Patches[Index].Address);
			MovedRows.Add(MakeShared<FJsonValueObject>(PlacedRow(Patches[Index], *Existing[Index])));
		}
	}
	for (int32 Index = 0; Index < Requests.Num(); ++Index)
	{
		McpDmxPatch::FPatch& Placed = Patches[Existing.Num() + Index];
		FDMXEntityFixturePatchConstructionParams Params;
		Params.FixtureTypeRef = FDMXEntityFixtureTypeRef(Requests[Index].Type ? Requests[Index].Type : GenericType(*Library, Requests[Index].Channels));
		Params.ActiveMode = Requests[Index].Mode;
		Params.UniverseID = Placed.Universe;
		Params.StartingAddress = Placed.Address;
		UDMXEntityFixturePatch* Patch = UDMXEntityFixturePatch::CreateFixturePatchInLibrary(Params, Requests[Index].Name);
		KeepName(*Library, *Patch, Requests[Index].Name);
		Placed.Name = Patch->GetDisplayName();
		PlacedRows.Add(MakeShared<FJsonValueObject>(PlacedRow(Placed, *Patch)));
	}
	Library->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Library);

	const TSharedPtr<FJsonObject> Result = Verify(*Library);
	Result->SetStringField(TEXT("libraryPath"), Library->GetPathName());
	Result->SetBoolField(TEXT("created"), bMade);
	Result->SetArrayField(TEXT("placed"), PlacedRows);
	Result->SetArrayField(TEXT("moved"), MovedRows);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Patched %d fixtures and moved %d in %s; %s."), PlacedRows.Num(), MovedRows.Num(),
		*Library->GetName(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
#else
bool HandlePatchDmxFixtures(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's DMX plugin lacks the API EngineWire's DMX bridge is written against (fixture patches created in a library), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif
} // namespace McpDmx
