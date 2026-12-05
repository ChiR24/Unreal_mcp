// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's bindings reader (McpSeqAudit.h). A possessable is looked for in the open level as the sequence
// resolves it; one under a spawnable or held by a custom binding (5.5+: spawnable or replaceable, found by reading the
// sequence's binding references by name) is made at play time and not looked for. Every sequence the root nests,
// cinematic shots too, is exported once; rule set sequence walks them as playback nests them.

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneSubTrack.h"

namespace McpSeqAudit
{
namespace
{
constexpr int64 OpenLow = -(int64(1) << 62);
constexpr int64 OpenHigh = int64(1) << 62;
// The custom binding object a 5.5+ sequence holds for Guid, read by name; null on older engines or a plain locator.
UObject* CustomBinding(const ULevelSequence& Sequence, const FGuid& Guid)
{
    const FStructProperty* Refs = CastField<FStructProperty>(ULevelSequence::StaticClass()->FindPropertyByName(TEXT("BindingReferences")));
    const FArrayProperty* Sorted = Refs ? CastField<FArrayProperty>(Refs->Struct->FindPropertyByName(TEXT("SortedReferences"))) : nullptr;
    const FStructProperty* Row = Sorted ? CastField<FStructProperty>(Sorted->Inner) : nullptr;
    const FStructProperty* Id = Row ? CastField<FStructProperty>(Row->Struct->FindPropertyByName(TEXT("ID"))) : nullptr;
    const FObjectPropertyBase* Custom = Row ? CastField<FObjectPropertyBase>(Row->Struct->FindPropertyByName(TEXT("CustomBinding"))) : nullptr;
    if (!Id || !Custom || Id->Struct != TBaseStructure<FGuid>::Get())
    {
        return nullptr;
    }
    FScriptArrayHelper Array(Sorted, Sorted->ContainerPtrToValuePtr<void>(Refs->ContainerPtrToValuePtr<void>(&Sequence)));
    for (int32 Index = 0; Index < Array.Num(); ++Index)
    {
        if (*Id->ContainerPtrToValuePtr<FGuid>(Array.GetRawPtr(Index)) == Guid)
        {
            return Custom->GetObjectPropertyValue_InContainer(Array.GetRawPtr(Index));
        }
    }
    return nullptr;
}

// A binding that spawns its object from a template: a spawnable, or a custom spawnable binding (what CreateSpawnable
// makes from 5.5), which keeps its template in ActorTemplate. Null there spawns nothing.
bool FromTemplate(const ULevelSequence& Sequence, UMovieScene& Scene, const FGuid& Guid)
{
    const UObject* Custom = Scene.FindSpawnable(Guid) ? nullptr : CustomBinding(Sequence, Guid);
    return Scene.FindSpawnable(Guid) || (Custom && FindFProperty<FObjectPropertyBase>(Custom->GetClass(), TEXT("ActorTemplate")));
}

bool IsCamera(const UObject* Object)
{
    const AActor* Actor = Cast<AActor>(Object);
    return Object && (Object->IsA<UCameraComponent>() || (Actor && Actor->FindComponentByClass<UCameraComponent>()) ||
                      (Object->IsA<UClass>() && Cast<UClass>(Object)->IsChildOf(ACameraActor::StaticClass())));
}

FString Frames(const TRange<FFrameNumber>& Range)
{
    return FString::Printf(TEXT("%d-%d"), Range.GetLowerBoundValue().Value, Range.GetUpperBoundValue().Value);
}

FString BindingName(UMovieScene& Scene, const FGuid& Guid)
{
    const FMovieScenePossessable* Possessable = Scene.FindPossessable(Guid);
    const FMovieSceneSpawnable* Spawnable = Possessable ? nullptr : Scene.FindSpawnable(Guid);
    return Possessable ? Possessable->GetName() : Spawnable ? Spawnable->GetName() : Guid.ToString();
}

int32 StartOf(const UMovieSceneSection& Section)
{
    return Section.HasStartFrame() ? Section.GetInclusiveStartFrame().Value : 0;
}

// A range as [lo, hi): an inclusive lower or exclusive upper end is its value, the other kind one past it.
FMcpInt64Point Normal(const TRange<FFrameNumber>& Range)
{
    const TRangeBound<FFrameNumber>& Lo = Range.GetLowerBound();
    const TRangeBound<FFrameNumber>& Hi = Range.GetUpperBound();
    return FMcpInt64Point(Lo.IsOpen() ? OpenLow : Lo.GetValue().Value + (Lo.IsExclusive() ? 1 : 0),
                       Hi.IsOpen() ? OpenHigh : Hi.GetValue().Value + (Hi.IsInclusive() ? 1 : 0));
}

struct FExporter
{
    UWorld* World = nullptr;
    FRead& Read;

    void Add(const TCHAR* Relation, std::initializer_list<McpDatalog::FValue> Values)
    {
        Read.Facts.Add(Relation, Values);
    }

