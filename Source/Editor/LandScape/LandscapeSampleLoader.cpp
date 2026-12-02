#include "EnginePCH.h"
#include "Editor/LandScape/LandscapeSampleLoader.h"
#include "Editor/LandScape/LandscapeEditorTypes.h"
#include "Editor/LandScape/LandscapeFileFormatPng.h"
#include "Editor/LandScape/LandscapeFileFormatRaw.h"
#include "Asset/AssetManager.h"
#include "Asset/AssetUtils.h"
#include "Core/Misc/Paths.h"
#include "Render/Texture2D.h"
#include "Render/Material.h"
#include "stb_image.h"

#include <format>
#include <limits>
#include <utility>

namespace
{
	bool ResolveFile(const FString& Path, const FString& Label, FString& OutPath, FString& OutError)
	{
		OutPath = FAssetUtils::ResolveAssetFilePath(Path);
		std::error_code Error;
		if (OutPath.empty() || !std::filesystem::is_regular_file(FPaths::FromUtf8(OutPath), Error))
		{
			OutError = std::format("{} 파일을 찾을 수 없습니다: '{}'", Label, Path);
			return false;
		}
		return true;
	}

	bool ValidatePng(const FString& Path, const FString& Label, int32 RequiredChannels, bool bRequire16Bit,
	                 FString& OutError)
	{
		int Width = 0, Height = 0, Channels = 0;
		if (_stricmp(FPaths::GetExtension(Path).c_str(), "png") != 0 ||
		    !stbi_info(Path.c_str(), &Width, &Height, &Channels) || Width < 2 || Height < 2)
		{
			OutError = std::format("{}는 가로·세로 2픽셀 이상의 PNG여야 합니다: '{}'", Label, Path);
			return false;
		}
		if (Channels != RequiredChannels || (stbi_is_16_bit(Path.c_str()) != 0) != bRequire16Bit)
		{
			OutError = std::format("{}는 {}비트 {}채널 PNG여야 합니다: '{}'", Label,
			                       bRequire16Bit ? 16 : 8, RequiredChannels, Path);
			return false;
		}
		if (!bRequire16Bit && (Width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
		                      Height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION))
		{
			OutError = std::format("{}가 D3D11 텍스처 최대 크기를 초과합니다: '{}'", Label, Path);
			return false;
		}
		return true;
	}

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

	bool LoadTexture(const FString& Path, const FString& Label, UTexture2D*& OutTexture, FString& OutError)
	{
		OutTexture = UAssetManager::Get().LoadTexture(Path);
		if (!OutTexture || !OutTexture->GetResource() || !OutTexture->GetResource()->GetSRV())
		{
			OutError = std::format("{} 텍스처 로드에 실패했습니다: '{}'", Label, Path);
			return false;
		}
		return true;
	}
}

bool FLandscapeSampleLoader::Load(const FLandscapeImportSettings& Settings, FLandscapeSampleData& OutData,
                                FString& OutError)
{
	OutError.clear();
	FLandscapeSampleData PendingData;
	if (!ValidateInputFiles(Settings, OutError) || !LoadHeightmap(Settings, PendingData, OutError) ||
	    !LoadSurfaceTextures(Settings, PendingData, OutError))
	{
		return false;
	}
	if (!PendingData.IsValid())
	{
		OutError = "로드한 랜드스케이프 샘플 데이터가 유효하지 않습니다.";
		return false;
	}
	OutData = std::move(PendingData);
	return true;
}

bool FLandscapeSampleLoader::ValidateInputFiles(const FLandscapeImportSettings& Settings, FString& OutError)
{
	// UI 외부에서 호출하더라도 잘못된 크기로 오버플로 또는 거대한 배열을 만들지 않는다.
	if (Settings.SectionSizeQuads < 1 || Settings.SectionSizeQuads > 255 ||
	    Settings.SectionsPerComponent < 1 || Settings.SectionsPerComponent > 2 ||
	    Settings.ComponentCountX < 1 || Settings.ComponentCountX > 64 ||
	    Settings.ComponentCountY < 1 || Settings.ComponentCountY > 64)
	{
		OutError = "섹션 크기는 1~255, 컴포넌트별 섹션은 1~2, 컴포넌트 수는 각 축 1~64여야 합니다.";
		return false;
	}
	const int32 TargetX = Settings.GetOverallResolutionX();
	const int32 TargetY = Settings.GetOverallResolutionY();
	if (Settings.HeightmapWidth < 2 || Settings.HeightmapHeight < 2)
	{
		OutError = "하이트맵의 가로·세로 해상도는 2 이상이어야 합니다.";
		return false;
	}
	const uint64 SourcePixelCount = static_cast<uint64>(Settings.HeightmapWidth) * Settings.HeightmapHeight;
	const uint64 TargetPixelCount = static_cast<uint64>(TargetX) * TargetY;
	const uint64 MaxPixelCount = static_cast<uint64>((std::numeric_limits<int32>::max)()) / sizeof(uint16);
	if (SourcePixelCount > MaxPixelCount || TargetPixelCount > MaxPixelCount)
	{
		OutError = "전체 하이트맵이 지원하는 배열 크기를 초과합니다.";
		return false;
	}

	FString Resolved;
	if (!ResolveFile(Settings.HeightmapFilePath, "하이트맵", Resolved, OutError))
		return false;
	const FString Extension = FPaths::GetExtension(Resolved);
	if (_stricmp(Extension.c_str(), "png") == 0)
	{
		if (!ValidatePng(Resolved, "하이트맵", 1, true, OutError))
			return false;
	}
	else if (_stricmp(Extension.c_str(), "raw") == 0 || _stricmp(Extension.c_str(), "r16") == 0)
	{
		std::error_code Error;
		const uint64 FileSize = std::filesystem::file_size(FPaths::FromUtf8(Resolved), Error);
		if (Error || FileSize != SourcePixelCount * sizeof(uint16))
		{
			OutError = std::format("RAW는 {}x{}개의 16비트 little-endian 높이값이어야 합니다: '{}'",
			                       Settings.HeightmapWidth, Settings.HeightmapHeight, Resolved);
			return false;
		}
	}
	else
	{
		OutError = std::format("지원하지 않는 하이트맵 포맷입니다: '{}' (PNG/RAW/R16 필요)", Resolved);
		return false;
	}

	// 스플랫 맵을 생략하면 레이어 경로도 사용하지 않고 단일 머티리얼로 렌더링한다.
	if (!Settings.HasSplatMap())
		return true;
	if (!ResolveFile(Settings.SplatMapFilePath, "SplatMap", Resolved, OutError) ||
	    !ValidatePng(Resolved, "SplatMap", 4, false, OutError))
		return false;

	for (int32 Layer = 0; Layer < FLandscapeSampleData::LayerCount; ++Layer)
	{
		const FLandscapeLayerSource& Source = Settings.Layers[Layer];
		const UMaterial* Material = Source.Material;
		if (Material && (Material->MaterialDomain != EMaterialDomain::Surface ||
		                 Material->BlendMode != EMaterialBlendMode::Opaque))
		{
			OutError = std::format("레이어 {} ({})에는 Surface/Opaque 머티리얼을 선택해 주세요.", Layer, Source.Name);
			return false;
		}
	}
	return true;
}

