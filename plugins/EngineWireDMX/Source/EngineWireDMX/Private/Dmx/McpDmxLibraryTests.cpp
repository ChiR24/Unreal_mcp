// Copyright (c) 2025 EngineWire Contributors

#include "Dmx/McpDmx.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_DMX
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "DMXProtocolSettings.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EngineWireSubsystem.h"
#include "IO/DMXOutputPortConfig.h"
#include "IO/DMXPortManager.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "Library/DMXLibrary.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDmxLibraryTest, "EngineWire.Cinematics.DmxLibrary",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
UDMXEntityFixtureType* DmxType(UDMXLibrary& Library, const FString& Name, int32 Channels)
{
	FDMXEntityFixtureTypeConstructionParams Params;
	Params.ParentDMXLibrary = &Library;
	UDMXEntityFixtureType* Type = UDMXEntityFixtureType::CreateFixtureTypeInLibrary(Params, Name, false);
	const int32 Mode = MCP_DMX_ADD_MODE(Type, FString(TEXT("Mode")));
	for (int32 Each = 0; Each < Channels; ++Each)
	{
		Type->AddFunction(Mode);
	}
	Type->UpdateChannelSpan(Mode);
	return Type;
}

UDMXEntityFixturePatch* DmxPatch(UDMXEntityFixtureType* Type, const FString& Name, int32 Universe, int32 Address)
{
	FDMXEntityFixturePatchConstructionParams Params;
	Params.FixtureTypeRef = FDMXEntityFixtureTypeRef(Type);
	Params.UniverseID = Universe;
	Params.StartingAddress = Address;
	return UDMXEntityFixturePatch::CreateFixturePatchInLibrary(Params, Name, false);
}

TSet<FString> DmxChecks(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TSet<FString> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")));
	}
	return Out;
}
} // namespace