    // What the binding stands for: the object it finds in the level, a spawnable's template, else null. bMade:
    // it is made at play time (a spawnable, a custom binding, or under one), so null is not a miss.
    UObject* Bound(ULevelSequence& Sequence, UMovieScene& Scene, const FGuid& Guid, bool& bMade)
    {
        bMade = false;
        if (FMovieSceneSpawnable* Spawnable = Scene.FindSpawnable(Guid))
        {
            bMade = true;
            return Spawnable->GetObjectTemplate();
        }
        if (UObject* Custom = CustomBinding(Sequence, Guid))
        {
            bMade = true;
            const FObjectPropertyBase* Template = FindFProperty<FObjectPropertyBase>(Custom->GetClass(), TEXT("ActorTemplate"));
            return Template ? Template->GetObjectPropertyValue_InContainer(Custom) : Custom;
        }
        const FMovieScenePossessable* Possessable = Scene.FindPossessable(Guid);
        if (Possessable && Possessable->GetParent().IsValid())
        {
            bool bParentMade = false;
            Bound(Sequence, Scene, Possessable->GetParent(), bParentMade);
            bMade = bParentMade;
        }
        TArray<UObject*, TInlineAllocator<1>> Found;
        if (World && !bMade)
        {
            McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, World, Found);
        }
        return Found.Num() > 0 ? Found[0] : nullptr;
    }

    void Tracks(int32 Q, int32 B, int32 T, const UMovieSceneTrack* Track)
    {
        using McpDatalog::FValue;
        if (!Track)
        {
            return;
        }
        Read.Tracks.Add(FIntVector4(Q, B, T, -1), Track->GetDisplayName().ToString());
        const TArray<UMovieSceneSection*>& Sections = Track->GetAllSections();
        Add(TEXT("track"), {FValue::Number(Q), FValue::Number(B), FValue::Number(T), FValue::Number(Sections.Num())});
        for (int32 S = 0; S < Sections.Num(); ++S)
        {
            const TRange<FFrameNumber> Range = Sections[S] ? Sections[S]->GetRange() : TRange<FFrameNumber>::All();
            const FMcpInt64Point At = Normal(Range);
            // Its frames as text only where both ends are bounded: the only finding that names them (section_outside_range)
            // is for a bounded section, and an open end (a section that runs forever, as a sub-sequence's or a transform's
            // section can) has no value to print: reading it asserted.
            if (Range.HasLowerBound() && Range.HasUpperBound()) Read.Tracks.Add(FIntVector4(Q, B, T, S), Frames(Range));
            Add(TEXT("section"), {FValue::Number(Q), FValue::Number(B), FValue::Number(T), FValue::Number(S), FValue::Number(At.X), FValue::Number(At.Y),
                                  FValue::Bool(Range.HasLowerBound() && Range.HasUpperBound() && !Range.IsEmpty())});
        }
    }

    void Cuts(int32 Q, ULevelSequence& Sequence, UMovieScene& Scene)
    {
        using McpDatalog::FValue;
        const UMovieSceneCameraCutTrack* Track = Cast<UMovieSceneCameraCutTrack>(Scene.GetCameraCutTrack());
        if (!Track || Track->GetAllSections().Num() == 0)
        {
            return;
        }
        Add(TEXT("cut_track"), {FValue::Number(Q)});
        const TArray<UMovieSceneSection*>& Sections = Track->GetAllSections();
        for (int32 C = 0; C < Sections.Num(); ++C)
        {
            const UMovieSceneCameraCutSection* Cut = Cast<UMovieSceneCameraCutSection>(Sections[C]);
            if (!Cut || !Cut->IsActive())
            {
                continue;
            }
            const FGuid Guid = Cut->GetCameraBindingID().GetGuid();
            const bool bLocal = Cut->GetCameraBindingID().GetRelativeSequenceID() == MovieSceneSequenceID::Root;
            const bool bHas = Scene.FindPossessable(Guid) || Scene.FindSpawnable(Guid);
            bool bMade = false;
            const UObject* Camera = bLocal && bHas ? Bound(Sequence, Scene, Guid, bMade) : nullptr;
            const TRange<FFrameNumber> Range = Cut->GetRange();
            const FMcpInt64Point At = Normal(Range);
            Read.CutLowerRaw.Add(FMcpInt64Point(Q, At.X), Range.HasLowerBound() ? Range.GetLowerBoundValue().Value : 0);
            Read.CutUpperRaw.Add(FMcpInt64Point(Q, At.Y), Range.HasUpperBound() ? Range.GetUpperBoundValue().Value : 0);
            Read.Labels.Add(FIntVector(Q, 1, C), FString::Printf(TEXT("camera cut at %d"), StartOf(*Cut)));
            Read.Labels.Add(FIntVector(Q, 2, C), BindingName(Scene, Guid));
            Add(TEXT("cut"), {FValue::Number(Q), FValue::Number(C), FValue::Number(1), FValue::Bool(bLocal), FValue::Bool(bHas), FValue::Bool(Camera != nullptr),
                              FValue::Bool(Camera && (IsCamera(Camera) || IsCamera(Camera->GetClass()))), FValue::Number(At.X), FValue::Number(At.Y)});
        }
    }

