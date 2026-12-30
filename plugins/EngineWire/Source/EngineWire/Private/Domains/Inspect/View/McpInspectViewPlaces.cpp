// Copyright (c) 2025 EngineWire Contributors
//
// Where capture_views looks from and to (McpInspectViewSheet.cpp draws it): views given one by one, or places along a route.

#include "Domains/Inspect/View/McpInspectViewSheet.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpInspectHandlers
{
namespace ViewPlaces // named: a unity blob merges files, and anonymous helper names collide
{
constexpr double TurnsToCm = 300.0; // along a route the view turns to what lies this far on: into a corner as one comes up to it

// The point {x, y, z} Value gives, or the place of the actor it names: the middle of what it draws, or where it stands.
bool ReadPlace(UWorld* World, const TSharedPtr<FJsonValue>& Value, bool bMiddle, FVector& Out, FString& OutCode, FString& OutError)
{
    FString Name;
    if (Value.IsValid() && Value->Type == EJson::String && Value->TryGetString(Name))
    {
        const AActor* const Actor = FindActorByNameInWorldForMcp(World, Name, true);
        const FBox Drawn = Actor && bMiddle ? McpPlacement::DrawnBounds(*Actor) : FBox(ForceInit);
        Out = Drawn.IsValid ? Drawn.GetCenter() : Actor ? Actor->GetActorLocation() : FVector::ZeroVector;
        OutCode = TEXT("ACTOR_NOT_FOUND");
        OutError = FString::Printf(TEXT("no actor '%s' in the level"), *Name);
        return Actor != nullptr;
    }
    const FVector Unset(TNumericLimits<double>::Max());
    Out = ReadJsonVector(Value, Unset);
    OutCode = TEXT("INVALID_ARGUMENT");
    OutError = TEXT("a place is a point {x, y, z} or the name of an actor");
    return Out.X < Unset.X && Out.Y < Unset.Y && Out.Z < Unset.Z;
}

FVector PointAt(const TArray<FVector>& Route, double Along)
{
    for (int32 At = 1; At < Route.Num(); ++At)
    {
        const double Leg = FVector::Dist(Route[At - 1], Route[At]);
        if (Along < Leg)
        {
            return FMath::Lerp(Route[At - 1], Route[At], Along / Leg);
        }
        Along -= Leg;
    }
    return Route.Last();
}

// The view one of `views` asks for. Its angle and width are the payload's where it gives none.
bool ReadView(UWorld* World, const FJsonObject& Payload, const TSharedPtr<FJsonValue>& Given, FMcpPlacedView& Out, FString& OutCode, FString& OutError)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    if (Given->TryGetObject(Object))
    {
        Row = *Object;
    }
    FVector From, At;
    const TSharedPtr<FJsonValue> Place = Row->TryGetField(TEXT("location"));
    const TSharedPtr<FJsonValue> Target = Row->TryGetField(TEXT("lookAt"));
    if ((Place.IsValid() && !ReadPlace(World, Place, false, From, OutCode, OutError)) || (Target.IsValid() && !ReadPlace(World, Target, true, At, OutCode, OutError)))
    {
        return false;
    }
    // An actor is looked up once: the views are read again before each picture, and a level holds thousands.
    if (Place.IsValid())
    {
        Row->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(From));
    }
    if (Target.IsValid())
    {
        Row->SetObjectField(TEXT("lookAt"), McpHandlerUtils::VectorToJson(At));
    }
    double Shared = 0.0;
    const FString Camera = GetJsonStringField(Row, TEXT("camera"));
    Row->SetNumberField(TEXT("width"), Payload.TryGetNumberField(TEXT("width"), Shared) ? Shared : 960.0);
    if (Camera.IsEmpty() && !Row->HasField(TEXT("fov")))
    {
        Row->SetNumberField(TEXT("fov"), Payload.TryGetNumberField(TEXT("fov"), Shared) ? Shared : 90.0);
    }
    if (Camera.IsEmpty() && (Target.IsValid() || Row->HasField(TEXT("rotation"))))
    {
        // An axis left out is level, not the viewport's; lookAt turns it below.
        Row->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(ExtractRotatorField(Row, TEXT("rotation"), FRotator::ZeroRotator)));
    }
    Out.Name = GetJsonStringField(Row, TEXT("name"), Camera);
    if (!McpLook::ReadView(World, Row, Out.View, OutCode, OutError))
    {
        return false;
    }
    Out.View.Rotation = Target.IsValid() ? (At - Out.View.Location).Rotation() : Out.View.Rotation;
    return true;
}

