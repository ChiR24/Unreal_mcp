#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Security/McpResolvedPaths.h"
#include "Dom/JsonValue.h"
#include "Engine/ObjectLibrary.h"
#include "Foundation/BridgeHelpers/Properties/McpPropRefGuard.h"
#include "Foundation/BridgeHelpers/Security/McpRedirectChain.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameMapsSettings.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Slate/SlateBrushAsset.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePropertyWriteEdgesTest, "EngineWire.PathGate.PropertyWriteEdges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The reference guard on both property writers, where a write leaves a reference without succeeding or without an
// object reference: a struct whose later field fails keeps the fields set before it, and a soft path written as a
// struct (FSoftObjectPath) is stored as names, and a soft path to a redirector in the caller's own folder stands for where
// it points. Another team's content is put back and refused each way; a redirector to the caller's own content is set.
// A list that already held their asset may move it between slots, not copy it into a second.
bool FMcpPathGatePropertyWriteEdgesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_PathGateEdge"));
	UObjectRedirector* ToTheirs = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_PathGateEdge"));
	ToTheirs->DestinationObject = Theirs;
	UObjectRedirector* ToOwn = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_PathGateEdgeOwn"));
	ToOwn->DestinationObject = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_PathGateEdgeOwn"));
	const auto SoftTo = [](const UObject* Object) { return MakeShared<FJsonValueString>(Object->GetPathName()); };
	USlateBrushAsset* BrushAsset = NewObject<USlateBrushAsset>(GetTransientPackage());
	UGameMapsSettings* Maps = NewObject<UGameMapsSettings>(GetTransientPackage());
	FProperty* Brush = USlateBrushAsset::StaticClass()->FindPropertyByName(TEXT("Brush"));
	FProperty* StartupMap = UGameMapsSettings::StaticClass()->FindPropertyByName(TEXT("EditorStartupMap"));
	if (!TestNotNull(TEXT("the brush asset's brush"), Brush) || !TestNotNull(TEXT("the startup map setting"), StartupMap))
	{
		return false;
	}
	// ResourceObject comes before OutlineSettings in FSlateBrush, and a number is no struct: the converter sets the
	// first and fails on the second.
	TSharedPtr<FJsonObject> Fields = MakeShared<FJsonObject>();
	Fields->SetStringField(TEXT("ResourceObject"), Theirs->GetPathName());
	Fields->SetNumberField(TEXT("OutlineSettings"), 5);
	const TSharedPtr<FJsonValue> HalfWritten = MakeShared<FJsonValueObject>(Fields);
	const TSharedPtr<FJsonValue> SoftPath = MakeShared<FJsonValueString>(Theirs->GetPathName());
	AddExpectedError(TEXT("property OutlineSettings"), EAutomationExpectedErrorFlags::Contains, 0); // the converter says so twice
	const FSoftObjectPath StartupBefore = Maps->EditorStartupMap; // a settings object starts from the project's config
	FString Error;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		TestFalse(TEXT("a struct write that failed after setting their asset"), ApplyJsonValueToProperty(BrushAsset, Brush, HalfWritten, Error));
		TestTrue(TEXT("names the reference"), Error.Contains(TEXT("outside the paths this caller may use")));
		TestNull(TEXT("and keeps none of it"), BrushAsset->Brush.GetResourceObject());
		TestFalse(TEXT("through the reflection writer too"),
			McpPropertyReflection::ApplyJsonValueToProperty(BrushAsset, Brush, HalfWritten, Error));
		TestNull(TEXT("left as it was there too"), BrushAsset->Brush.GetResourceObject());
		TestFalse(TEXT("a soft path struct naming their asset"), ApplyJsonValueToProperty(Maps, StartupMap, SoftPath, Error));
		TestTrue(TEXT("is put back"), Maps->EditorStartupMap == StartupBefore);
		TestFalse(TEXT("through the reflection writer too"),
			McpPropertyReflection::ApplyJsonValueToProperty(Maps, StartupMap, SoftPath, Error));
		TestTrue(TEXT("put back there too"), Maps->EditorStartupMap == StartupBefore);
		TestFalse(TEXT("a soft path to the caller's redirector to their asset"), ApplyJsonValueToProperty(Maps, StartupMap, SoftTo(ToTheirs), Error));
		TestTrue(TEXT("refused as a redirector"), Error.Contains(TEXT("a redirector to content outside")) && Maps->EditorStartupMap == StartupBefore);
		TestTrue(TEXT("a soft path to the caller's redirector to its own asset"), ApplyJsonValueToProperty(Maps, StartupMap, SoftTo(ToOwn), Error));
		TestEqual(TEXT("is set"), Maps->EditorStartupMap.ToString(), ToOwn->GetPathName());
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestTrue(TEXT("their own team sets the soft path"), ApplyJsonValueToProperty(Maps, StartupMap, SoftPath, Error));
		TestEqual(TEXT("to their asset"), Maps->EditorStartupMap.ToString(), Theirs->GetPathName());
	}
	// A list already holding their asset (set by someone who may): a second slot taking it is judged as a new reference
	// (the importer finds a short name in memory wherever it lies); one that only moves between slots is not.
	UObjectLibrary* Library = NewObject<UObjectLibrary>(GetTransientPackage());
	FArrayProperty* Objects = CastField<FArrayProperty>(UObjectLibrary::StaticClass()->FindPropertyByName(TEXT("Objects")));
	if (!TestNotNull(TEXT("the object library's list"), Objects))
	{
		return false;
	}
	const auto SetList = [Library, Objects](const TArray<UObject*>& Items)
	{
		FScriptArrayHelper List(Objects, Objects->ContainerPtrToValuePtr<void>(Library));
		List.EmptyValues();
		for (UObject* Item : Items)
		{
			CastField<FObjectPropertyBase>(Objects->Inner)->SetObjectPropertyValue(List.GetRawPtr(List.AddValue()), Item);
		}
		return List.Num();
	};
	UObject* Own = ToOwn->DestinationObject;
	SetList({Theirs, Own});
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		{
			const McpPropRefGuard::FGuard Guard(Library, Objects);
			SetList({Own, Theirs});
			TestTrue(TEXT("their asset moving to another slot"), Guard.Held(Error));
		}
		{
			const McpPropRefGuard::FGuard Guard(Library, Objects);
			SetList({Theirs, Own, Theirs});
			TestFalse(TEXT("a second slot taking their asset"), Guard.Held(Error));
			TestEqual(TEXT("is put back"), FScriptArrayHelper(Objects, Objects->ContainerPtrToValuePtr<void>(Library)).Num(), 2);
		}
	}
	Library->MarkAsGarbage();
	BrushAsset->MarkAsGarbage();
	Maps->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePlayInEditorMapTest, "EngineWire.PathGate.PlayInEditorMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Play In Editor copies a map as UEDPIE_<n>_<Map> beside it: a caller held to that one map reaches its copy's objects,
