#include "Domains/MaterialAuthoring/McpMatPrivate.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

#include "Editor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Materials/MaterialInstance.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

// set_material_usage: give a material (or, from UE 5.8, a material instance) a usage flag such as SkeletalMesh, or take
// it away. A material draws on a kind of mesh only with that flag; in the editor a missing one is set as the mesh
// registers, but never saved, and a game or Play session draws the default material there instead. A material
// instance assigned at run time (a Set Material node) is never seen by the editor at all, so its flag stays unset.
// Setting the flag on the base material did not reach instances already loaded either: each keeps the flags it
// copied from its parent when it loaded, so the surface stayed the default material until the editor restarted.
namespace McpMaterialAuthoringHandlers
{
namespace
{
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
FString UsageName(EMaterialUsage Usage) { return UMaterialInterface::GetUsageName(Usage); }
bool UsageFlag(const UMaterialInterface* Owner, EMaterialUsage Usage) { return Owner->GetUsageByFlag(Usage); }
#else
// Each usage's flag on UMaterial (a bUsedWith... property). The engine's own name table is not exported here, so the
// pairing is read from the engine: each such property is flipped on a scratch material and the usage whose flag the
// engine then reads differently is the one it holds.
const TArray<FBoolProperty*>& UsageProperties()
{
    static TArray<FBoolProperty*> ByUsage;
    if (ByUsage.Num() == 0)
    {
        ByUsage.SetNumZeroed(MATUSAGE_MAX);
        UMaterial* Scratch = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
        for (TFieldIterator<FBoolProperty> It(UMaterial::StaticClass()); It; ++It)
        {
            if (!It->GetName().StartsWith(TEXT("bUsedWith")))
            {
                continue;
            }
            TArray<bool> Before;
            for (int32 Index = 0; Index < MATUSAGE_MAX; ++Index)
            {
                Before.Add(Scratch->GetUsageByFlag(EMaterialUsage(Index)));
            }
            const bool bWas = It->GetPropertyValue_InContainer(Scratch);
            It->SetPropertyValue_InContainer(Scratch, !bWas);
            for (int32 Index = 0; Index < MATUSAGE_MAX; ++Index)
            {
                ByUsage[Index] = !ByUsage[Index] && Scratch->GetUsageByFlag(EMaterialUsage(Index)) != Before[Index] ? *It : ByUsage[Index];
            }
            It->SetPropertyValue_InContainer(Scratch, bWas);
        }
        Scratch->MarkAsGarbage();
    }
    return ByUsage;
}

// The property's name without bUsedWith, as the engine's later GetUsageName spells most usages.
FString UsageName(EMaterialUsage Usage)
{
    const FBoolProperty* Property = UsageProperties()[Usage];
    return Property ? Property->GetName().Mid(9) : FString();
}
bool UsageFlag(const UMaterialInterface* Owner, EMaterialUsage Usage) { return CastChecked<UMaterial>(Owner)->GetUsageByFlag(Usage); }
#endif

bool ParseUsage(const FString& Given, EMaterialUsage& Out, FString& OutValid)
{
    const FString Bare = Given.StartsWith(TEXT("bUsedWith")) ? Given.Mid(9) : Given;
    TArray<FString> Names;
    for (int32 Index = 0; Index < MATUSAGE_MAX; ++Index)
    {
        const FString Name = UsageName(EMaterialUsage(Index));
        if (Name.IsEmpty())
        {
            continue;
        }
        Names.Add(Name);
        // GetUsageName says SplineMesh where the property is bUsedWithSplineMeshes: both spellings are accepted.
        if (Name.Equals(Bare, ESearchCase::IgnoreCase) || (Name + TEXT("es")).Equals(Bare, ESearchCase::IgnoreCase) ||
            (Name + TEXT("s")).Equals(Bare, ESearchCase::IgnoreCase) || (Bare + TEXT("es")).Equals(Name, ESearchCase::IgnoreCase) ||
            (Bare + TEXT("s")).Equals(Name, ESearchCase::IgnoreCase))
        {
            Out = EMaterialUsage(Index);
            return true;
        }
    }
    OutValid = FString::Join(Names, TEXT(", "));
    return false;
}

#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
UMaterialInterface* FlagOwner(UMaterialInterface* Target) { return Target; }
#else
// Before 5.8 an instance has no flags of its own: they are its base material's.
UMaterialInterface* FlagOwner(UMaterialInterface* Target) { return Target->GetMaterial(); }
#endif

void SetFlag(UMaterialInterface* Owner, EMaterialUsage Usage, bool bValue)
{
    Owner->Modify();
    if (bValue)
    {
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
        Owner->SetMaterialUsage(Usage);
#else
        bool bNeedsRecompile = false;
        static_cast<UMaterial*>(Owner)->SetMaterialUsage(bNeedsRecompile, Usage);
#endif
        return;
    }
    if (UMaterial* Material = Cast<UMaterial>(Owner))
    {
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
        Material->SetUsageByFlag(Usage, false);
#else
        UsageProperties()[Usage]->SetPropertyValue_InContainer(Material, false);  // the engine's setter is private here
#endif
        return;
    }
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Owner))
    {
        Instance->BasePropertyOverrides.bOverride_UsageFlags |= 1u << Usage;
        Instance->BasePropertyOverrides.UsageFlags &= ~(1u << Usage);
        // The flags the instance reads are derived from these overrides; the engine's own setter is not exported.
        Instance->UpdateOverridableBaseProperties();
    }
#endif
}

