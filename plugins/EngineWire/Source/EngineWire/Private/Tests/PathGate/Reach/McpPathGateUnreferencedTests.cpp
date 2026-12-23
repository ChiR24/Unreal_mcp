#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpReplyScope.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsFolderDelete.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateUnreferencedTest, "EngineWire.PathGate.Unreferenced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateUnreferencedTest
{
// manage_asset's reply as it leaves the handler, before the funnel confines it: Caller is the request's (null: the owner).
FMcpCapturedResponse Call(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& Id,
	const TSharedPtr<FJsonObject>& Payload)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
}

int32 Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	return Object.IsValid() && Object->HasTypedField<EJson::Number>(Field) ? (int32)Object->GetNumberField(Field) : INDEX_NONE;
}

FString Write(const TSharedPtr<FJsonObject>& Object)
{
	FString Out;
	if (Object.IsValid())
	{
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
	}
	return Out;
}

// The unreferenced report of Directory, or with none of all of /Game the caller may see.
TSharedPtr<FJsonObject> Report(const FString& Directory)
{
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("action"), TEXT("generate_report"));
	Payload->SetStringField(TEXT("reportType"), TEXT("unreferenced"));
	if (!Directory.IsEmpty())
	{
		Payload->SetStringField(TEXT("directory"), Directory);
	}
	return Payload;
}

// A delete of Path, forced (or not, for an asset nothing uses).
TSharedPtr<FJsonObject> Delete(const FString& Path, bool bForce)
{
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("action"), TEXT("delete"));
	Payload->SetStringField(TEXT("path"), Path);
	Payload->SetBoolField(TEXT("force"), bForce);
	return Payload;
}

// The packages a report lists as unreferenced, in its order.
TArray<FString> Listed(const FMcpCapturedResponse& Reply)
{
	TArray<FString> Packages;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("assets"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString Path;
			if (Row.IsValid() && Row->TryGetObject(Object) && (*Object)->TryGetStringField(TEXT("path"), Path))
			{
				Packages.Add(FPackageName::ObjectPathToPackageName(Path));
			}
		}
	}
	return Packages;
}

// The file the registry reads a package from.
FString FileOf(const FString& Package)
{
	return FPackageName::LongPackageNameToFilename(Package, FPackageName::GetAssetPackageExtension());
}

// The registry's referencers of Package (the view the report reads).
TArray<FName> ReferencersOf(IAssetRegistry& Registry, const FString& Package)
{
	TArray<FName> Referencers;
	Registry.GetReferencers(FName(*Package), Referencers);
	return Referencers;
}

// Team A's delete was refused, kept its asset (in memory and on disk), said content outside its paths uses it, and named
// nothing of Team B's.
void ExpectKept(FAutomationTestBase& Test, const FString& What, const FMcpCapturedResponse& Reply, bool bStillThere, const FString& TeamB)
{
	Test.TestFalse(What + TEXT(" deletes nothing"), Reply.bSuccess);
	Test.TestTrue(What + TEXT(" keeps Team A's asset, which Team B's package uses"), bStillThere);
	Test.TestTrue(What + TEXT(" says content outside Team A's paths uses it"), Write(Reply.Result).Contains(McpReplyScope::Placeholder));
	Test.TestFalse(What + TEXT(" names nothing of Team B's"), Write(Reply.Result).Contains(TeamB) || Reply.Message.Contains(TeamB));
}
} // namespace McpPathGateUnreferencedTest

