#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#if MCP_HAS_ANIM_SEQUENCER_EULER_TRACKS
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "Sections/MovieSceneParameterSection.h"
#include "UObject/UnrealType.h"
#endif

namespace McpAnimationAuthoring {

#if MCP_HAS_ANIM_SEQUENCER_EULER_TRACKS
namespace {
// Angle wound on from Previous: the same direction, within half a turn of it.
double WindAngleNear(double Previous, double Angle)
{
    return Angle + 360.0 * FMath::RoundToDouble((Previous - Angle) / 360.0);
}

// The angles (roll, pitch, yaw: the Euler curves' X, Y, Z) of the rotation Key holds that lie nearest Previous: the
// key as stored or its equivalent (180 - pitch, yaw + 180, roll + 180), each angle wound on from the one before.
FVector NearestEquivalent(const FVector& Previous, const FVector& Key)
{
    FVector Best = Key;
    double BestDistance = TNumericLimits<double>::Max();
    for (const FVector& Choice : {Key, FVector(Key.X + 180.0, 180.0 - Key.Y, Key.Z + 180.0)})
    {
        const FVector Wound(WindAngleNear(Previous.X, Choice.X), WindAngleNear(Previous.Y, Choice.Y), WindAngleNear(Previous.Z, Choice.Z));
        const double Distance = FMath::Abs(Wound.X - Previous.X) + FMath::Abs(Wound.Y - Previous.Y) + FMath::Abs(Wound.Z - Previous.Z);
        if (Distance < BestDistance - UE_KINDA_SMALL_NUMBER)
        {
            Best = Wound;
            BestDistance = Distance;
        }
    }
    return Best;
}

// The bone's transform curves in the data model's FK section: the model keeps its movie scene as a property, and the
// section its transform parameters (a control named after the bone, "<bone>_CONTROL") as one.
FTransformParameterNameAndCurves* BoneCurves(UAnimSequence& Sequence, FName Bone)
{
    UObject* Model = Sequence.GetDataModelInterface().GetObject();
    const FObjectProperty* SceneProperty = Model ? FindFProperty<FObjectProperty>(Model->GetClass(), TEXT("MovieScene")) : nullptr;
    const UMovieScene* Scene = SceneProperty ? Cast<UMovieScene>(SceneProperty->GetObjectPropertyValue_InContainer(Model)) : nullptr;
    if (!Scene)
    {
        return nullptr;
    }
    const FName Control(*(Bone.ToString() + TEXT("_CONTROL")));
    for (const UMovieSceneTrack* Track : Scene->GetTracks())
    {
        if (!Track)
        {
            continue;
        }
        for (UMovieSceneSection* Section : Track->GetAllSections())
        {
            const FArrayProperty* Curves = Section ? FindFProperty<FArrayProperty>(Section->GetClass(), TEXT("TransformParameterNamesAndCurves")) : nullptr;
            const FStructProperty* Inner = Curves ? CastField<FStructProperty>(Curves->Inner) : nullptr;
            if (!Inner || Inner->Struct != FTransformParameterNameAndCurves::StaticStruct())
            {
                continue;
            }
            FScriptArrayHelper Array(Curves, Curves->ContainerPtrToValuePtr<void>(Section));
            for (int32 Index = 0; Index < Array.Num(); ++Index)
            {
                auto* Each = reinterpret_cast<FTransformParameterNameAndCurves*>(Array.GetRawPtr(Index));
                if (Each->ParameterName == Control)
                {
                    Section->Modify();
                    return Each;
                }
            }
        }
    }
    return nullptr;
}
} // namespace
#endif

int32 McpWindBoneRotationKeys(UAnimSequence& Sequence, FName Bone)
{
#if MCP_HAS_ANIM_SEQUENCER_EULER_TRACKS
    FTransformParameterNameAndCurves* Curves = BoneCurves(Sequence, Bone);
    if (!Curves)
    {
        return 0;
    }
    TMovieSceneChannelData<FMovieSceneFloatValue> X = Curves->Rotation[0].GetData(), Y = Curves->Rotation[1].GetData(), Z = Curves->Rotation[2].GetData();
    // The engine keys the three angles together; curves keyed apart are not one rotation a key to wind.
    const TArrayView<const FFrameNumber> Times = X.GetTimes();
    if (Times.Num() != Y.GetTimes().Num() || Times.Num() != Z.GetTimes().Num())
    {
        return 0;
    }
    for (int32 Key = 0; Key < Times.Num(); ++Key)
    {
        if (Times[Key] != Y.GetTimes()[Key] || Times[Key] != Z.GetTimes()[Key])
        {
            return 0;
        }
    }
    TArrayView<FMovieSceneFloatValue> Xs = X.GetValues(), Ys = Y.GetValues(), Zs = Z.GetValues();
    int32 Rewound = 0;
    for (int32 Key = 1; Key < Xs.Num(); ++Key)
    {
        const FVector Previous(Xs[Key - 1].Value, Ys[Key - 1].Value, Zs[Key - 1].Value);
        const FVector Stored(Xs[Key].Value, Ys[Key].Value, Zs[Key].Value);
        const FVector Near = NearestEquivalent(Previous, Stored);
        if (!Near.Equals(Stored, 1e-4))
        {
            Xs[Key].Value = static_cast<float>(Near.X);
            Ys[Key].Value = static_cast<float>(Near.Y);
            Zs[Key].Value = static_cast<float>(Near.Z);
            ++Rewound;
        }
    }
    if (Rewound > 0)
    {
        // The curves changed under the model; it tells the sequence, which compresses its frames again.
        Sequence.GetController().NotifyPopulated();
    }
    return Rewound;
#else
    return 0;
#endif
}

} // namespace McpAnimationAuthoring
