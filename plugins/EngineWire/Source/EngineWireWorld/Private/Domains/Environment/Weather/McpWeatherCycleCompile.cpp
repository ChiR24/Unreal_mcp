// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_weather_cycle (McpWeatherCycle.h): the day modelled, keyed onto a level sequence (the sun's
// turn on a rotation-only transform section, its intensity and temperature, the sky light, the height fog, the rain and
// snow emitters' visibility; each segment's state a marked frame), played looping in game by a level sequence actor, in
// one undo step, and proved by audit_weather_cycle. The tracks it owns are written afresh each time.

#include "Domains/Environment/Weather/McpWeatherCycle.h"

#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "LevelSequence.h"
#include "Domains/Environment/Weather/McpWeatherTrackOwner.h"
#include "LevelSequenceActor.h"
#include "MovieScene.h"
#include "Safety/McpSafeOperationsAssetSave.h"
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
template <typename T>
T* Named(UWorld* World, const FString& Name, TFunctionRef<bool(T*)> Prefer)
{
    if (!Name.IsEmpty()) return Cast<T>(FindActorByNameInWorldForMcp(World, Name, true));
    T* First = nullptr;
    for (TActorIterator<T> It(World); It; ++It)
    {
        if (Prefer(*It)) return *It;
        First = First ? First : *It;
    }
    return First;
}

// A float property track of the actor binding's light or fog, replaced by one that spans the day. The property is its
// component's, so the track goes on the component's own binding; an earlier compile's track of it on the actor's
// binding (a path through RootComponent, which play wrote over the actor's RootComponent pointer) goes too.
FMovieSceneFloatChannel* FreshFloat(ULevelSequence& Sequence, const FGuid& ActorGuid, const TCHAR* Name, FFrameNumber End)
{
    UMovieScene& Scene = *Sequence.GetMovieScene();
    FString Path = Name, Error;
    FGuid Guid;
    McpSequenceCinematics::FNewBinding Made;
    const FProperty* Property = McpSequenceCinematics::ResolveBoundProperty(&Sequence, ActorGuid, Path, Guid, Made, Error);
    if (!Property || !Property->IsA<FFloatProperty>()) return nullptr;
    Made.Keep();
    // Found by property name, not FindTrack's path: the actor binding's tracks have the path RootComponent.<name>, and
    // each of those compiles added another, its earlier one never found.
    TArray<UMovieSceneFloatTrack*> Old;
    for (const FGuid& Each : {ActorGuid, Guid})
    {
        const FMovieSceneBinding* Binding = Scene.FindBinding(Each);
        for (UMovieSceneTrack* Track : Binding ? Binding->GetTracks() : TArray<UMovieSceneTrack*>())
        {
            UMovieSceneFloatTrack* Float = Cast<UMovieSceneFloatTrack>(Track);
            if (Float && Float->GetPropertyName() == Property->GetFName()) Old.AddUnique(Float);
        }
    }
    for (UMovieSceneFloatTrack* Track : Old) Scene.RemoveTrack(*Track);
    UMovieSceneFloatTrack* Track = Scene.AddTrack<UMovieSceneFloatTrack>(Guid);
    if (!Track) return nullptr;
    Track->SetPropertyNameAndPath(Property->GetFName(), Path);
    UMovieSceneFloatSection* Section = Cast<UMovieSceneFloatSection>(Track->CreateNewSection());
    if (!Section) return nullptr;
    Section->SetRange(TRange<FFrameNumber>(0, End + 1));
    Track->AddSection(*Section);
    return Section->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0);
}

FMovieSceneBoolChannel* FreshVisibility(UMovieScene& Scene, const FGuid& Guid, FFrameNumber End)
{
    if (UMovieSceneVisibilityTrack* Old = Scene.FindTrack<UMovieSceneVisibilityTrack>(Guid)) Scene.RemoveTrack(*Old);
    UMovieSceneVisibilityTrack* Track = Scene.AddTrack<UMovieSceneVisibilityTrack>(Guid);
    if (!Track) return nullptr;
    Track->SetPropertyNameAndPath(TEXT("bHidden"), TEXT("bHidden"));
    UMovieSceneBoolSection* Section = Cast<UMovieSceneBoolSection>(Track->CreateNewSection());
    if (!Section) return nullptr;
    Section->SetRange(TRange<FFrameNumber>(0, End + 1));
    Track->AddSection(*Section);
    return Section->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
}

