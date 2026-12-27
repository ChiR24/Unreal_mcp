// Copyright (c) 2025 EngineWire Contributors

// assemble_modular_rig's module settings: those measured from the skeleton, each kept only where it brings the
// untouched rig closer to the reference pose, and those the request gives.

#include "McpModularRig.h"

#if MCP_HAS_MODULAR_RIG
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "ControlRigOverride.h"

namespace McpModularRig
{
void DescribeSettings(UClass* Class, const TSharedPtr<FJsonObject>& Row)
{
	TSharedPtr<FJsonObject> Settings = MakeShared<FJsonObject>();
	const UObject* Defaults = Class->GetDefaultObject();
	for (TFieldIterator<FProperty> It(Class, EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Edit) || It->HasAnyPropertyFlags(CPF_DisableEditOnInstance)) continue;
		FString Text;
		It->ExportTextItem_Direct(Text, It->ContainerPtrToValuePtr<void>(Defaults), nullptr, nullptr, PPF_None);
		Settings->SetStringField(It->GetName(), Text.Left(2000));
	}
	Row->SetObjectField(TEXT("settings"), Settings);
}

bool FModularAssembly::SetConfig(FName Module, UClass* Class, const FString& Variable, const FString& Member, const FString& Value)
{
	const FProperty* Prop = Class ? Class->FindPropertyByName(FName(*Variable)) : nullptr;
	if (!Prop) return false;
	const FProperty* Field = nullptr;
	if (!Member.IsEmpty())
	{
		const FStructProperty* StructProp = CastField<FStructProperty>(Prop);
		if (!StructProp) return false;
		for (TFieldIterator<FProperty> It(StructProp->Struct); It && !Field; ++It)
		{
			if (It->GetAuthoredName().Replace(TEXT(" "), TEXT("")) == Member || It->GetName().StartsWith(Member + TEXT("_"))) Field = *It;
		}
		if (!Field) return false;
	}
	const FString Path = Field ? Prop->GetName() + FControlRigOverrideValue::PathSeparator + Field->GetName() : Prop->GetName();
#if MCP_HAS_CONTROL_RIG_OVERRIDE_OWNER_MEMORY
	// No owner memory: the path is read against the module class, as the engine's own module model makes its overrides.
	const FControlRigOverrideValue Override(Path, Class, nullptr, Value);
#else
	const FControlRigOverrideValue Override(Path, Class, Value);
#endif
	return Controller->SetConfigValueInModule(Module, Override, false);
}

