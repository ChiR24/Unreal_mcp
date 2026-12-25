// Copyright (c) 2025 EngineWire Contributors

#include "Stylized/McpStylized.h"
#include "Locomotion/McpLocomotionClip.h"
#include "McpCharJson.h"

#include "Animation/AnimSequence.h"
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Misc/Paths.h"

namespace McpStylized
{
bool FinishSquashStretch(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, UAnimSequence* Sequence,
	const FReferenceSkeleton& Ref, int32 Rate, const TArray<TArray<FTransform>>& Local, const TArray<TArray<FTransform>>& Comp, int32 Chains, TFunctionRef<double(int32, const TSharedPtr<FJsonObject>&)> ChainRow)
{
	FString OutputPath = McpCharJson::String(Payload, TEXT("outputPath"), TEXT(""));
	if (OutputPath.IsEmpty())
	{
		const FString Pkg = Sequence->GetOutermost()->GetName();
		OutputPath = (Pkg.StartsWith(TEXT("/Game/")) ? FPaths::GetPath(Pkg) : FString(TEXT("/Game/Animation"))) / (Sequence->GetName() + TEXT("_Squash"));
	}
	OutputPath = SanitizeProjectRelativePath(OutputPath);
	if (OutputPath.IsEmpty() || !OutputPath.StartsWith(TEXT("/Game/")))
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("outputPath is not a /Game path"), TEXT("INVALID_PATH"));
		return true;
	}
	// A sequence there is replaced; anything else there, the clip itself included, is refused.
	FString CopyError, CopyCode;
	bool bReplaced = false;
    UAnimSequence* Baked = McpLocomotion::StageSequence(Sequence);
	if (!Baked)
	{
		Self.SendAutomationError(Socket, RequestId, CopyError.IsEmpty() ? FString::Printf(TEXT("The sequence %s could not be made"), *OutputPath) : CopyError, CopyCode.IsEmpty() ? FString(TEXT("BUILD_FAILED")) : CopyCode);
		return true;
	}
	McpLocomotion::WriteLocalTracks(Baked, Ref, Rate, Local, TEXT("Squash and stretch"));
	// Read back at the keys, as the engine evaluates the written clip: every bone where the stretch put it, at its scale.
	const TArray<TArray<FTransform>> Back = McpLocomotion::ReadKeys(Baked, Ref, Local.Num(), 1.0 / Rate);
	double WriteError = 0.0, ScaleError = 0.0;
	for (int32 K = 0; K < Local.Num(); ++K)
	{
		for (int32 B = 0; B < Ref.GetNum(); ++B)
		{
			WriteError = FMath::Max(WriteError, FVector3d::Dist(Back[K][B].GetLocation(), Comp[K][B].GetLocation()));
			ScaleError = FMath::Max(ScaleError, (Back[K][B].GetScale3D() - Comp[K][B].GetScale3D()).GetAbsMax());
		}
	}
	const bool bSaved = McpCharJson::Flag(Payload, TEXT("save"), true);
	const double MaxChange = McpCharJson::Number(Payload, TEXT("maxVolumeChange"), 0.03, 0.0, 1.0);
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("keys"), Local.Num());
	Result->SetNumberField(TEXT("rate"), Rate);
	TArray<TSharedPtr<FJsonValue>> Rows;
	int32 Failed = 0;
	for (int32 I = 0; I < Chains; ++I)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Failed += ChainRow(I, Row) > MaxChange;
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetArrayField(TEXT("chains"), Rows);
	Result->SetNumberField(TEXT("writeError"), WriteError);
	Result->SetNumberField(TEXT("scaleError"), ScaleError);
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	Rules->SetObjectField(TEXT("volume"), McpCharJson::Rule(Chains, Failed, FString::Printf(TEXT("%d of %d chains' skinned regions change volume by more than %.1f%% in some key"), Failed, Chains, 100.0 * MaxChange)));
	const bool bWritten = WriteError <= 0.05 && ScaleError <= 1e-3;
	Rules->SetObjectField(TEXT("written"), McpCharJson::Rule(1, !bWritten, FString::Printf(TEXT("the written clip read back is %.4f cm and %.5f in scale from the stretched pose"), WriteError, ScaleError)));
	Result->SetObjectField(TEXT("rules"), Rules);
	const bool bPass = !Failed && bWritten;
	Result->SetStringField(TEXT("verdict"), bPass ? TEXT("pass") : TEXT("fail"));
    if (!bPass) {
        McpDiscardStaged(Baked);
        Result->SetBoolField(TEXT("saved"), false);
        Self.SendAutomationResponse(Socket, RequestId, false, TEXT("The staged clip failed verification; output unchanged."), Result, TEXT("VERIFICATION_FAILED"));
        return true;
    }
    if (!McpMoveStagedToOutput(Baked, OutputPath, UAnimSequence::StaticClass(), Sequence, bReplaced, CopyError, CopyCode, bSaved)) {
        McpDiscardStaged(Baked);
        Self.SendAutomationError(Socket, RequestId, CopyError, CopyCode);
        return true;
    }
    Result->SetStringField(TEXT("animationPath"), Baked->GetPathName());
    Result->SetBoolField(TEXT("saved"), bSaved);
    Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Squash and stretch of %s on %d chains: %s"), *Sequence->GetName(), Chains, bPass ? TEXT("pass") : TEXT("fail")), Result);
	return true;
}
} // namespace McpStylized