// Loaded instances under Owner (its children, their children, ...) take its new flags. Each re-derives the flags it
// copies from its parent, parents before their children so a chain of instances reads the updated value; nothing is
// recompiled.
int32 RefreshLoadedInstances(UMaterialInterface* Owner)
{
    int32 Refreshed = 0;
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    TArray<TPair<int32, UMaterialInstance*>> Instances;
    for (TObjectIterator<UMaterialInstance> It; It; ++It)
    {
        if (*It == Owner || It->HasAnyFlags(RF_ClassDefaultObject))
        {
            continue;
        }
        int32 Depth = 0;
        bool bUnderOwner = false;
        for (const UMaterialInstance* Link = *It; Link; Link = Cast<UMaterialInstance>(Link->Parent))
        {
            ++Depth;
            bUnderOwner |= Link->Parent == Owner;
        }
        if (bUnderOwner)
        {
            Instances.Emplace(Depth, *It);
        }
    }
    Instances.Sort([](const TPair<int32, UMaterialInstance*>& A, const TPair<int32, UMaterialInstance*>& B) { return A.Key < B.Key; });
    for (const TPair<int32, UMaterialInstance*>& Entry : Instances)
    {
        if (Entry.Value->Parent)
        {
            Entry.Value->UpdateOverridableBaseProperties();
            ++Refreshed;
        }
    }
#endif
    return Refreshed;
}
}

bool HandleSetMaterialUsage(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction,
                            const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (SubAction != TEXT("set_material_usage"))
    {
        return false;
    }
    FString Given, Valid;
    EMaterialUsage Usage = MATUSAGE_SkeletalMesh;
    if (!Payload->TryGetStringField(TEXT("usage"), Given) || !ParseUsage(Given, Usage, Valid))
    {
        Bridge->SendAutomationError(Socket, RequestId,
            Given.IsEmpty() ? FString(TEXT("Missing 'usage'."))
                            : FString::Printf(TEXT("Unknown usage '%s'. Valid usages: %s"), *Given, *Valid),
            Given.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("INVALID_ENUM"));
        return true;
    }
    // The engine sets a flag only in the editor outside Play; during Play it would refuse and say nothing.
    if (GEditor && GEditor->IsPlayingSessionInEditor())
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("Usage flags change only while the editor is not playing: stop Play first."),
                                    TEXT("EDITOR_STATE_MISMATCH"));
        return true;
    }
    FString Path;
    UMaterialInterface* Target = LoadPropertyTarget(Bridge, RequestId, Payload, Socket, Path);
    UMaterialInterface* Owner = Target ? FlagOwner(Target) : nullptr;
    if (!Owner || (Owner != Target && McpRefuseEngineMaterialEdit(Bridge, RequestId, Socket, Owner)))
    {
        return true;
    }
    const bool bValue = GetJsonBoolField(Payload, TEXT("value"), true);
    const bool bWas = UsageFlag(Owner, Usage);
    {
        const FMcpMaterialEditStep EditStep(Owner, Payload); // ended before the recompile and the save
        SetFlag(Owner, Usage, bValue);
    }
    TSharedPtr<FJsonObject> Result = FinishPropertyEdit(RequestId, Payload, Owner);
    const bool bNow = UsageFlag(Owner, Usage);
    const int32 Refreshed = bWas != bNow ? RefreshLoadedInstances(Owner) : 0;
    Result->SetStringField(TEXT("usage"), UsageName(Usage));
    Result->SetBoolField(TEXT("value"), bNow);
    Result->SetBoolField(TEXT("changed"), bWas != bNow);
    Result->SetStringField(TEXT("flagOwner"), Owner->GetPathName());
    Result->SetNumberField(TEXT("instancesRefreshed"), Refreshed);
    if (bNow != bValue)
    {
        // A cleared flag comes straight back when a mesh in the open level draws with the material: the editor sets a
        // missing flag as the mesh registers (Automatically Set Usage in Editor on the base material).
        const UMaterial* Base = Owner->GetMaterial();
        const bool bEditorSetsBack = !bValue && Base && Base->bAutomaticallySetUsageInEditor;
        Bridge->SendAutomationResponse(Socket, RequestId, false,
            FString::Printf(TEXT("%s still reads %s for %s after the edit.%s"), *Owner->GetPathName(), bNow ? TEXT("true") : TEXT("false"),
                            *UsageName(Usage),
                            bEditorSetsBack ? TEXT(" A mesh of that kind in the open level draws with it, and the editor sets the flag again while "
                                                   "it does (Automatically Set Usage in Editor on the base material): clear it with no such mesh "
                                                   "loaded, or turn that setting off first.")
                                            : TEXT("")),
            Result, TEXT("USAGE_NOT_SET"));
        return true;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%s usage %s on %s%s."), *UsageName(Usage), bNow ? TEXT("set") : TEXT("cleared"),
                        *Owner->GetName(), Owner != Target ? TEXT(" (the instance's base material holds its flags on this engine)") : TEXT("")),
        Result);
    return true;
}
} // namespace McpMaterialAuthoringHandlers

