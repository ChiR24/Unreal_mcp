// McpAnimPoseRead.cpp — where bones are at given times of an animation, with no level or actor (get_animation_info's times): a
// prop that goes into a hand, or a laptop onto a lap, needs the place, and it took a Play and a measurement to learn it.

#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#include "AnimPose.h"

namespace McpAnimationAuthoring
{
bool AddPoses(const UAnimSequence& Sequence, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode)
{
    const TArray<TSharedPtr<FJsonValue>>* Asked = nullptr;
    if (!Params->TryGetArrayField(TEXT("times"), Asked) || Asked->Num() == 0)
    {
        return true;
    }
    const double Length = Sequence.GetPlayLength();
    if (!Sequence.GetSkeleton() || Sequence.GetNumberOfSampledKeys() < 2 || Length <= 0.0)
    {
        OutError = FString::Printf(TEXT("%s has no skeleton or fewer than two frames, so no pose."), *Sequence.GetName());
        OutCode = TEXT("EMPTY_ANIMATION");
        return false;
    }
    TArray<FString> Names;
    Params->TryGetStringArrayField(TEXT("boneNames"), Names);
    FAnimPoseEvaluationOptions Options;
    Options.bExtractRootMotion = false; // a root bone that travels stands where it is by then
    TArray<TSharedPtr<FJsonValue>> Poses;
    for (const TSharedPtr<FJsonValue>& Time : *Asked)
    {
        // By time, not by frame: the engine reads a frame number at the source data's rate, and the keys are counted at the
        // sequence's target rate, so where the two differ the frame was another moment.
        const double Seconds = FMath::Clamp(Time.IsValid() ? Time->AsNumber() : 0.0, 0.0, Length);
        FAnimPose Pose;
        UAnimPoseExtensions::GetAnimPoseAtTime(&Sequence, Seconds, Options, Pose);
        TArray<FName> Bones;
        UAnimPoseExtensions::GetBoneNames(Pose, Bones);
        const TSharedPtr<FJsonObject> Places = MakeShared<FJsonObject>();
        const auto Add = [&Pose, &Places](const FName Bone)
        {
            const FTransform At = UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World); // the component's space
            const FRotator Turn = At.Rotator();
            const TSharedPtr<FJsonObject> Place = MakeShared<FJsonObject>();
            const auto Triple = [](double A, double B, double C)
            {
                return TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(McpRoundTo(A, 100.0)), MakeShared<FJsonValueNumber>(McpRoundTo(B, 100.0)), MakeShared<FJsonValueNumber>(McpRoundTo(C, 100.0))};
            };
            Place->SetArrayField(TEXT("location"), Triple(At.GetLocation().X, At.GetLocation().Y, At.GetLocation().Z));
            Place->SetArrayField(TEXT("rotation"), Triple(Turn.Pitch, Turn.Yaw, Turn.Roll));
            Places->SetObjectField(Bone.ToString(), Place);
        };
        for (const FString& Name : Names)
        {
            const FName Bone(*Name);
            if (!Bones.Contains(Bone))
            {
                OutError = FString::Printf(TEXT("%s has no bone %s; get_skeleton_info info=bones lists them."), *Sequence.GetSkeleton()->GetName(), *Name);
                OutCode = TEXT("BONE_NOT_FOUND");
                return false;
            }
            Add(Bone);
        }
        for (int32 Index = 0; Names.Num() == 0 && Index < Bones.Num(); ++Index)
        {
            Add(Bones[Index]);
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("time"), McpRoundTo(Seconds, 1000.0));
        Row->SetObjectField(TEXT("bones"), Places);
        Poses.Add(MakeShared<FJsonValueObject>(Row));
    }
    Response->SetArrayField(TEXT("poses"), Poses);
    return true;
}
} // namespace McpAnimationAuthoring
