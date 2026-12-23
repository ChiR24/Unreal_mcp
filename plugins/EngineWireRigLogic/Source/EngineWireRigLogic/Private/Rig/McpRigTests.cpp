// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigPruneTest, "EngineWire.Character.RigProfile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
/** root -> j1 -> j2 -> j4, root -> j3; one group of two inputs, rows for j3 ty, j2 rx, j4 tz, j1 tx, j1 ty. */
McpRig::FBehavior RigChain()
{
	McpRig::FBehavior Rig;
	Rig.LodCount = 2;
	Rig.InputCount = 2;
	Rig.JointNames = {TEXT("root"), TEXT("j1"), TEXT("j2"), TEXT("j3"), TEXT("j4")};
	Rig.Parents = {INDEX_NONE, 0, 1, 0, 2};
	Rig.LodJoints = {{0, 1, 2, 3, 4}, {0, 1, 2, 3, 4}};
	McpRig::FGroup& G = Rig.Groups.AddDefaulted_GetRef();
	G.Lods = {5, 5};
	G.Inputs = {0, 1};
	G.Outputs = {3 * 9 + 1, 2 * 9 + 3, 4 * 9 + 2, 1 * 9 + 0, 1 * 9 + 1};
	G.Values = {1.f, 0.f, 1.f, 0.f, 0.006f, 0.f, 0.004f, 0.f, 0.f, -0.003f};
	G.Joints = {1, 2, 3, 4};
	return Rig;
}
} // namespace

