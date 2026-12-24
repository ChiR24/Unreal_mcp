// Copyright (c) 2025 EngineWire Contributors
//
// audit_weather_cycle (McpWeatherCycle.h): a day-cycle sequence sampled across its playback range and judged, writing
// nothing. Rules: resolves (each binding finds its actor or component in the level, and no keyed path steps into an object), sun_path (with a latitude: the sun's turn stands
// where the solar position puts it, within 1 degree of elevation and 2 of azimuth), night (no direct sun while it is down,
// some while it is up), continuous (no channel jumps: a step that stays as large however finely its interval is halved),
// loop (each channel ends where it starts, so the day loops without a seam) and precipitation (in each marked weather
// segment the rain and snow emitters are shown as its state asks).

#include "Domains/Environment/Weather/McpWeatherCycle.h"

#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneBoolSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tracks/MovieSceneVisibilityTrack.h"

namespace McpWeatherCycle
{
namespace
{
struct FTally
{
    TMap<FString, FIntPoint> Rules;
    TArray<TSharedPtr<FJsonValue>> Violations;
    void Note(const TCHAR* Rule, bool bHolds, const FString& Where)
    {
        FIntPoint& Count = Rules.FindOrAdd(Rule, FIntPoint(0, 0));  // FIntPoint() is uninitialised on UE 5.0
        ++Count.X;
        if (bHolds) return;
        ++Count.Y;
        if (Violations.Num() >= 50) return;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("rule"), Rule);
        Row->SetStringField(TEXT("where"), Where);
        Violations.Add(MakeShared<FJsonValueObject>(Row));
    }
};

template <typename TChannel, typename TSection>
const TChannel* FirstChannel(const UMovieSceneTrack* Track, int32 Index = 0)
{
    const TArray<UMovieSceneSection*>& Sections = Track ? Track->GetAllSections() : TArray<UMovieSceneSection*>();
    const TSection* Section = Sections.Num() > 0 ? Cast<TSection>(Sections[0]) : nullptr;
    if (!Section) return nullptr;
    TArrayView<TChannel*> All = const_cast<TSection*>(Section)->GetChannelProxy().template GetChannels<TChannel>();
    return All.IsValidIndex(Index) ? All[Index] : nullptr;
}

// The channels judged, each as a function of the share of the day gone.
struct FScalar
{
    FString Name;
    TFunction<double(double)> At;
    bool bAngle = false;
};
} // namespace

