// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigActions.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_RIGLOGIC
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Rig/McpRigVerify.h"
#endif

namespace McpRig
{
#if MCP_HAS_RIGLOGIC
namespace
{
TArray<FString> Strings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
	TArray<FString> Out;
	Payload->TryGetStringArrayField(Field, Out);
	return Out;
}

double Number(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, double Default, double Lo, double Hi)
{
	double V = Default;
	Payload->TryGetNumberField(Field, V);
	return FMath::Clamp(V, Lo, Hi);
}
} // namespace

bool HandleVerifyRigPerformance(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	FString Code, Why;
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	TArray<FString> Checks = Strings(Payload, TEXT("checks"));
	static const TArray<FString> Known = {TEXT("expressions"), TEXT("contact"), TEXT("budget"), TEXT("liveLink"), TEXT("lodSync")};
	for (const FString& C : Checks)
		if (!Known.Contains(C)) return Fail(FString::Printf(TEXT("checks: '%s' is not one of expressions, contact, budget, liveLink, lodSync"), *C), TEXT("INVALID_ARGUMENT"));
	FString MeshPath, ActorName;
	Payload->TryGetStringField(TEXT("skeletalMeshPath"), MeshPath);
	Payload->TryGetStringField(TEXT("actorName"), ActorName);
	if (Checks.Num() == 0)
	{
		Checks = {TEXT("expressions"), TEXT("contact"), TEXT("budget"), TEXT("liveLink")};
		if (!MeshPath.IsEmpty()) Checks.Add(TEXT("lodSync"));
	}
	if (Checks.Contains(TEXT("lodSync")) && MeshPath.IsEmpty()) return Fail(TEXT("the lodSync check needs skeletalMeshPath (the skeletal mesh built from this DNA)"), TEXT("INVALID_ARGUMENT"));
	USkeletalMesh* Mesh = nullptr;
	if (!MeshPath.IsEmpty())
	{
		Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Mesh && !MeshPath.Contains(TEXT("."))) Mesh = LoadObject<USkeletalMesh>(nullptr, *(MeshPath + TEXT(".") + FPaths::GetBaseFilename(MeshPath)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Mesh) return Fail(FString::Printf(TEXT("no skeletal mesh at %s"), *MeshPath), TEXT("ASSET_NOT_FOUND"));
	}
	FSource Source;
	if (!ResolveSource(Payload, Source, Code, Why)) return Fail(Why, Code);
	FBehavior Rig;
	if (!ReadBehavior(*Source.Reader, Rig, Why)) return Fail(Why, TEXT("READ_FAILED"));
	FEval Eval(Source.Reader);
	if (!Eval.IsValid()) return Fail(FString::Printf(TEXT("RigLogic could not be built from %s"), *Source.Origin), TEXT("RIGLOGIC_FAILED"));
	const int32 Lod = int32(Number(Payload, TEXT("lod"), 0, 0, Eval.Lods() - 1));
	const int32 Samples = int32(Number(Payload, TEXT("samples"), 64, 1, 1024));
	const int32 Seed = int32(Number(Payload, TEXT("seed"), 1, 0, 1e9));
	TArray<FString> GuiNames;
	for (int32 G = 0; G < Eval.GuiControls(); ++G) GuiNames.Add(Source.Reader->GetGUIControlName(uint16(G)));
	FGeometry Geometry;
	const bool bShapes = Checks.Contains(TEXT("expressions")) || Checks.Contains(TEXT("contact"));
	ReadGeometry(*Source.Reader, bShapes, Geometry);
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	int32 Failed = 0;
	// A MetaHuman Performance's frames, when given, drive contact and the budget beside their own poses.
	FString PerformancePath;
	Payload->TryGetStringField(TEXT("performancePath"), PerformancePath);
	TArray<TArray<float>> Frames;
	if (!PerformancePath.IsEmpty())
	{
		if (!ReadPerformance(PerformancePath, *Source.Reader, Rig, int32(Number(Payload, TEXT("performanceFrames"), 256, 1, 4096)), Frames, *Rules, *Result, Code, Why)) return Fail(Why, Code);
		for (const TCHAR* Rule : {TEXT("performanceCoverage"), TEXT("performanceRange")})
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			if (Rules->TryGetObjectField(Rule, Row) && Row) Failed += int32((*Row)->GetNumberField(TEXT("failed")));
		}
	}
	if (Checks.Contains(TEXT("expressions")))
	{
		const FScale Scale = MeasureScale(Rig, Eval, Geometry, Eval.BlendShapes().Num());
		Failed += CheckExpressions(Eval, Scale, GuiNames, int32(Number(Payload, TEXT("steps"), 16, 2, 256)), Number(Payload, TEXT("plateauLimit"), 0.25, 0, 1),
			Number(Payload, TEXT("cosLimit"), 0.5, 0, 1), Number(Payload, TEXT("cancelLimit"), 0.9, 0, 1), *Rules, *Result);
	}
	if (Checks.Contains(TEXT("contact")))
		Failed += CheckContact(Eval, GuiNames, Geometry, Lod, Strings(Payload, TEXT("skinMeshes")), Strings(Payload, TEXT("eyeMeshes")), Strings(Payload, TEXT("teethMeshes")),
			Number(Payload, TEXT("zoneRadius"), 0.5, 0.01, 10), Number(Payload, TEXT("contactTolerance"), 0.05, 0, 10), Samples, Seed, Frames, *Rules, *Result);
	if (Checks.Contains(TEXT("budget")))
	{
		TArray<int32> Crowd;
		const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
		if (Payload->TryGetArrayField(TEXT("crowd"), Given) && Given)
			for (const TSharedPtr<FJsonValue>& V : *Given) Crowd.Add(FMath::Max(0, int32(V->AsNumber())));
		if (Crowd.Num() == 0) Crowd.Add(1);
		Failed += CheckBudget(Eval, Rig, Source.Reader, Mesh, Frames, Crowd, Number(Payload, TEXT("budgetMs"), 1.0, 0, 1000), Samples, Seed, *Rules, *Result);
	}
	if (Checks.Contains(TEXT("liveLink"))) Failed += CheckLiveLink(Eval, Rig, Source.Reader, Mesh, int32(Number(Payload, TEXT("liveLinkSamples"), 16, 1, 256)), Seed, *Rules, *Result);
	if (Checks.Contains(TEXT("lodSync")))
	{
		const int32 Bad = CheckLodSync(Rig, Mesh, ActorName, *Rules, *Result, Code, Why);
		if (Bad < 0) return Fail(Why, Code);
		Failed += Bad;
	}
	Result->SetStringField(TEXT("source"), Source.Origin);
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), Rules);
	TArray<TSharedPtr<FJsonValue>> Ran;
	for (const FString& C : Checks) Ran.Add(MakeShared<FJsonValueString>(C));
	Result->SetArrayField(TEXT("checks"), Ran);
	Result->SetNumberField(TEXT("joints"), Rig.JointNames.Num());
	Result->SetNumberField(TEXT("lods"), Rig.LodCount);
	Result->SetNumberField(TEXT("guiControls"), Eval.GuiControls());
	Result->SetNumberField(TEXT("rawControls"), Eval.RawControls());
	TSharedPtr<FJsonObject> Inputs = MakeShared<FJsonObject>();
	Inputs->SetNumberField(TEXT("curveControls"), Rig.CurveControls);
	Inputs->SetNumberField(TEXT("driverJointControls"), Rig.DriverControls);
	Inputs->SetNumberField(TEXT("psdControls"), Rig.PsdControls);
	Inputs->SetNumberField(TEXT("mlControls"), Rig.MlControls);
	Inputs->SetNumberField(TEXT("rbfControls"), Rig.RbfControls);
	Result->SetObjectField(TEXT("inputs"), Inputs);
	Result->SetNumberField(TEXT("blendShapeChannels"), Eval.BlendShapes().Num());
	Result->SetNumberField(TEXT("meshes"), Geometry.Meshes.Num());
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Checked %s (%s): %s."), *Source.Name, *FString::Join(Checks, TEXT(", ")),
		Failed == 0 ? TEXT("every rule held") : *FString::Printf(TEXT("%d findings against its rules (verdict fail)"), Failed)), Result);
	return true;
}
#else
bool HandleVerifyRigPerformance(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("verify_rig_performance needs RigLogic's dedicated DNA asset (UE 5.8 and later), which this engine lacks."), TEXT("RIGLOGIC_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpRig
