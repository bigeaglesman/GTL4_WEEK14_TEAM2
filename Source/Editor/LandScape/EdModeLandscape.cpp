#include "EnginePCH.h"
#include "Editor/LandScape/EdModeLandscape.h"
#include "Editor/LandScape/LandscapeFileFormatPng.h"
#include "Editor/LandScape/LandscapeFileFormatRaw.h"
#include "Core/EngineLog.h"
#include "LandscapeSampleLoader.h"
#include "Editor/KurisuEd/Editor.h"          
#include "Editor/KurisuEd/EditorEngine.h"
#include "GameFramework/Actor/LandscapeActor.h"
#include "Landscape/LandscapeUVParams.h"
#include "Math/Transform.h"
#include "Render/LineBatcher.h"
#include "Render/Material.h"

#include <algorithm>
#include <filesystem>
#include <format>

namespace
{
	// 확장자로 포맷을 골라 하이트맵을 읽는다. 미리보기와 임포트가 같이 쓴다
	FLandscapeImportData<uint16> LoadHeightmapFile(const FString& FilePath, const FLandscapeFileResolution& ExpectedResolution)
	{
		const FString Ext = FPaths::GetExtension(FilePath, false);
		const std::filesystem::path WidePath = FPaths::FromUtf8(FilePath);

		if (_stricmp(Ext.c_str(), "png") == 0)
			return FLandscapeHeightFileFormat_Png().Import(WidePath.c_str(), ExpectedResolution);
		if (_stricmp(Ext.c_str(), "raw") == 0 || _stricmp(Ext.c_str(), "r16") == 0)
			return FLandscapeHeightmapFileFormat_Raw().Import(WidePath.c_str(), ExpectedResolution);

		FLandscapeImportData<uint16> Result;
		Result.ResultCode = ELandscapeImportResult::Error;
		Result.ErrorMessage = std::format("지원하지 않는 하이트맵 포맷: '{}'", FilePath);
		return Result;
	}

	// 하이트맵 16bit 값 → 로컬 높이. LandscapeComponent.cpp·VF_Landscape.hlsli와 같은 식이어야 미리보기와 실제 지형이 겹친다
	float ToLocalHeight(uint16 Height)
	{
		return (static_cast<float>(Height) - 32768.0f) / 128.0f;
	}
}

bool FEdModeLandscape::RefreshImportHeightData()
{
	ImportLandscape_Data.Empty();
	ImportDataWidth = 0;
	ImportDataHeight = 0;

	const FLandscapeImportSettings& Settings = UISettings;
	if (Settings.HeightmapFilePath.empty() || Settings.HeightmapWidth <= 0 || Settings.HeightmapHeight <= 0)
		return false;

	FLandscapeImportData<uint16> HeightData = LoadHeightmapFile(
	    Settings.HeightmapFilePath,
	    FLandscapeFileResolution(static_cast<uint32>(Settings.HeightmapWidth), static_cast<uint32>(Settings.HeightmapHeight)));
	if (HeightData.ResultCode == ELandscapeImportResult::Error)
	{
		KRS_LOG(Warning, "하이트맵 미리보기를 읽지 못했다: '{}' ({})", Settings.HeightmapFilePath, HeightData.ErrorMessage);
		return false;
	}

	ImportLandscape_Data = std::move(HeightData.Data);
	ImportDataWidth = Settings.HeightmapWidth;
	ImportDataHeight = Settings.HeightmapHeight;
	return true;
}

uint16 FEdModeLandscape::GetImportHeight(int32 X, int32 Y) const
{
	const int32 SrcX = (std::min)(X, ImportDataWidth - 1);  // 모자라면 가장자리 값으로 채움
	const int32 SrcY = (std::min)(Y, ImportDataHeight - 1); // 남으면 자연히 잘려 나감
	return ImportLandscape_Data[SrcY * ImportDataWidth + SrcX];
}