bool FMcpDmxLibraryTest::RunTest(const FString& Parameters)
{
	UDMXLibrary* Library = NewObject<UDMXLibrary>(GetTransientPackage());
	UDMXEntityFixtureType* Wash = DmxType(*Library, TEXT("Wash"), 10);
	DmxType(*Library, TEXT("Spare"), 4);
	DmxPatch(Wash, TEXT("A"), 1, 1);
	DmxPatch(Wash, TEXT("B"), 1, 11);
	DmxPatch(Wash, TEXT("C"), 2, 1);
	{
		const TSharedPtr<FJsonObject> Verified = McpDmx::Verify(*Library);
		TestEqual(TEXT("three clean patches are sound"), Verified->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
		TestTrue(TEXT("a type no patch uses is noted"), DmxChecks(Verified, TEXT("notes")).Contains(TEXT("unused_fixture_type")));
		TestTrue(TEXT("a library with no ports is noted"), DmxChecks(Verified, TEXT("notes")).Contains(TEXT("no_ports")));
		const TSharedPtr<FJsonObject> First = Verified->GetArrayField(TEXT("rows"))[0]->AsObject();
		TestEqual(TEXT("universe 1 holds 20 channels"), First->GetNumberField(TEXT("channelsUsed")), 20.0);
		TestEqual(TEXT("and 492 free after them"), First->GetNumberField(TEXT("largestGap")), 492.0);
	}
	DmxPatch(Wash, TEXT("D"), 1, 15);   // 15-24 over B's 11-20
	DmxPatch(Wash, TEXT("E"), 2, 508);  // 508-517: 5 past 512
	DmxPatch(Wash, TEXT("F"), 3, 1)->SetFixtureType(nullptr);
	{
		const TSharedPtr<FJsonObject> Verified = McpDmx::Verify(*Library);
		const TSet<FString> Problems = DmxChecks(Verified, TEXT("problems"));
		TestTrue(TEXT("D over B overlaps"), Problems.Contains(TEXT("overlap")));
		TestTrue(TEXT("E runs past 512"), Problems.Contains(TEXT("past_end")));
		TestTrue(TEXT("F has no type"), Problems.Contains(TEXT("no_fixture_type")));
		TArray<McpDmxPatch::FPatch> Patches = McpDmx::ReadPatches(*Library);
		TestEqual(TEXT("the solver sees all six"), Patches.Num(), 6);
		TestEqual(TEXT("and leaves the one with no type out"), Patches[5].Address, 0);
	}
	{
		// An Art-Net port for universes 1 and 2, in memory only: the library takes up every port in the settings.
		UDMXProtocolSettings* Settings = GetMutableDefault<UDMXProtocolSettings>();
		FDMXOutputPortConfigParams Port;
		Port.PortName = TEXT("EngineWire test");
		Port.ProtocolName = FName(TEXT("Art-Net"));
		Port.CommunicationType = EDMXCommunicationType::Broadcast;
		Port.DeviceAddress = TEXT("127.0.0.1");
		Port.bLoopbackToEngine = true;
		Port.LocalUniverseStart = 1;
		Port.NumUniverses = 2;
		Port.ExternUniverseStart = 1;
		Port.Priority = 100;
#if MCP_HAS_DMX_PORT_TIME_TO_LIVE
		Port.TimeToLive = 1;  // the packets stay on this machine
#endif
		Port.DelayFrameRate = FFrameRate(1, 1);
		const FGuid Guid = FGuid::NewGuid();
		Settings->OutputPortConfigs.Add(FDMXOutputPortConfig(Guid, Port));
		FDMXPortManager::Get().UpdateFromProtocolSettings();
		Library->UpdatePorts();
		const TSharedPtr<FJsonObject> Verified = McpDmx::Verify(*Library);
		TestFalse(TEXT("F in universe 3 has no type, so it is not also unreachable"), DmxChecks(Verified, TEXT("problems")).Contains(TEXT("unreachable")));
		DmxPatch(Wash, TEXT("G"), 3, 1);
		TestTrue(TEXT("G, in universe 3, is unreachable"), DmxChecks(McpDmx::Verify(*Library), TEXT("problems")).Contains(TEXT("unreachable")));
		TestFalse(TEXT("and the library has ports now"), DmxChecks(Verified, TEXT("notes")).Contains(TEXT("no_ports")));
		Settings->OutputPortConfigs.RemoveAll([&Guid](const FDMXOutputPortConfig& Each) { return Each.GetPortGuid() == Guid; });
		FDMXPortManager::Get().UpdateFromProtocolSettings();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDmxUndoTest, "EngineWire.Cinematics.DmxUndo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A library a call makes is in no undo step: undone, it was left dead over its file. Fixtures added to one that is there are.
bool FMcpDmxUndoTest::RunTest(const FString& Parameters)
{
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("undo: the subsystem"), Bridge))
	{
		return false;
	}
	const FString Name = TEXT("DL_McpUndo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), Path = TEXT("/Game/McpDmxUndo/") + Name;
	const auto Patch = [&](int32 Count)
	{
		const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>(), Fixture = MakeShared<FJsonObject>();
		Fixture->SetNumberField(TEXT("channels"), 4);
		Fixture->SetNumberField(TEXT("count"), Count);
		Payload->SetStringField(TEXT("libraryPath"), Path);
		Payload->SetArrayField(TEXT("fixtures"), {MakeShared<FJsonValueObject>(Fixture)});
		return McpCaptureResponse(TEXT("dmx-undo"), [&]() { McpDmx::HandlePatchDmxFixtures(*Bridge, TEXT("dmx-undo"), Payload, nullptr); }, false);
	};
	const auto Held = [&]()
	{
		const UDMXLibrary* Library = FindObject<UDMXLibrary>(nullptr, *(Path + TEXT(".") + Name));
		return IsValid(Library) ? Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>().Num() : INDEX_NONE;
	};
	GEditor->ResetTransaction(FText::FromString(TEXT("dmx undo test")));
	const FMcpCapturedResponse Made = Patch(3);
	TestTrue(FString::Printf(TEXT("undo: a new library with three fixtures (%s)"), *Made.Message), Made.bSuccess && Held() == 3);
	TestFalse(TEXT("undo: which no step holds"), GEditor->Trans->CanUndo());
	const FMcpCapturedResponse More = Patch(2);
	TestTrue(FString::Printf(TEXT("undo: two more in it (%s)"), *More.Message), More.bSuccess && Held() == 5);
	TestTrue(TEXT("undo: one undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: takes the two back and leaves the library"), Held(), 3);
	GEditor->ResetTransaction(FText::FromString(TEXT("dmx undo test")));
	McpSafeOperations::McpDeleteAssetAndFile(Path);
	return true;
}
#endif
