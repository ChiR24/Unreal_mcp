// Copyright (c) 2025 EngineWire Contributors
//
// A film (control_editor start_video_capture) read for a sheet of its pictures. It is hundreds of files and the list of how long
// each stands on the screen: a caller that wanted to see what happened in it had to choose and join them with tools of its own.

#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Algo/BinarySearch.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpSystemControlHandlers {

bool McpOpenFilm(FString Path, FMcpFilm& Out) {
  FPaths::NormalizeDirectoryName(Path);
  Path.RemoveFromEnd(TEXT(".mp4"));
  FString List = Path / TEXT("frames.ffconcat");
  FString Full, Root, Code, Why, Name;
  TArray<FString> Lines;
  // An hour at 60 pictures a second is 10 MB of list; what is larger is none, and is not read.
  if (Path.IsEmpty() || !ResolveOutputFile(List, Full, Root, Code, Why, /*bToRead=*/true) || IFileManager::Get().FileSize(*Full) > 16 * 1024 * 1024 ||
      !FFileHelper::LoadFileToStringArray(Lines, *Full)) {
    return false;
  }
  // file 'frame_000012.jpg', then how long it stands: duration 0.0334. The last one is named once more, without a duration.
  for (const FString& Line : Lines) {
    if (Line.StartsWith(TEXT("file '"))) {
      Name = Line.Mid(6).LeftChop(1);
    } else if (Line.StartsWith(TEXT("duration ")) && !Name.IsEmpty()) {
      Out.Files.Add(FPaths::GetPath(List) / Name);
      Out.Starts.Add(Out.Seconds);
      Out.Seconds += FCString::Atod(*Line.Mid(9));
    }
  }
  return Out.Files.Num() > 0;
}

int32 FMcpFilm::At(double Second) const {
  return FMath::Max(0, static_cast<int32>(Algo::UpperBound(Starts, Second)) - 1);
}

}  // namespace McpSystemControlHandlers
