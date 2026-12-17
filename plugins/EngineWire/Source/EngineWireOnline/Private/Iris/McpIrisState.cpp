// Copyright (c) 2025 EngineWire Contributors
//
// Replication as the engine and the project hold it: the Iris, push model and subobject list variables, the
// replication driver the game net driver is configured with, the running game's net driver, and the project's
// replicated classes. A struct is judged as Iris's descriptor builder judges it: a NetSerializer registered for it or
// a struct it derives from is used; a struct with its own NetSerialize or NetDeltaSerialize and none is described by
// its properties (unless listed in SupportsStructNetSerializerList), and so is every plain struct, whose members are
// judged in turn.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Iris/McpIris.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "UObject/UnrealType.h"

#if MCP_IRIS_STRUCT_CHECK
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/ReplicationState/ReplicationStateDescriptorConfig.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#endif

namespace McpIris
{
namespace
{
bool VarOn(const TCHAR* Name)
{
	const IConsoleVariable* Found = IConsoleManager::Get().FindConsoleVariable(Name);
	return Found && Found->GetInt() != 0;
}

#if MCP_IRIS_STRUCT_CHECK
FString StructVerdict(const UScriptStruct& Struct)
{
	for (const UStruct* Each = &Struct; Each; Each = Each->GetSuperStruct())
	{
		if (UE::Net::FPropertyNetSerializerInfoRegistry::FindStructSerializerInfo(Each->GetFName()))
		{
			return TEXT("custom_serializer");
		}
	}
	const bool bOwn = !Struct.IsChildOf(FFastArraySerializer::StaticStruct()) && EnumHasAnyFlags(Struct.StructFlags, EStructFlags(STRUCT_NetSerializeNative | STRUCT_NetDeltaSerializeNative));
	if (!bOwn)
	{
		return TEXT("struct_serializer");
	}
	const FName Name = Struct.GetFName();
	// The config class is not exported from IrisCore (no MinimalAPI: its StaticClass does not link from another module),
	// only its list accessor is, so its defaults are found by the class's script path.
	const UClass* ConfigClass = FindObject<UClass>(nullptr, TEXT("/Script/IrisCore.ReplicationStateDescriptorConfig"));
	const UReplicationStateDescriptorConfig* Config =
		ConfigClass ? static_cast<const UReplicationStateDescriptorConfig*>(ConfigClass->GetDefaultObject()) : nullptr;
	const bool bListed = Config && Config->GetSupportsStructNetSerializerList().ContainsByPredicate(
		[Name](const FSupportsStructNetSerializerConfig& Item) { return Item.StructName == Name && Item.bCanUseStructNetSerializer; });
	return bListed ? TEXT("struct_serializer") : TEXT("ignored_serialize");
}

// The structs a replicated property sends, judged; a plain struct's members are judged in turn. Seen holds the structs
// on the path being walked (a struct holding an array of itself ends there), so each property that sends a struct is
// listed, a second one of the same struct in the same class too.
void Judge(const FProperty* Property, const FString& Class, const FString& Path, TSet<const UScriptStruct*>& Seen, TArray<FIgnoredSerializer>& Out)
{
	if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
	{
		Judge(Array->Inner, Class, Path, Seen, Out);
		return;
	}
	const FStructProperty* AsStruct = CastField<FStructProperty>(Property);
	const UScriptStruct* Struct = AsStruct ? AsStruct->Struct : nullptr;
	if (!Struct || Seen.Contains(Struct))
	{
		return;
	}
	Seen.Add(Struct);
	const FString Verdict = StructVerdict(*Struct);
	if (Verdict == TEXT("ignored_serialize"))
	{
		Out.Add({Class, Path, Struct->GetName()});
	}
	else if (Verdict == TEXT("struct_serializer"))
	{
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_RepSkip))
			{
				Judge(*It, Class, Path + TEXT(".") + It->GetName(), Seen, Out);
			}
		}
	}
	Seen.Remove(Struct);
}
#endif

