// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "Foundation/Solvers/CpSat/McpCpSatLibrary.h"
#include "Foundation/Solvers/CpSat/McpCpSatWire.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCpSatTest, "EngineWire.Foundation.CpSat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The wire format both ways, then models whose optimum is known solved by the library: linear rows with offsets,
// Boolean constraints, enforcement literals, optional intervals and 2D no-overlap, feasible and infeasible.
bool FMcpCpSatTest::RunTest(const FString &) {
  using namespace McpCpSat;
  {
    McpCpSatWire::FWriter W;
    W.Packed(1, TArray<int64>{-1, 300, MAX_int64});
    W.Double(2, -2.5);
    McpCpSatWire::FReader R(W.Bytes.GetData(), W.Bytes.Num());
    TArray<int64> Back;
    TestEqual(TEXT("packed tag"), R.Varint(), uint64(10));
    for (McpCpSatWire::FReader S = R.Sub(); !S.Done();) {
      Back.Add(static_cast<int64>(S.Varint()));
    }
    TestEqual(TEXT("negatives as ten byte two's complement"), Back, TArray<int64>{-1, 300, MAX_int64});
    TestEqual(TEXT("double tag"), R.Varint(), uint64(17));
    TestEqual(TEXT("double"), R.Double(), -2.5);
    TestTrue(TEXT("read to the end"), R.Done() && !R.bBad);
    McpCpSatWire::FReader Short(W.Bytes.GetData(), 3);
    Short.Varint();
    Short.Sub();
    TestTrue(TEXT("a cut message is bad"), Short.bBad);
    // A fixed64 or fixed32 field cut short is bad, and the reader stays inside the message.
    for (const uint32 Wire : {1u, 5u}) {
      McpCpSatWire::FWriter Cut;
      Cut.Tag(3, Wire);
      Cut.Bytes.Append({1, 2, 3});
      McpCpSatWire::FReader Reader(Cut.Bytes.GetData(), Cut.Bytes.Num());
      Reader.Varint();
      const uint8 *Before = Reader.At;
      Reader.Skip(Wire);
      TestTrue(FString::Printf(TEXT("a cut fixed field (wire %u) is bad"), Wire), Reader.bBad && Reader.At == Before);
    }
  }

  FString Why;
  if (!Available(Why)) {
    // Not a skip: packaging fetches OR-Tools for every build, so a checkout without it is not one this test passes.
    AddError(FString::Printf(TEXT("CP-SAT is part of every build (packaging fetches OR-Tools), so this test needs it here. %s"), *Why));
    return false;
  }
  {
    // A copy that does not load is passed over for the next folder, and named if none serves.
    const FString Junk = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("McpCpSatTest"), FGuid::NewGuid().ToString());
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Junk, false, true); };
    FFileHelper::SaveStringToFile(TEXT("not a library"), *FPaths::Combine(Junk, LibraryName()));
#if PLATFORM_UNIX
    AddExpectedError(TEXT("dlopen failed"), EAutomationExpectedErrorFlags::Contains, 2); // the junk copy, once per load below
