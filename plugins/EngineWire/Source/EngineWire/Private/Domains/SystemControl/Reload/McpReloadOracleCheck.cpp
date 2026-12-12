// Copyright (c) 2025 EngineWire Contributors
//
// What is stale after a reload, and its recovery (McpReloadOracle.h).

#include "Domains/SystemControl/Reload/McpReloadOracle.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace McpReloadOracle
{
namespace
{
constexpr int32 MaxFindings = 200;
const TCHAR* const Prefixes[] = {TEXT("HOTRELOAD_"), TEXT("LIVECODING_"), TEXT("REINST_")};

bool Live(const UObject* Object)
{
	return Object && !Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && IsValid(Object) &&
		!Object->GetOutermost()->HasAnyPackageFlags(PKG_PlayInEditor);
}
} // namespace

bool IsStale(const UClass* Class)
{
	if (!Class)
	{
		return false;
	}
	if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return true;
	}
	const FString Name = Class->GetName();
	for (const TCHAR* Prefix : Prefixes)
	{
		if (Name.StartsWith(Prefix))
		{
			return true;
		}
	}
	return false;
}

UClass* NewerOf(const UClass* Stale)
{
	FString Name = Stale->GetName();
	for (const TCHAR* Prefix : Prefixes)
	{
		Name.RemoveFromStart(Prefix);
	}
	// A reload may number its renamed copies (HOTRELOAD_AThing_3); the original name has no such tail.
	UClass* Found = FindObject<UClass>(Stale->GetOuter(), *Name);
	if (!Found || IsStale(Found))
	{
		int32 Under = INDEX_NONE;
		if (Name.FindLastChar(TEXT('_'), Under) && Name.Mid(Under + 1).IsNumeric())
		{
			Found = FindObject<UClass>(Stale->GetOuter(), *Name.Left(Under));
		}
	}
	return Found && Found != Stale && !IsStale(Found) ? Found : nullptr;
}

TArray<FFinding> Check(bool* OutTruncated)
{
	// One past the limit is gathered, so a cut is known (truncated) rather than guessed.
	const int32 Gather = MaxFindings + 1;
	TArray<FFinding> Out;
	for (TObjectIterator<UClass> It; It && Out.Num() < Gather; ++It)
	{
		UClass* Class = *It;
		// A Blueprint compile's REINST_ copies hold nothing live once it finishes; one that still does is as stale.
		if (!IsStale(Class) || Class->HasAnyClassFlags(CLASS_Abstract) || Class->GetName().StartsWith(TEXT("SKEL_")))
		{
			continue;
		}
		TArray<UObject*> Instances;
		GetObjectsOfClass(Class, Instances, false, RF_ClassDefaultObject | RF_ArchetypeObject, EInternalObjectFlags::Garbage);
		UClass* Newer = NewerOf(Class);
		for (UObject* Instance : Instances)
		{
			if (!Live(Instance) || Out.Num() >= Gather)
			{
				continue;
			}
			FFinding& Row = Out.AddDefaulted_GetRef();
			Row.Kind = Instance->IsA<AActor>() ? TEXT("stale_actor") : TEXT("stale_object");
			Row.Object = Instance->GetPathName();
			Row.Class = Class->GetName();
			Row.Newer = Newer ? Newer->GetPathName() : FString();
			Row.Target = Instance;
			Row.Old = Class;
			Row.New = Newer;
		}
	}
	for (TObjectIterator<UBlueprint> It; It && Out.Num() < Gather; ++It)
	{
		UBlueprint* Blueprint = *It;
		UClass* Parent = Blueprint->ParentClass;
		if (!Live(Blueprint) || !IsStale(Parent) || Blueprint->GetName().StartsWith(TEXT("REINST_")))
		{
			continue;
		}
		UClass* Newer = NewerOf(Parent);
		FFinding& Row = Out.AddDefaulted_GetRef();
		Row.Kind = TEXT("stale_parent");
		Row.Object = Blueprint->GetPathName();
		Row.Class = Parent->GetName();
		Row.Newer = Newer ? Newer->GetPathName() : FString();
		Row.Target = Blueprint;
		Row.Old = Parent;
		Row.New = Newer;
	}
	const bool bTruncated = Out.Num() > MaxFindings;
	if (bTruncated) Out.SetNum(MaxFindings);
	if (OutTruncated) *OutTruncated = bTruncated;
	RebuiltModules(Out);
	return Out;
}

int32 Recover(const TArray<FFinding>& Findings, TArray<FString>& OutNotes)
{
	int32 Done = 0;
	TMap<UClass*, UClass*> OldToNew;
	for (const FFinding& Row : Findings)
	{
		if ((Row.Kind == TEXT("stale_actor") || Row.Kind == TEXT("stale_object")) && Row.Old.IsValid())
		{
			if (Row.New.IsValid())
			{
				OldToNew.Add(Row.Old.Get(), Row.New.Get());
			}
			else
			{
				OutNotes.AddUnique(FString::Printf(TEXT("%s has no newer class loaded: its instances stay (restart the editor)."), *Row.Class));
			}
		}
	}
	if (!OldToNew.IsEmpty())
	{
		// The editor's own re-instancer, as a Blueprint compile and a reload use: each instance replaced in place, its
		// references moved to the new one, level actors respawned with their transforms and properties.
		MCP_REINSTANCE_BATCH_PARAMS Params;
		FBlueprintCompileReinstancer::BatchReplaceInstancesOfClass(OldToNew, Params);
		for (const FFinding& Row : Findings)
		{
			Done += (Row.Kind == TEXT("stale_actor") || Row.Kind == TEXT("stale_object")) && Row.New.IsValid() ? 1 : 0;
		}
	}
	for (const FFinding& Row : Findings)
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(Row.Target.Get());
		if (Row.Kind != TEXT("stale_parent") || !Blueprint)
		{
			continue;
		}
		if (!Row.New.IsValid())
		{
			OutNotes.Add(FString::Printf(TEXT("%s: its parent %s has no newer class loaded; left as it is."), *Row.Object, *Row.Class));
			continue;
		}
		Blueprint->Modify();
		Blueprint->ParentClass = Row.New.Get();
		FBlueprintEditorUtils::RefreshAllNodes(Blueprint);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		++Done;
		if (Blueprint->Status == BS_Error)
		{
			OutNotes.Add(FString::Printf(TEXT("%s compiled with errors against the new %s."), *Row.Object, *Row.New->GetName()));
		}
	}
	for (const FFinding& Row : Findings)
	{
		if (Row.Kind == TEXT("module_rebuilt"))
		{
			OutNotes.AddUnique(FString::Printf(TEXT("%s was rebuilt after it loaded: the editor runs the old code until %s."), *Row.Object,
				WITH_LIVE_CODING ? TEXT("a Live Coding compile or a restart") : TEXT("a hot reload (console: Module Recompile <module>) or a restart")));
		}
	}
	return Done;
}

TSharedPtr<FJsonObject> ToJson(const FFinding& Finding)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("kind"), Finding.Kind);
	Out->SetStringField(TEXT("object"), Finding.Object);
	Out->SetStringField(TEXT("class"), Finding.Class);
	if (!Finding.Newer.IsEmpty())
	{
		Out->SetStringField(Finding.Kind == TEXT("module_rebuilt") ? TEXT("binary") : TEXT("newer"), Finding.Newer);
	}
	return Out;
}
} // namespace McpReloadOracle