// A class the engine ships (a native class of a module under the engine folder): its properties are the engine's.
bool EngineOwned(const UClass* Class)
{
	const FString Package = Class->GetOutermost()->GetName();
	if (!Class->HasAnyClassFlags(CLASS_Native) || !Package.StartsWith(TEXT("/Script/")))
	{
		return false;
	}
	static TMap<FString, bool> Known;
	if (const bool* Found = Known.Find(Package))
	{
		return *Found;
	}
	const FString File = FModuleManager::Get().GetModuleFilename(FName(*Package.RightChop(8)));
	return Known.Add(Package, !File.IsEmpty() && FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(File), FPaths::ConvertRelativePathToFull(FPaths::EngineDir())));
}

bool Replicates(const UObject* Defaults)
{
	if (const AActor* Actor = Cast<AActor>(Defaults))
	{
		return Actor->GetIsReplicated();
	}
	const UActorComponent* Component = Cast<UActorComponent>(Defaults);
	return Component && Component->GetIsReplicated();
}

// From the registry alone: a Blueprint built on an actor or component, or with replicated properties of its own (a
// replicated subobject). A Blueprint without the tags (not yet saved by this engine) is loaded to be sure.
bool MayReplicate(const FAssetData& Asset)
{
	FString Parent;
	FString Count;
	if (!Asset.GetTagValue(FBlueprintTags::NativeParentClassPath, Parent) || !Asset.GetTagValue(FBlueprintTags::NumReplicatedProperties, Count))
	{
		return true;
	}
	const UClass* Native = FindObject<UClass>(nullptr, *FPackageName::ExportTextPathToObjectPath(Parent));
	return !Native || Native->IsChildOf<AActor>() || Native->IsChildOf<UActorComponent>() || FCString::Atoi(*Count) > 0;
}

void ReadClass(UClass* Class, FFacts& Out)
{
	const UObject* Defaults = Class ? Class->GetDefaultObject() : nullptr;
	if (!Defaults)
	{
		return;
	}
	int32 Properties = 0;
	TSet<const UScriptStruct*> Seen;
	for (TFieldIterator<FProperty> It(Class); It; ++It)
	{
		// Engine classes' own replicated properties are the engine's to serialize; the project's are judged.
		if (!It->HasAnyPropertyFlags(CPF_Net) || EngineOwned(It->GetOwnerClass()))
		{
			continue;
		}
		++Properties;
#if MCP_IRIS_STRUCT_CHECK
		Judge(*It, Class->GetName(), It->GetName(), Seen, Out.Ignored);
#endif
	}
	if (!Replicates(Defaults) && Properties == 0)
	{
		return;
	}
	++Out.ReplicatedClasses;
	Out.ReplicatedProperties += Properties;
	const UClass* Owner = Class->IsChildOf<AActor>() ? AActor::StaticClass() : Class->IsChildOf<UActorComponent>() ? UActorComponent::StaticClass() : nullptr;
	const FBoolProperty* List = Owner ? FindFProperty<FBoolProperty>(Owner, TEXT("bReplicateUsingRegisteredSubObjectList")) : nullptr;
	if (List && !List->GetPropertyValue_InContainer(Defaults))
	{
		Out.SubObjectListOff.Add(Class->GetName());
	}
}
} // namespace

bool IrisBuilt()
{
	return MCP_WITH_IRIS != 0;
}

