#include "Domains/Environment/McpEnvShared.h"

#include "EngineUtils.h"

// A water body spawned outside the editor's own factory has no surface material and no waves, so it
// renders nothing and lies flat. These fill what it lacks from the same settings that factory reads
// (UWaterBodyActorFactory), reached by reflection so the bridge needs no link to the Water modules.
namespace McpEnvironmentHandlers {

namespace {
// The UWaterEditorSettings member holding this kind of body's defaults: WaterBodyOceanDefaults and so on.
FName McpWaterDefaultsName(const AActor *WaterActor)
{
    for (const UClass *Class = WaterActor->GetClass(); Class; Class = Class->GetSuperClass())
    {
        const FString Name = Class->GetName();
        if (Name == TEXT("WaterBodyOcean") || Name == TEXT("WaterBodyLake") || Name == TEXT("WaterBodyRiver") || Name == TEXT("WaterBodyCustom"))
        {
            return FName(*(Name + TEXT("Defaults")));
        }
    }
    return NAME_None;
}

// A default the settings name but that does not load (its plugin's content is not installed) goes into Missing: the body
// is made without it, and the reply says so instead of listing nothing.
UObject *McpLoadSoftMember(const UStruct *Struct, const void *Container, const TCHAR *Name, TArray<FString> &Missing)
{
    const FSoftObjectProperty *Property = CastField<FSoftObjectProperty>(Struct->FindPropertyByName(FName(Name)));
    if (!Property)
    {
        return nullptr;
    }
    const FSoftObjectPtr &Soft = Property->GetPropertyValue_InContainer(Container);
    UObject *Loaded = Soft.LoadSynchronous();
    if (!Loaded && !Soft.IsNull())
    {
        Missing.Add(FString::Printf(TEXT("%s (%s) did not load"), Name, *Soft.ToSoftObjectPath().ToString()));
    }
    return Loaded;
}

// Sets one default (a material, or a custom body's mesh) the body's component lacks, with the change notice the
// details panel sends so the water body is rebuilt with it.
bool McpFillWaterDefault(UObject *Component, const TCHAR *Name, UObject *Value)
{
    FObjectProperty *Property = CastField<FObjectProperty>(Component->GetClass()->FindPropertyByName(FName(Name)));
    if (!Property || !Value || !Value->IsA(Property->PropertyClass) || Property->GetObjectPropertyValue_InContainer(Component))
    {
        return false;
    }
    Component->Modify();
    Property->SetObjectPropertyValue_InContainer(Component, Value);
    FPropertyChangedEvent Event(Property);
    Component->PostEditChangeProperty(Event);
    return true;
}
} // namespace

TArray<FString> McpMissingWaterBrushContent(UWorld *World)
{
    TArray<FString> Missing;
    // A water body carves the landscape through the water brush, which renders with these materials and parameter
    // collection; with no landscape in the level the brush draws nothing and none is needed.
    UClass *LandscapeClass = FindObject<UClass>(nullptr, TEXT("/Script/Landscape.LandscapeProxy"));
    UClass *SettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/WaterEditor.WaterEditorSettings"));
    if (!World || !LandscapeClass || !SettingsClass || !TActorIterator<AActor>(World, LandscapeClass))
    {
        return Missing;
    }
    const UObject *Settings = SettingsClass->GetDefaultObject();
    for (TFieldIterator<FSoftObjectProperty> It(SettingsClass); It; ++It)
    {
        const FString Name = It->GetName();
        if (Name != TEXT("LandscapeMaterialParameterCollection") && !(Name.StartsWith(TEXT("Default")) && Name.EndsWith(TEXT("Material"))))
        {
            continue;
        }
        // An unassigned parameter collection is missing too: the brush cannot render without it ("No Landscape
        // MaterialParameterCollection Assigned").
        const FSoftObjectPtr Ref = It->GetPropertyValue_InContainer(Settings);
        if (Ref.IsNull() ? Name == TEXT("LandscapeMaterialParameterCollection") : !Ref.LoadSynchronous())
        {
            Missing.Add(Ref.IsNull() ? Name + TEXT(" (unassigned)") : Ref.ToSoftObjectPath().ToString());
        }
    }
    return Missing;
}

FString McpMissingWaterBodyMesh(const FString &ClassPath)
{
    UClass *Subsystem = FindObject<UClass>(nullptr, TEXT("/Script/Water.WaterSubsystem"));
    const FObjectProperty *Mesh = Subsystem ? CastField<FObjectProperty>(Subsystem->FindPropertyByName(TEXT("DefaultRiverMesh"))) : nullptr;
    if (!ClassPath.EndsWith(TEXT(".WaterBodyRiver")) || !Mesh || Mesh->GetObjectPropertyValue_InContainer(Subsystem->GetDefaultObject()))
    {
        return FString();
    }
    return TEXT("WaterSubsystem.DefaultRiverMesh (the Water plugin's RiverMesh)");
}

TArray<AActor *> McpWaterBrushManagers(UWorld *World)
{
    TArray<AActor *> Out;
    UClass *ManagerClass = FindObject<UClass>(nullptr, TEXT("/Script/WaterEditor.WaterBrushManager"));
    for (TActorIterator<AActor> It(World, ManagerClass ? ManagerClass : AActor::StaticClass()); ManagerClass && It; ++It)
    {
        Out.Add(*It);
    }
    return Out;
}

void McpKeepWaterOffLandscape(AActor &WaterActor, const TArray<AActor *> &Before, const TArray<FString> &Missing, TSharedPtr<FJsonObject> Resp)
{
    TArray<UActorComponent *> Components;
    WaterActor.GetComponents(Components);
    for (UActorComponent *Component : Components)
    {
        FBoolProperty *Affects = Component ? CastField<FBoolProperty>(Component->GetClass()->FindPropertyByName(TEXT("bAffectsLandscape"))) : nullptr;
        if (Affects && Affects->GetPropertyValue_InContainer(Component))
        {
            Component->Modify();
            Affects->SetPropertyValue_InContainer(Component, false);
            FPropertyChangedEvent Event(Affects);
            Component->PostEditChangeProperty(Event);
        }
    }
    TArray<FString> Removed;
    for (AActor *Manager : McpWaterBrushManagers(WaterActor.GetWorld()))
    {
        if (!Before.Contains(Manager))
        {
            Removed.Add(Manager->GetActorLabel());
            WaterActor.GetWorld()->EditorDestroyActor(Manager, true);
        }
    }
    Resp->SetBoolField(TEXT("carvesLandscape"), false);
    Resp->SetArrayField(TEXT("missingContent"), McpHandlerUtils::ToJsonStringArray(Missing));
    Resp->SetArrayField(TEXT("removedBrushManagers"), McpHandlerUtils::ToJsonStringArray(Removed));
}

bool McpAssignWaterWaves(AActor *WaterActor, UObject *Waves)
{
    WaterActor->Modify();
    if (!McpInvokeObjectSetter(WaterActor, FName(TEXT("SetWaterWaves")), Waves))
    {
        McpSetObjectPropertyValue(WaterActor, TEXT("WaterWaves"), Waves);
    }
    return Waves && McpGetObjectPropertyValue(WaterActor, TEXT("WaterWaves")) == Waves;
}

void McpApplyWaterBodyDefaults(AActor *WaterActor, TSharedPtr<FJsonObject> Resp)
{
    UClass *SettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/WaterEditor.WaterEditorSettings"));
    UObject *Settings = SettingsClass ? SettingsClass->GetDefaultObject() : nullptr;
    const FName DefaultsName = McpWaterDefaultsName(WaterActor);
    const FStructProperty *DefaultsProperty = Settings && !DefaultsName.IsNone()
        ? CastField<FStructProperty>(SettingsClass->FindPropertyByName(DefaultsName)) : nullptr;
    UObject *Component = McpGetObjectPropertyValue(WaterActor, TEXT("WaterBodyComponent"));
    if (!DefaultsProperty || !Component)
    {
        return;
    }
    const void *Defaults = DefaultsProperty->ContainerPtrToValuePtr<void>(Settings);
    TArray<FString> Filled, Missing;
    for (const TCHAR *Name : {TEXT("WaterMaterial"), TEXT("WaterStaticMeshMaterial"), TEXT("WaterHLODMaterial"), TEXT("UnderwaterPostProcessMaterial")})
    {
        if (McpFillWaterDefault(Component, Name, McpLoadSoftMember(DefaultsProperty->Struct, Defaults, Name, Missing)))
        {
            Filled.Add(Name);
        }
    }
    // A custom body draws only its WaterMeshOverride, which the factory sets from these defaults' WaterMesh (the Water
    // plugin's S_WaterPlane_256). Without it the body answered created while drawing nothing, and Map Check said it
    // "requires a static mesh to be rendered". Ocean, lake and river defaults have no WaterMesh: nothing is filled.
    if (McpFillWaterDefault(Component, TEXT("WaterMeshOverride"), McpLoadSoftMember(DefaultsProperty->Struct, Defaults, TEXT("WaterMesh"), Missing)))
    {
        Filled.Add(TEXT("WaterMeshOverride"));
    }
    UClass *RuntimeClass = FindObject<UClass>(nullptr, TEXT("/Script/Water.WaterRuntimeSettings"));
    if (RuntimeClass && McpFillWaterDefault(Component, TEXT("WaterInfoMaterial"),
            McpLoadSoftMember(RuntimeClass, RuntimeClass->GetDefaultObject(), TEXT("DefaultWaterInfoMaterial"), Missing)))
    {
        Filled.Add(TEXT("WaterInfoMaterial"));
    }
    // An ocean or lake takes its own copy of the default waves, as the factory gives it.
    const FObjectProperty *WavesProperty = CastField<FObjectProperty>(DefaultsProperty->Struct->FindPropertyByName(TEXT("WaterWaves")));
    UObject *DefaultWaves = WavesProperty ? WavesProperty->GetObjectPropertyValue_InContainer(Defaults) : nullptr;
    if (DefaultWaves && !McpGetObjectPropertyValue(WaterActor, TEXT("WaterWaves")))
    {
        UObject *Waves = DuplicateObject(DefaultWaves, WaterActor, MakeUniqueObjectName(WaterActor, DefaultWaves->GetClass(), TEXT("WaterWaves")));
        if (McpAssignWaterWaves(WaterActor, Waves))
        {
            Filled.Add(TEXT("WaterWaves"));
        }
    }
    if (Filled.Num() > 0)
    {
        Resp->SetArrayField(TEXT("defaultsApplied"), McpHandlerUtils::ToJsonStringArray(Filled));
    }
    if (Missing.Num() > 0)
    {
        Resp->SetArrayField(TEXT("defaultsMissing"), McpHandlerUtils::ToJsonStringArray(Missing));
    }
}

} // namespace McpEnvironmentHandlers
