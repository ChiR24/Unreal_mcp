// Copyright (c) 2025 EngineWire Contributors

// assemble_modular_rig's wiring: each module's primary connector, its bone connectors by role, its parent control
// (McpModularParent), and the connectors' rows.

#include "McpModularRig.h"

#if MCP_HAS_MODULAR_RIG
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/PackageName.h"

namespace McpModularRig
{
const TCHAR* ModuleAssetFor(const FString& Kind)
{
	if (Kind == TEXT("root")) return TEXT("/ControlRig/Modules/Root.Root");
	if (Kind == TEXT("spine")) return TEXT("/ControlRigModules/Modules/Spine.Spine");
	if (Kind == TEXT("neck")) return TEXT("/ControlRigModules/Modules/Neck.Neck");
	if (Kind == TEXT("shoulder")) return TEXT("/ControlRigModules/Modules/Shoulder.Shoulder");
	if (Kind == TEXT("arm")) return TEXT("/ControlRigModules/Modules/Arm.Arm");
	if (Kind == TEXT("leg")) return TEXT("/ControlRigModules/Modules/Leg.Leg");
	if (Kind == TEXT("finger")) return TEXT("/ControlRigModules/Modules/Finger.Finger");
	if (Kind == TEXT("tail")) return TEXT("/ControlRigModules/Modules/Tail.Tail");
	// Four-legged bodies: Epic's animal spine and neck, and the digitigrade leg (thigh, shank, metatarsus, paw) for
	// the hind legs and for the front legs below the shoulder blade.
	if (Kind == TEXT("animalspine")) return TEXT("/ControlRigModules/Modules/AnimalSpine.AnimalSpine");
	if (Kind == TEXT("animalneck")) return TEXT("/ControlRigModules/Modules/AnimalNeck.AnimalNeck");
	if (Kind == TEXT("hindleg")) return TEXT("/ControlRigModules/Modules/HindLeg.HindLeg");
	return TEXT("/ControlRigModules/Modules/Chain.Chain");
}

TSubclassOf<UControlRig> LoadModuleClass(const FString& Path, FString& OutWhy)
{
	UControlRigBlueprint* BP = Cast<UControlRigBlueprint>(McpLoadAsset(Path));
	if (!BP)
	{
		OutWhy = FString::Printf(TEXT("no module asset at %s"), *Path);
		return nullptr;
	}
	if (BP->Status != BS_Error) return Cast<UClass>(BP->GeneratedClass);
	// A module whose graph did not compile builds no controls, so it is refused by name rather than wired to move
	// nothing. The usual cause is a package it calls that the engine install lacks (the spline library the Tail, Neck
	// and Chain modules call lives in the ControlRigSpline plugin's content): those are named.
	TArray<FName> Uses;
	TArray<FString> Missing;
	IAssetRegistry::GetChecked().GetDependencies(FName(*FPackageName::ObjectPathToPackageName(Path)), Uses, UE::AssetRegistry::EDependencyCategory::Package);
	for (const FName& Use : Uses)
	{
		const FString Name = Use.ToString();
		if (!Name.StartsWith(TEXT("/Script/")) && !FPackageName::DoesPackageExist(Name)) Missing.Add(Name);
	}
	OutWhy = FString::Printf(TEXT("the module asset %s does not compile%s"), *Path,
		Missing.Num() ? *FString::Printf(TEXT(": the packages it uses are missing from the engine install (%s)"), *FString::Join(Missing, TEXT(", ")))
					  : TEXT(" (its graph has errors: see the editor's compiler log)"));
	return nullptr;
}

// The blueprint's modular rig model: through the Control Rig asset interface where the engine has it, else its
// ModularRigModel property.
FModularRigModel& ModularRigModelOf(UControlRigBlueprint* Blueprint)
{
#if MCP_HAS_CONTROL_RIG_MODULAR_MODEL_GETTER
	return Blueprint->GetModularRigModel();
#else
	return Blueprint->ModularRigModel;
#endif
}

FString ConnectorName(const FRigElementKey& Key)
{
	FString Name = Key.Name.ToString();
	int32 Colon = INDEX_NONE;
	if (Name.FindLastChar(TEXT(':'), Colon)) Name = Name.Mid(Colon + 1);
	if (Name.FindLastChar(TEXT('/'), Colon)) Name = Name.Mid(Colon + 1);
	return Name;
}

int32 RigSideOfName(const FString& Name)
{
	const FString L = Name.ToLower();
	if (L.EndsWith(TEXT("_l")) || L.Contains(TEXT("_l_")) || L.Contains(TEXT("left"))) return -1;
	if (L.EndsWith(TEXT("_r")) || L.Contains(TEXT("_r_")) || L.Contains(TEXT("right"))) return 1;
	return 0;
}

TArray<FString> FModularAssembly::Wire(FName Module, const TArray<int32>& Bones, const TSharedPtr<FJsonObject>& Row, int32 Side, const TArray<FString>& Aliases)
{
	FWireAt W;
	W.Module = Module;
	W.Bones = &Bones;
	W.Row = Row;
	W.Aliases = Aliases;
	W.Live = Cast<UModularRig>(static_cast<UBlueprint*>(BP)->GetObjectBeingDebugged());
	if (!W.Live && BP->GeneratedClass) W.Live = Cast<UModularRig>(BP->GeneratedClass->GetDefaultObject(true));
	W.LiveHierarchy = W.Live ? W.Live->GetHierarchy() : nullptr;
	W.Rules = W.LiveHierarchy ? W.LiveHierarchy->GetRuleManager() : nullptr;
	W.Instance = W.Live ? W.Live->FindModule(Module) : nullptr;
	for (int32 B : Bones) W.ChainBones.Add(Skeleton.Bones[B].Name);
	BonesOfModule.Add(Module.ToString(), W.ChainBones);
	for (int32 P = Skeleton.Bones[Bones[0]].Parent; P != INDEX_NONE; P = Skeleton.Bones[P].Parent) W.Above.Add(Skeleton.Bones[P].Name);
	W.Side = RigSideOfName(Skeleton.Bones[Bones[0]].Name.ToString()) != 0 ? RigSideOfName(Skeleton.Bones[Bones[0]].Name.ToString()) : Side;
	SideOfModule.Add(Module.ToString(), W.Side);
	ParentConnector = FRigElementKey();
	ParentCandidates.Reset();
	const TArray<FRigElementKey> Connectors = Controller->GetConnectorsForModule(Module);
	TArray<FRigElementKey> Secondary;
	TArray<FString> Refused;
	for (const FRigElementKey& Key : Connectors)
	{
		const FRigConnectorElement* E = Hierarchy->Find<FRigConnectorElement>(Key);
		if (E && !E->IsPrimary()) Secondary.Add(Key);
		else if (E && !WirePrimary(W, Key)) Refused.Add(ConnectorName(Key));
	}
	WireByRole(W, Secondary);
	WireParent(W, Secondary);
	TArray<FString> Unbound = ConnectorRows(W, Connectors);
	for (const FString& Name : Refused) Unbound.AddUnique(Name);
	return Unbound;
}

bool FModularAssembly::WirePrimary(const FWireAt& W, const FRigElementKey& Key)
{
	const TArray<int32>& Bones = *W.Bones;
	const TSharedPtr<FJsonObject>& Row = W.Row;
	URigHierarchy* LiveHierarchy = W.LiveHierarchy;
	UModularRigRuleManager* Rules = W.Rules;
	const FRigModuleInstance* Instance = W.Instance;
	const int32 ChainSide = W.Side;
	const TArray<FString>& Aliases = W.Aliases;
	// The primary takes what the rules allow (often a socket of the parent module rather than a bone): the
	// chain's first bone when it is a match; else of the sockets offered the one the chain hangs from,
	// named for it (its first bone, or what that bone is: a shoulder for a clavicle or a front leg, a
	// thigh for a hind leg), on its side of the body, nearest where it starts; else the default match.
	const FRigElementKey First(Skeleton.Bones[Bones[0]].Name, ERigElementType::Bone);
	FRigElementKey Pick;
	if (Rules && Instance)
	{
		const FModularRigResolveResult Matches = Rules->FindMatchesForPrimaryConnector(Instance);
		if (Matches.ContainsMatch(First)) Pick = First;
		const FVector3d Start = Skeleton.Bones[Bones[0]].Component.GetLocation();
		double Best = 1e300;
		for (const FRigElementResolveResult& M : Matches.GetMatches())
		{
			if (Pick == First || M.GetKey().Type != ERigElementType::Socket) continue;
			const int32 Index = LiveHierarchy->GetIndex(M.GetKey());
			const FString SocketName = M.GetKey().Name.ToString();
			double Score = Index != INDEX_NONE ? FVector3d::Dist(LiveHierarchy->GetInitialGlobalTransform(Index).GetLocation(), Start) : 1e6;
			const int32 SocketSide = RigSideOfName(SocketName);
			if (SocketSide != 0 && SocketSide != ChainSide) Score += 1e4; // a left socket for a right limb, a side socket for a tail
			// A socket named for the chain (a parent module's socket per finger, an ear's on the neck) or
			// for what the chain hangs from.
			bool bNamed = false;
			for (const FString& Alias : Aliases) bNamed |= !Alias.IsEmpty() && SocketName.Contains(Alias, ESearchCase::IgnoreCase);
			for (int32 B : Bones) bNamed |= SocketName.Contains(Skeleton.Bones[B].Name.ToString() + TEXT("_"), ESearchCase::IgnoreCase);
			if (bNamed) Score -= 1e5;
			if (Score < Best)
			{
				Best = Score;
				Pick = M.GetKey();
			}
		}
		if (!Pick.IsValid())
		{
			if (const FRigElementResolveResult* Default = Matches.GetDefaultMatch()) Pick = Default->GetKey();
		}
		TArray<TSharedPtr<FJsonValue>> Offered;
		for (const FRigElementResolveResult& M : Matches.GetMatches())
		{
			if (Offered.Num() < 12) Offered.Add(MakeShared<FJsonValueString>(M.GetKey().ToString()));
		}
		Row->SetArrayField(TEXT("primaryMatches"), Offered);
	}
	if (!Pick.IsValid()) Pick = First;
	Row->SetStringField(TEXT("primaryIndexed"), LiveHierarchy ? FString::FromInt(LiveHierarchy->GetIndex(Pick)) : TEXT("no live hierarchy"));
	if (LiveHierarchy && LiveHierarchy->GetIndex(Pick) != INDEX_NONE)
	{
		const FVector3d At = LiveHierarchy->GetInitialGlobalTransform(LiveHierarchy->GetIndex(Pick)).GetLocation();
		Row->SetArrayField(TEXT("primaryAt"), {MakeShared<FJsonValueNumber>(At.X), MakeShared<FJsonValueNumber>(At.Y), MakeShared<FJsonValueNumber>(At.Z)});
		const FRigElementKey Up = LiveHierarchy->GetFirstParent(Pick);
		Row->SetStringField(TEXT("primaryParent"), Up.IsValid() ? Up.ToString() : FString());
	}
	const bool bConnected = Controller->ConnectConnectorToElement(Key, Pick, false, true, true);
	Row->SetBoolField(TEXT("primaryConnected"), bConnected);
	return bConnected;
}

TArray<FString> FModularAssembly::ConnectorRows(const FWireAt& W, const TArray<FRigElementKey>& Connectors)
{
	const TArray<int32>& Bones = *W.Bones;
	const TSharedPtr<FJsonObject>& Row = W.Row;
	const TSet<FName>& ChainBones = W.ChainBones;
	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<FString> Unbound;
	for (const FRigElementKey& Key : Connectors)
	{
		const FRigConnectorElement* E = Hierarchy->Find<FRigConnectorElement>(Key);
		FRigElementKey Target = ModularRigModelOf(BP).Connections.FindTargetFromConnector(Key);
		if (E && !E->IsPrimary() && !E->IsOptional() && (!Target.IsValid() || (Target.Type == ERigElementType::Bone && !ChainBones.Contains(Target.Name))))
		{
			// A bone connector the auto-resolve left empty or put off the chain: by its role, the chain's last
			// bone for an end, tip or effector, its first for a start; whichever the rules accept.
			const FString Name = ConnectorName(Key).ToLower();
			int32 Want = INDEX_NONE;
			if (Name.Contains(TEXT("end")) || Name.Contains(TEXT("tip")) || Name.Contains(TEXT("effector")) || Name.Contains(TEXT("last"))) Want = Bones.Last();
			else if (Name.Contains(TEXT("start")) || Name.Contains(TEXT("first")) || Name.Contains(TEXT("base"))) Want = Bones[0];
			if (Want != INDEX_NONE)
			{
				Controller->ConnectConnectorToElement(Key, FRigElementKey(Skeleton.Bones[Want].Name, ERigElementType::Bone), false, false, true);
				Target = ModularRigModelOf(BP).Connections.FindTargetFromConnector(Key);
			}
		}
		const bool bNeeded = E && !E->IsOptional();
		Required += bNeeded;
		Unresolved += bNeeded && !Target.IsValid();
		if (bNeeded && !Target.IsValid()) Unbound.Add(ConnectorName(Key));
		TSharedPtr<FJsonObject> C = MakeShared<FJsonObject>();
		C->SetStringField(TEXT("connector"), ConnectorName(Key));
		C->SetStringField(TEXT("kind"), E && E->IsPrimary() ? TEXT("primary") : (E && E->IsOptional() ? TEXT("optional") : TEXT("secondary")));
		C->SetStringField(TEXT("target"), Target.IsValid() ? Target.Name.ToString() : FString());
		Rows.Add(MakeShared<FJsonValueObject>(C));
	}
	Row->SetArrayField(TEXT("connectors"), Rows);
	return Unbound;
}
} // namespace McpModularRig
#endif
