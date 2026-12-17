#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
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
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateAuditDepsTest, "EngineWire.PathGate.AuditDeps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateAuditDepsTest
{
// audit_project's reply as it leaves the handler, before the funnel confines it: Caller is the request's (null: the owner).
FMcpCapturedResponse Audit(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& Id,
	const TSharedPtr<FJsonObject>& Payload)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
}

TSharedPtr<FJsonObject> Child(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	const TSharedPtr<FJsonObject>* Found = nullptr;
	return Object.IsValid() && Object->TryGetObjectField(Field, Found) ? *Found : nullptr;
}

int32 Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	return Object.IsValid() && Object->HasTypedField<EJson::Number>(Field) ? (int32)Object->GetNumberField(Field) : INDEX_NONE;
}

FString StringOf(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	FString Out;
	return Object.IsValid() && Object->TryGetStringField(Field, Out) ? Out : FString();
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

// The file the registry reads a package from.
FString FileOf(const FString& Package)
{
	return FPackageName::LongPackageNameToFilename(Package, FPackageName::GetAssetPackageExtension());
}

// Whether the registry lists Package from its file (the view a lookup of a referred package had).
bool OnDisk(const IAssetRegistry& Registry, const FString& Package)
{
	TArray<FAssetData> Listed;
	Registry.GetAssetsByPackageName(FName(*Package), Listed, true);
	return Listed.Num() > 0;
}

// Team A's audit after Team B's change: incremental, with no package read again, no fact come or gone, as many facts
// held as before, nothing derived changed, nothing broken, nothing come or gone since its last call, and nothing of
// Team B's named. While another team's package was a target, it was read again here and its coming or going moved these.
void ExpectNothingMoved(FAutomationTestBase& Test, const FString& After, const FMcpCapturedResponse& Reply, int32 Held, int32 Hard, const FString& TeamB)
{
	const TSharedPtr<FJsonObject> Stats = Child(Reply.Result, TEXT("incremental"));
	const TSharedPtr<FJsonObject> Since = Child(Reply.Result, TEXT("sinceLastCall"));
	Test.TestTrue(After + TEXT(", Team A's audit is incremental"), Reply.bSuccess && StringOf(Stats, TEXT("mode")) == TEXT("incremental"));
	Test.TestEqual(After + TEXT(", no package is read again for it"), Number(Stats, TEXT("packagesRetaken")), 0);
	Test.TestEqual(After + TEXT(", no fact came"), Number(Stats, TEXT("factsCame")), 0);
	Test.TestEqual(After + TEXT(", no fact went"), Number(Stats, TEXT("factsWent")), 0);
	Test.TestEqual(After + TEXT(", as many facts are held"), Number(Stats, TEXT("factsHeld")), Held);
	Test.TestEqual(After + TEXT(", nothing derived changed"), Number(Stats, TEXT("derivedChanged")), 0);
	Test.TestEqual(After + TEXT(", as many hard references are counted"), Number(Child(Reply.Result, TEXT("facts")), TEXT("hardReferences")), Hard);
	Test.TestEqual(After + TEXT(", nothing of Team A's is broken"), Number(Child(Reply.Result, TEXT("findings")), TEXT("brokenCount")), 0);
	Test.TestEqual(After + TEXT(", no broken reference came"), Number(Child(Since, TEXT("came")), TEXT("brokenCount")), 0);
	Test.TestEqual(After + TEXT(", nor went"), Number(Child(Since, TEXT("went")), TEXT("brokenCount")), 0);
	Test.TestTrue(After + TEXT(", its message tells of no change"), Reply.Message.EndsWith(TEXT("0 finding(s) came and 0 went since the last call.")));
	Test.TestFalse(After + TEXT(", its reply names nothing of Team B's"), Write(Reply.Result).Contains(TeamB) || Reply.Message.Contains(TeamB));
}
} // namespace McpPathGateAuditDepsTest

// What Team A's audit says of Team B's packages that its own refer to. Whether another team's package exists is not
// Team A's to learn, so a reference to one is no fact of its audit: neither its redirector to Team B's saved package nor
// the one to a package Team B has not saved is broken or counted, and when Team B deletes the first and saves the second,
// Team A's next audits, a forced rebuild among them, read nothing of Team B's and their facts, counts and findings stay
// as they were; reading its own redirector to the deleted package again finds nothing broken either. The owner, held to
// no paths, is told that reference is broken.
bool FMcpPathGateAuditDepsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateAuditDepsTest;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Subsystem))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Kept = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_Kept"));
	UPhysicalMaterial* Later = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_Later"));
	UObjectRedirector* ToKept = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_ToKept"));
	ToKept->DestinationObject = Kept;
	UObjectRedirector* ToLater = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_ToLater"));
	ToLater->DestinationObject = Later;
	const FString KeptName = FMcpPathGateFixture::PathOf(Kept);
	const FString LaterName = FMcpPathGateFixture::PathOf(Later);
	const TArray<FString> Files = {FileOf(KeptName), FileOf(LaterName), FileOf(FMcpPathGateFixture::PathOf(ToKept)),
		FileOf(FMcpPathGateFixture::PathOf(ToLater))};
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPackageName::LongPackageNameToFilename(Fixture.Root + TEXT("/X"))), false, true);
		Registry.ScanModifiedAssetFiles(Files); // the files are gone: so is what the registry read from them
	};

	// The registry reads a package's references from its file: Team B's PM_Kept and Team A's two redirectors are saved
	// and read again, PM_Later is not. Each step of the setup must hold, or what follows tests something else; the
	// cleanup above runs either way.
	for (UObject* Saved : TArray<UObject*>{Kept, ToKept, ToLater})
	{
		if (!TestTrue(Saved->GetName() + TEXT(" is saved"), McpSafeOperations::McpSafeAssetSave(Saved)))
		{
			return false;
		}
	}
	Registry.ScanModifiedAssetFiles({Files[0], Files[2], Files[3]});
	TArray<FName> FromKept, FromLater;
	Registry.GetDependencies(FName(*FMcpPathGateFixture::PathOf(ToKept)), FromKept);
	Registry.GetDependencies(FName(*FMcpPathGateFixture::PathOf(ToLater)), FromLater);
	if (!TestTrue(TEXT("the registry reads each redirector's reference to Team B's package"),
			FromKept.Contains(FName(*KeptName)) && FromLater.Contains(FName(*LaterName)) && OnDisk(Registry, KeptName) && !OnDisk(Registry, LaterName)))
	{
		return false;
	}

	// Team A audits its broken references with no paths: all of /Game it may see, its two redirectors.
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("action"), TEXT("audit_project"));
	const TArray<TSharedPtr<FJsonValue>> Broken = {MakeShared<FJsonValueString>(TEXT("broken"))};
	Payload->SetArrayField(TEXT("audits"), Broken);
	const FMcpCapturedResponse First = Audit(*Subsystem, &Fixture.A, TEXT("audit-deps-first"), Payload);
	const TSharedPtr<FJsonObject> FirstStats = Child(First.Result, TEXT("incremental"));
	TestTrue(TEXT("Team A's first audit builds its own engine"), First.bSuccess && StringOf(FirstStats, TEXT("mode")) == TEXT("full"));
	TestEqual(TEXT("its redirector to Team B's saved package is not broken, nor the one to Team B's unsaved package"),
		Number(Child(First.Result, TEXT("findings")), TEXT("brokenCount")), 0);
	TestFalse(TEXT("and its reply names nothing of Team B's"), Write(First.Result).Contains(Fixture.TeamB) || First.Message.Contains(Fixture.TeamB));
	const int32 Held = Number(FirstStats, TEXT("factsHeld"));
	const int32 Hard = Number(Child(First.Result, TEXT("facts")), TEXT("hardReferences"));
	TestTrue(TEXT("its engine holds its packages' facts"), Held > 0);

	// Team B deletes PM_Kept as the editor does: out of the registry and memory, and its file off disk.
	FAssetRegistryModule::AssetDeleted(Kept);
	Kept->ClearFlags(RF_Public | RF_Standalone);
	Kept->MarkAsGarbage();
	IFileManager::Get().Delete(*Files[0], false, true, true);
	Registry.ScanModifiedAssetFiles({Files[0]});
	if (!TestFalse(TEXT("the registry no longer lists Team B's deleted package"), OnDisk(Registry, KeptName)))
	{
		return false;
	}
	ExpectNothingMoved(*this, TEXT("After Team B deleted a package Team A refers to"),
		Audit(*Subsystem, &Fixture.A, TEXT("audit-deps-deleted"), Payload), Held, Hard, Fixture.TeamB);
	// A forced rebuild reads Team A's packages from the registry afresh, which no longer lists the redirector's reference
	// to the deleted package: it still holds and counts what the first audit did.
	Payload->SetBoolField(TEXT("rebuild"), true);
	const FMcpCapturedResponse Rebuilt = Audit(*Subsystem, &Fixture.A, TEXT("audit-deps-rebuilt"), Payload);
	Payload->RemoveField(TEXT("rebuild"));
	TestTrue(TEXT("Team A's forced rebuild runs"), Rebuilt.bSuccess && StringOf(Child(Rebuilt.Result, TEXT("incremental")), TEXT("mode")) == TEXT("full"));
	TestEqual(TEXT("and holds as many facts as before the deletion"), Number(Child(Rebuilt.Result, TEXT("incremental")), TEXT("factsHeld")), Held);
	TestEqual(TEXT("and counts as many hard references"), Number(Child(Rebuilt.Result, TEXT("facts")), TEXT("hardReferences")), Hard);
	TestEqual(TEXT("with nothing broken"), Number(Child(Rebuilt.Result, TEXT("findings")), TEXT("brokenCount")), 0);

	// Team B saves PM_Later, which the registry then lists as a package that came.
	if (!TestTrue(TEXT("Team B's PM_Later is saved"), McpSafeOperations::McpSafeAssetSave(Later)))
	{
		return false;
	}
	Registry.ScanModifiedAssetFiles({Files[1]});
	if (!TestTrue(TEXT("the registry lists Team B's saved package"), OnDisk(Registry, LaterName)))
	{
		return false;
	}
	ExpectNothingMoved(*this, TEXT("After Team B saved a package Team A refers to"),
		Audit(*Subsystem, &Fixture.A, TEXT("audit-deps-saved"), Payload), Held, Hard, Fixture.TeamB);

	// The registry dropped the redirector's reference with the package it named (a deleted package's node takes its
	// referencers' edges with it); reading the redirector's file again gives it back, as a rescan in the editor does.
	Registry.ScanModifiedAssetFiles({Files[2]});
	TArray<FName> Again;
	Registry.GetDependencies(FName(*FMcpPathGateFixture::PathOf(ToKept)), Again);
	if (!TestTrue(TEXT("the registry reads the redirector's reference to Team B's deleted package again"), Again.Contains(FName(*KeptName))))
	{
		return false;
	}
	const FMcpCapturedResponse Reread = Audit(*Subsystem, &Fixture.A, TEXT("audit-deps-reread"), Payload);
	TestEqual(TEXT("Team A, reading its own redirector again, still finds nothing broken"),
		Number(Child(Reread.Result, TEXT("findings")), TEXT("brokenCount")), 0);
	TestFalse(TEXT("and names nothing of Team B's"), Write(Reread.Result).Contains(Fixture.TeamB) || Reread.Message.Contains(Fixture.TeamB));

	// The owner, held to no paths, is told of every package: the redirector to PM_Kept refers to one that is gone.
	const TArray<TSharedPtr<FJsonValue>> Root = {MakeShared<FJsonValueString>(Fixture.Root)};
	Payload->SetArrayField(TEXT("paths"), Root);
	const FMcpCapturedResponse Owner = Audit(*Subsystem, nullptr, TEXT("audit-deps-owner"), Payload);
	const TSharedPtr<FJsonObject> OwnerFindings = Child(Owner.Result, TEXT("findings"));
	TestEqual(TEXT("the owner's audit finds one broken reference"), Number(OwnerFindings, TEXT("brokenCount")), 1);
	TestTrue(TEXT("the one to Team B's deleted package"), Write(OwnerFindings).Contains(KeptName));
	return true;
}
#endif