// another team does not, and a saved package that is only named like a copy is not taken for one.
bool FMcpPathGatePlayInEditorMapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* InCopy = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("UEDPIE_0_L_Arena"));
	UPhysicalMaterial* NamedLikeOne = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("UEDPIE_1_L_Arena"));
	InCopy->GetOutermost()->SetPackageFlags(PKG_PlayInEditor);
	FMcpCapabilityPrincipal MapOnly = Fixture.A;
	MapOnly.AllowedPathPrefixes = {Fixture.TeamA + TEXT("/L_Arena")};
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&MapOnly);
		TestTrue(TEXT("the map's play copy is the map's"), McpCapabilityPrincipal::ActiveRequestPermitsObject(InCopy));
		TestFalse(TEXT("a package only named like one is not"), McpCapabilityPrincipal::ActiveRequestPermitsObject(NamedLikeOne));
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestFalse(TEXT("another team's play copy"), McpCapabilityPrincipal::ActiveRequestPermitsObject(InCopy));
	}
	InCopy->GetOutermost()->ClearPackageFlags(PKG_PlayInEditor);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateRedirectorOnDiskTest, "EngineWire.PathGate.RedirectorOnDisk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A redirector on disk that neither the asset registry nor memory holds, as while asset discovery runs after the editor