bool FMcpRigPruneTest::RunTest(const FString&)
{
	// The L_inf bound over [0,1]^n is the larger of the positive and the negative sums, attained at a corner.
	{
		const float A[] = {0.5f, -0.2f, 0.3f}, B[] = {-0.5f, -0.4f, 0.1f};
		TestEqual(TEXT("bound: positive side"), McpRig::RowBound(A, 3), 0.8, 1e-6);
		TestEqual(TEXT("bound: negative side"), McpRig::RowBound(B, 3), 0.9, 1e-6);
		// Over real ranges: a driver-joint input in [-1, 1] reaches its magnitude both ways; an unbounded one has none.
		const uint16 In[] = {0, 1, 2};
		const TArray<FVector2d> Ranges = {FVector2d(0, 1), FVector2d(-1, 1), FVector2d(0, 0.5)};
		TestEqual(TEXT("bound: box of ranges"), McpRig::RowBound(A, In, 3, Ranges), 0.5 + 0.2 + 0.15, 1e-6);
		TestEqual(TEXT("bound: box, negative side"), McpRig::RowBound(B, In, 3, Ranges), 0.5 + 0.4, 1e-6);
		const TArray<FVector2d> Open = {FVector2d(0, 1), FVector2d(-UE_DOUBLE_BIG_NUMBER, UE_DOUBLE_BIG_NUMBER), FVector2d(0, 1)};
		TestTrue(TEXT("bound: unbounded column"), McpRig::RowBound(A, In, 3, Open) >= TNumericLimits<double>::Max());
		// PSDs: min(1, w x product of clamped inputs); a negative weight flips the interval.
		const FVector2d P = McpRig::PsdRange(2.0, {FVector2d(0.25, 1.0), FVector2d(-1.0, 0.5)});
		TestEqual(TEXT("psd: low"), P.X, 0.0, 1e-9);
		TestEqual(TEXT("psd: high capped at 1"), P.Y, 1.0, 1e-9);
		const FVector2d N = McpRig::PsdRange(-0.5, {FVector2d(0.5, 1.0)});
		TestEqual(TEXT("psd: negative weight low"), N.X, -0.5, 1e-9);
		TestEqual(TEXT("psd: negative weight high"), N.Y, -0.25, 1e-9);
		// The chord: exact for a point at that reach, capped at a half turn.
		TestEqual(TEXT("chord: quarter turn"), McpRig::Chord(10.0, UE_DOUBLE_HALF_PI), 10.0 * FMath::Sqrt(2.0), 1e-9);
		TestEqual(TEXT("chord: past a half turn"), McpRig::Chord(10.0, 4.0), 20.0, 1e-9);
	}
	const McpRig::FBehavior Rig = RigChain();
	const TArray<double> Reach = {0.0, 0.0, 10.0, 0.0, 0.0};
	const TArray<TArray<double>> E = McpRig::JointErrors(Rig, Reach);
	// Translations add in quadrature; a rotation is the chord its angle bound sweeps at the joint's reach.
	TestEqual(TEXT("error: j1 translation"), E[0][1], 0.005, 1e-6);
	TestEqual(TEXT("error: j2 rotation chord"), E[0][2], 2.0 * 10.0 * FMath::Sin(0.5 * FMath::DegreesToRadians(1.0)), 1e-9);
	TestEqual(TEXT("error: j4"), E[0][4], 0.006, 1e-6);
	TestEqual(TEXT("error: unanimated root"), E[0][0], 0.0, 1e-9);
	// LOD 0 (0.01 cm): j1 goes; j4 would bring its chain to 0.011, so it stays. LOD 1 (0.2 cm): j4 and then j2 go,
	// their chain summing about 0.1855; j3 (1 cm) stays at both.
	const TArray<TSet<uint16>> Skinning = {{4}, {3}};
	const McpRig::FProfile P = McpRig::Prune(Rig, E, {0.01, 0.2}, Skinning);
	TestEqual(TEXT("kept: j1 pruned everywhere"), P.KeptTo[1], int32(INDEX_NONE));
	TestEqual(TEXT("kept: j2 to LOD 0"), P.KeptTo[2], 0);
	TestEqual(TEXT("kept: j3 to LOD 1"), P.KeptTo[3], 1);
	TestEqual(TEXT("kept: j4 to LOD 0 (the chain sum)"), P.KeptTo[4], 0);
	TestEqual(TEXT("bound LOD 0"), P.Bound[0], 0.005, 1e-6);
	TestEqual(TEXT("bound LOD 1"), P.Bound[1], 0.005 + E[1][2] + 0.006, 1e-6);
	TestEqual(TEXT("animated after LOD 0"), P.AnimatedAfter[0], 3);
	TestEqual(TEXT("animated after LOD 1"), P.AnimatedAfter[1], 1);
	// Closure: LOD 0 keeps j4 (skinned) and its chain; LOD 1 keeps j3 (animated, skinned) and the root.
	TestTrue(TEXT("LOD 0 joints"), P.LodJoints[0] == TArray<uint16>({0, 1, 2, 3, 4}));
	TestTrue(TEXT("LOD 1 joints"), P.LodJoints[1] == TArray<uint16>({0, 3}));
	// Tolerances given decreasing are made non-decreasing: LOD 1 prunes at least what LOD 0 did.
	const McpRig::FProfile Q = McpRig::Prune(Rig, E, {0.01, 0.0}, Skinning);
	TestEqual(TEXT("monotone: j1 stays pruned at LOD 1"), Q.KeptTo[1], int32(INDEX_NONE));
	TestEqual(TEXT("monotone: j4 kept to LOD 1"), Q.KeptTo[4], 1);
	// Apply: j1's rows dropped, the rest deepest first, the unused input column dropped, LOD rows a nested prefix.
	const McpRig::FBehavior A = McpRig::Apply(Rig, P);
	const McpRig::FGroup& G = A.Groups[0];
	TestEqual(TEXT("apply: rows kept"), G.Outputs.Num(), 3);
	TestEqual(TEXT("apply: deepest row first (j3 ty)"), int32(G.Outputs[0]), 3 * 9 + 1);
	TestTrue(TEXT("apply: LOD rows"), G.Lods == TArray<uint16>({3, 1}));
	TestTrue(TEXT("apply: input columns"), G.Inputs == TArray<uint16>({0}));
	TestTrue(TEXT("apply: joints"), G.Joints == TArray<uint16>({2, 3, 4}));
	TestEqual(TEXT("apply: values follow their rows"), G.Values[0], 1.f);
	TestEqual(TEXT("closure holds"), McpRig::ClosureViolations(A), 0);
	// A LOD list missing a parent, or LOD rows growing, is a violation.
	McpRig::FBehavior Broken = A;
	Broken.LodJoints[1] = {3, 4};
	Broken.Groups[0].Lods = {1, 3};
	TestEqual(TEXT("closure: orphan and growing rows"), McpRig::ClosureViolations(Broken), 3);
	// Without geometry no listed joint leaves a LOD.
	const McpRig::FProfile NoMesh = McpRig::Prune(Rig, E, {0.01, 0.2}, {});
	TestEqual(TEXT("no geometry: LOD 1 list kept"), NoMesh.LodJoints[1].Num(), 5);
	// Plateaus: a sweep that stops moving for its last quarter, one that keeps moving, one that never moves.
	TestEqual(TEXT("plateau: last quarter flat"), McpRig::PlateauFraction({1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0}), 0.25, 1e-9);
	TestEqual(TEXT("plateau: moving to the end"), McpRig::PlateauFraction({0.0, 0.0, 1.0, 1.0}), 0.0, 1e-9);
	TestEqual(TEXT("plateau: under 1% of the mean step is flat"), McpRig::PlateauFraction({1.0, 1.0, 0.001}), 1.0 / 3.0, 1e-9);
	TestEqual(TEXT("plateau: inert"), McpRig::PlateauFraction({0.0, 0.0, 0.0}), 0.0, 1e-9);
	return true;
}

