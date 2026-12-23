// Copyright (c) 2025 EngineWire Contributors
// manage_geometry compile_hard_surface. The program and everything the compile reads are taken on the game thread as
// plain data; the parts are tessellated and the chain run through Manifold on a worker thread (the engine kernel's
// chain makes objects, so it runs on the game thread); the asset is written and read back on the game thread; the
// stored mesh is proved on a worker thread; the actor is placed and the answer sent on the game thread.

#include "HardSurface/McpHardSurfaceActions.h"
#include "HardSurface/McpHardSurfaceRequest.h"
#include "McpCharJson.h"
#include "McpCharRevision.h"
#include "McpCharWork.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#endif

namespace McpHardSurface
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
/** One compile, carried between its steps. Only the game-thread steps touch Written. */
struct FHsCompile
{
	FProgram Program;
	bool bEngine = false;
	FString Collision, AssetPath;
	TArray<FString> Sources;       // the mesh parts' packages: never the output
	TArray<FString> MaterialPaths; // per slot, empty for none
	FAuditOptions Options;
	FPlaceRequest Place;
	TArray<FInstance> Instances;
	McpSpatial::FMesh Built, Stored;
	TSharedPtr<FJsonObject> Stats, Proof;
	FString Why, Code;
	bool bOk = false, bReplacing = false;
	int32 Triangles = 0, Slots = 0;
	int64 Handed = 0; // the triangles the copies hand the booleans, as expanded and admitted
	TWeakObjectPtr<UStaticMesh> Written;
	FString WrittenPath; // the object path it was written at
	int64 StoredReadBytes = 0; // what reading it as stored holds (MeshReadBytes), from the read-back
	// The compile's part of the memory the compiles share, from before its mesh parts are read until it has answered.
	McpCharWork::FHoldRef Hold = MakeShared<McpCharWork::FHold, ESPMode::ThreadSafe>();
};
using FHsCompileRef = TSharedRef<FHsCompile, ESPMode::ThreadSafe>;
using FHsSocket = TSharedPtr<FMcpBridgeWebSocket>;

/** Whether the compile may write its asset: not a package it reads, and nothing there but a static mesh (replaced). */
bool HsCheckOutput(FHsCompile& C, FString& Why, FString& Code)
{
	// A mesh part by its package as named, and by its asset wherever it went since (renamed or moved to the output path).
	TArray<TWeakObjectPtr<UObject>> Parts;
	for (const FPart& Part : C.Program.Parts)
	{
		if (Part.MeshAsset.IsValid()) Parts.Add(Part.MeshAsset.Get());
	}
	if (McpCharWork::ReadsFrom(C.AssetPath, C.Sources, Why, Code) || McpCharWork::NowReadsFrom(C.AssetPath, Parts, Why, Code)) return false;
	UObject* Existing = nullptr;
	if (!McpCheckOwnOutputPath(C.AssetPath, UStaticMesh::StaticClass(), nullptr, Existing, Why, Code)) return false;
	C.bReplacing = Existing != nullptr;
	return true;
}

/** The material of every slot the parts use, loaded by path (on the game thread, at each step that needs them). */
bool HsLoadMaterials(const FHsCompile& C, TArray<UMaterialInterface*>& Out, FString& Why)
{
	int32 Slots = 1;
	for (const FPart& Part : C.Program.Parts) Slots = FMath::Max(Slots, Part.Material + 1);
	Out.Init(nullptr, FMath::Max(Slots, C.MaterialPaths.Num()));
	for (int32 I = 0; I < C.MaterialPaths.Num(); ++I)
	{
		if (C.MaterialPaths[I].IsEmpty()) continue;
		Out[I] = Cast<UMaterialInterface>(McpLoadAsset(SanitizeProjectRelativePath(C.MaterialPaths[I])));
		if (!Out[I])
		{
			Why = FString::Printf(TEXT("materials[%d]: no material at %s"), I, *C.MaterialPaths[I]);
			return false;
		}
	}
	return true;
}

