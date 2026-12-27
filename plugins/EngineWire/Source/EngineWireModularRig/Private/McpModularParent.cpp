// Copyright (c) 2025 EngineWire Contributors

#include "McpModularRig.h"

#if MCP_HAS_MODULAR_RIG
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/ScopeExit.h"

namespace McpModularRig
{
void FModularAssembly::WireByRole(const FWireAt& W, const TArray<FRigElementKey>& Secondary)
{
	const TArray<int32>& Bones = *W.Bones;
	const TSharedPtr<FJsonObject>& Row = W.Row;
	int32 Knees = 0;
	bool bPelvisConnector = false;
	for (const FRigElementKey& Key : Secondary)
	{
		const FString N = ConnectorName(Key).ToLower();
		Knees += N.Contains(TEXT("knee")) || N.Contains(TEXT("elbow"));
		bPelvisConnector |= N.Contains(TEXT("pelvis")) || N.Contains(TEXT("hips"));
	}
	const int32 Hang = Skeleton.Bones[Bones[0]].Parent;
	const bool bChainIsTrunk = bPelvisConnector && Row->HasField(TEXT("kind")) && Row->GetStringField(TEXT("kind")).Contains(TEXT("spine"));
	TArray<FRigElementKey> Unassigned;
	for (const FRigElementKey& Key : Secondary)
	{
		const FRigConnectorElement* E = Hierarchy->Find<FRigConnectorElement>(Key);
		const FString N = ConnectorName(Key).ToLower();
		int32 Want = INDEX_NONE;
		const int32 Last = Bones.Num() - 1;
		if (N.Contains(TEXT("control")) || N.Contains(TEXT("pole")) || N.Contains(TEXT("settings"))) Want = INDEX_NONE;
		else if (N.Contains(TEXT("pelvis")) || N.Contains(TEXT("hips"))) Want = bChainIsTrunk ? Bones[0] : Hang;
		else if (N.Contains(TEXT("chest"))) Want = Hang;
		else if (N.Contains(TEXT("upper knee")) || N.Contains(TEXT("upper elbow"))) Want = Bones[FMath::Min(1, Last)];
		else if (N.Contains(TEXT("lower knee")) || N.Contains(TEXT("lower elbow"))) Want = Bones[FMath::Min(2, Last)];
		else if (N.Contains(TEXT("knee")) || N.Contains(TEXT("elbow"))) Want = Bones[FMath::Min(1, Last)];
		else if (N.Contains(TEXT("foot")) || N.Contains(TEXT("hand")) || N.Contains(TEXT("ankle")) || N.Contains(TEXT("wrist"))) Want = Bones[FMath::Min(Knees + 1, Last)];
		else if (N.Contains(TEXT("end")) || N.Contains(TEXT("tip")) || N.Contains(TEXT("effector")) || N.Contains(TEXT("last")) || N.Contains(TEXT("head"))) Want = Bones[Last];
		else if (N.Contains(TEXT("start")) || N.Contains(TEXT("thigh")) || N.Contains(TEXT("upper")) || N.Contains(TEXT("first")) || N.Contains(TEXT("base")))
		{
			Want = bChainIsTrunk && Bones.Num() > 1 ? Bones[1] : Bones[0];
		}
		// Optional bone connectors too (a finger's start and end): left to auto-resolve they take the first bones
		// the rules allow, a forearm and a weapon bone for a finger.
		const bool bDone = Want != INDEX_NONE && E
			&& Controller->ConnectConnectorToElement(Key, FRigElementKey(Skeleton.Bones[Want].Name, ERigElementType::Bone), false, false, true);
		if (!bDone) Unassigned.Add(Key);
	}
	if (Unassigned.Num()) Controller->AutoConnectSecondaryConnectors(Unassigned, false, false);
}

void FModularAssembly::WireParent(const FWireAt& W, const TArray<FRigElementKey>& Secondary)
{
	const TArray<int32>& Bones = *W.Bones;
	URigHierarchy* LiveHierarchy = W.LiveHierarchy;
	UModularRigRuleManager* Rules = W.Rules;
	const FRigModuleInstance* Instance = W.Instance;
	const int32 ChainSide = W.Side;
	const TArray<FName>& Above = W.Above;
	const FName Module = W.Module;
	// A parent control: the control of another module the chain hangs from, the one nearest where the chain
	// starts on its side of the body (the shoulder blade's control for a front leg, the hips' for a hind leg
	// or a tail), of the controls the module's rules accept. The module holding the chain's nearest ancestor
	// bone comes first, then those holding farther ones, then the root's (no chain of its own), then the rest:
	// a finger takes its arm's hand control, not the thigh control its hand rests beside, an ear its neck's.
	// Of two controls at one place the module's default wins, else the one higher in the hierarchy (a body
	// control over the first spine control on it, which the spline moves).
	const FVector3d Start = Skeleton.Bones[Bones[0]].Component.GetLocation();
	const FString Own = Module.ToString() + TEXT("/");
	// Where the controls stand once the rig is built: the editing rig's hierarchy keeps the transforms its
	// controls had before this module's construction ran.
	UControlRig* Built = BP->CreateControlRig();
	if (Built)
	{
		Built->RequestConstruction();
		Built->Evaluate_AnyThread();
	}
	ON_SCOPE_EXIT { if (Built) Built->MarkAsGarbage(); }; // as RestScore's
	URigHierarchy* BuiltHierarchy = Built ? Built->GetHierarchy() : nullptr;
	for (const FRigElementKey& Key : Secondary)
	{
		const FString N = ConnectorName(Key).ToLower();
		if (!N.Contains(TEXT("parent")) || N.Contains(TEXT("pole")) || !Rules || !Instance || !LiveHierarchy) continue;
		const FRigConnectorElement* LiveConnector = LiveHierarchy->Find<FRigConnectorElement>(Key);
		if (!LiveConnector) continue;
		const FModularRigResolveResult Matches = Rules->FindMatches(LiveConnector, Instance);
		const FRigElementResolveResult* Default = Matches.GetDefaultMatch();
		FRigElementKey Pick;
		double Best = 1e300;
		TArray<TPair<double, FRigElementKey>> Scored;
		for (const FRigElementResolveResult& M : Matches.GetMatches())
		{
			if (M.GetKey().Type != ERigElementType::Control) continue;
			const FString ControlName = M.GetKey().Name.ToString();
			if (ControlName.StartsWith(Own)) continue;
			URigHierarchy* Where = BuiltHierarchy && BuiltHierarchy->GetIndex(M.GetKey()) != INDEX_NONE ? BuiltHierarchy : LiveHierarchy;
			const int32 Index = Where->GetIndex(M.GetKey());
			if (Index == INDEX_NONE) continue;
			// Only a control with a frame to carry the chain: not an animation channel or a float, bool or
			// enum setting (a module's Stretch, PV Follow, FK/IK switch).
			const FRigControlElement* Control = Where->Get<FRigControlElement>(Index);
			if (!Control || McpControlAnimationType(Where, Control) != ERigControlAnimationType::AnimationControl) continue;
			const ERigControlType Type = McpControlType(Where, Control);
			if (Type != ERigControlType::Transform && Type != ERigControlType::TransformNoScale && Type != ERigControlType::EulerTransform
				&& Type != ERigControlType::Rotator && Type != ERigControlType::Position) continue;
			double Score = FVector3d::Dist(Where->GetGlobalTransform(Index).GetLocation(), Start);
			// The side a control is on is its module's (Epic's arm and leg modules name some controls of
			// the left limb _r), else its name's.
			FString Owner;
			ControlName.Split(TEXT("/"), &Owner, nullptr);
			const int32* OwnerSide = SideOfModule.Find(Owner);
			const int32 ControlSide = OwnerSide ? *OwnerSide : RigSideOfName(ControlName);
			if (ControlSide != 0 && ControlSide != ChainSide) Score += 1e4;
			const TSet<FName>* OwnerBones = BonesOfModule.Find(Owner);
			int32 Rank = INDEX_NONE;
			for (int32 A = 0; A < Above.Num() && Rank == INDEX_NONE && OwnerBones; ++A)
			{
				if (OwnerBones->Contains(Above[A])) Rank = A;
			}
			Score += Rank != INDEX_NONE ? 1e3 * Rank : (OwnerBones && OwnerBones->Num() ? 1e6 : 1e5);
			int32 Depth = 0;
			for (FRigElementKey Up = Where->GetFirstParent(M.GetKey()); Up.IsValid() && Depth < 256; Up = Where->GetFirstParent(Up)) ++Depth;
			Score += 0.01 * Depth;
			if (Default && Default->GetKey() == M.GetKey()) Score -= 0.5; // the module's own preference, at a tie
			Scored.Emplace(Score, M.GetKey());
			if (Score < Best)
			{
				Best = Score;
				Pick = M.GetKey();
			}
		}
		if (Pick.IsValid() && Controller->ConnectConnectorToElement(Key, Pick, false, false, true))
		{
			// The calibration also tries the next few controls of the same module (the same ancestor):
			// which of a spine's chest and top spine controls holds a neck at rest is the module's affair.
			Scored.Sort([](const TPair<double, FRigElementKey>& A, const TPair<double, FRigElementKey>& B) { return A.Key < B.Key; });
			ParentConnector = Key;
			for (const TPair<double, FRigElementKey>& Each : Scored)
			{
				if (ParentCandidates.Num() < 4 && Each.Key < FMath::FloorToDouble(Best / 1e3) * 1e3 + 1e3 - 1.0) ParentCandidates.Add(Each.Value);
			}
		}
	}
}
} // namespace McpModularRig
#endif
