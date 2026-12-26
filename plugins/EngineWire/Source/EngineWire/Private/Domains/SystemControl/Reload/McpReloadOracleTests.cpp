// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Reload/McpReloadOracle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReloadOracleTest, "EngineWire.SystemControl.ReloadOracle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReloadOracleTest::RunTest(const FString&)
{
	using namespace McpReloadOracle;
	TestFalse(TEXT("a live class is not stale"), IsStale(AActor::StaticClass()));

	// A reload's renamed copy and the class that replaced it, side by side in one package.
	// A package of its own each run: the last run's objects stay until garbage collection, and their names would clash.
	UPackage* Package = CreatePackage(*(TEXT("/Temp/McpReloadOracleTest_") + FGuid::NewGuid().ToString()));
	TStrongObjectPtr<UClass> Newer(NewObject<UClass>(Package, TEXT("McpOracleProbe")));
	TStrongObjectPtr<UClass> Old(NewObject<UClass>(Package, TEXT("HOTRELOAD_McpOracleProbe_2")));
	// Actor classes, as a reload's are: a Blueprint's parent class must be one (a parent of no known kind reads as none).
	Newer->SetSuperStruct(AActor::StaticClass());
	Old->SetSuperStruct(AActor::StaticClass());
	TestTrue(TEXT("a renamed copy is stale"), IsStale(Old.Get()));
	TestEqual(TEXT("its numbered name leads to the class that replaced it"), NewerOf(Old.Get()), Newer.Get());

	TStrongObjectPtr<UBlueprint> Blueprint(FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package,
		TEXT("BP_McpOracleProbe"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	if (!TestNotNull(TEXT("a Blueprint"), Blueprint.Get()))
	{
		return false;
	}
	Blueprint->ParentClass = Old.Get();
	const TArray<FFinding> Found = Check();
	const FFinding* Row = Found.FindByPredicate([&](const FFinding& F) { return F.Target.Get() == Blueprint.Get(); });
	TestTrue(TEXT("a Blueprint on a stale parent is found, with the class that replaced it"),
		Row && Row->Kind == TEXT("stale_parent") && Row->New.Get() == Newer.Get());
	TestTrue(TEXT("nothing live counts as stale"), !Found.ContainsByPredicate([&](const FFinding& F) {
		return F.Kind != TEXT("module_rebuilt") && F.Target.Get() != Blueprint.Get() && F.Old.IsValid() && !IsStale(F.Old.Get()); }));
	Blueprint->ParentClass = AActor::StaticClass();

	// A module binary written after the editor loaded it: rebuilt, until its time is put back.
	const FString File = FModuleManager::Get().GetModuleFilename(TEXT("EngineWire"));
	const FDateTime Was = IFileManager::Get().GetTimeStamp(*File);
	auto Rebuilt = [] {
		TArray<FFinding> Rows;
		RebuiltModules(Rows);
		return Rows.ContainsByPredicate([](const FFinding& F) { return F.Object == TEXT("EngineWire"); });
	};
	TestFalse(TEXT("this module runs the binary on disk"), Rebuilt());
	if (IFileManager::Get().SetTimeStamp(*File, Was + FTimespan::FromMinutes(2.0)))
	{
		TestTrue(TEXT("a newer binary is a rebuilt module"), Rebuilt());
		IFileManager::Get().SetTimeStamp(*File, Was);
		TestFalse(TEXT("the original time is not"), Rebuilt());
	}
	else
	{
		AddError(FString::Printf(TEXT("cannot set the time of %s"), *File));
	}

	McpLetGoBlueprint(Blueprint.Get());
	Old->MarkAsGarbage();
	Newer->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveReloadHistory, "EngineWire.Preservation.ReloadHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPreserveReloadHistory::RunTest(const FString&)
{
	using namespace McpReloadOracle;
	TArray<FReload> Rows;
	for (int32 I = 0; I < 40; ++I) BeginRow(Rows, false).Frame = I;
	TestEqual(TEXT("only 32 retained"), Rows.Num(), 32);
	TestTrue(TEXT("newest is stable"), Rows.Num() == 32 && Rows[0].Frame == 8 && BeginRow(Rows, true).Frame == 39);
	return true;
}
#endif
