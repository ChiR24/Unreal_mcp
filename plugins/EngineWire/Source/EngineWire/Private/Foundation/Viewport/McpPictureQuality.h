// McpPictureQuality.h: a picture or a Play at another scalability level than the editor is set to. It was raised by hand before each
// picture and lowered after it, 156 times in a day, and a script that stopped in between left the editor on High.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpPictureQuality
{
/** Draws at Payload's quality, 0 (low) to 4 (cinematic), until Holder gives it back; why that cannot be, or nothing, as where none
 *  is sent. Of several holders the latest counts. */
FString Take(const FString& Holder, const TSharedPtr<FJsonObject>& Payload);

/** The same for the Play about to begin, until it ends. */
FString TakeForPlay(const TSharedPtr<FJsonObject>& Payload);

/** Holder is done; with the last one gone the editor draws as it was set. A holder that never took any changes nothing. */
void GiveBack(const FString& Holder);

/** Who the Play's is held by. */
constexpr const TCHAR* Play = TEXT("play");
} // namespace McpPictureQuality