namespace McpMaterialUsage
{
FEnsured Ensure(TConstArrayView<UMaterialInterface*> Materials, EMaterialUsage Usage)
{
    using namespace McpMaterialAuthoringHandlers;
    FEnsured Out{UsageName(Usage)};
    const bool bPlaying = GEditor && GEditor->IsPlayingSessionInEditor();
    TSet<UMaterialInterface*> Seen;
    for (UMaterialInterface* Material : Materials)
    {
        UMaterialInterface* Owner = Material ? McpMaterialUsage::FlagOwner(Material, Usage) : nullptr;
        if (!Owner || Seen.Contains(Owner))
        {
            continue;
        }
        Seen.Add(Owner);
        // A caller held to its own folders reaches other folders' materials with no path the gate checks (a Set Material
        // pin's default, a source mesh's slot): one of those is left as it is and named, not changed in memory and then
        // refused at its save while the reply said it was set.
        const bool bPermitted = McpCapabilityPrincipal::ActiveRequestPermitsObject(Owner);
        if (UsageFlag(Owner, Usage))
        {
            // Held, but maybe only in memory: the editor sets a missing flag while it draws outside Play and never saves
            // it, and the owner was passed over here, so a cooked game drew the default material.
            if (Pending(Owner, Usage))
            {
                if (bPermitted)
                {
                    Out.Set.Add(Owner);
                }
                else
                {
                    Out.Missing.Add(FString::Printf(TEXT("%s (%s): set in memory only, and it is outside the paths this caller may change"),
                                                    *Owner->GetPathName(), *UsageName(Usage)));
                }
            }
            continue;
        }
        const UMaterial* Base = Owner->GetMaterial();
        if (Base && Base->bUsedAsSpecialEngineMaterial)
        {
            continue;  // the engine's own fallbacks draw on every kind of mesh
        }
        FString Why = McpSafeOperations::IsEngineContentPackage(Owner->GetOutermost()->GetName()) ? TEXT("engine content is not changed")
                      : bPlaying ? TEXT("usage flags change only while the editor is not playing")
                      : !bPermitted ? TEXT("it is outside the paths this caller may change") : TEXT("");
        if (Why.IsEmpty())
        {
            SetFlag(Owner, Usage, true);
            Why = UsageFlag(Owner, Usage) ? TEXT("")
                  : Base && !Base->bAutomaticallySetUsageInEditor ? TEXT("Automatically Set Usage in Editor is off on its base material")
                                                                  : TEXT("its material domain draws on no mesh");
        }
        if (Why.IsEmpty())
        {
            RefreshLoadedInstances(Owner);
            Out.Set.Add(Owner);
            continue;
        }
        Out.Missing.Add(FString::Printf(TEXT("%s (%s): %s"), *Owner->GetPathName(), *UsageName(Usage), *Why));
    }
    return Out;
}
} // namespace McpMaterialUsage
