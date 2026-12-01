#include "EnginePCH.h"
#include "Landscape/LandscapeMaterialResources.h"
#include "Render/Buffer.h"
#include "Render/RenderCommand.h"
#include "Render/Texture2D.h"

namespace
{
	bool IsSRGB(DXGI_FORMAT Format)
	{
		switch (Format)
		{
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
		case DXGI_FORMAT_BC1_UNORM_SRGB:
		case DXGI_FORMAT_BC2_UNORM_SRGB:
		case DXGI_FORMAT_BC3_UNORM_SRGB:
		case DXGI_FORMAT_BC7_UNORM_SRGB:
			return true;
		default:
			return false;
		}
	}

	bool IsFloatColor(DXGI_FORMAT Format)
	{
		return Format == DXGI_FORMAT_R32G32B32A32_FLOAT || Format == DXGI_FORMAT_R16G16B16A16_FLOAT ||
		       Format == DXGI_FORMAT_R11G11B10_FLOAT || Format == DXGI_FORMAT_R9G9B9E5_SHAREDEXP ||
		       Format == DXGI_FORMAT_BC6H_UF16 || Format == DXGI_FORMAT_BC6H_SF16;
	}
}

FLandscapeMaterialResources::FLandscapeMaterialResources() = default;
FLandscapeMaterialResources::~FLandscapeMaterialResources() = default;

bool FLandscapeMaterialResources::Initialize(const FLandscapeSampleData& Data)
{
	if (!Data.HasSplatMap() || !Data.IsValid() || Data.SplatMap->GetResource()->GetFormat() != DXGI_FORMAT_R8G8B8A8_UNORM)
		return false;
	FLandscapeLayerParams Params;
	for (int32 Layer = 0; Layer < FLandscapeSampleData::LayerCount; ++Layer)
	{
		const DXGI_FORMAT ColorFormat = Data.Albedos[Layer]->GetResource()->GetFormat();
		const DXGI_FORMAT NormalFormat = Data.Normals[Layer]->GetResource()->GetFormat();
		if (IsSRGB(NormalFormat))
			return false;
		// 정규화 정수 albedo는 sRGB 콘텐츠라는 입력 규약. sRGB SRV와 HDR은 이미 선형이다.
		Params.AlbedoNeedsSRGBDecode.Component(Layer) = !IsSRGB(ColorFormat) && !IsFloatColor(ColorFormat) ? 1.0f : 0.0f;
		Params.NormalEncoding.Component(Layer) = NormalFormat == DXGI_FORMAT_BC5_SNORM ? 3.0f :
		                                        NormalFormat == DXGI_FORMAT_BC5_UNORM ? 2.0f : 1.0f;
		Params.FlipNormalY.Component(Layer) = Data.FlipNormalY[Layer] ? 1.0f : 0.0f;
		Params.BaseColors[Layer] = Data.LayerBaseColors[Layer];
	}
	auto NewBuffer = RenderCommand::CreateConstantBuffer(sizeof(Params));
	if (!NewBuffer || !NewBuffer->GetBuffer())
		return false;
	RenderCommand::UpdateBufferData(NewBuffer.get(), &Params, sizeof(Params));
	SplatMap = Data.SplatMap;
	for (int32 Layer = 0; Layer < FLandscapeSampleData::LayerCount; ++Layer)
	{
		Albedos[Layer] = Data.Albedos[Layer];
		Normals[Layer] = Data.Normals[Layer];
	}
	LayerParamBuffer = std::move(NewBuffer);
	return true;
}

bool FLandscapeMaterialResources::IsValid() const
{
	return SplatMap && LayerParamBuffer && LayerParamBuffer->GetBuffer();
}