/** Worker: the parts tessellated and, through Manifold, the chain run. */
void HsBuild(FHsCompile& C, const McpCharWork::FRun& Run)
{
	Run.Progress(5.0f, TEXT("tessellating the parts"));
	// The compile's part of the memory, counted again where a mesh part's repair gives the copies more triangles.
	auto Admit = [&C](int64 Triangles, FString& OutWhy, FString& OutCode)
	{
		if (!McpCharWork::Need(C.Hold, C.Program.MeshBytes + HeldTriangleBytes * Triangles, TEXT("This compile"), OutWhy, OutCode)) return false;
		C.Handed = Triangles;
		return true;
	};
	if (!Expand(C.Program, C.Instances, C.Why, C.Code, Run.Flag(), Admit)) return;
	if (C.bEngine)
	{
		C.bOk = true;
		return;
	}
	Run.Progress(20.0f, FString::Printf(TEXT("running the chain of %d copies through Manifold"), C.Instances.Num()));
	C.bOk = Evaluate(C.Program, C.Instances, false, C.Built, C.Stats, C.Why, C.Code, Run.Flag());
}

TSharedPtr<FJsonObject> HsWrittenResult(const FHsCompile& C, const FString& Path)
{
	const TSharedPtr<FJsonObject> Result = C.Stats.IsValid() ? C.Stats : TSharedPtr<FJsonObject>(MakeShared<FJsonObject>());
	Result->SetStringField(TEXT("assetPath"), Path);
	Result->SetBoolField(TEXT("replaced"), C.bReplacing);
	Result->SetNumberField(TEXT("parts"), C.Program.Parts.Num());
	Result->SetArrayField(TEXT("changedAssets"), {MakeShared<FJsonValueString>(Path)});
	return Result;
}

/** Game thread, last: the mesh checked to be the one proved, still where it was written, the actor placed and the
 *  answer sent. */