#if MCP_HAS_RIGLOGIC
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Misc/Paths.h"
#include "Rig/McpRigProfile.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <unistd.h>
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigSameFileTest, "EngineWire.Character.RigProfileSameFile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// compile_rig_profile never writes its .dna over the source: a hard link (another path, the same file) is the source.
bool FMcpRigSameFileTest::RunTest(const FString&)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigSameFile"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	IFileManager::Get().MakeDirectory(*Dir, true);
	const FString Source = Dir / TEXT("Source.dna"), Hard = Dir / TEXT("Hard.dna"), Copy = Dir / TEXT("Copy.dna");
	TestTrue(TEXT("files made"), FFileHelper::SaveStringToFile(TEXT("dna"), *Source) && FFileHelper::SaveStringToFile(TEXT("dna"), *Copy));
#if PLATFORM_WINDOWS
	const bool bHard = CreateHardLinkW(*Hard, *Source, nullptr) != 0;
#else
	const bool bHard = link(TCHAR_TO_UTF8(*Source), TCHAR_TO_UTF8(*Hard)) == 0;
	const FString Soft = Dir / TEXT("Soft.dna");
	TestTrue(TEXT("a symbolic link is the same file"), symlink(TCHAR_TO_UTF8(*Source), TCHAR_TO_UTF8(*Soft)) == 0 && McpRig::SameFileOnDisk(Soft, Source));
#endif
	TestTrue(TEXT("a hard link made"), bHard);
	TestTrue(TEXT("a hard link is the same file"), bHard && McpRig::SameFileOnDisk(Hard, Source));
	TestTrue(TEXT("one path is the same file"), McpRig::SameFileOnDisk(Source, Source));
	TestFalse(TEXT("a copy is another file"), McpRig::SameFileOnDisk(Copy, Source));
	TestFalse(TEXT("a path with no file is no file"), McpRig::SameFileOnDisk(Dir / TEXT("None.dna"), Source));
	TestFalse(TEXT("no source"), McpRig::SameFileOnDisk(Source, FString()));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRigPutBackTest, "EngineWire.Character.RigProfilePutBack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A failed compile puts an output's file back, or removes one it made, only while the file there is the one this call