void FEdModeLandscape::DrawNewLandscapePreview(FLineBatcher& Lines) const
{
	if (!HasImportHeightData())
		return;

	const FLandscapeImportSettings& Settings = UISettings;

	// 로컬 단위는 쿼드 1칸 = 1이다. 액터 변환(Scale 포함)을 곱해 월드 크기가 된다.
	const int32 QuadsPerSection = Settings.SectionSizeQuads;
	const int32 SectionCountX = Settings.ComponentCountX * Settings.SectionsPerComponent;
	const int32 SectionCountY = Settings.ComponentCountY * Settings.SectionsPerComponent;
	const int32 SizeX = QuadsPerSection * SectionCountX;
	const int32 SizeY = QuadsPerSection * SectionCountY;

	const FMatrix LocalToWorld = FTransform(Settings.Rotation, Settings.Location, Settings.Scale).GetLocalMatrix();
	auto ToWorld = [this, &LocalToWorld](int32 X, int32 Y)
	{
		return LocalToWorld.TransformPosition(
		    FVector(static_cast<float>(X), static_cast<float>(Y), ToLocalHeight(GetImportHeight(X, Y))));
	};

	const FVector4 ComponentColor(0.2f, 1.0f, 0.3f, 1.0f);
	const FVector4 SectionColor(0.1f, 0.45f, 0.15f, 1.0f);

	// 섹션 경계마다 선을 긋되, 직선 하나가 아니라 정점마다 짧은 선분을 이어 지형 높이를 따라 꺾이게 한다.
	// 모든 격자선을 그리면 1025x1025에서 약 200만 선분이라, 경계선만 그린다 (섹션 16개면 약 3.5만 선분).
	// 컴포넌트 경계(섹션 SectionsPerComponent개마다)는 밝은 색이다.
	// FLineBatcher는 한 프레임에 선분 32,768개(정점 65,536개)까지만 받고 넘치면 조용히 버린다.
	// 2049 하이트맵이면 경계선 66줄 × 2048칸 ≈ 13.5만 선분이라, 먼저 그린 방향의 일부만 남고 다른 방향은 통째로 사라진다.
	// 그래서 두 방향을 합친 전체 선분 수가 예산을 넘지 않게 간격(Stride)을 정한다. 나머지 절반은 다른 디버그 선 몫으로 남긴다
	constexpr int32 SegmentBudget = 16384;
	const int32 NumLines = (SectionCountX + 1) + (SectionCountY + 1);
	const int32 MaxSegmentsPerLine = (std::max)(1, SegmentBudget / NumLines);
	const int32 StrideX = (std::max)(1, (SizeX + MaxSegmentsPerLine - 1) / MaxSegmentsPerLine);
	const int32 StrideY = (std::max)(1, (SizeY + MaxSegmentsPerLine - 1) / MaxSegmentsPerLine);

	for (int32 i = 0; i <= SectionCountX; ++i)
	{
		const int32 X = i * QuadsPerSection;
		const FVector4& Color = (i % Settings.SectionsPerComponent) == 0 ? ComponentColor : SectionColor;
		FVector Prev = ToWorld(X, 0);
		for (int32 Y = StrideY; ; Y += StrideY)
		{
			const int32 ClampedY = (std::min)(Y, SizeY); // 마지막 점은 항상 끝(SizeY)에 닿게 한다
			const FVector Next = ToWorld(X, ClampedY);
			Lines.AddLine(Prev, Next, Color);
			Prev = Next;
			if (ClampedY == SizeY)
				break;
		}
	}
	for (int32 j = 0; j <= SectionCountY; ++j)
	{
		const int32 Y = j * QuadsPerSection;
		const FVector4& Color = (j % Settings.SectionsPerComponent) == 0 ? ComponentColor : SectionColor;
		FVector Prev = ToWorld(0, Y);
		for (int32 X = StrideX; ; X += StrideX)
		{
			const int32 ClampedX = (std::min)(X, SizeX);
			const FVector Next = ToWorld(ClampedX, Y);
			Lines.AddLine(Prev, Next, Color);
			Prev = Next;
			if (ClampedX == SizeX)
				break;
		}
	}
}

void FEdModeLandscape::ImportLandscape()
{
	const FLandscapeImportSettings& Settings = UISettings;

	KRS_LOG(Info, "Landscape Import requested: file='{}', heightmap={}x{}, overall={}x{}, components={}x{} ({})",
	        Settings.HeightmapFilePath,
	        Settings.HeightmapWidth,
	        Settings.HeightmapHeight,
	        Settings.GetOverallResolutionX(),
	        Settings.GetOverallResolutionY(),
	        Settings.ComponentCountX,
	        Settings.ComponentCountY,
	        Settings.GetTotalComponents());

	// 미리보기 뒤에 파일이 바뀌었을 수 있으므로 임포트 직전에 다시 읽는다. 실패 이유는 RefreshImportHeightData가 남긴다
	if (!RefreshImportHeightData())
	{
		KRS_LOG(Error, "하이트맵 임포트 실패: '{}'", Settings.HeightmapFilePath);
		return;
	}

	// 해상도를 Q * N + 1에 맞춘다 (언리얼 ExpandOffset 방식). 미리보기와 같은 GetImportHeight 규칙을 쓴다
	const int32 TargetX = Settings.GetOverallResolutionX();
	const int32 TargetY = Settings.GetOverallResolutionY();
	TArray<uint16> LandscapeHeights;
	LandscapeHeights.SetNum(TargetX * TargetY);
	for (int32 y = 0; y < TargetY; ++y)
		for (int32 x = 0; x < TargetX; ++x)
			LandscapeHeights[y * TargetX + x] = GetImportHeight(x, y);

	//ALandscape 스폰,임포트
	UWorld* World = GEditor ? GEditor->GetEditorWorld() : nullptr;
	if (!World)
	{
		LastImportError = "랜드스케이프를 만들 에디터 월드가 없습니다.";
		KRS_LOG(Error, "{}", LastImportError);
		return;
	}

	if (!FLandscapeUVParams::AreTilingSettingsValid(Settings.TileWorldSize, Settings.TilingOffset))
	{
		LastImportError = "타일 월드 크기는 양수여야 하며, 크기·역수·UV 오프셋은 유한한 값이어야 합니다.";
		KRS_LOG(Error, "{}", LastImportError);
		return;
	}
	if (Settings.HasSplatMap() && Settings.Material &&
	    (Settings.Material->MaterialDomain != EMaterialDomain::Surface ||
	     Settings.Material->BlendMode != EMaterialBlendMode::Opaque))
	{
		LastImportError = "4레이어 지형에는 Surface/Opaque 머티리얼을 선택해 주세요.";
		KRS_LOG(Error, "{}", LastImportError);
		return;
	}
	FLandscapeSampleData Data;
	if (!FLandscapeSampleLoader::Load(Settings, Data, LastImportError))
	{
		KRS_LOG(Error, "Landscape 샘플 로드 실패: {}", LastImportError);
		return;
	}

	const FTransform Transform(Settings.Rotation, Settings.Location, Settings.Scale);
	ALandscape* Landscape = World->SpawnActor<ALandscape>(NAME_None, &Transform);
	if (!Landscape)
	{
		LastImportError = "ALandscape 생성에 실패했습니다.";
		KRS_LOG(Error, "{}", LastImportError);
		return;
	}
	if (!Landscape->SetUVSettings(Settings.TileWorldSize, Settings.TilingOffset))
	{
		LastImportError = "랜드스케이프 UV 설정 적용에 실패했습니다.";
		Landscape->Destroy();
		KRS_LOG(Error, "{}", LastImportError);
		return;
	}
	if (!Landscape->ImportSampleData(std::move(Data), Settings.SectionSizeQuads, Settings.SectionsPerComponent,
	                                 Settings.ComponentCountX, Settings.ComponentCountY))
	{
		LastImportError = "지형 생성에 실패했습니다. 청크 구성과 재질 리소스를 확인해 주세요.";
		Landscape->Destroy();
		KRS_LOG(Error, "{}", LastImportError);
		return;
	}
	Landscape->SetLandscapeMaterial(Settings.Material);
	KRS_LOG(Info, "Landscape 임포트 완료: {}x{}, {}개 청크, {}",
	        Settings.HeightmapWidth, Settings.HeightmapHeight, Settings.GetTotalComponents(),
	        Settings.HasSplatMap() ? "SplatMap + 4개 albedo/normal 레이어" :
	        (Settings.Material ? "단일 머티리얼" : "기본 머티리얼"));
}