void HsAnswer(UEngineWireSubsystem& Self, const FHsCompileRef& C, const McpCharWork::FRun& Run, const FHsSocket& Socket)
{
	UStaticMesh* Mesh = C->Written.Get();
	const TSharedPtr<FJsonObject> Result = HsWrittenResult(*C, C->WrittenPath);
	const TCHAR* Unplaced = C->Place.bPlace ? TEXT(" Nothing was placed.") : TEXT("");
	if (!C->Proof.IsValid())
	{
		return McpCharWork::Cancelled(Self, Run, Socket, FString::Printf(TEXT("%s was written and saved; its proof was stopped, so it carries no verdict.%s"), *C->AssetPath, Unplaced), Result);
	}
	// An answer with no verdict, the written path kept in it and nothing placed; CANCELLED instead when a cancel was
	// accepted before it.
	const FString Kept = FString::Printf(TEXT("It keeps no verdict from this call.%s"), Unplaced);
	auto Unproved = [&](const FString& Text, const TCHAR* ErrorCode)
	{
		if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, FString::Printf(TEXT("%s was written and saved; the cancel came before it was checked again. %s"), *C->AssetPath, *Kept), Result);
		McpCharWork::End(Self, Run);
		Self.SendAutomationResponse(Socket, Run.RequestId, false, Text, Result, ErrorCode);
	};
	// The asset again, as it is now: a verdict is reported, and the asset placed, only for the version it was proved on,
	// at the path it was written to (one renamed or moved meanwhile is changed: what is there now was not written). It is
	// read only at the size it was stored at, with that copy's memory asked for first (a mesh of another size has changed).
	if (!Mesh) return Unproved(FString::Printf(TEXT("%s was deleted while it was proved. %s"), *C->AssetPath, *Kept), TEXT("ASSET_NOT_FOUND"));
	const FString ChangedText = McpCharRevision::Changed(C->AssetPath, TEXT("it was proved"), *Kept);
	const int64 ReadBytes = McpCharWork::MeshReadBytes(Mesh);
	if (Mesh->GetPathName() != C->WrittenPath || ReadBytes != C->StoredReadBytes) return Unproved(ChangedText, TEXT("ASSET_CHANGED"));
	McpSpatial::FMesh Now;
	FString Why, Code;
	if (!McpCharWork::Need(C->Hold, C->Hold->Bytes + ReadBytes, TEXT("Reading the written asset again"), Why, Code))
	{
		Why.RemoveFromEnd(TEXT(" Nothing was written."));
		return Unproved(FString::Printf(TEXT("%s was written, saved and proved, but could not be read again to confirm it is the version proved: %s %s"), *C->AssetPath, *Why, *Kept), *Code);
	}
	if (!McpSpatialMeshes::ReadStaticMesh(Mesh, FTransform::Identity, Now, Why) || !McpCharRevision::Same(Now, C->Stored)) return Unproved(ChangedText, TEXT("ASSET_CHANGED"));
	const FString Verdict = C->Proof->GetStringField(TEXT("verdict"));
	Result->SetStringField(TEXT("verdict"), Verdict);
	Result->SetObjectField(TEXT("proof"), C->Proof);
	Result->SetNumberField(TEXT("materialSlots"), C->Slots);
	// The level edit and the answer cannot be taken back by a cancel: one accepted before this point places nothing.
	if (!McpCharWork::Commit(Self, Run))
	{
		return McpCharWork::Cancelled(Self, Run, Socket, FString::Printf(TEXT("%s was written, saved and proved (%s) before the cancel came.%s"), *C->AssetPath, *Verdict, Unplaced), Result);
	}
	if (C->Place.bPlace && !PlaceActor(C->Place, Mesh, Run.RequestId, Result, Why, Code))
	{
		McpCharWork::End(Self, Run);
		Self.SendAutomationResponse(Socket, Run.RequestId, false, Why, Result, Code);
		return;
	}
	McpCharWork::End(Self, Run);
	Self.SendAutomationResponse(Socket, Run.RequestId, true,
		FString::Printf(TEXT("Built %s through %s: %d triangles from %d copies of %d parts; proof %s."), *Result->GetStringField(TEXT("assetPath")), C->bEngine ? TEXT("engine") : TEXT("manifold"),
			C->Triangles, C->Instances.Num(), C->Program.Parts.Num(),
			*(Verdict == TEXT("pass") ? Verdict : FString::Printf(TEXT("%s (%s)"), *Verdict, *FMcpRuleJudge::InWords(C->Proof->GetArrayField(TEXT("violations")))))),
		Result);
}

/** Game thread, after the chain: the asset written and read back as stored, then proved on a worker thread. */
void HsWrite(UEngineWireSubsystem& Self, const FHsCompileRef& C, const McpCharWork::FRun& Run, const FHsSocket& Socket)
{
	const TCHAR* NotWritten = TEXT("the program was not finished and nothing was written.");
	// Until the write, an error answers CANCELLED instead once a cancel was accepted (Refused).
	if (McpCharWork::Cancelling(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	if (!C->bOk) return McpCharWork::Refused(Self, Run, Socket, C->Why, C->Code);
	if (C->bEngine && !Evaluate(C->Program, C->Instances, true, C->Built, C->Stats, C->Why, C->Code)) return McpCharWork::Refused(Self, Run, Socket, C->Why, C->Code);
	if (C->Built.NumTriangles() == 0)
	{
		if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
		McpCharWork::End(Self, Run);
		Self.SendAutomationResponse(Socket, Run.RequestId, false, TEXT("The program leaves no solid (every part is cut away or the intersections are empty). Nothing was written."),
			C->Stats, TEXT("EMPTY_RESULT"));
		return;
	}
	// The output and the materials again, as they are now: either may have changed while the chain ran.
	FString Why, Code;
	TArray<UMaterialInterface*> Materials;
	if (!HsCheckOutput(*C, Why, Code)) return McpCharWork::Refused(Self, Run, Socket, Why, Code);
	if (!HsLoadMaterials(*C, Materials, Why)) return McpCharWork::Refused(Self, Run, Socket, Why, TEXT("ASSET_NOT_FOUND"));
	// The compile's part of the memory, kept across its stages, asked for once more before anything is written: the
	// stored mesh it reads back and proves beside the copies has the triangles it writes.
	const auto ProofBytes = [&C](int64 Stored) { return C->Program.MeshBytes + HeldTriangleBytes * (C->Handed + Stored); };
	if (!McpCharWork::Need(C->Hold, ProofBytes(C->Built.NumTriangles()), TEXT("This compile's proof"), Why, Code)) return McpCharWork::Refused(Self, Run, Socket, Why, Code);
	// The write cannot be stopped part way: a cancel accepted before this point writes nothing, one during it is told so.
	if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	UStaticMesh* Mesh = McpWriteStaticMesh(C->Built, Materials, C->AssetPath, FVector::ZeroVector, C->Collision, Code, Why);
	if (!Mesh) return McpCharWork::Failed(Self, Run, Socket, Why, Code);
	C->Written = Mesh;
	C->WrittenPath = Mesh->GetPathName();
	C->Slots = Materials.Num();
	C->Triangles = C->Built.NumTriangles();
	C->Built = McpSpatial::FMesh();
	// The proof reads the asset back as the engine stored it, not the mesh in memory.
	if (!McpSpatialMeshes::ReadStaticMesh(Mesh, FTransform::Identity, C->Stored, Why))
	{
		return McpCharWork::Failed(Self, Run, Socket, FString::Printf(TEXT("%s was written but could not be read back: %s"), *Mesh->GetPathName(), *Why), TEXT("READ_BACK_FAILED"));
	}
	C->StoredReadBytes = McpCharWork::MeshReadBytes(Mesh);
	// The part again for the mesh as stored, never raised past what the others leave: a refusal keeps the asset, unproved.
	if (!McpCharWork::Need(C->Hold, ProofBytes(C->Stored.NumTriangles()), TEXT("This compile's proof"), Why, Code))
	{
		Why.RemoveFromEnd(TEXT(" Nothing was written."));
		return McpCharWork::Failed(Self, Run, Socket, FString::Printf(TEXT("%s was written and saved, but its proof was not run: %s It carries no verdict and was not placed."), *C->AssetPath, *Why), Code);
	}
	// The proof may be stopped again: the asset then stays written, with no verdict.
	McpCharWork::Reopen(Self, Run);
	Run.Progress(60.0f, TEXT("proving the stored mesh against the program"));
	if (!McpCharWork::Then(Run, [C, Run]() { C->Proof = Audit(C->Stored, &C->Program, C->Instances, C->Options, Run.Flag()); },
			[C, Run, Socket](UEngineWireSubsystem& Owner) { HsAnswer(Owner, C, Run, Socket); }))
	{
		// A cancel accepted since the stage reopened is answered as one, under the lock the transport accepts it under.
		const TCHAR* Unplaced = C->Place.bPlace ? TEXT(" Nothing was placed.") : TEXT("");
		if (!McpCharWork::Commit(Self, Run))
		{
			return McpCharWork::Cancelled(Self, Run, Socket, FString::Printf(TEXT("%s was written and saved; the cancel came before its proof started, so it carries no verdict.%s"), *C->AssetPath, Unplaced),
				HsWrittenResult(*C, C->WrittenPath));
		}
		McpCharWork::Failed(Self, Run, Socket, FString::Printf(TEXT("%s was written and saved, but its proof did not start: %s. It carries no verdict and was not placed."), *C->AssetPath, McpCharWork::NoWorker()),
			TEXT("WORKER_UNAVAILABLE"));
	}
}
} // namespace

bool HandleCompileHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FHsCompileRef C = MakeShared<FHsCompile, ESPMode::ThreadSafe>();
	FString Why, Code;
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	if (!ParseProgram(Payload, C->Program, Why, Code)) return Fail(Why, Code);
	const FString Kernel = McpCharJson::String(Payload, TEXT("kernel"), TEXT("manifold")).ToLower();
	if (Kernel != TEXT("manifold") && Kernel != TEXT("engine")) return Fail(FString::Printf(TEXT("kernel '%s' is not manifold or engine"), *Kernel), TEXT("INVALID_ARGUMENT"));
	C->bEngine = Kernel == TEXT("engine");
	C->Collision = McpCharJson::String(Payload, TEXT("collision"), TEXT("complex")).ToLower();
	if (C->Collision != TEXT("box") && C->Collision != TEXT("complex") && C->Collision != TEXT("none"))
		return Fail(FString::Printf(TEXT("collision '%s' is not box, complex or none"), *C->Collision), TEXT("INVALID_ARGUMENT"));
	if (!McpCharJson::OutputPath(Payload, TEXT("/Game/GeneratedMeshes/"), TEXT("SM_HardSurface"), C->AssetPath, Why)) return Fail(Why, TEXT("INVALID_PATH"));
	for (const FPart& Part : C->Program.Parts)
	{
		if (!Part.MeshPackage.IsEmpty()) C->Sources.AddUnique(Part.MeshPackage);
	}
	// A static mesh there is replaced in place; a mesh part's own asset, or any other asset there, is refused before
	// anything is built.
	if (!HsCheckOutput(*C, Why, Code)) return Fail(Why, Code);
	const TArray<TSharedPtr<FJsonValue>>* MaterialPaths = nullptr;
	if (Payload->TryGetArrayField(TEXT("materials"), MaterialPaths) && MaterialPaths)
	{
		for (int32 I = 0; I < MaterialPaths->Num() && I < 64; ++I) C->MaterialPaths.Add((*MaterialPaths)[I]->AsString());
	}
	TArray<UMaterialInterface*> Materials;
	if (!HsLoadMaterials(*C, Materials, Why)) return Fail(Why, TEXT("ASSET_NOT_FOUND"));
	C->Place = ReadPlaceRequest(Payload, C->AssetPath);
	AStaticMeshActor* Reused = nullptr;
	if (C->Place.bPlace && !FindPlacedActor(C->Place, C->AssetPath, Reused, Why, Code)) return Fail(Why, Code);
	// The mesh parts read last, once everything cheaper has been checked, each asset once and within the ceiling, their
	// memory taken before each is read (MEMORY_BUSY while other compiles hold it), then the chain's.
	auto Need = [&C, &Why, &Code](int64 Bytes) { return McpCharWork::Need(C->Hold, Bytes, TEXT("This compile"), Why, Code); };
	if (!ReadMeshParts(C->Program, Need, Why, Code)) return Fail(Why, Code);
	if (!Need(C->Program.MeshBytes + HeldTriangleBytes * ProgramTriangles(C->Program))) return Fail(Why, Code);
	C->Options = ReadAuditOptions(Payload, &C->Program);
	const McpCharWork::FRun Run = McpCharWork::Begin(Self, RequestId, TEXT("manage_geometry compile_hard_surface"));
	if (!McpCharWork::Then(Run, [C, Run]() { HsBuild(*C, Run); }, [C, Run, Socket](UEngineWireSubsystem& Owner) { HsWrite(Owner, C, Run, Socket); }))
	{
		McpCharWork::Refused(Self, Run, Socket, FString::Printf(TEXT("The compile did not start: %s. Nothing was written."), McpCharWork::NoWorker()), TEXT("WORKER_UNAVAILABLE"));
	}
	return true;
}
#else
bool HandleCompileHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("compile_hard_surface needs Geometry Script, which this engine lacks"), TEXT("GEOMETRY_SCRIPT_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpHardSurface
