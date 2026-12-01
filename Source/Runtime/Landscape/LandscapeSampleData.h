#pragma once

#include "Containers/Array.h"

class UTexture2D;

// 전체 높이 배열은 이 값 타입이 소유한다. 텍스처는 UAssetManager가 관리하므로 참조만 한다.
// albedo는 sRGB 색상 데이터, SplatMap과 normal은 선형 데이터로 해석해야 한다.
struct FLandscapeSampleData
{
	static constexpr int32 LayerCount = 4;

	int32 ResolutionX = 0;
	int32 ResolutionY = 0;
	TArray<uint16> Heights;
	UTexture2D* SplatMap = nullptr;
	UTexture2D* Albedos[LayerCount] = {};
	UTexture2D* Normals[LayerCount] = {};
	bool FlipNormalY[LayerCount] = {};

	bool IsValid() const;
	void Reset();
};
