// Copyright (c) 2025 EngineWire Contributors
//
// The project's own C++ source, for list_cpp_classes (McpCppSourceList.cpp) and read_cpp_class (McpCppSourceRead.cpp).
// Nothing outside the project's Source folder is listed or read, and nothing for a caller held to path prefixes.

#pragma once

#include "CoreMinimal.h"

struct FModuleContextInfo;

namespace McpCppSource {
// The project's Source folder, full path ending in /.
FString SourceDir();
// A full path as the project names it: relative to the project folder (Source/MyGame/Public/X.h), / separated.
FString ProjectRelative(const FString& FullPath);
// header (.h .hpp .hh .hxx .inl), source (.cpp .cc .cxx .c .ispc) or rules (.cs: Build.cs, Target.cs); empty for any
// other file, which is never listed or read.
FString KindOf(const FString& Path);
// The project module whose folder holds FullPath, or null (a Target.cs beside the modules).
const FModuleContextInfo* ModuleOf(const FString& FullPath);
// Why a caller held to path prefixes is refused (PATH_NOT_PERMITTED), or empty for any other caller: the Source folder
// lies under none of its prefixes.
FString PathRestrictedRefusal();
// The outermost symbolic link (or Windows reparse point) on the way to FullPath, a path under the Source folder: the
// Source folder itself, a folder below it, or the file. Empty when there is none. A file reached through a link is
// neither listed nor read, since a link can lead out of the project.
FString LinkOnTheWay(const FString& FullPath);
// The refusal for reading FullPath when a link is on the way to it; empty when there is none.
FString LinkRefusal(const FString& FullPath);
} // namespace McpCppSource