bool FLandscapeSampleLoader::LoadHeightmap(const FLandscapeImportSettings& Settings, FLandscapeSampleData& OutData,
                                         FString& OutError)
{
	const std::filesystem::path Path = FPaths::FromUtf8(FAssetUtils::ResolveAssetFilePath(Settings.HeightmapFilePath));
	const FLandscapeFileResolution Resolution(static_cast<uint32>(Settings.HeightmapWidth),
	                                          static_cast<uint32>(Settings.HeightmapHeight));
	FLandscapeImportData<uint16> HeightData;
	if (_stricmp(FPaths::GetExtension(Settings.HeightmapFilePath).c_str(), "png") == 0)
		HeightData = FLandscapeHeightFileFormat_Png{}.Import(Path.c_str(), Resolution);
	else
		HeightData = FLandscapeHeightmapFileFormat_Raw{}.Import(Path.c_str(), Resolution);

	if (HeightData.ResultCode == ELandscapeImportResult::Error)
	{
		OutError = std::format("하이트맵 임포트 실패: '{}' ({})", Settings.HeightmapFilePath, HeightData.ErrorMessage);
		return false;
	}
	OutData.ResolutionX = Settings.HeightmapWidth;
	OutData.ResolutionY = Settings.HeightmapHeight;
	OutData.Heights = std::move(HeightData.Data);
	return true;
}

bool FLandscapeSampleLoader::LoadSurfaceTextures(const FLandscapeImportSettings& Settings, FLandscapeSampleData& OutData,
                                               FString& OutError)
{
	if (!Settings.HasSplatMap())
		return true;
	if (!LoadTexture(Settings.SplatMapFilePath, "SplatMap", OutData.SplatMap, OutError))
		return false;
	if (OutData.SplatMap->GetResource()->GetFormat() != DXGI_FORMAT_R8G8B8A8_UNORM)
	{
		OutError = "SplatMap은 색 공간 변환 없는 RGBA8 UNORM 리소스여야 합니다.";
		return false;
	}
	for (int32 Layer = 0; Layer < FLandscapeSampleData::LayerCount; ++Layer)
	{
		const FLandscapeLayerSource& Source = Settings.Layers[Layer];
		const UMaterial* Material = Source.Material ? Source.Material :
		    UAssetManager::GetAssetByPath<UMaterial>("DefaultMaterial");
		if (!Material)
		{
			OutError = "레이어에 사용할 기본 머티리얼을 찾을 수 없습니다.";
			return false;
		}
		UTexture2D* Albedo = Material->GetBaseColorTexture();
		UTexture2D* Normal = Material->GetNormalTexture();
		OutData.Albedos[Layer] = Albedo ? Albedo : UAssetManager::GetAssetByPath<UTexture2D>("WhiteTexture");
		OutData.Normals[Layer] = Normal ? Normal : UAssetManager::GetAssetByPath<UTexture2D>("FlatNormalTexture");
		const auto IsReady = [](const UTexture2D* Texture)
		{
			return Texture && Texture->GetResource() && Texture->GetResource()->GetSRV();
		};
		if (!IsReady(OutData.Albedos[Layer]) || !IsReady(OutData.Normals[Layer]))
		{
			OutError = std::format("레이어 {} ({})의 머티리얼 텍스처가 준비되지 않았습니다.", Layer, Source.Name);
			return false;
		}
		if (IsSRGB(OutData.Normals[Layer]->GetResource()->GetFormat()))
		{
			OutError = std::format("레이어 {} ({}) 머티리얼의 normal은 sRGB가 아닌 선형 포맷이어야 합니다.", Layer, Source.Name);
			return false;
		}
		OutData.FlipNormalY[Layer] = Material->bFlipNormalY;
		OutData.LayerBaseColors[Layer] = Material->BaseColor;
	}
	return true;
}