void Key(FMovieSceneFloatChannel* Channel, FFrameNumber Frame, double Value)
{
    if (!Channel) return;
    FMovieSceneFloatValue Value_(static_cast<float>(Value));
    Value_.InterpMode = RCIM_Linear; // linear: a light keyed off at the horizon never dips below it between keys
    Channel->GetData().UpdateOrAddKey(Frame, Value_);
}

bool ReadSpec(const TSharedPtr<FJsonObject>& Payload, FCycleSpec& Spec, FString& Why)
{
    Spec.LatitudeDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("latitude"), 45.0), -89.0, 89.0);
    Spec.DayOfYear = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("dayOfYear"), 172.0)), 1, 365);
    // A whole number of segments a day.
    const double Asked = FMath::Clamp(GetJsonNumberField(Payload, TEXT("segmentHours"), 3.0), 1.0, 24.0);
    Spec.SegmentHours = 24.0 / FMath::Max(1, FMath::RoundToInt(24.0 / Asked));
    Spec.BlendHours = FMath::Clamp(GetJsonNumberField(Payload, TEXT("blendHours"), 1.0), 0.0, Spec.SegmentHours);
    Spec.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
    Spec.Persistence = FMath::Clamp(GetJsonNumberField(Payload, TEXT("persistence"), 0.6), 0.0, 1.0);
    for (const TPair<const TCHAR*, TArray<EState>*>& List : {TPair<const TCHAR*, TArray<EState>*>(TEXT("schedule"), &Spec.Schedule), TPair<const TCHAR*, TArray<EState>*>(TEXT("states"), &Spec.Allowed)})
    {
        for (const FString& Name : McpGetStringListField(Payload, List.Key, TEXT("")))
        {
            const EState State = StateNamed(Name);
            if (State == EState::Count)
            {
                Why = FString::Printf(TEXT("%s names '%s': the states are clear, overcast, rain, storm, fog and snow."), List.Key, *Name);
                return false;
            }
            List.Value->Add(State);
        }
    }
    return true;
}
} // namespace

bool HandleCompileWeatherCycle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Fail = [&](const FString& Why, const FString& Code) { Bridge.SendAutomationError(Socket, RequestId, Why, Code); return true; };
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World) return Fail(TEXT("No level is open."), TEXT("NO_WORLD"));
    FCycleSpec Spec;
    FString Why;
    if (!ReadSpec(Payload, Spec, Why)) return Fail(Why, TEXT("INVALID_ARGUMENT"));
    ADirectionalLight* Sun = Named<ADirectionalLight>(World, GetJsonStringField(Payload, TEXT("sunActor"), TEXT("")), [](ADirectionalLight* Light) {
        const UDirectionalLightComponent* Part = Cast<UDirectionalLightComponent>(Light->GetLightComponent());
        return Part && Part->IsUsedAsAtmosphereSunLight();
    });
    if (!Sun) return Fail(TEXT("The level has no directional light to be the sun: add one (build_environment create_atmosphere_actor kind sky_sphere) or name it in sunActor."), TEXT("SUN_NOT_FOUND"));
    ASkyLight* Sky = Named<ASkyLight>(World, GetJsonStringField(Payload, TEXT("skyLightActor"), TEXT("")), [](ASkyLight*) { return true; });
    AExponentialHeightFog* Fog = Named<AExponentialHeightFog>(World, GetJsonStringField(Payload, TEXT("fogActor"), TEXT("")), [](AExponentialHeightFog*) { return true; });
    AActor* Rain = nullptr;
    AActor* Snow = nullptr;
    for (const TPair<const TCHAR*, AActor**>& One : {TPair<const TCHAR*, AActor**>(TEXT("rainActor"), &Rain), TPair<const TCHAR*, AActor**>(TEXT("snowActor"), &Snow)})
    {
        const FString Name = GetJsonStringField(Payload, One.Key, TEXT(""));
        *One.Value = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, true);
        if (!Name.IsEmpty() && !*One.Value) return Fail(FString::Printf(TEXT("%s names no actor '%s'."), One.Key, *Name), TEXT("ACTOR_NOT_FOUND"));
    }
    ULightComponent* SunLight = Sun->GetLightComponent();
    if (!SunLight) return Fail(FString::Printf(TEXT("%s has no light component to drive."), *Sun->GetActorLabel()), TEXT("INVALID_ARGUMENT"));
    Spec.SunLux = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("sunLux"), SunLight->Intensity));
    Spec.SkyIntensity = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("skyIntensity"), Sky && Sky->GetLightComponent() ? Sky->GetLightComponent()->Intensity : 1.0));

    const FString Path = GetJsonStringField(Payload, TEXT("sequencePath"), TEXT(""));
    if (!Path.StartsWith(TEXT("/"))) return Fail(TEXT("sequencePath names the level sequence to write, such as /Game/Weather/LS_Day."), TEXT("INVALID_ARGUMENT"));
    const double DayLength = FMath::Clamp(GetJsonNumberField(Payload, TEXT("dayLengthSeconds"), 600.0), 10.0, 86400.0);
    // The hour play starts at, so the day can begin where the level's other clocks do (a crowd schedule's startHour).
    const double StartHour = FMath::Fmod(FMath::Clamp(GetJsonNumberField(Payload, TEXT("startHour"), 0.0), 0.0, 24.0), 24.0);
    const TArray<EState> Day = States(Spec);
    double Sunrise = -1.0, Sunset = -1.0;
    const TArray<double> Hours = KeyHours(Spec, Day.Num(), GetJsonNumberField(Payload, TEXT("keyMinutes"), 30.0), Sunrise, Sunset);

    ULevelSequence* Sequence = Cast<ULevelSequence>(McpLoadAsset(Path));
    FString CreateError, CreateCode;
    if (!Sequence) Sequence = McpSequence::CreateSequenceAsset(FPackageName::GetShortName(Path), FPackageName::GetLongPackagePath(Path), CreateError, CreateCode);
    UMovieScene* Scene = Sequence ? Sequence->GetMovieScene() : nullptr;
    if (!Scene) return Fail(CreateError.IsEmpty() ? FString::Printf(TEXT("No level sequence could be made at '%s'."), *Path) : CreateError, CreateCode.IsEmpty() ? TEXT("CREATE_ASSET_FAILED") : *CreateCode);
    if (!CanReplaceCycle(*Scene)) return Fail(TEXT("Sequence contains tracks or marks not owned by weather. Choose a new sequencePath."), TEXT("SEQUENCE_IN_USE"));
    TArray<UObject*> Touched = {Sequence, Scene, Sun};
    for (AActor* Actor : TArray<AActor*>{Sky, Fog, Rain, Snow}) if (Actor) Touched.Add(Actor);
    // The light components themselves change (mobility, temperature, real-time capture): recorded with their actors, so
    // the undo step puts those back too.
    Touched.Add(SunLight);
    if (Sky && Sky->GetLightComponent()) Touched.Add(Sky->GetLightComponent());
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Weather Cycle")), EMcpMutationDurability::EditorStateOnly, Touched);
    if (!Transaction.IsRecordingUndo()) return Fail(Transaction.GetRefusalDetail(), Transaction.GetRefusalCode());

    // The day at 30 frames a second of play, its length the day's.
    Scene->SetDisplayRate(FFrameRate(30, 1));
    const FFrameRate Ticks = Scene->GetTickResolution();
    const FFrameNumber End = Ticks.AsFrameNumber(DayLength);
    Scene->SetPlaybackRange(TRange<FFrameNumber>(0, End));
    const auto FrameAt = [&](double Hour) { return Ticks.AsFrameNumber(DayLength * Hour / 24.0); };
    // A dynamic sun moves and lights by temperature; the sky light follows the sky as it changes.
    SunLight->SetMobility(EComponentMobility::Movable);
    SunLight->bUseTemperature = true;
    if (Sky && Sky->GetLightComponent())
    {
        Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        Sky->GetLightComponent()->bRealTimeCapture = true;
    }
    if (Rain) Rain->Tags.AddUnique(TEXT("mcp.weather.rain"));
    if (Snow) Snow->Tags.AddUnique(TEXT("mcp.weather.snow"));

    const FGuid SunId = McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Sun);
    if (UMovieScene3DTransformTrack* Old = Scene->FindTrack<UMovieScene3DTransformTrack>(SunId)) Scene->RemoveTrack(*Old);
    UMovieScene3DTransformTrack* Turn = Scene->AddTrack<UMovieScene3DTransformTrack>(SunId);
    UMovieScene3DTransformSection* Turned = Turn ? Cast<UMovieScene3DTransformSection>(Turn->CreateNewSection()) : nullptr;
    if (!Turned) { Transaction.TakeBack(); return Fail(TEXT("The sun could not be bound to the sequence."), TEXT("BIND_FAILED")); }
    Turned->SetRange(TRange<FFrameNumber>(0, End + 1));
    Turned->SetMask(FMovieSceneTransformMask(EMovieSceneTransformChannel::Rotation));
    Turn->AddSection(*Turned);
    TArrayView<FMovieSceneDoubleChannel*> Rotation = Turned->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
    FMovieSceneFloatChannel* SunPower = FreshFloat(*Sequence, SunId, TEXT("Intensity"), End);
    FMovieSceneFloatChannel* SunWarmth = FreshFloat(*Sequence, SunId, TEXT("Temperature"), End);
    const FGuid SkyId = Sky ? McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Sky) : FGuid();
    FMovieSceneFloatChannel* SkyPower = Sky ? FreshFloat(*Sequence, SkyId, TEXT("Intensity"), End) : nullptr;
    FMovieSceneFloatChannel* FogDensity = Fog ? FreshFloat(*Sequence, McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Fog), TEXT("FogDensity"), End) : nullptr;
    FMovieSceneBoolChannel* RainShown = Rain ? FreshVisibility(*Scene, McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Rain), End) : nullptr;
    FMovieSceneBoolChannel* SnowShown = Snow ? FreshVisibility(*Scene, McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Snow), End) : nullptr;
    if (Rotation.Num() < 6 || !SunPower || !SunWarmth || (Sky && !SkyPower) || (Fog && !FogDensity) || (Rain && !RainShown) || (Snow && !SnowShown)) {
        Transaction.TakeBack(); return Fail(TEXT("A weather channel could not be bound."), TEXT("BIND_FAILED"));
    }
    double Yaw = 0.0;
    for (int32 Index = 0; Index < Hours.Num(); ++Index)
    {
        const FSample At = SampleAt(Spec, Day, Hours[Index]);
        const FFrameNumber Frame = FrameAt(Hours[Index]);
        // The light points away from the sun; its yaw unwrapped so the turn never spins back through a whole circle.
        const double Want = At.Sun.AzimuthDeg + 180.0;
        Yaw = Index == 0 ? Want : Yaw + FMath::FindDeltaAngleDegrees(Yaw, Want);
        const double Values[3] = {0.0, -At.Sun.ElevationDeg, Yaw};
        for (int32 Axis = 0; Axis < 3 && Rotation.Num() >= 6; ++Axis)
        {
            FMovieSceneDoubleValue Value(Values[Axis]);
            Value.InterpMode = RCIM_Cubic;
            Rotation[3 + Axis]->GetData().UpdateOrAddKey(Frame, Value);
        }
        Key(SunPower, Frame, At.SunIntensity);
        Key(SunWarmth, Frame, At.Temperature);
        Key(SkyPower, Frame, At.SkyIntensity);
        Key(FogDensity, Frame, At.FogDensity);
        if (RainShown) RainShown->GetData().UpdateOrAddKey(Frame, At.bRain);
        if (SnowShown) SnowShown->GetData().UpdateOrAddKey(Frame, At.bSnow);
    }
    for (int32 Axis = 3; Axis < 6 && Rotation.Num() >= 6; ++Axis) Rotation[Axis]->AutoSetTangents();
    // Each segment's state, marked where it starts.
    for (int32 Index = Scene->GetMarkedFrames().Num() - 1; Index >= 0; --Index)
    {
        if (Scene->GetMarkedFrames()[Index].Label.StartsWith(TEXT("weather:"))) Scene->DeleteMarkedFrame(Index);
    }
    TArray<TSharedPtr<FJsonValue>> Segments;
    for (int32 Index = 0; Index < Day.Num(); ++Index)
    {
        FMovieSceneMarkedFrame Mark(FrameAt(Spec.SegmentHours * Index));
        Mark.Label = FString(TEXT("weather:")) + StateName(Day[Index]);
        Scene->AddMarkedFrame(Mark);
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("state"), StateName(Day[Index]));
        Row->SetNumberField(TEXT("fromHour"), Spec.SegmentHours * Index);
        Row->SetNumberField(TEXT("toHour"), Spec.SegmentHours * (Index + 1));
        Segments.Add(MakeShared<FJsonValueObject>(Row));
    }
    Scene->Modify();
    // Played looping from the start of play, entering the day at startHour; each loop then runs the whole day.
    FString PlayerName;
    if (GetJsonBoolField(Payload, TEXT("playInGame"), true))
    {
        const FString Label = FPackageName::GetShortName(Path) + TEXT("_Player");
        ALevelSequenceActor* Player = Cast<ALevelSequenceActor>(FindActorByNameInWorldForMcp(World, Label, true));
        if (Player && !Player->Tags.Contains(WeatherPlayerKey(*Sequence))) { Transaction.TakeBack(); return Fail(TEXT("The player name is already in use."), TEXT("ACTOR_NAME_TAKEN")); }
        Player = Player ? Player : World->SpawnActor<ALevelSequenceActor>(ALevelSequenceActor::StaticClass(), FTransform::Identity);
        if (!Player) { Transaction.TakeBack(); return Fail(TEXT("Weather player spawn failed."), TEXT("SPAWN_FAILED")); }
        {
            Player->Modify();
            Player->Tags.AddUnique(WeatherPlayerKey(*Sequence));
            Player->SetActorLabel(Label);
            Player->SetSequence(Sequence);
            Player->PlaybackSettings.bAutoPlay = true;
            Player->PlaybackSettings.LoopCount.Value = -1;
            Player->PlaybackSettings.StartTime = static_cast<float>(DayLength * StartHour / 24.0);
            PlayerName = Label;
        }
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // Written before the save, which no undo takes back: the step holds the level and the sequence, and only its file keeps the day.
    Transaction.DescribeInto(Result);
    MarkCycle(*Scene);
    if (!CanReplaceCycle(*Scene) || !McpSafeAssetSave(Sequence)) { Transaction.TakeBack(); return Fail(TEXT("Weather sequence could not be committed. Check the level and sequence before retrying."), TEXT("SAVE_FAILED")); }
    Result->SetStringField(TEXT("sequencePath"), Sequence->GetPathName());
    Result->SetArrayField(TEXT("segments"), Segments);
    Result->SetNumberField(TEXT("keys"), Hours.Num());
    if (Sunrise >= 0.0) Result->SetNumberField(TEXT("sunriseHour"), FMath::RoundToDouble(Sunrise * 100.0) / 100.0);
    if (Sunset >= 0.0) Result->SetNumberField(TEXT("sunsetHour"), FMath::RoundToDouble(Sunset * 100.0) / 100.0);
    if (!PlayerName.IsEmpty()) Result->SetStringField(TEXT("player"), PlayerName);
    if (!PlayerName.IsEmpty()) Result->SetNumberField(TEXT("startHour"), StartHour);
    const TSharedPtr<FJsonObject> Proof = AuditCycle(*Sequence, World, Payload);
    Result->SetObjectField(TEXT("proof"), Proof);
    Result->SetStringField(TEXT("verdict"), Proof->GetStringField(TEXT("verdict")));
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Keyed a %.0f s day of %d weather segment(s) onto %s; proof %s."), DayLength, Day.Num(),
                                  *Sequence->GetName(), *Proof->GetStringField(TEXT("verdict"))), Result);
    return true;
}
} // namespace McpWeatherCycle