void FModularAssembly::Calibrate(FName Module, UClass* Class, const FChain& C, const TSharedPtr<FJsonObject>& Row)
{
	TArray<int32> Carried;
	{
		TSet<int32> Under{C.Bones[0]};
		for (int32 I = 0; I < Skeleton.Bones.Num(); ++I)
		{
			if (Under.Contains(Skeleton.Bones[I].Parent)) Under.Add(I);
		}
		Carried = Under.Array();
	}
	auto RestScore = [&]()
	{
		UControlRig* Fresh = BP->CreateControlRig();
		if (!Fresh) return 1e9;
		Fresh->RequestConstruction();
		Fresh->Evaluate_AnyThread();
		URigHierarchy* FH = Fresh->GetHierarchy();
		double Score = 0.0;
		for (int32 B : Carried)
		{
			const FRigElementKey Key(Skeleton.Bones[B].Name, ERigElementType::Bone);
			const FTransform Now = FH->GetGlobalTransform(Key), Was = FH->GetInitialGlobalTransform(Key);
			Score += FVector3d::Dist(Now.GetLocation(), Was.GetLocation()) + FMath::RadiansToDegrees(Now.GetRotation().AngularDistance(Was.GetRotation())) / 10.0;
		}
		// Every recompile constructs the modules of each rig of this class that is still there: with the trials of all modules
		// kept, the last fingers of a mannequin took seven seconds each.
		Fresh->MarkAsGarbage();
		return Score;
	};
	struct FSetting { FString Variable; FString Value; };
	TArray<TPair<FString, TArray<FSetting>>> Proposals;
	// The bone axis: the one the chain's bones point down toward their children, as measured (a mirrored
	// skeleton's right side points down -X), rather than the module's guess; with it the knee's bend axis: where
	// the chain's second joint sits off the line from its first to its third, in that bone's frame, the module's
	// secondary axis facing away from the bend.
	if (C.Bones.Num() >= 2 && Class->FindPropertyByName(TEXT("Primary Axis")))
	{
		FVector3d Sum = FVector3d::ZeroVector;
		for (int32 I = 1; I < C.Bones.Num(); ++I) Sum += Skeleton.Bones[C.Bones[I]].Local.GetLocation().GetSafeNormal();
		const int32 Major = FMath::Abs(Sum.X) >= FMath::Abs(Sum.Y) && FMath::Abs(Sum.X) >= FMath::Abs(Sum.Z) ? 0 : (FMath::Abs(Sum.Y) >= FMath::Abs(Sum.Z) ? 1 : 2);
		FVector3d Axis = FVector3d::ZeroVector;
		Axis[Major] = FMath::Sign(Sum[Major]);
		TArray<FSetting> Axes{{TEXT("Primary Axis"), FString::Printf(TEXT("(X=%.1f,Y=%.1f,Z=%.1f)"), Axis.X, Axis.Y, Axis.Z)}};
		if (Class->FindPropertyByName(TEXT("Auto Determine Axis"))) Axes.Add({TEXT("Auto Determine Axis"), TEXT("False")});
		if (Class->FindPropertyByName(TEXT("Orient IK to World"))) Axes.Add({TEXT("Orient IK to World"), TEXT("False")});
		if (C.Bones.Num() >= 3 && Class->FindPropertyByName(TEXT("Pole Vector Position")) && Class->FindPropertyByName(TEXT("Secondary Axis")))
		{
			const FVector3d A = Skeleton.Bones[C.Bones[0]].Component.GetLocation();
			const FVector3d Knee = Skeleton.Bones[C.Bones[1]].Component.GetLocation();
			const FVector3d End = Skeleton.Bones[C.Bones[2]].Component.GetLocation();
			const FVector3d Line = (End - A).GetSafeNormal();
			FVector3d Local = Skeleton.Bones[C.Bones[1]].Component.GetRotation().UnrotateVector(((Knee - A) - ((Knee - A) | Line) * Line).GetSafeNormal());
			Local[Major] = 0.0;
			const int32 Minor = FMath::Abs(Local.X) >= FMath::Abs(Local.Y) && FMath::Abs(Local.X) >= FMath::Abs(Local.Z) ? 0 : (FMath::Abs(Local.Y) >= FMath::Abs(Local.Z) ? 1 : 2);
			FVector3d Secondary = FVector3d::ZeroVector;
			Secondary[Minor] = -FMath::Sign(Local[Minor]);
			if (!Secondary.IsNearlyZero()) Axes.Add({TEXT("Secondary Axis"), FString::Printf(TEXT("(X=%.1f,Y=%.1f,Z=%.1f)"), Secondary.X, Secondary.Y, Secondary.Z)});
		}
		Proposals.Emplace(TEXT("measured bone axes"), Axes);
	}
	// Controls kept in their bones' frames: a module that re-orients its controls (to the chain or an up axis)
	// drives its bones from the re-oriented frames with no offset.
	if (Class->FindPropertyByName(TEXT("Re-Orient Controls"))) Proposals.Emplace(TEXT("controls in their bones' frames"), TArray<FSetting>{{TEXT("Re-Orient Controls"), TEXT("False")}});
	// A spline spine starts its curve at the hips control: at the pelvis where the pelvis lies on the spine's
	// line (within 10 degrees of the first spine segment), else at the spine's first bone.
	if (C.Bones.Num() >= 3 && Class->FindPropertyByName(TEXT("Hips at Pelvis")))
	{
		const FVector3d P0 = Skeleton.Bones[C.Bones[0]].Component.GetLocation();
		const FVector3d P1 = Skeleton.Bones[C.Bones[1]].Component.GetLocation();
		const FVector3d P2 = Skeleton.Bones[C.Bones[2]].Component.GetLocation();
		const bool bOnLine = ((P1 - P0).GetSafeNormal() | (P2 - P1).GetSafeNormal()) >= FMath::Cos(FMath::DegreesToRadians(10.0));
		Proposals.Emplace(TEXT("hips on the spine's line"), TArray<FSetting>{{TEXT("Hips at Pelvis"), bOnLine ? TEXT("True") : TEXT("False")}});
	}
	TArray<TSharedPtr<FJsonValue>> Calibration;
	double Current = Proposals.Num() || ParentCandidates.Num() > 1 ? RestScore() : 0.0;
	// The parent control first: of the candidates the one the untouched rig holds the rest pose best with
	// (none tried where the first already holds it, to a micron).
	if (ParentConnector.IsValid() && ParentCandidates.Num() > 1 && Current > 1e-4)
	{
		FRigElementKey Kept = ParentCandidates[0];
		for (int32 I = 1; I < ParentCandidates.Num(); ++I)
		{
			const bool bSet = Controller->ConnectConnectorToElement(ParentConnector, ParentCandidates[I], false, false, true);
			if (bSet) BP->RecompileModularRig();
			const double With = bSet ? RestScore() : 1e300;
			const bool bKeep = With < Current - 1e-6;
			TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
			R->SetStringField(TEXT("proposal"), TEXT("parent control ") + ParentCandidates[I].Name.ToString() + TEXT(" for ") + Kept.Name.ToString());
			R->SetNumberField(TEXT("restBefore"), Current);
			R->SetNumberField(TEXT("restWith"), bSet ? With : -1.0);
			R->SetBoolField(TEXT("kept"), bKeep);
			Calibration.Add(MakeShared<FJsonValueObject>(R));
			if (bKeep)
			{
				Kept = ParentCandidates[I];
				Current = With;
			}
			else if (bSet)
			{
				// The next trial's compile takes it back, or the next module's, or the assembly's last: so do the settings below.
				Controller->ConnectConnectorToElement(ParentConnector, Kept, false, false, true);
			}
		}
		Row->SetStringField(TEXT("parentControl"), Kept.Name.ToString());
	}
	for (const TPair<FString, TArray<FSetting>>& Proposal : Proposals)
	{
		TMap<FString, FString> Defaults;
		for (const FSetting& Each : Proposal.Value)
		{
			const FProperty* Prop = Class->FindPropertyByName(FName(*Each.Variable));
			FString Text;
			Prop->ExportTextItem_Direct(Text, Prop->ContainerPtrToValuePtr<void>(Class->GetDefaultObject()), nullptr, nullptr, PPF_None);
			Defaults.Add(Each.Variable, Text);
			SetConfig(Module, Class, Each.Variable, FString(), Each.Value);
		}
		BP->RecompileModularRig();
		const double With = RestScore();
		const bool bKeep = With < Current - 1e-6;
		if (!bKeep)
		{
			for (const TPair<FString, FString>& Each : Defaults) SetConfig(Module, Class, Each.Key, FString(), Each.Value);
		}
		TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetStringField(TEXT("proposal"), Proposal.Key);
		TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
		for (const FSetting& Each : Proposal.Value) Values->SetStringField(Each.Variable, Each.Value);
		R->SetObjectField(TEXT("settings"), Values);
		R->SetNumberField(TEXT("restBefore"), Current);
		R->SetNumberField(TEXT("restWith"), With);
		R->SetBoolField(TEXT("kept"), bKeep);
		Calibration.Add(MakeShared<FJsonValueObject>(R));
		if (bKeep) Current = With;
	}
	if (Calibration.Num()) Row->SetArrayField(TEXT("calibration"), Calibration);
}