TSharedPtr<FJsonObject> AuditCycle(ULevelSequence& Sequence, UWorld* World, const TSharedPtr<FJsonObject>& Payload)
{
    FTally Tally;
    for (const TCHAR* Rule : {TEXT("resolves"), TEXT("sun_path"), TEXT("night"), TEXT("continuous"), TEXT("loop"), TEXT("precipitation")}) Tally.Rules.Add(Rule, FIntPoint(0, 0));
    UMovieScene* Scene = Sequence.GetMovieScene();
    const TRange<FFrameNumber> Range = Scene->GetPlaybackRange();
    const double Start = Range.GetLowerBoundValue().Value, Span = FMath::Max(1.0, double(Range.GetUpperBoundValue().Value - Range.GetLowerBoundValue().Value));
    const auto Time = [&](double Share) { return FFrameTime::FromDecimal(Start + Span * FMath::Clamp(Share, 0.0, 1.0)); };
    TArray<FScalar> Scalars;
    const FMovieSceneDoubleChannel* Pitch = nullptr;
    const FMovieSceneDoubleChannel* Yaw = nullptr;
    const FMovieSceneFloatChannel* SunPower = nullptr;
    const FMovieSceneBoolChannel* Shown[2] = {nullptr, nullptr}; // rain, snow
    for (int32 Index = 0; Index < Scene->GetPossessableCount(); ++Index)
    {
        const FMovieScenePossessable& Possessable = Scene->GetPossessable(Index);
        const FGuid Guid = Possessable.GetGuid();
        // A component's binding is found through its actor's.
        TArray<UObject*, TInlineAllocator<1>> Found, Parent;
        if (Possessable.GetParent().IsValid()) McpSequenceCinematics::LocateBindingObjects(&Sequence, Possessable.GetParent(), World, Parent);
        McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, Possessable.GetParent().IsValid() ? (Parent.Num() > 0 ? Parent[0] : nullptr) : World, Found);
        Tally.Note(TEXT("resolves"), Found.Num() > 0, FString::Printf(TEXT("'%s' is bound to nothing in the level"), *Possessable.GetName()));
        const AActor* Actor = Found.Num() > 0 ? Cast<AActor>(Found[0]) : nullptr;
        const UClass* Class = Possessable.GetPossessedObjectClass();
        const auto Is = [Class](const UClass* Holder, const UClass* Part) { return Class && (Class->IsChildOf(Holder) || Class->IsChildOf(Part)); };
        const FString Role = Is(ADirectionalLight::StaticClass(), UDirectionalLightComponent::StaticClass()) ? TEXT("sun")
                           : Is(ASkyLight::StaticClass(), USkyLightComponent::StaticClass()) ? TEXT("sky")
                           : Is(AExponentialHeightFog::StaticClass(), UExponentialHeightFogComponent::StaticClass()) ? TEXT("fog") : Possessable.GetName();
        const FMovieSceneBinding* Binding = Scene->FindBinding(Guid);
        for (const UMovieSceneTrack* Track : Binding ? Binding->GetTracks() : TArray<UMovieSceneTrack*>())
        {
            if (const UMovieSceneFloatTrack* Float = Cast<UMovieSceneFloatTrack>(Track))
            {
                // A path through an object (an earlier compile's RootComponent.Intensity on the actor) resolves to the
                // pointer itself, and play writes the keyed value over it.
                FString Head;
                const FString Path = Float->GetPropertyPath().ToString();
                const bool bIntoObject = Class && Path.Split(TEXT("."), &Head, nullptr) && FindFProperty<FObjectPropertyBase>(Class, FName(*Head));
                Tally.Note(TEXT("resolves"), !bIntoObject, FString::Printf(TEXT("'%s' keys %s through an object, which play writes over that pointer: compile the cycle again"), *Possessable.GetName(), *Path));
                const FMovieSceneFloatChannel* Channel = FirstChannel<FMovieSceneFloatChannel, UMovieSceneFloatSection>(Float);
                if (!Channel) continue;
                const FString Name = Role + TEXT(".") + Float->GetPropertyName().ToString();
                if (Name == TEXT("sun.Intensity")) SunPower = Channel;
                Scalars.Add({Name, [Channel, Time](double Share) { float V = 0.f; Channel->Evaluate(Time(Share), V); return double(V); }});
            }
            else if (Cast<UMovieScene3DTransformTrack>(Track) && Role == TEXT("sun"))
            {
                Pitch = FirstChannel<FMovieSceneDoubleChannel, UMovieScene3DTransformSection>(Track, 4);
                Yaw = FirstChannel<FMovieSceneDoubleChannel, UMovieScene3DTransformSection>(Track, 5);
            }
            else if (Cast<UMovieSceneVisibilityTrack>(Track) && Actor)
            {
                const int32 Kind = Actor->Tags.Contains(TEXT("mcp.weather.rain")) ? 0 : Actor->Tags.Contains(TEXT("mcp.weather.snow")) ? 1 : INDEX_NONE;
                if (Kind != INDEX_NONE) Shown[Kind] = FirstChannel<FMovieSceneBoolChannel, UMovieSceneBoolSection>(Track);
            }
        }
    }
    const auto Eval = [&Time](const FMovieSceneDoubleChannel* Channel, double Share) { double V = 0.0; if (Channel) Channel->Evaluate(Time(Share), V); return V; };
    if (Pitch) Scalars.Add({TEXT("sun.pitch"), [&, Pitch](double Share) { return Eval(Pitch, Share); }, true});
    if (Yaw) Scalars.Add({TEXT("sun.yaw"), [&, Yaw](double Share) { return Eval(Yaw, Share); }, true});
    const int32 Samples = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("samples"), 97.0)), 25, 1000);
    const bool bModel = Payload->HasField(TEXT("latitude"));
    const double Latitude = GetJsonNumberField(Payload, TEXT("latitude"), 45.0);
    const int32 DayOfYear = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("dayOfYear"), 172.0)), 1, 365);
    double MaxPower = 0.0;
    for (int32 K = 0; K < Samples && SunPower; ++K) MaxPower = FMath::Max(MaxPower, Scalars.FindByPredicate([](const FScalar& S) { return S.Name == TEXT("sun.Intensity"); })->At(double(K) / (Samples - 1)));
    for (int32 K = 0; K < Samples && Pitch; ++K)
    {
        const double Share = double(K) / (Samples - 1), Hour = 24.0 * Share;
        const double Elevation = -Eval(Pitch, Share);
        const double Azimuth = FMath::Fmod(Eval(Yaw, Share) - 180.0 + 720.0, 360.0);
        if (bModel)
        {
            const FSun Want = SunAt(Latitude, DayOfYear, Hour);
            const double Off = FMath::Abs(Elevation - Want.ElevationDeg), Turned = FMath::Abs(FMath::FindDeltaAngleDegrees(Azimuth, Want.AzimuthDeg));
            Tally.Note(TEXT("sun_path"), Off <= 1.0 && (Want.ElevationDeg <= 3.0 || Turned <= 2.0),
                       FString::Printf(TEXT("at %.2f h the sun stands at %.1f/%.1f degrees, the solar position %.1f/%.1f"), Hour, Elevation, Azimuth, Want.ElevationDeg, Want.AzimuthDeg));
        }
        if (SunPower)
        {
            float Power = 0.f;
            SunPower->Evaluate(Time(Share), Power);
            const bool bHolds = Elevation < -0.5 ? Power <= 1e-3 * MaxPower + 1e-6 : Elevation > 3.0 ? Power > 0.f : true;
            Tally.Note(TEXT("night"), bHolds, FString::Printf(TEXT("at %.2f h the sun is %.1f degrees %s the horizon and lights at %.3f"), Hour, FMath::Abs(Elevation), Elevation < 0 ? TEXT("below") : TEXT("above"), Power));
        }
    }
    for (const FScalar& Scalar : Scalars)
    {
        double Lo = TNumericLimits<double>::Max(), Hi = TNumericLimits<double>::Lowest();
        for (int32 K = 0; K < Samples; ++K) { const double V = Scalar.At(double(K) / (Samples - 1)); Lo = FMath::Min(Lo, V); Hi = FMath::Max(Hi, V); }
        const double Size = FMath::Max(Hi - Lo, Scalar.bAngle ? 1.0 : 1e-6);
        int32 Jumps = 0;
        for (int32 K = 0; K + 1 < Samples; ++K)
        {
            double A = double(K) / (Samples - 1), B = double(K + 1) / (Samples - 1);
            const double Step = FMath::Abs(Scalar.At(B) - Scalar.At(A));
            if (Step <= 0.05 * Size) continue;
            for (int32 Halving = 0; Halving < 10; ++Halving)
            {
                const double M = 0.5 * (A + B);
                (FMath::Abs(Scalar.At(M) - Scalar.At(A)) >= FMath::Abs(Scalar.At(B) - Scalar.At(M)) ? B : A) = M;
            }
            Jumps += FMath::Abs(Scalar.At(B) - Scalar.At(A)) > 0.5 * Step ? 1 : 0;
        }
        Tally.Note(TEXT("continuous"), Jumps == 0, FString::Printf(TEXT("%s jumps %d time(s)"), *Scalar.Name, Jumps));
        const double Seam = Scalar.bAngle ? FMath::Abs(FMath::FindDeltaAngleDegrees(Scalar.At(0.0), Scalar.At(1.0))) : FMath::Abs(Scalar.At(1.0) - Scalar.At(0.0));
        Tally.Note(TEXT("loop"), Scalar.bAngle ? Seam <= 0.5 : Seam <= 0.01 * Size + 1e-4, FString::Printf(TEXT("%s ends %.3f from where it starts"), *Scalar.Name, Seam));
    }
    // The weather as marked: each segment judged at its middle, away from the blends.
    TArray<FMovieSceneMarkedFrame> Marks = Scene->GetMarkedFrames().FilterByPredicate([](const FMovieSceneMarkedFrame& Mark) { return Mark.Label.StartsWith(TEXT("weather:")); });
    // Where a mark starts: a mark spans a range where the engine has one (GetStartFrame), one FrameNumber before it.
    const auto At = [](const FMovieSceneMarkedFrame& Mark) {
#if MCP_HAS_MARKED_FRAME_RANGE
        return Mark.GetStartFrame();
#else
        return Mark.FrameNumber;
#endif
    };
    Marks.Sort([&At](const FMovieSceneMarkedFrame& A, const FMovieSceneMarkedFrame& B) { return At(A) < At(B); });
    TArray<TSharedPtr<FJsonValue>> States;
    for (int32 Index = 0; Index < Marks.Num(); ++Index)
    {
        const FString Name = Marks[Index].Label.Mid(8);
        States.Add(MakeShared<FJsonValueString>(Name));
        const double From = At(Marks[Index]).Value, To = Index + 1 < Marks.Num() ? At(Marks[Index + 1]).Value : Start + Span;
        const FFrameTime Middle = FFrameTime::FromDecimal(0.5 * (From + To));
        const FLook Look = LookOf(StateNamed(Name));
        for (int32 Kind = 0; Kind < 2; ++Kind)
        {
            bool bShown = false;
            if (!Shown[Kind]) continue;
            Shown[Kind]->Evaluate(Middle, bShown);
            const bool bWant = Kind == 0 ? Look.bRain : Look.bSnow;
            Tally.Note(TEXT("precipitation"), bShown == bWant, FString::Printf(TEXT("the %s segment %s the %s"), *Name, bShown ? TEXT("shows") : TEXT("hides"), Kind == 0 ? TEXT("rain") : TEXT("snow")));
        }
    }
    int32 Failed = 0;
    const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    for (const TPair<FString, FIntPoint>& Rule : Tally.Rules)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("checked"), Rule.Value.X);
        Row->SetNumberField(TEXT("failed"), Rule.Value.Y);
        Rules->SetObjectField(Rule.Key, Row);
        Failed += Rule.Value.Y;
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : !Pitch ? TEXT("inconclusive") : TEXT("pass"));
    Out->SetNumberField(TEXT("failed"), Failed);
    Out->SetNumberField(TEXT("samples"), Samples);
    Out->SetNumberField(TEXT("channels"), Scalars.Num());
    Out->SetArrayField(TEXT("states"), States);
    Out->SetObjectField(TEXT("rules"), Rules);
    Out->SetArrayField(TEXT("violations"), Tally.Violations);
    return Out;
}

bool HandleAuditWeatherCycle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    ULevelSequence* Sequence = Cast<ULevelSequence>(McpLoadAsset(GetJsonStringField(Payload, TEXT("sequencePath"), TEXT(""))));
    if (!World || !Sequence || !Sequence->GetMovieScene())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("sequencePath names no level sequence.") : TEXT("No level is open."), World ? TEXT("INVALID_SEQUENCE") : TEXT("NO_WORLD"));
        return true;
    }
    const TSharedPtr<FJsonObject> Result = AuditCycle(*Sequence, World, Payload);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Audited the day in %s: %s (%d rule(s) broken)."), *Sequence->GetName(),
                                  *Result->GetStringField(TEXT("verdict")), static_cast<int32>(Result->GetNumberField(TEXT("failed")))), Result);
    return true;
}
} // namespace McpWeatherCycle
