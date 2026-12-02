#pragma once

#include "Math/Vector2.h"
#include "Math/Vector4.h"
#include <cmath>
#include <cstddef>

// VF_Landscape.hlsli의 LandscapeUVParams(b4)와 동일한 16바이트 단위 배치.
struct alignas(16) FLandscapeUVParams
{
	// xy: 1 / (원본 하이트맵 해상도 - 1), zw: SectionBase / (원본 하이트맵 해상도 - 1)
	FVector4 SplatUVScaleBias = FVector4(1.0f, 1.0f, 0.0f, 0.0f);
	// xy: 1 / TileWorldSize, zw: TilingOffset. 오프셋 단위는 UV다.
	FVector4 TilingUVScaleBias = FVector4(0.001f, 0.001f, 0.0f, 0.0f);

	static bool AreTilingSettingsValid(const FVector2& TileWorldSize, const FVector2& TilingOffset)
	{
		return std::isfinite(TileWorldSize.X) && std::isfinite(TileWorldSize.Y) &&
		       TileWorldSize.X > 0.0f && TileWorldSize.Y > 0.0f &&
		       std::isfinite(1.0f / TileWorldSize.X) && std::isfinite(1.0f / TileWorldSize.Y) &&
		       std::isfinite(TilingOffset.X) && std::isfinite(TilingOffset.Y);
	}
};
static_assert(sizeof(FLandscapeUVParams) == 32);
static_assert(offsetof(FLandscapeUVParams, TilingUVScaleBias) == 16);