FFacts ReadFacts(const TArray<FString>& Paths, const TArray<FString>& ClassPaths, const TArray<FString>& Structs)
{
	FFacts Out;
	Out.bIrisBuilt = IrisBuilt();
#if MCP_IRIS_STRUCT_CHECK
	// The NetSerializer registry fills when IrisCore starts (each module's serializers registered then); an editor
	// replicating with the legacy system may not have started it yet.
	FModuleManager::Get().LoadModule(TEXT("IrisCore"));
#endif
	Out.bIrisEnabled = VarOn(TEXT("net.Iris.UseIrisReplication"));
	Out.bPushModel = VarOn(TEXT("net.IsPushModelEnabled"));
	Out.bDefaultSubObjectList = VarOn(TEXT("net.SubObjects.DefaultUseSubObjectReplicationList"));
	Out.bStructCheck = MCP_IRIS_STRUCT_CHECK != 0;
	for (const TCHAR* Section : {TEXT("/Script/OnlineSubsystemUtils.IpNetDriver"), TEXT("/Script/Engine.NetDriver")})
	{
		FString Driver;
		if (Out.ReplicationDriver.IsEmpty() && GConfig->GetString(Section, TEXT("ReplicationDriverClassName"), Driver, GEngineIni) && !Driver.IsEmpty())
		{
			Out.ReplicationDriver = Driver;
		}
	}
	if (GEngine)
	{
		for (const FWorldContext* ContextHeld : McpHandlerUtils::GetEngineWorldContexts())
		{
			const FWorldContext& Context = *ContextHeld;
			const UNetDriver* Driver = Context.World() && Context.WorldType != EWorldType::Editor ? Context.World()->GetNetDriver() : nullptr;
			if (Driver)
			{
				Out.bGameNetDriver = true;
				// The driver says itself wherever the target builds with Iris; it was asked only where the struct checks
				// linked IrisCore, and elsewhere Iris read as not running.
#if MCP_WITH_IRIS
				Out.bIrisRunningKnown = true;
				Out.bIrisRunning |= Driver->IsUsingIrisReplication();
#endif
			}
		}
	}
	TArray<FAssetData> Blueprints;
	if (!Paths.IsEmpty())
	{
		FARFilter Filter;
		MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
		Filter.bRecursivePaths = true;
		Filter.bRecursiveClasses = true;
		for (const FString& Path : Paths)
		{
			Filter.PackagePaths.Add(FName(*Path));
		}
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Blueprints);
	}
	for (const FAssetData& Asset : Blueprints)
	{
		// Only a Blueprint that can replicate is loaded (every Blueprint under the paths used to be, widgets and
		// animation Blueprints too): an actor or component, or one the registry says has replicated properties.
		if (!MayReplicate(Asset))
		{
			continue;
		}
		const UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
		ReadClass(Blueprint ? Blueprint->GeneratedClass.Get() : nullptr, Out);
	}
	for (const FString& Path : ClassPaths)
	{
		UClass* Class = LoadObject<UClass>(nullptr, *Path);
		if (!Class)
		{
			const UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *Path);
			Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
		}
		ReadClass(Class, Out);
	}
	for (const FString& Name : Structs)
	{
		// A struct by its C++ name (FHitResult) or its reflected one (HitResult).
		const FString Bare = Name.StartsWith(TEXT("F")) ? Name.Mid(1) : Name;
#if MCP_HAS_FIND_FIRST_OBJECT
		const UScriptStruct* Struct = FindFirstObject<UScriptStruct>(*Bare, EFindFirstObjectOptions::NativeFirst);
		Struct = Struct ? Struct : FindFirstObject<UScriptStruct>(*Name, EFindFirstObjectOptions::NativeFirst);
#else
		const UScriptStruct* Struct = FindObject<UScriptStruct>(ANY_PACKAGE, *Bare);
		Struct = Struct ? Struct : FindObject<UScriptStruct>(ANY_PACKAGE, *Name);
#endif
#if MCP_IRIS_STRUCT_CHECK
		Out.Asked.Add({Name, Struct ? StructVerdict(*Struct) : FString(TEXT("not_found"))});
#else
		Out.Asked.Add({Name, Struct ? FString(TEXT("unchecked")) : FString(TEXT("not_found"))});
#endif
	}
	return Out;
}
} // namespace McpIris
