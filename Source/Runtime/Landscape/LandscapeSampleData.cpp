#include "EnginePCH.h"
#include "Landscape/LandscapeSampleData.h"
#include "Render/Texture2D.h"

namespace
{
	bool IsTextureReady(const UTexture2D* Texture)
	{
		return Texture && Texture->GetWidth() > 0 && Texture->GetHeight() > 0 &&
		       Texture->GetResource() && Texture->GetResource()->GetSRV();
	}
}

bool FLandscapeSampleData::IsValid() const
{
	if (ResolutionX < 2 || ResolutionY < 2 ||
	    static_cast<uint64>(Heights.Num()) != static_cast<uint64>(ResolutionX) * ResolutionY)
	{
		return false;
	}
	if (!HasSplatMap())
		return true;
	if (!IsTextureReady(SplatMap))
		return false;

	for (int32 Layer = 0; Layer < LayerCount; ++Layer)
	{
		if (!IsTextureReady(Albedos[Layer]) || !IsTextureReady(Normals[Layer]))
		{
			return false;
		}
	}
	return true;
}

void FLandscapeSampleData::Reset()
{
	*this = FLandscapeSampleData{};
}
