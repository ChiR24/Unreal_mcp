#pragma once

#include "Containers/ArrayView.h"
#include "Engine/Texture.h"
#include "TextureCompiler.h"

// A texture just loaded is built in the background, and until its build is done it answers the size, pixel format, mips
// and memory of the engine's stand-in texture (UTexture2D::GetSizeX and the rest). A read of those finishes the builds
// of the textures it reads first, all at once; a texture not building is left as it is.
inline void McpFinishTextureBuilds(TArrayView<const UTexture *const> Textures)
{
  TArray<UTexture *> Building;
  Building.Reserve(Textures.Num());
  for (const UTexture *Texture : Textures) {
    if (Texture) {
      // Finishing a build changes no setting or source of the texture, only what its getters answer.
      Building.Add(const_cast<UTexture *>(Texture));
    }
  }
  FTextureCompilingManager::Get().FinishCompilation(Building);
}