#endif
    const FLibrary Broken = LoadFrom({Junk});
    TestTrue(TEXT("a broken copy alone does not serve"), !Broken.Solve && !Broken.Handle && Broken.Why.Contains(TEXT("did not load")));
    TArray<FString> Folders{Junk};
    Folders.Append(SearchFolders());
    const FLibrary Next = LoadFrom(Folders);
    TestTrue(TEXT("a broken copy first is passed over for the next folder"), Next.Solve && Next.Handle);
    // Next is not freed. On Windows, from UE 5.2, GetDllHandle answers a library that is already loaded with its handle
    // and takes no reference, so a free here unloaded the copy Library() holds and the Solve below called into unmapped
    // memory, which closed the editor. The library stays loaded for the session either way.
  }
  FParams Params;
  Params.Seconds = 5;
  {
    // x + y = 7, 2x - y + 1 >= 6, minimise x + 3: x = 4, y = 3, objective 7.
    FModel M;
    const int32 X = M.NewInt(0, 10, TEXT("x")), Y = M.NewInt(-10, 10, TEXT("y"));
    M.Linear(FExpr::Var(X).Add(Y, 1), 7, 7);
    FExpr Row = FExpr::Var(X, 2).Add(Y, -1);
    Row.Offset = 1;
    M.Linear(Row, 6, MAX_int32);
    FExpr Cost = FExpr::Var(X);
    Cost.Offset = 3;
    M.Minimize(Cost);
    M.Hint(X, 9);
    const FResult R = Solve(M, Params);
    TestEqual(TEXT("linear: optimal"), FString(StatusName(R.Status)), FString(TEXT("optimal")));
    TestTrue(TEXT("linear: x 4, y 3"), R.Value(X) == 4 && R.Value(Y) == 3);
    TestEqual(TEXT("linear: objective with its offset"), R.Objective, 7.0);
    TestEqual(TEXT("linear: proven bound"), R.Bound, 7.0);
  }
  {
    // b => x >= 8, not b => x <= 2, minimise 5b - x: b = 1, x = 10, objective -5.
    FModel M;
    const int32 B = M.NewBool(TEXT("b")), X = M.NewInt(0, 10, TEXT("x"));
    M.Linear(FExpr::Var(X), 8, 10, {B});
    M.Linear(FExpr::Var(X), 0, 2, {Not(B)});
    M.Minimize(FExpr::Var(B, 5).Add(X, -1));
    const FResult R = Solve(M, Params);
    TestTrue(TEXT("enforced: b and x 10"), R.Status == EStatus::Optimal && R.True(B) && R.Value(X) == 10 && R.Objective == -5);
  }
  {
    // Exactly one of a, b, c; at most one of b, c, d; a implies d; d or c: the only answer is a and d.
    FModel M;
    const int32 A = M.NewBool(), B = M.NewBool(), C = M.NewBool(), D = M.NewBool();
    M.ExactlyOne({A, B, C});
    M.AtMostOne({B, C, D});
    M.Implies(A, {D});
    M.BoolOr({D, C});
    M.Minimize(FExpr::Var(B).Add(C, 1));
    const FResult R = Solve(M, Params);
    TestTrue(TEXT("Boolean: a and d"), R.Status == EStatus::Optimal && R.True(A) && R.True(D) && R.True(Not(B)) && R.True(Not(C)));
  }
  // N two by two boxes in a four by four square, each optional or not: four fit, a fifth does not.
  const auto Boxes = [&](int32 N, bool bOptional, TArray<int32> &Present) {
    FModel M;
    TArray<int32> Xs, Ys;
    FExpr Missing;
    for (int32 I = 0; I < N; ++I) {
      const int32 X = M.NewInt(0, 2), Y = M.NewInt(0, 2);
      const int32 P = bOptional ? M.NewBool() : Always;
      Xs.Add(M.Interval(FExpr::Var(X), 2, P));
      Ys.Add(M.Interval(FExpr::Var(Y), 2, P));
      Present.Add(P);
      if (bOptional) {
        Missing.Add(P, -1);
        Missing.Offset += 1;
      }
    }
    M.NoOverlap2D(Xs, Ys);
    if (bOptional) {
      M.Minimize(Missing); // the count of boxes left out
    }
    return Solve(M, Params);
  };
  TArray<int32> Present;
  TestTrue(TEXT("four boxes fit"), Boxes(4, false, Present).HasSolution());
  TestEqual(TEXT("five boxes do not"), Boxes(5, false, Present).Status, EStatus::Infeasible);
  Present.Reset();
  const FResult Optional = Boxes(6, true, Present);
  int32 Placed = 0;
  for (const int32 P : Present) {
    Placed += Optional.True(P) ? 1 : 0;
  }
  TestTrue(TEXT("six optional boxes: four placed, proven"), Optional.Status == EStatus::Optimal && Placed == 4 && Optional.Objective == 2);
  // Two boxes (the disjunction encoding): two by two on a row, starting in [0, Room - 2]; one of them optional and
  // asked present, and its width turning (2, or 3 when Turn is set).
  const auto Pair = [&](int32 Room, bool bOptional, bool bTurn, int32 &OutX0, int32 &OutX1, bool &bOutPresent) {
    FModel M;
    const int32 X0 = M.NewInt(0, Room - 2), X1 = M.NewInt(0, Room - 2), Turn = M.NewBool();
    const int32 P = bOptional ? M.NewBool() : Always;
    M.Linear(FExpr::Var(Turn), bTurn ? 1 : 0, bTurn ? 1 : 0);
    const int32 AX = M.Interval(FExpr::Var(X0), 2), AY = M.Interval(FExpr::Const(0), 2);
    FExpr Width = FExpr::Var(Turn);
    Width.Offset = 2;
    M.Linear(FExpr(Width).Add(X1, 1), 0, Room); // inside the room however wide
    const int32 BX = M.Interval(FExpr::Var(X1), Width, P), BY = M.Interval(FExpr::Const(0), 2, P);
    M.NoOverlap2D({AX, BX}, {AY, BY});
    if (bOptional) M.Minimize(FExpr::Var(P, -1));
    const FResult R = Solve(M, Params);
    OutX0 = static_cast<int32>(R.Value(X0));
    OutX1 = static_cast<int32>(R.Value(X1));
    bOutPresent = !bOptional || R.True(P);
    return R.Status;
  };
  int32 X0 = 0, X1 = 0;
  bool bPresent = false;
  TestEqual(TEXT("two boxes side by side in four"), Pair(4, false, false, X0, X1, bPresent), EStatus::Optimal);
  TestTrue(TEXT("two boxes apart"), FMath::Abs(X0 - X1) >= 2);
  TestEqual(TEXT("two boxes do not fit in three"), Pair(3, false, false, X0, X1, bPresent), EStatus::Infeasible);
  TestTrue(TEXT("an optional box that cannot fit is left out"), Pair(3, true, false, X0, X1, bPresent) == EStatus::Optimal && !bPresent);
  TestEqual(TEXT("a turned box three wide does not fit beside one in four"), Pair(4, false, true, X0, X1, bPresent), EStatus::Infeasible);
  {
    // A rectangle of area 12 with sides 2 to 5 and the width the larger: 4 x 3.
    FModel M;
    const int32 W = M.NewInt(2, 5), H = M.NewInt(2, 5), A = M.NewInt(0, 25);
    M.Product(FExpr::Var(A), FExpr::Var(W), FExpr::Var(H));
    M.Linear(FExpr::Var(A), 12, 12);
    M.Linear(FExpr::Var(W).Add(H, -1), 1, 25);
    const FResult R = Solve(M, Params);
    TestTrue(TEXT("a product: 12 as 4 x 3"), R.HasSolution() && R.Value(W) == 4 && R.Value(H) == 3);
  }
  return true;
}
#endif
