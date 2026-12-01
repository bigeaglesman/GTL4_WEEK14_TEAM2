#pragma once

#include "Landscape/LandscapeSampleData.h"
#include "Math/Vector4.h"
#include <cstddef>

class FConstantBuffer;

inline constexpr uint32 LandscapeSplatTextureSlot = 16;
inline constexpr uint32 LandscapeLayerBufferSlot = 5;

// LandscapeLayers.hlsli의 b5와 동일한 배치. NormalEncoding이 모두 0이면 기존 단일 재질 경로다.
struct alignas(16) FLandscapeLayerParams
{
	FVector4 AlbedoNeedsSRGBDecode = FVector4(0.0f);
	FVector4 NormalEncoding = FVector4(0.0f);
	FVector4 FlipNormalY = FVector4(0.0f);
	FVector4 BaseColors[FLandscapeSampleData::LayerCount] = {};
};
static_assert(sizeof(FLandscapeLayerParams) == 112);
static_assert(offsetof(FLandscapeLayerParams, NormalEncoding) == 16);
static_assert(offsetof(FLandscapeLayerParams, FlipNormalY) == 32);
static_assert(offsetof(FLandscapeLayerParams, BaseColors) == 48);

// 액터·청크·렌더 패킷이 공유한다. 텍스처 소유권은 UAssetManager에 있다.
class FLandscapeMaterialResources
{
public:
	FLandscapeMaterialResources();
	~FLandscapeMaterialResources();
	// GPU 자원을 생성하므로 메인 스레드에서 호출한다. 실패하면 기존 상태를 유지한다.
	bool Initialize(const FLandscapeSampleData& Data);
	bool IsValid() const;
	UTexture2D* GetSplatMap() const { return SplatMap; }
	UTexture2D* GetAlbedo(int32 Layer) const { return Layer >= 0 && Layer < FLandscapeSampleData::LayerCount ? Albedos[Layer] : nullptr; }
	UTexture2D* GetNormal(int32 Layer) const { return Layer >= 0 && Layer < FLandscapeSampleData::LayerCount ? Normals[Layer] : nullptr; }
	FConstantBuffer* GetLayerParamBuffer() const { return LayerParamBuffer.get(); }

private:
	UTexture2D* SplatMap = nullptr;
	UTexture2D* Albedos[FLandscapeSampleData::LayerCount] = {};
	UTexture2D* Normals[FLandscapeSampleData::LayerCount] = {};
	TUniquePtr<FConstantBuffer> LayerParamBuffer;
};
