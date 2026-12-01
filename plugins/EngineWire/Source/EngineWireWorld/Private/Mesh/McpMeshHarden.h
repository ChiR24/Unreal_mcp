// Copyright (c) 2025 EngineWire Contributors
//
// External mesh hardening (T038): an imported mesh (USD, FBX, OBJ, glTF, a scan) made sound for the engine, without
// touching what was authored right. Degenerate faces go; faces wound against their neighbours are turned to agree, the
// neighbours being those that share an edge and those whose corners only lie at the same places (an unwelded seam), by
// majority of area in each joined piece; then the seams are welded where their faces agree, and a closed piece that
// encloses a negative volume (inside out) is turned round. An open piece keeps the side it was authored facing: a wall or
// a room seen from inside is not "inside out". Turned faces take their normals with them; hard edges and UV seams stay.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;

namespace UE::Geometry
{
class FDynamicMesh3;
}

namespace McpMeshHarden
{
struct FOptions
{
	double WeldCm = 0.01;        // corners closer than this are one place
	bool bOrient = true;         // turn faces to agree with their neighbours
	bool bTurnInsideOut = true;  // turn closed pieces that enclose a negative volume
	bool bRecomputeNormals = false;
	double HardEdgeDegrees = 60.0;  // with bRecomputeNormals: faces meeting at a sharper angle keep a hard edge
};

struct FStats
{
	int32 DegenerateRemoved = 0;
	int32 TrianglesTurned = 0;     // turned to agree with their neighbours
	int32 PiecesTurned = 0;        // closed pieces turned outward
	int32 SeamEdgesWelded = 0;     // boundary edge pairs joined
	int32 Conflicts = 0;           // joins whose two sides could not agree (a one-sided surface such as a Moebius strip)
	bool Changed() const { return DegenerateRemoved + TrianglesTurned + PiecesTurned + SeamEdgesWelded > 0; }
};

FStats Harden(UE::Geometry::FDynamicMesh3& Mesh, const FOptions& Options);

bool HandleHardenMesh(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpMeshHarden
