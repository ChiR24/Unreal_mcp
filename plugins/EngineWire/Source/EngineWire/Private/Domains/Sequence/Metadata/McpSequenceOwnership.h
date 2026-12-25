#pragma once
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

// Section ownership belongs to the subobject, not the sequence asset as a whole.
namespace McpSequenceOwnership
{
inline auto& Metadata(UObject& Object)
{
#if MCP_HAS_PACKAGE_METADATA_STRUCT
    return Object.GetOutermost()->GetMetaData();
#else
    return *Object.GetOutermost()->GetMetaData();
#endif
}
inline FString Get(UObject* Object, FName Key) { return Metadata(*Object).GetValue(Object, Key); }
inline void Put(UObject* Object, FName Key, const FString& Value) { Metadata(*Object).SetValue(Object, Key, *Value); }
}
