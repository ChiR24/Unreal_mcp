#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpAnimationAuthoring {

TSharedPtr<FJsonObject> HandleSequenceSettingsActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
    if (SubAction == TEXT("add_sync_marker"))
    {
        FString AssetPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
        FString MarkerName = GetJsonStringField(Params, TEXT("markerName"), TEXT(""));
        int32 Frame = static_cast<int32>(GetJsonNumberField(Params, TEXT("frame"), 0));
        bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

        if (MarkerName.IsEmpty())
        {
            ANIM_ERROR_RESPONSE(TEXT("markerName is required"), TEXT("MISSING_MARKER_NAME"));
        }

        UAnimSequence* Sequence = LoadAnimSequenceOrFail(AssetPath, Response);
        if (!Sequence)
        {
            return Response;
        }

        // A sequence with no sampled frames reports a 0 rate (the time was divided by zero), and a marker past the end
        // never syncs.
        const double FrameRate = AnimSamplingRate(Sequence);
        const float Time = static_cast<float>(Frame / FrameRate);
        if (Frame < 0 || Time > Sequence->GetPlayLength() + KINDA_SMALL_NUMBER)
        {
            ANIM_ERROR_RESPONSE(FString::Printf(TEXT("frame must lie in 0..%d (the sequence's last frame); nothing was added."),
                FMath::RoundToInt32(Sequence->GetPlayLength() * FrameRate)), TEXT("INVALID_ARGUMENT"));
        }
        {
            const FMcpAssetEdit Edit(TEXT("Add Sync Marker"), {Sequence}, Response);
            FAnimSyncMarker NewMarker;
            NewMarker.MarkerName = FName(*MarkerName);
            NewMarker.Time = Time;
            Sequence->AuthoredSyncMarkers.Add(NewMarker);
            Sequence->RefreshSyncMarkerDataFromAuthored();
        }
        SaveAnimAsset(Sequence, bSave);

        ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("Sync marker '%s' added"), *MarkerName));
        McpHandlerUtils::AddVerification(Response, Sequence);
        return Response;
    }

    if (SubAction == TEXT("set_root_motion_settings"))
    {
        FString AssetPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
        const FString LockName = GetJsonStringField(Params, TEXT("rootMotionRootLock"));
        bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
        // Only what is sent changes: forceRootLock alone also switched root motion on, and a lock the engine does not
        // know was written as RefPose.
        const bool bEnableSent = Params->HasField(TEXT("enableRootMotion"));
        const bool bForceSent = Params->HasField(TEXT("forceRootLock"));
        ERootMotionRootLock::Type Lock = ERootMotionRootLock::RefPose;
        if (LockName.IsEmpty() ? !bEnableSent && !bForceSent : !McpParseEnum(LockName, Lock))
        {
            ANIM_ERROR_RESPONSE(TEXT("Nothing was changed: send enableRootMotion, forceRootLock or rootMotionRootLock (RefPose, AnimFirstFrame or Zero)"), TEXT("INVALID_ARGUMENT"));
        }

        UAnimSequence* Sequence = LoadAnimSequenceOrFail(AssetPath, Response);
        if (!Sequence)
        {
            return Response;
        }

        {
            const FMcpAssetEdit Edit(TEXT("Set Root Motion Settings"), {Sequence}, Response);
            if (bEnableSent) { Sequence->bEnableRootMotion = GetJsonBoolField(Params, TEXT("enableRootMotion"), true); }
            if (bForceSent) { Sequence->bForceRootLock = GetJsonBoolField(Params, TEXT("forceRootLock"), false); }
            if (!LockName.IsEmpty()) { Sequence->RootMotionRootLock = Lock; }
        }
        SaveAnimAsset(Sequence, bSave);

        ANIM_SUCCESS_RESPONSE(TEXT("Root motion settings updated"));
        McpHandlerUtils::AddVerification(Response, Sequence);
        return Response;
    }

    if (SubAction == TEXT("set_additive_settings"))
    {
        FString AssetPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
        FString AdditiveAnimType = GetJsonStringField(Params, TEXT("additiveAnimType"), TEXT("NoAdditive"));
        FString BasePoseType = GetJsonStringField(Params, TEXT("basePoseType"), TEXT("RefPose"));
        FString BasePoseAnimation = GetJsonStringField(Params, TEXT("basePoseAnimation"), TEXT(""));
        bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
        // Only what is sent changes: a base pose alone made an additive clip a full pose again.
        const bool bTypeSent = Params->HasField(TEXT("additiveAnimType"));
        const bool bPoseSent = Params->HasField(TEXT("basePoseType"));
        const bool bFrameSent = Params->HasField(TEXT("basePoseFrame"));
        if (!bTypeSent && !bPoseSent && !bFrameSent && BasePoseAnimation.IsEmpty())
        {
            ANIM_ERROR_RESPONSE(TEXT("Nothing to set: send additiveAnimType, basePoseType, basePoseFrame or basePoseAnimation"), TEXT("INVALID_ARGUMENT"));
        }

        UAnimSequence* Sequence = LoadAnimSequenceOrFail(AssetPath, Response);
        if (!Sequence)
        {
            return Response;
        }
        // A base pose animation that does not load was skipped and the call
        // still reported success; refuse it before anything changes.
        UAnimSequence* BaseAnim = nullptr;
        if (!BasePoseAnimation.IsEmpty())
        {
            BaseAnim = LoadAnimSequenceFromPath(NormalizeAnimPath(BasePoseAnimation));
            if (!BaseAnim)
            {
                ANIM_ERROR_RESPONSE(FString::Printf(TEXT("Could not load base pose animation: %s"), *BasePoseAnimation), TEXT("ANIMATION_NOT_FOUND"));
            }
        }

        // An unknown name used to turn additive OFF and still answer success.
        const bool bLocal = AdditiveAnimType == TEXT("LocalSpaceAdditive");
        const bool bMesh = AdditiveAnimType == TEXT("MeshSpaceAdditive");
        const bool bFrame = BasePoseType == TEXT("AnimationFrame") || BasePoseType == TEXT("AnimFrame");
        const bool bScaled = BasePoseType == TEXT("AnimationScaled") || BasePoseType == TEXT("AnimScaled");
        if ((!bLocal && !bMesh && AdditiveAnimType != TEXT("NoAdditive")) ||
            (!bFrame && !bScaled && BasePoseType != TEXT("RefPose")))
        {
            ANIM_ERROR_RESPONSE(TEXT("additiveAnimType must be NoAdditive, LocalSpaceAdditive or MeshSpaceAdditive, and basePoseType RefPose, AnimScaled or AnimFrame"), TEXT("INVALID_ARGUMENT"));
        }
        {
            const FMcpAssetEdit Edit(TEXT("Set Additive Settings"), {Sequence}, Response);
            if (bTypeSent) { Sequence->AdditiveAnimType = bLocal ? AAT_LocalSpaceBase : (bMesh ? AAT_RotationOffsetMeshSpace : AAT_None); }
            if (bPoseSent) { Sequence->RefPoseType = bFrame ? ABPT_AnimFrame : (bScaled ? ABPT_AnimScaled : ABPT_RefPose); }
            if (bFrameSent) { Sequence->RefFrameIndex = GetJsonIntField(Params, TEXT("basePoseFrame"), 0); }
            if (BaseAnim)
            {
                Sequence->RefPoseSeq = BaseAnim;
            }
            // Only the change event for these properties rebuilds the compressed data as deltas; without it the clip
            // played its absolute pose on top of the base until the editor restarted.
            FPropertyChangedEvent AdditiveChanged(FindFProperty<FProperty>(UAnimSequence::StaticClass(), GET_MEMBER_NAME_CHECKED(UAnimSequence, AdditiveAnimType)));
            Sequence->PostEditChangeProperty(AdditiveChanged);
        }
        // The engine drops a base animation of another skeleton, one of a clip that is not additive and one beside RefPose, and
        // plays an additive clip whose base names none as a full pose.
        if (BaseAnim && Sequence->RefPoseSeq != BaseAnim)
        {
            McpHandlerUtils::AppendWarning(Response, BaseAnim->GetSkeleton() != Sequence->GetSkeleton()
                ? TEXT("basePoseAnimation was not kept: it is made for another skeleton than this clip.")
                : Sequence->AdditiveAnimType == AAT_None ? TEXT("basePoseAnimation was not kept: the clip is not additive, so it has no base pose; send additiveAnimType too.")
                : TEXT("basePoseAnimation was not kept: an additive clip reads it with basePoseType AnimScaled or AnimFrame only."));
        }
        if (Sequence->AdditiveAnimType != AAT_None && !Sequence->IsValidAdditive())
        {
            McpHandlerUtils::AppendWarning(Response, TEXT("The clip still plays as a full pose: this basePoseType needs a basePoseAnimation on the same skeleton."));
        }
        SaveAnimAsset(Sequence, bSave);

        ANIM_SUCCESS_RESPONSE(TEXT("Additive settings updated"));
        McpHandlerUtils::AddVerification(Response, Sequence);
        return Response;
    }

    if (SubAction == TEXT("set_play_rate"))
    {
        const FString AssetPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
        double Rate = 0.0;
        // 0 freezes the clip on its first frame wherever it plays; a negative rate plays it backwards.
        if (!Params->TryGetNumberField(TEXT("rateScale"), Rate) || Rate == 0.0 || FMath::Abs(Rate) > 10.0)
        {
            ANIM_ERROR_RESPONSE(TEXT("rateScale is how fast the clip plays: 2 twice as fast, 0.5 half as fast, -1 backwards (not 0, at most 10 either way)"), TEXT("INVALID_ARGUMENT"));
        }
        UAnimSequence* Sequence = LoadAnimSequenceOrFail(AssetPath, Response);
        if (!Sequence)
        {
            return Response;
        }
        const float Before = Sequence->RateScale;
        {
            const FMcpAssetEdit Edit(TEXT("Set Play Rate"), {Sequence}, Response);
            Sequence->RateScale = static_cast<float>(Rate);
            Sequence->PostEditChange();
        }
        const bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
        Response->SetBoolField(TEXT("saved"), SaveAnimAsset(Sequence, bSave) && bSave);
        ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("%s plays at %gx (was %gx): %.2f s a loop"), *Sequence->GetName(), Sequence->RateScale, Before,
                                              Sequence->GetPlayLength() / FMath::Abs(Sequence->RateScale)));
        Response->SetNumberField(TEXT("rateScale"), Sequence->RateScale);
        Response->SetNumberField(TEXT("previousRateScale"), Before);
        McpHandlerUtils::AddVerification(Response, Sequence);
        return Response;
    }

    return nullptr;
}

} // namespace McpAnimationAuthoring
