// Copyright (c) 2025 EngineWire Contributors
//
// compile_interior's items (McpInterior.h): each a static mesh scaled to the size asked, or an actor already in the
// level measured as it draws; the ones that stand on no other item are the layout's.

#include "Domains/Environment/Interiors/McpInterior.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"

namespace McpInterior
{
namespace
{
// layoutHint: a pose for every floor item ({name, turn 0-3, corner [x, y] in whole cm from the room's corner, inside the
// room}), as a correction's call carries the layout its search laid, so the room is laid from it again.
bool ReadHint(const TSharedPtr<FJsonObject>& Payload, const FRoom& Room, const TArray<FItem>& Floor, TArray<FPose>& Hint, FString& Why)
{
    const FVector2D Size = Room.Max - Room.Min;
    const auto Inside = [](const TSharedPtr<FJsonValue>& Value, double Extent) {
        double At = -1.0;
        return Value.IsValid() && Value->TryGetNumber(At) && FMath::IsFinite(At) && At >= 0.0 && At <= Extent;
    };
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (!Payload->TryGetArrayField(TEXT("layoutHint"), Given) || !Given) return true;
    Hint.SetNum(Floor.Num());
    TArray<bool> Seen;
    Seen.Init(false, Floor.Num());
    for (const TSharedPtr<FJsonValue>& Value : *Given)
    {
        const TSharedPtr<FJsonObject> Entry = Value.IsValid() ? Value->AsObject() : nullptr;
        const FString Name = Entry ? GetJsonStringField(Entry, TEXT("name"), TEXT("")) : FString();
        const int32 I = Floor.IndexOfByPredicate([&](const FItem& Item) { return Item.Name == Name; });
        const TArray<TSharedPtr<FJsonValue>>* Corner = nullptr;
        const double Turn = Entry ? GetJsonNumberField(Entry, TEXT("turn"), -1.0) : -1.0;
        if (I == INDEX_NONE || Seen[I] || !(Turn == 0.0 || Turn == 1.0 || Turn == 2.0 || Turn == 3.0) || !Entry->TryGetArrayField(TEXT("corner"), Corner) || !Corner ||
            Corner->Num() != 2 || !Inside((*Corner)[0], Size.X) || !Inside((*Corner)[1], Size.Y))
        {
            Why = FString::Printf(TEXT("layoutHint's entry for '%s' is no {name of a floor item, turn 0-3, corner [x, y] cm from the room's min, inside the room} (each floor item once)."), *Name);
            return false;
        }
        Seen[I] = true;
        Hint[I].Turn = static_cast<int32>(Turn);
        Hint[I].Corner = FIntPoint(FMath::RoundToInt((*Corner)[0]->AsNumber()), FMath::RoundToInt((*Corner)[1]->AsNumber()));
    }
    if (Seen.Contains(false))
    {
        Why = TEXT("layoutHint gives a pose for every floor item or none.");
        return false;
    }
    return true;
}
} // namespace

bool ReadItems(UWorld* World, const TSharedPtr<FJsonObject>& Payload, const FRoom& Room, TArray<FAsked>& Out, TArray<FItem>& Floor, TArray<FPose>& Hint, FString& Why)
{
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    if (!Payload->TryGetArrayField(TEXT("items"), Items) || !Items || Items->Num() < 1 || Items->Num() > 24)
    {
        Why = TEXT("items holds 1-24 {name, mesh with size, or actor}.");
        return false;
    }
    for (int32 Index = 0; Index < Items->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Items)[Index].IsValid() ? (*Items)[Index]->AsObject() : nullptr;
        FAsked& Asked = Out.AddDefaulted_GetRef();
        Asked.Name = Entry ? GetJsonStringField(Entry, TEXT("name"), TEXT("")) : FString();
        const FString MeshPath = Entry ? GetJsonStringField(Entry, TEXT("mesh"), TEXT("")) : FString();
        const FString ActorName = Entry ? GetJsonStringField(Entry, TEXT("actor"), TEXT("")) : FString();
        const FString Place = Entry ? GetJsonStringField(Entry, TEXT("place"), TEXT("any")).ToLower() : FString();
        Why = FString::Printf(TEXT("items[%d] "), Index);
        if (Asked.Name.IsEmpty() || Out.ContainsByPredicate([&](const FAsked& Other) { return &Other != &Asked && Other.Name == Asked.Name; }))
        {
            Why += TEXT("needs a name of its own.");
            return false;
        }
        if (Place != TEXT("any") && Place != TEXT("wall") && Place != TEXT("corner") && Place != TEXT("center"))
        {
            Why += TEXT("place is any, wall, corner or center.");
            return false;
        }
        if (!ActorName.IsEmpty())
        {
            Asked.Actor = FindActorByNameInWorldForMcp(World, ActorName, true);
            Asked.Local = Asked.Actor ? McpPlacement::DrawnBoundsIn(*Asked.Actor, FTransform(FRotator(0.0, Asked.Actor->GetActorRotation().Yaw, 0.0), Asked.Actor->GetActorLocation())) : FBox(ForceInit);
            if (!Asked.Local.IsValid)
            {
                Why += FString::Printf(TEXT("actor '%s' is no actor that draws something."), *ActorName);
                return false;
            }
        }
        else
        {
            Asked.Mesh = Cast<UStaticMesh>(McpLoadAsset(MeshPath));
            const FBox Bounds = Asked.Mesh ? Asked.Mesh->GetBoundingBox() : FBox(ForceInit);
            if (!Bounds.IsValid || Bounds.GetSize().GetMin() < 0.01)
            {
                Why += FString::Printf(TEXT("needs mesh (a static mesh path) or actor: '%s' is no static mesh with a size."), *MeshPath);
                return false;
            }
            const FVector Size = ExtractVectorField(Entry, TEXT("size"), Bounds.GetSize());
            Asked.Scale = Size.ComponentMax(FVector(1.0)) / Bounds.GetSize();
            Asked.Local = FBox(Bounds.Min * Asked.Scale, Bounds.Max * Asked.Scale);
        }
        Asked.On = GetJsonStringField(Entry, TEXT("on"), TEXT(""));
        if (Asked.On.IsEmpty())
        {
            Asked.Floor = Floor.Num();
            FItem& Item = Floor.AddDefaulted_GetRef();
            Item.Name = Asked.Name;
            Item.Half = FVector2D(Asked.Local.GetExtent());
            Item.Look = Asked.Mesh ? Asked.Mesh->GetPathName() + Asked.Scale.ToString() : Asked.Actor ? Asked.Actor->GetPathName() : FString();
            Item.Place = Place == TEXT("wall") ? EPlace::Wall : Place == TEXT("corner") ? EPlace::Corner : Place == TEXT("center") ? EPlace::Center : EPlace::Any;
            // access: front (default; true) or side, reached at any one side (false: a chair pulled up to a table).
            const TSharedPtr<FJsonValue> Access = Entry->TryGetField(TEXT("access"));
            Item.bFront = !Access.IsValid() || (Access->Type == EJson::Boolean ? Access->AsBool() : Access->AsString() != TEXT("side"));
        }
    }
    for (const FAsked& Asked : Out)
    {
        if (!Asked.On.IsEmpty() && !Out.ContainsByPredicate([&](const FAsked& Other) { return Other.Name == Asked.On && &Other != &Asked; }))
        {
            Why = FString::Printf(TEXT("'%s' stands on '%s', which is no item."), *Asked.Name, *Asked.On);
            return false;
        }
    }
    if (!ReadHint(Payload, Room, Floor, Hint, Why)) return false;
    // Every stack must come down to a floor piece: a ring of 'on' (a on b, b on a) stands on nothing.
    for (const FAsked& Asked : Out)
    {
        const FAsked* Base = &Asked;
        for (int32 Hops = 0; Base && !Base->On.IsEmpty(); ++Hops)
        {
            if (Hops >= Out.Num())
            {
                Why = FString::Printf(TEXT("'%s' stands on a ring of items that never reaches the floor."), *Asked.Name);
                return false;
            }
            const FString On = Base->On;
            Base = Out.FindByPredicate([&On](const FAsked& Other) { return Other.Name == On; });
        }
    }
    return true;
}
} // namespace McpInterior