// wrote: another writer's change stays (even the same bytes, as another file), the writer's refusal says so, and the
// put-back never writes through a link out of the folder.
bool FMcpRigPutBackTest::RunTest(const FString&)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests/RigPutBack"));
	const FString Real = Dir / TEXT("Real"), Link = Dir / TEXT("Link");
	// The link goes first: the engine's tree delete cannot tell what a link to a removed folder is, and leaves it.
	const auto Clean = [&]()
	{
#if !PLATFORM_WINDOWS
		unlink(TCHAR_TO_UTF8(*Link));
#endif
		IFileManager::Get().DeleteDirectory(*Dir, false, true);
	};
	Clean();
	const FString File = Dir / TEXT("Out.dna");
	FString Why;
	const TArray<uint8> Ours = {1, 2, 3}, Theirs = {4, 5, 6, 7}, Later = {8, 9};
	TArray<uint8> Read;
	FMcpProjectFileStamp Stamp;
	// What this call writes: over the file kept, and the state the writer's stamp gives it.
	const auto WriteOurs = [&](McpRig::FKeptFile& Kept)
	{
		const bool bWritten = McpReplaceProjectFile(File, Ours, Kept.Kept.Stamp, Stamp, Why);
		Kept.Written = McpRig::FileStateWritten(Stamp);
		return bWritten && Kept.Written.bThere && Kept.Written == McpRig::FileStateOf(Ours);
	};
	// A kept file this call wrote over, unchanged since: put back as it was.
	McpRig::FKeptFile Kept;
	TestTrue(TEXT("kept"), McpWriteProjectFile(File, Theirs, Why) && McpRig::KeepFile(File, Kept, Why) && Kept.bHad && Kept.Bytes == Theirs && Kept.Kept.Stamp.bValid);
	TestTrue(TEXT("written over the file kept"), WriteOurs(Kept));
	TestTrue(TEXT("put back over its own"), McpRig::PutBackFile(Kept, Why) && FFileHelper::LoadFileToArray(Read, *File) && Read == Theirs);
	// A write over a file that is no longer the one kept is refused, and the file there stays.
	TestFalse(TEXT("not written over a file changed since it was kept"), McpReplaceProjectFile(File, Ours, Kept.Kept.Stamp, Stamp, Why));
	TestTrue(TEXT("which stays"), FFileHelper::LoadFileToArray(Read, *File) && Read == Theirs);
	// Another writer's update since this call wrote it: left as it is, and said so; the same bytes written again by
	// another writer are another file, and stay too.
	TestTrue(TEXT("kept again"), McpRig::KeepFile(File, Kept, Why) && WriteOurs(Kept) && McpWriteProjectFile(File, Later, Why));
	TestFalse(TEXT("never put back over another writer's update"), McpRig::PutBackFile(Kept, Why));
	TestTrue(TEXT("which stays, and the refusal says so"), FFileHelper::LoadFileToArray(Read, *File) && Read == Later && Why.Contains(TEXT("not the one expected")));
	TestTrue(TEXT("kept a third time"), McpRig::KeepFile(File, Kept, Why) && WriteOurs(Kept) && McpWriteProjectFile(File, Ours, Why));
	TestFalse(TEXT("the same bytes from another writer are another file"), McpRig::PutBackFile(Kept, Why));
	TestTrue(TEXT("and stay"), FFileHelper::LoadFileToArray(Read, *File) && Read == Ours);
	// A state from bytes alone names no file: nothing is put back on it.
	McpRig::FKeptFile Unknown = Kept;
	Unknown.Written = McpRig::FileStateOf(Ours);
	TestFalse(TEXT("no file named, nothing put back"), McpRig::PutBackFile(Unknown, Why));
	TestTrue(TEXT("the file there stays"), FFileHelper::LoadFileToArray(Read, *File) && Read == Ours);
	// Nothing written by this call: nothing to put back.
	McpRig::FKeptFile Untouched;
	TestTrue(TEXT("nothing written is nothing to put back"), McpRig::KeepFile(File, Untouched, Why) && McpRig::PutBackFile(Untouched, Why));
	// Where there was none, the file this call made is removed while it is that file; another writer's file at the
	// name since stays, and so does nothing at all.
	IFileManager::Get().Delete(*File);
	McpRig::FKeptFile None;
	TestTrue(TEXT("none kept"), McpRig::KeepFile(File, None, Why) && !None.bHad && !None.Kept.bThere && !None.Kept.Stamp.bValid);
	TestTrue(TEXT("made where none is"), WriteOurs(None));
	TestFalse(TEXT("not made again where one now is"), McpReplaceProjectFile(File, Theirs, None.Kept.Stamp, Stamp, Why));
	TestTrue(TEXT("the file this call made is removed"), McpRig::PutBackFile(None, Why) && !FPaths::FileExists(File));
	TestTrue(TEXT("nothing there is nothing to remove"), McpRig::PutBackFile(None, Why));
	TestTrue(TEXT("made again"), McpRig::KeepFile(File, None, Why) && WriteOurs(None) && McpWriteProjectFile(File, Theirs, Why));
	TestFalse(TEXT("another writer's file at the name is not removed"), McpRig::PutBackFile(None, Why));
	TestTrue(TEXT("it stays, and the refusal says so"), FFileHelper::LoadFileToArray(Read, *File) && Read == Theirs && Why.Contains(TEXT("not the one this call made")));
	IFileManager::Get().Delete(*File);
	TestTrue(TEXT("states: none equals none, bytes their own"), McpRig::FileStateAt(File) == McpRig::FKeptFile().Kept && McpRig::FileStateOf(Ours) == McpRig::FileStateOf(Ours) && !(McpRig::FileStateOf(Ours) == McpRig::FileStateOf(Theirs)));
#if !PLATFORM_WINDOWS
	// A link on the way leads elsewhere: nothing is kept through it, and the file it reaches is never written to put
	// something back.
	TestTrue(TEXT("a real file"), McpWriteProjectFile(Real / TEXT("In.dna"), Theirs, Why));
	TestTrue(TEXT("a folder link"), symlink(TCHAR_TO_UTF8(*Real), TCHAR_TO_UTF8(*Link)) == 0);
	McpRig::FKeptFile Through;
	TestFalse(TEXT("not kept through the link"), McpRig::KeepFile(Link / TEXT("In.dna"), Through, Why));
	TestTrue(TEXT("the refusal names the link"), Why.Contains(TEXT("link")));
	Through.Path = Link / TEXT("In.dna");
	Through.bHad = true;
	Through.Bytes = Ours;
	Through.Written = McpRig::FileStateAt(Real / TEXT("In.dna"));
	TestFalse(TEXT("a link on the way is not followed"), McpRig::PutBackFile(Through, Why));
	TestTrue(TEXT("and the file it reaches stays"), FFileHelper::LoadFileToArray(Read, *(Real / TEXT("In.dna"))) && Read == Theirs);
#endif
	Clean();
	TestFalse(TEXT("nothing is left behind"), IFileManager::Get().DirectoryExists(*Dir));
	return true;
}
#endif
#endif
