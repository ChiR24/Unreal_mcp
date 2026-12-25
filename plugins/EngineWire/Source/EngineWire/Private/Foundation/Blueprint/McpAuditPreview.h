#pragma once
#include "CoreMinimal.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "UObject/UnrealType.h"

// Never invoke an audit event on a placed actor. Spawn fresh, transient defaults and explicitly rebind
// the named targets; copying the placed actor as a spawn template would retain references into the editor.
class FMcpAuditPreview
{
    FPreviewScene Scene;
    TMap<AActor*, AActor*> Copies;
public:
    AActor* Actor(AActor* Original)
    {
        if (!IsValid(Original) || !Scene.GetWorld()) return nullptr;
        if (AActor** Found = Copies.Find(Original)) return *Found;
        FActorSpawnParameters Args;
        Args.ObjectFlags = RF_Transient;
        Args.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AActor* Copy = Scene.GetWorld()->SpawnActor<AActor>(Original->GetClass(), Original->GetActorTransform(), Args);
        if (IsValid(Copy)) Copies.Add(Original, Copy);
        return IsValid(Copy) ? Copy : nullptr;
    }
    UObject* Bind(AActor* Host, const FString& Field, UObject* Target)
    {
        const FObjectProperty* Slot = Host ? FindFProperty<FObjectProperty>(Host->GetClass(), *Field) : nullptr;
        if (!Slot || !IsValid(Target)) return nullptr;
        UActorComponent* Component = Cast<UActorComponent>(Target);
        AActor* Owner = Actor(Component ? Component->GetOwner() : Cast<AActor>(Target));
        UObject* Copy = Owner;
        if (Owner && Component) Copy = FindObject<UActorComponent>(Owner, *Component->GetName());
        if (!IsValid(Copy) || Copy->GetClass() != Target->GetClass() || !Copy->IsA(Slot->PropertyClass)) return nullptr;
        Slot->SetObjectPropertyValue_InContainer(Host, Copy);
        return Slot->GetObjectPropertyValue_InContainer(Host) == Copy ? Copy : nullptr;
    }
};