bool ReadRoute(UWorld* World, const TSharedPtr<FJsonObject>& Payload, const TArray<TSharedPtr<FJsonValue>>& Places, TArray<FMcpPlacedView>& Out, FString& OutCode, FString& OutError)
{
    TArray<FVector> Route;
    TArray<TSharedPtr<FJsonValue>> Found;
    double Length = 0.0;
    for (const TSharedPtr<FJsonValue>& Place : Places)
    {
        FVector At;
        if (!ReadPlace(World, Place, false, At, OutCode, OutError))
        {
            OutError = FString::Printf(TEXT("route, place %d: %s"), Route.Num() + 1, *OutError);
            return false;
        }
        Found.Add(MakeShared<FJsonValueObject>(McpHandlerUtils::VectorToJson(At)));
        At.Z += GetJsonNumberField(Payload, TEXT("eyeHeightCm"), 0.0);
        Length += Route.Num() > 0 ? FVector::Dist(Route.Last(), At) : 0.0;
        Route.Add(At);
    }
    Payload->SetArrayField(TEXT("route"), Found); // Places is gone with this
    const FString Look = GetJsonStringField(Payload, TEXT("look"), TEXT("ahead"));
    const bool bBack = Look.Equals(TEXT("back"), ESearchCase::IgnoreCase), bBoth = Look.Equals(TEXT("both"), ESearchCase::IgnoreCase);
    const int32 Count = GetJsonIntField(Payload, TEXT("count"), 12);
    // mcp-cap: input (refused with an error that names the limit)
    if (Length < 1.0 || Count < 2 || Count > McpMaxPlacedViews || !(bBack || bBoth || Look.Equals(TEXT("ahead"), ESearchCase::IgnoreCase)))
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        OutError = FString::Printf(TEXT("route takes two places or more that lie apart, in the order they are passed, count 2 to %d places along it, and look ahead, back or both"), McpMaxPlacedViews);
        return false;
    }
    const TSharedPtr<FJsonObject> Start = MakeShared<FJsonObject>();
    Start->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Route[0]));
    Start->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(FRotator::ZeroRotator));
    FMcpPlacedView Each;
    if (!ReadView(World, *Payload, MakeShared<FJsonValueObject>(Start), Each, OutCode, OutError))
    {
        return false;
    }
    const double Step = FMath::Min(TurnsToCm, Length);
    for (int32 At = 0; At < Count; ++At)
    {
        const double Along = Length * At / (Count - 1);
        const double From = FMath::Min(Along, Length - Step); // at its end one looks on the way one came
        const FVector Way = PointAt(Route, From + Step) - PointAt(Route, From);
        Each.View.Location = PointAt(Route, Along);
        for (const bool bTurned : {false, true})
        {
            if (bBoth || bTurned == bBack)
            {
                Each.View.Rotation = (bTurned ? -Way : Way).Rotation();
                Each.Name = FString::Printf(TEXT("%.1f m%s"), Along / 100.0, bTurned ? TEXT(" back") : TEXT(""));
                Out.Add(Each);
            }
        }
    }
    return true;
}
} // namespace ViewPlaces

bool McpReadPlacedViews(UWorld* World, const TSharedPtr<FJsonObject>& Payload, TArray<FMcpPlacedView>& Out, FString& OutCode, FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* Views = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Places = nullptr;
    Payload->TryGetArrayField(TEXT("views"), Views);
    Payload->TryGetArrayField(TEXT("route"), Places);
    for (int32 At = 0; Views && At < Views->Num(); ++At)
    {
        if (!ViewPlaces::ReadView(World, *Payload, (*Views)[At], Out.AddDefaulted_GetRef(), OutCode, OutError))
        {
            OutError = FString::Printf(TEXT("views, number %d: %s"), At + 1, *OutError);
            return false;
        }
    }
    if (Places && !ViewPlaces::ReadRoute(World, Payload, *Places, Out, OutCode, OutError))
    {
        return false;
    }
    // mcp-cap: input (refused with an error that names the limit)
    if (Out.Num() == 0 || Out.Num() > McpMaxPlacedViews)
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        OutError = Out.Num() == 0 ? FString(TEXT("give views (each a location with lookAt or rotation, or a camera), or a route of places to look along"))
                                  : FString::Printf(TEXT("that makes %d pictures and a sheet holds %d: give fewer views or a smaller count (look both takes two at each place)"), Out.Num(), McpMaxPlacedViews);
        return false;
    }
    return true;
}
} // namespace McpInspectHandlers
