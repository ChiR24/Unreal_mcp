// Copyright (c) 2025 EngineWire Contributors

#include "McpModularRig.h"

#if MCP_HAS_MODULAR_RIG
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpModularRig
{
namespace
{
/** A rule's row: what it checked, how many failed, and what that means (the Character pack's rule rows). */
TSharedPtr<FJsonObject> Rule(int32 Checked, int32 Failed, const FString& Text)
{
	TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
	R->SetNumberField(TEXT("checked"), Checked);
	R->SetNumberField(TEXT("failed"), Failed);
	R->SetStringField(TEXT("text"), Text);
	return R;
}
} // namespace

TSharedPtr<FJsonObject> ProveModularRig(UControlRigBlueprint* BP, const FSkeleton& Skeleton, const TArray<FChain>& Chains, const TArray<FName>& ChainModule,
	const TArray<FString>& NotBuilt, int32 Required, int32 Unresolved, int32& OutControls)
{
	TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
	int32 Controls = 0, Driven = 0, Checked = 0;
	double RestError = 0.0, RestTurn = 0.0;
	if (UControlRig* Rig = BP->CreateControlRig())
	{
		Rig->RequestConstruction();
		Rig->Evaluate_AnyThread();
		URigHierarchy* H = Rig->GetHierarchy();
		const TArray<FRigControlElement*> All = McpRigControls(H);
		Controls = All.Num();
		FName RestBone;
		TSet<FName> SkeletonBones;
		for (const FBone& B : Skeleton.Bones) SkeletonBones.Add(B.Name);
		for (const FRigBoneElement* Bone : McpRigBones(H))
		{
			// The mesh's own bones; the modules' internal rig joints are free to sit where their solve puts them.
			if (!SkeletonBones.Contains(Bone->GetFName())) continue;
			const FTransform Now = H->GetGlobalTransform(Bone->GetIndex());
			const FTransform Initial = H->GetInitialGlobalTransform(Bone->GetIndex());
			const double E = FVector3d::Dist(Now.GetLocation(), Initial.GetLocation());
			if (E > RestError)
			{
				RestError = E;
				RestBone = Bone->GetFName();
			}
			RestTurn = FMath::Max(RestTurn, FMath::RadiansToDegrees(Now.GetRotation().AngularDistance(Initial.GetRotation())));
		}
		Proof->SetStringField(TEXT("restWorstBone"), RestBone.ToString());
		{
			// The side metadata the modules read (each module decides which side it is on from its root's mirror axis).
			TArray<TSharedPtr<FJsonValue>> SideRows;
			for (const FRigElementKey& Key : H->GetAllKeys(true))
			{
				for (const FName& Name : H->GetMetadataNames(Key))
				{
					if (!Name.ToString().Contains(TEXT("Mirror")) && !Name.ToString().Contains(TEXT("Axis"))) continue;
					// Read through the hierarchy's exported lookup. Its GetVectorMetadata is inline and reads a data member of
					// the Control Rig DLL (FRigName::EmptyName); this module is linked with that DLL delay-loaded, as every
					// module that depends on the core is, and Windows refuses a data import there (LNK1194). The element's
					// own GetMetadata is no way round it: from UE 5.9 it is a stub that answers nothing and trips an ensure.
					// FindMetadataForElement is public and exported on every engine this module is built for (5.6 on).
					const FRigBaseElement* Element = H->Find(Key);
					const FRigBaseMetadata* Held = Element ? H->FindMetadataForElement(Element, Name, ERigMetadataType::Vector) : nullptr;
					const FVector V = Held ? *static_cast<const FVector*>(Held->GetValueData()) : FVector(-9, -9, -9);
					SideRows.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s %s %s"), *Key.ToString(), *Name.ToString(), *V.ToString())));
				}
			}
			Proof->SetArrayField(TEXT("sideMetadata"), SideRows);
		}
		{
			// The sixteen bones furthest from the reference pose, to tell which module holds the drift.
			TArray<TPair<double, FName>> Drift;
			for (const FRigBoneElement* Bone : McpRigBones(H))
			{
				if (!SkeletonBones.Contains(Bone->GetFName())) continue;
				Drift.Add({FVector3d::Dist(H->GetGlobalTransform(Bone->GetIndex()).GetLocation(), H->GetInitialGlobalTransform(Bone->GetIndex()).GetLocation()), Bone->GetFName()});
			}
			Drift.Sort([](const TPair<double, FName>& A, const TPair<double, FName>& B) { return A.Key > B.Key; });
			TArray<TSharedPtr<FJsonValue>> DriftRows;
			for (int32 I = 0; I < FMath::Min(16, Drift.Num()) && Drift[I].Key > 0.01; ++I)
			{
				TSharedPtr<FJsonObject> D = MakeShared<FJsonObject>();
				D->SetStringField(TEXT("bone"), Drift[I].Value.ToString());
				D->SetNumberField(TEXT("cm"), Drift[I].Key);
				const FQuat Now = H->GetGlobalTransform(FRigElementKey(Drift[I].Value, ERigElementType::Bone)).GetRotation();
				const FQuat Was = H->GetInitialGlobalTransform(FRigElementKey(Drift[I].Value, ERigElementType::Bone)).GetRotation();
				D->SetNumberField(TEXT("deg"), FMath::RadiansToDegrees(Now.AngularDistance(Was)));
				{
					FVector3d Axis;
					double Angle;
					(Was.Inverse() * Now).ToAxisAndAngle(Axis, Angle);
					D->SetStringField(TEXT("localAxis"), FString::Printf(TEXT("%.2f %.2f %.2f"), Axis.X, Axis.Y, Axis.Z));
				}
				const FRigElementKey Up = H->GetFirstParent(FRigElementKey(Drift[I].Value, ERigElementType::Bone));
				D->SetStringField(TEXT("parent"), Up.Name.ToString());
				DriftRows.Add(MakeShared<FJsonValueObject>(D));
			}
			Proof->SetArrayField(TEXT("restDrift"), DriftRows);
		}
		// Each module: every control it owns is moved by a tenth of the chain's length and turned 20 degrees from
		// the rest pose; the module drives when one of them moves its own bones. The row names the control that
		// moved them most and how many of the module's controls moved them at all.
		TArray<TSharedPtr<FJsonValue>> DriveRows;
		for (int32 K = 0; K < Chains.Num(); ++K)
		{
			if (ChainModule[K] == NAME_None) continue;
			// Keys, not element pointers: each construction below rebuilds the hierarchy's elements.
			TArray<FRigElementKey> Own;
			for (const FRigControlElement* E : McpRigControls(H))
			{
				const ERigControlType Type = McpControlType(H, E);
				if (E->GetKey().Name.ToString().StartsWith(ChainModule[K].ToString() + TEXT("/")) && McpControlAnimationType(H, E) != ERigControlAnimationType::VisualCue
					&& (Type == ERigControlType::EulerTransform || Type == ERigControlType::Transform || Type == ERigControlType::TransformNoScale
						|| Type == ERigControlType::Position || Type == ERigControlType::Rotator))
				{
					Own.Add(E->GetKey());
				}
			}
			TSharedPtr<FJsonObject> D = MakeShared<FJsonObject>();
			D->SetStringField(TEXT("module"), ChainModule[K].ToString());
			D->SetNumberField(TEXT("controls"), Own.Num());
			TArray<TSharedPtr<FJsonValue>> OwnNames;
			for (const FRigElementKey& Key : Own) OwnNames.Add(MakeShared<FJsonValueString>(Key.Name.ToString()));
			D->SetArrayField(TEXT("controlNames"), OwnNames);
			double Length = 0.0;
			for (int32 I = 1; I < Chains[K].Bones.Num(); ++I)
			{
				Length += FVector3d::Dist(Skeleton.Bones[Chains[K].Bones[I]].Component.GetLocation(), Skeleton.Bones[Chains[K].Bones[I - 1]].Component.GetLocation());
			}
			Length = FMath::Max(Length, 5.0);
			const bool bSingle = Chains[K].Bones.Num() == 1;
			double BestMoved = 0.0, BestTurned = 0.0;
			FRigElementKey Best;
			int32 Moving = 0;
			for (const FRigElementKey& Pick : Own)
			{
				Rig->RequestConstruction();
				Rig->Evaluate_AnyThread();
				TArray<FTransform> Before;
				for (int32 B : Chains[K].Bones) Before.Add(H->GetGlobalTransform(FRigElementKey(Skeleton.Bones[B].Name, ERigElementType::Bone)));
				FTransform T = H->GetGlobalTransform(Pick);
				T.AddToTranslation(FVector3d(0.0, 0.0, 0.1 * Length));
				T.SetRotation(T.GetRotation() * FQuat(FVector3d::XAxisVector, FMath::DegreesToRadians(20.0)));
				H->SetGlobalTransform(Pick, T, false, true);
				Rig->Evaluate_AnyThread();
				double Moved = 0.0, Turned = 0.0;
				for (int32 I = 0; I < Chains[K].Bones.Num(); ++I)
				{
					const FTransform After = H->GetGlobalTransform(FRigElementKey(Skeleton.Bones[Chains[K].Bones[I]].Name, ERigElementType::Bone));
					Moved = FMath::Max(Moved, FVector3d::Dist(After.GetLocation(), Before[I].GetLocation()));
					Turned = FMath::Max(Turned, FMath::RadiansToDegrees(After.GetRotation().AngularDistance(Before[I].GetRotation())));
				}
				// A single-bone chain is judged by its rotation, a longer one by how far its bones move.
				const double Score = bSingle ? Turned : Moved / Length;
				const bool bMoves = bSingle ? Turned > 1.0 : Moved > 1e-3 * Length;
				Moving += bMoves;
				if (!Best.IsValid() || Score > (bSingle ? BestTurned : BestMoved / Length))
				{
					Best = Pick;
					BestMoved = Moved;
					BestTurned = Turned;
				}
			}
			const bool bDriven = Moving > 0;
			Driven += bDriven;
			++Checked;
			D->SetStringField(TEXT("control"), Best.IsValid() ? Best.Name.ToString() : FString());
			D->SetNumberField(TEXT("moved"), BestMoved);
			D->SetNumberField(TEXT("turnedDeg"), BestTurned);
			D->SetNumberField(TEXT("movingControls"), Moving);
			D->SetBoolField(TEXT("driven"), bDriven);
			DriveRows.Add(MakeShared<FJsonValueObject>(D));
		}
		Rig->RequestConstruction();
		Rig->Evaluate_AnyThread();
		Proof->SetArrayField(TEXT("drive"), DriveRows);
	}
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	// The root and one module per chain: a chain left without its module is not rigged, so it fails here rather than
	// dropping out of the checks below.
	const int32 Modules = Chains.Num() + 1;
	Rules->SetObjectField(TEXT("modules"), Rule(Modules, NotBuilt.Num(), NotBuilt.Num()
		? FString::Printf(TEXT("%d of %d modules not built: %s"), NotBuilt.Num(), Modules, *FString::Join(NotBuilt, TEXT("; ")))
		: FString::Printf(TEXT("all %d modules built"), Modules)));
	Rules->SetObjectField(TEXT("connectors"), Rule(Required, Unresolved, FString::Printf(TEXT("%d of %d required connectors unresolved"), Unresolved, Required)));
	Rules->SetObjectField(TEXT("controls"), Rule(1, Controls > 0 ? 0 : 1, FString::Printf(TEXT("%d controls built"), Controls)));
	Rules->SetObjectField(TEXT("rest_pose"), Rule(1, RestError > 1e-3 || RestTurn > 0.1 ? 1 : 0,
		FString::Printf(TEXT("untouched, the rig holds the reference pose to %.5f cm and %.4f degrees (limits 0.001 cm, 0.1 degrees)"), RestError, RestTurn)));
	Rules->SetObjectField(TEXT("drive"), Rule(Checked, Checked - Driven, FString::Printf(TEXT("%d of %d modules' controls move their own bones"), Driven, Checked)));
	int32 Broken = 0;
	for (const auto& R : Rules->Values) Broken += R.Value->AsObject()->GetNumberField(TEXT("failed")) > 0;
	Proof->SetObjectField(TEXT("rules"), Rules);
	Proof->SetStringField(TEXT("verdict"), Broken ? TEXT("fail") : TEXT("pass"));
	Proof->SetNumberField(TEXT("controls"), Controls);
	Proof->SetNumberField(TEXT("restError"), RestError);
	Proof->SetNumberField(TEXT("restTurnDeg"), RestTurn);
	OutControls = Controls;
	return Proof;
}
} // namespace McpModularRig
#endif