void FModularAssembly::ApplyOverrides(const TSharedPtr<FJsonObject>& Payload, FName Module, UClass* Class, const FString& Kind, const TSharedPtr<FJsonObject>& Row)
{
	// Settings the request gives for this kind of module (moduleSettings {kind: {variable or variable->member: value}}),
	// applied after the calibrated ones so they win.
	const TSharedPtr<FJsonObject>* Overrides = nullptr;
	const TSharedPtr<FJsonObject>* ForKind = nullptr;
	if (Payload->TryGetObjectField(TEXT("moduleSettings"), Overrides) && (*Overrides)->TryGetObjectField(Kind, ForKind))
	{
		TArray<TSharedPtr<FJsonValue>> Applied;
		for (const auto& Each : (*ForKind)->Values)
		{
			const FString Setting(Each.Key);
			FString Variable = Setting, Member;
			Setting.Split(TEXT("->"), &Variable, &Member);
			const FString Value = Each.Value->Type == EJson::String ? Each.Value->AsString()
				: (Each.Value->Type == EJson::Boolean ? (Each.Value->AsBool() ? TEXT("True") : TEXT("False")) : FString::SanitizeFloat(Each.Value->AsNumber()));
			TSharedPtr<FJsonObject> A = MakeShared<FJsonObject>();
			A->SetStringField(TEXT("setting"), Setting);
			A->SetStringField(TEXT("value"), Value);
			A->SetBoolField(TEXT("set"), SetConfig(Module, Class, Variable, Member, Value));
			Applied.Add(MakeShared<FJsonValueObject>(A));
		}
		Row->SetArrayField(TEXT("settingsApplied"), Applied);
		BP->RecompileModularRig();
	}
}
} // namespace McpModularRig
#endif