// starts: the chain reads its file before it judges it, so it is followed to the content outside the caller's paths
// and refused, never taken for the end of the chain.
bool FMcpPathGateRedirectorOnDiskTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_PathGateDisk"));
	const FString PackageName = Fixture.TeamA + TEXT("/R_PathGateDisk");
	const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	UPackage* Package = CreatePackage(*PackageName);
	UObjectRedirector* OnDisk = NewObject<UObjectRedirector>(Package, TEXT("R_PathGateDisk"), RF_Public | RF_Standalone);
	OnDisk->DestinationObject = Theirs;
	ON_SCOPE_EXIT
	{
		FAssetRegistryModule::AssetDeleted(OnDisk);
		OnDisk->ClearFlags(RF_Public | RF_Standalone);
		OnDisk->MarkAsGarbage();
		Package->SetDirtyFlag(false);
		Package->MarkAsGarbage();
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPackageName::LongPackageNameToFilename(Fixture.Root + TEXT("/X"))), false, true);
		Registry.ScanModifiedAssetFiles({File}); // the file is gone: so is what the registry read from it
	};
	// Each step of the setup must hold, or what follows tests something else; the cleanup above runs either way.
	if (!TestTrue(TEXT("the redirector is saved"), McpSafeOperations::McpSafeAssetSave(OnDisk) && IFileManager::Get().FileExists(*File)))
	{
		return false;
	}
	// Out of memory and out of the registry under its name: only its file is left, as before discovery reads it. The
	// registry is told of a rename, not a delete (a deleted asset's package is kept as an empty one, which hides its file),
	// and forgets what it read from the file while the file is moved aside.
	const FString OldObjectPath = OnDisk->GetPathName();
	const FString Gone = FString::Printf(TEXT("/Temp/McpPathGateGone_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!TestTrue(TEXT("its package is moved out of memory under its name"),
			Package->Rename(*Gone, nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty)))
	{
		return false;
	}
	FAssetRegistryModule::AssetRenamed(OnDisk, OldObjectPath);
	const FString Aside = File + TEXT(".aside");
	if (!TestTrue(TEXT("its file is moved aside"), IFileManager::Get().Move(*Aside, *File)))
	{
		return false;
	}
	Registry.ScanModifiedAssetFiles({File});
	if (!TestTrue(TEXT("and back"), IFileManager::Get().Move(*File, *Aside)))
	{
		return false;
	}
	TArray<FAssetData> Listed;
	Registry.GetAssetsByPackageName(FName(*PackageName), Listed, false);
	TestTrue(TEXT("nothing in memory or the registry names it"), !FindPackage(nullptr, *PackageName) && Listed.Num() == 0);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		const McpRedirectChain::EVerdict Verdict = McpRedirectChain::Follow(PackageName,
			[](const FString& Hop) { return McpCapabilityPrincipal::ActiveRequestPermitsPath(Hop); });
		TestTrue(TEXT("its file is read and the chain leaves the caller's paths"), Verdict == McpRedirectChain::EVerdict::LeavesPaths);
		TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("objectPath"), PackageName);
		TestTrue(TEXT("a value naming it is refused"), McpResolvedPaths::Refusal(Payload).Contains(TEXT("redirector to content outside")));
	}
	Listed.Reset();
	Registry.GetAssetsByPackageName(FName(*PackageName), Listed, false);
	TestTrue(TEXT("read from its file, the registry lists it now"), Listed.Num() == 1 && Listed[0].IsRedirector());
	return true;
}
#endif
