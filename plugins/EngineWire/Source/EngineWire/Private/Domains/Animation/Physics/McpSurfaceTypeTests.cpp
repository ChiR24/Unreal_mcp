// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for McpSurfaceTypes::Index (create_physical_material's surfaceType, compile_stealth's surfaceLoudness):
// an index is one or two digits naming 0..62, alone or after SurfaceType; a sign, a fraction or a number past int32
// names no surface, instead of being cut or wrapped to one.

#include "Domains/Animation/Physics/McpSurfaceType.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSurfaceTypeIndexTest, "EngineWire.Animation.SurfaceTypeIndex",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSurfaceTypeIndexTest::RunTest(const FString &Parameters) {
  TestEqual(TEXT("Default"), McpSurfaceTypes::Index(TEXT("Default")), 0);
  TestEqual(TEXT("an index"), McpSurfaceTypes::Index(TEXT("3")), 3);
  TestEqual(TEXT("the last index"), McpSurfaceTypes::Index(TEXT("62")), 62);
  TestEqual(TEXT("SurfaceTypeN"), McpSurfaceTypes::Index(TEXT("SurfaceType7")), 7);
  TestEqual(TEXT("one past the last"), McpSurfaceTypes::Index(TEXT("63")), static_cast<int32>(INDEX_NONE));
  TestEqual(TEXT("a fraction is not cut to its whole part"), McpSurfaceTypes::Index(TEXT("1.5")), static_cast<int32>(INDEX_NONE));
  TestEqual(TEXT("nor after SurfaceType"), McpSurfaceTypes::Index(TEXT("SurfaceType1.9")), static_cast<int32>(INDEX_NONE));
  TestEqual(TEXT("a sign is no index"), McpSurfaceTypes::Index(TEXT("+5")), static_cast<int32>(INDEX_NONE));
  TestEqual(TEXT("nor a negative"), McpSurfaceTypes::Index(TEXT("-1")), static_cast<int32>(INDEX_NONE));
  TestEqual(TEXT("a number past int32 does not wrap to 1"), McpSurfaceTypes::Index(TEXT("4294967297")), static_cast<int32>(INDEX_NONE));
  TestEqual(TEXT("an empty key"), McpSurfaceTypes::Index(FString()), static_cast<int32>(INDEX_NONE));
  return true;
}
#endif
