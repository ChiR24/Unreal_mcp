// Copyright (c) 2025 EngineWire Contributors
//
// How a delete's outside users are told to the active caller (McpAssetReferencers.h). Defined here, in the EngineWire
// module, because the reply judge and reply scope they read are its own: the domain modules that include the header
// call these through the module's exports.

#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"

#include "Core/Security/McpReplyJudge.h"
#include "Core/Security/McpReplyScope.h"

bool McpReferencerOutsideCaller(const FString& RefPackage)
{
    return !McpCapabilityPrincipal::ActiveRequestPermitsPath(McpReplyJudge::AnswersTo(RefPackage));
}

void McpTellUsers(TArray<FString>& Users)
{
    const int32 Before = Users.Num();
    Users.RemoveAll([](const FString& User) { return McpReferencerOutsideCaller(User); });
    if (Users.Num() < Before) Users.Emplace(McpReplyScope::Placeholder);
}

bool McpUsedOutsideCaller(const TArray<FString>& Users)
{
    return Users.Contains(McpReplyScope::Placeholder);
}