    // Sequence as its id, exported with every sequence it nests the first time it is met.
    int32 Export(ULevelSequence& Sequence)
    {
        using McpDatalog::FValue;
        if (const int32* Known = Read.Sequences.Find(&Sequence))
        {
            return *Known;
        }
        const int32 Q = Read.Names.Add(Sequence.GetName());
        Read.Sequences.Add(&Sequence, Q);
        UMovieScene* Scene = Sequence.GetMovieScene();
        const TRange<FFrameNumber> Playback = Scene ? Scene->GetPlaybackRange() : TRange<FFrameNumber>::Empty();
        Read.Playback.Add(Playback.HasLowerBound() && Playback.HasUpperBound() ? Frames(Playback) : FString(TEXT("(open)")));
        Read.PlaybackBounds.Add(Normal(Playback));
        Read.PlaybackRaw.Add(FMcpInt64Point(Playback.GetLowerBound().IsOpen() ? 0 : Playback.GetLowerBoundValue().Value, Playback.GetUpperBound().IsOpen() ? 0 : Playback.GetUpperBoundValue().Value));
        if (!Scene)
        {
            return Q; // a sequence with no movie scene is neither walked nor judged
        }
        Add(TEXT("name"), {FValue::Number(Q), FValue::Symbol(Sequence.GetName())});
        Add(TEXT("playback"), {FValue::Number(Q), FValue::Number(Read.PlaybackBounds[Q].X), FValue::Number(Read.PlaybackBounds[Q].Y)});
        const TArray<FMovieSceneBinding>& Bindings = AsConst(*Scene).GetBindings();
        for (int32 B = 0; B < Bindings.Num(); ++B)
        {
            const FGuid Guid = Bindings[B].GetObjectGuid();
            bool bMade = false;
            const UObject* Object = Bound(Sequence, *Scene, Guid, bMade);
            // Named by its possessable or spawnable, as the Sequencer shows it (the binding's own name is empty on one a tool
            // or script made, and 5.7 deprecates it).
            Read.Labels.Add(FIntVector(Q, 0, B), BindingName(*Scene, Guid));
            Add(TEXT("binding"), {FValue::Number(Q), FValue::Number(B), FValue::Bool(Object != nullptr), FValue::Bool(bMade), FValue::Bool(FromTemplate(Sequence, *Scene, Guid)),
                                  FValue::Bool(Scene->FindPossessable(Guid) != nullptr), FValue::Number(Bindings[B].GetTracks().Num())});
            for (int32 T = 0; T < Bindings[B].GetTracks().Num(); ++T)
            {
                Tracks(Q, B, T, Bindings[B].GetTracks()[T]);
            }
        }
        const TArray<UMovieSceneTrack*>& Own = MCP_GET_MOVIESCENE_TRACKS(Scene);
        for (int32 T = 0; T < Own.Num(); ++T)
        {
            Tracks(Q, -1, T, Own[T]);
        }
        Cuts(Q, Sequence, *Scene);
        int32 K = 0;
        for (const UMovieSceneTrack* Track : Own)
        {
            const UMovieSceneSubTrack* Sub = Cast<UMovieSceneSubTrack>(Track);
            for (const UMovieSceneSection* Section : Sub ? Sub->GetAllSections() : TArray<UMovieSceneSection*>())
            {
                if (!Section)
                {
                    continue;
                }
                const UMovieSceneSubSection* Child = Cast<UMovieSceneSubSection>(Section);
                UMovieSceneSequence* Played = Child ? Child->GetSequence() : nullptr;
                ULevelSequence* Level = Cast<ULevelSequence>(Played);
                const int32 Id = Level ? Export(*Level) : Played ? -2 : -1;
                Read.Labels.Add(FIntVector(Q, 3, K), FString::Printf(TEXT("%s at %d"), *Sub->GetDisplayName().ToString(), StartOf(*Section)));
                Add(TEXT("sub"), {FValue::Number(Q), FValue::Number(K), FValue::Symbol(FString::Printf(TEXT("%05d"), K)), FValue::Bool(Child != nullptr), FValue::Number(Id),
                                  FValue::Bool(Level != nullptr)});
                ++K;
            }
        }
        return Q;
    }
};
} // namespace

void ReadBindings(ULevelSequence& Sequence, UWorld* World, FRead& Read)
{
    using McpDatalog::FValue;
    FExporter Exporter{World, Read};
    Read.Facts.Add(TEXT("root"), {FValue::Number(Exporter.Export(Sequence))});
    Read.Facts.Add(TEXT("open"), {FValue::Number(OpenLow), FValue::Number(OpenHigh)});
}
} // namespace McpSeqAudit