// What Team A is told of an asset of its own that only Team B's package uses, and what it may do to it. Whether another
// team's package uses its asset is not Team A's to learn: its unreferenced report counts only the referencers it may be
// told of, so the asset is listed, and listed alike before and after Team B deletes the package that used it. Its
// delete never breaks Team B's package: a forced delete of the asset and a delete of the folder holding it keep it, as
// do the shared delete wrappers themselves, naming nothing of Team B's, while an asset of Team A's that nothing uses is
// still deleted. The owner, held to no paths, is told the asset is in use.
bool FMcpPathGateUnreferencedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateUnreferencedTest;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Subsystem))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString UsedFolder = Fixture.TeamA + TEXT("/Used");
	UPhysicalMaterial* SharedMade = Fixture.Make<UPhysicalMaterial>(UsedFolder, TEXT("PM_Shared"));
	UPhysicalMaterial* SpareMade = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_Spare"));
	UObjectRedirector* ToShared = Fixture.Make<UObjectRedirector>(Fixture.TeamB, TEXT("R_ToShared"));
	ToShared->DestinationObject = SharedMade;
	const FString SharedName = FMcpPathGateFixture::PathOf(SharedMade);
	const FString SpareName = FMcpPathGateFixture::PathOf(SpareMade);
	// An asset of Team A's that Team A's own redirector uses: in use for it as for anyone.
	UPhysicalMaterial* InnerMade = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_Inner"));
	UObjectRedirector* ToInner = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_ToInner"));
	ToInner->DestinationObject = InnerMade;
	const FString InnerName = FMcpPathGateFixture::PathOf(InnerMade);
	const TArray<FString> Files = {FileOf(SharedName), FileOf(FMcpPathGateFixture::PathOf(ToShared)), FileOf(InnerName),
		FileOf(FMcpPathGateFixture::PathOf(ToInner))};
	// Team A's two assets are kept out of the fixture's cleanup, which holds what it made by plain pointer: a delete that
	// goes through has the asset and its package collected under it.
	TArray<TWeakObjectPtr<UObject>> Deletable;
	for (UPhysicalMaterial* Own : {SharedMade, SpareMade})
	{
		Deletable.Add(Own);
		Deletable.Add(Own->GetOutermost());
		Fixture.Made.Remove(Own);
		Fixture.Packages.Remove(Own->GetOutermost());
	}
	const TWeakObjectPtr<UPhysicalMaterial> Shared = SharedMade;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	ON_SCOPE_EXIT
	{
		for (const TWeakObjectPtr<UObject>& Left : Deletable)
		{
			if (UPackage* Package = Cast<UPackage>(Left.Get()))
			{
				Package->SetDirtyFlag(false);
				Package->MarkAsGarbage();
			}
			else if (UObject* Asset = Left.Get())
			{
				FAssetRegistryModule::AssetDeleted(Asset);
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->MarkAsGarbage();
			}
		}
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPackageName::LongPackageNameToFilename(Fixture.Root + TEXT("/X"))), false, true);
		Registry.ScanModifiedAssetFiles(Files); // the files are gone: so is what the registry read from them
	};
	// Team A's asset is still there, in memory and on disk.
	const auto StillThere = [&Shared, &Files]() { return Shared.IsValid() && IFileManager::Get().FileExists(*Files[0]); };

	// The registry reads a package's references from its file: Team A's PM_Shared and PM_Inner and the redirector to each
	// are saved and read again. Each step of the setup must hold, or what follows tests something else.
	for (UObject* Saved : TArray<UObject*>{SharedMade, ToShared, InnerMade, ToInner})
	{
		if (!TestTrue(Saved->GetName() + TEXT(" is saved"), McpSafeOperations::McpSafeAssetSave(Saved)))
		{
			return false;
		}
	}
	Registry.ScanModifiedAssetFiles(Files);
	if (!TestTrue(TEXT("the registry reads each redirector's reference to Team A's asset"),
			ReferencersOf(Registry, SharedName).Contains(FName(*FMcpPathGateFixture::PathOf(ToShared))) &&
				ReferencersOf(Registry, InnerName).Contains(FName(*FMcpPathGateFixture::PathOf(ToInner)))))
	{
		return false;
	}

	// Team A's report reads all of /Game it may see: its asset only Team B uses is unreferenced for it.
	const FMcpCapturedResponse First = Call(*Subsystem, &Fixture.A, TEXT("unreferenced-first"), Report(FString()));
	TestTrue(TEXT("Team A's unreferenced report answers"), First.bSuccess);
	TestTrue(TEXT("and lists its asset that only Team B's package uses"), Listed(First).Contains(SharedName));
	TestFalse(TEXT("but not its asset that its own package uses"), Listed(First).Contains(InnerName));
	TestFalse(TEXT("naming nothing of Team B's"), Write(First.Result).Contains(Fixture.TeamB) || First.Message.Contains(Fixture.TeamB));
	const FMcpCapturedResponse Owner = Call(*Subsystem, nullptr, TEXT("unreferenced-owner"), Report(Fixture.Root));
	TestFalse(TEXT("the owner's report, which reads every package, does not list it"), Listed(Owner).Contains(SharedName));

	// Team A's deletes keep it, forced or not, by the folder or by the shared wrappers whatever route asks.
	const FMcpCapturedResponse Forced = Call(*Subsystem, &Fixture.A, TEXT("unreferenced-delete"), Delete(SharedName, true));
	ExpectKept(*this, TEXT("Team A's forced delete"), Forced, StillThere(), Fixture.TeamB);
	const FMcpCapturedResponse Folder = Call(*Subsystem, &Fixture.A, TEXT("unreferenced-folder"), Delete(UsedFolder, true));
	ExpectKept(*this, TEXT("Team A's delete of the folder holding it"), Folder, StillThere(), Fixture.TeamB);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestFalse(TEXT("the asset delete wrapper refuses Team A"), McpSafeOperations::McpDeleteAssetAndFile(SharedName));
		TestFalse(TEXT("as does the folder delete wrapper"), McpSafeOperations::McpSafeDeleteFolder(UsedFolder));
	}
	TestTrue(TEXT("and Team A's asset is still there"), StillThere());
	const FMcpCapturedResponse Spare = Call(*Subsystem, &Fixture.A, TEXT("unreferenced-spare"), Delete(SpareName, false));
	TestTrue(TEXT("Team A still deletes an asset of its own nothing uses"), Spare.bSuccess && Number(Spare.Result, TEXT("deletedCount")) == 1);
	const FMcpCapturedResponse Before = Call(*Subsystem, &Fixture.A, TEXT("unreferenced-before"), Report(FString()));

	// Team B deletes its redirector as the editor does: out of the registry and memory, and its file off disk.
	FAssetRegistryModule::AssetDeleted(ToShared);
	ToShared->ClearFlags(RF_Public | RF_Standalone);
	ToShared->MarkAsGarbage();
	IFileManager::Get().Delete(*Files[1], false, true, true);
	Registry.ScanModifiedAssetFiles({Files[1]});
	if (!TestEqual(TEXT("the registry lists no referencer of Team A's asset now"), ReferencersOf(Registry, SharedName).Num(), 0))
	{
		return false;
	}
	const FMcpCapturedResponse After = Call(*Subsystem, &Fixture.A, TEXT("unreferenced-after"), Report(FString()));
	TestTrue(TEXT("Team A's report lists the same assets after Team B deleted its package"), Listed(After) == Listed(Before));
	TestTrue(TEXT("its asset among them"), Listed(After).Contains(SharedName));
	TestEqual(TEXT("and counts as many"), Number(After.Result, TEXT("assetCount")), Number(Before.Result, TEXT("assetCount")));
	return true;
}
#endif
