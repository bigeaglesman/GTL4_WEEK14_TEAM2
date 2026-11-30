#include "EnginePCH.h"
#include "Editor/LandScape/EdModeLandscape.h"
#include "Core/Misc/Paths.h"
#include "Core/EngineLog.h"
#include "LandscapeFileFormatInterface.h"
#include "LandscapeFileFormatPng.h"
#include "LandscapeFileFormatRaw.h"
#include "Editor/KurisuEd/Editor.h"          
#include "Editor/KurisuEd/EditorEngine.h"
#include "GameFramework/Actor/LandscapeActor.h"
#include "Math/Transform.h"
#include "Render/LineBatcher.h"

void FEdModeLandscape::DrawNewLandscapePreview(FLineBatcher& Lines) const
{
	const FLandscapeImportSettings& Settings = UISettings;

	// 로컬 단위는 쿼드 1칸 = 1이다. 액터 변환(Scale 포함)을 곱해 월드 크기가 된다.
	const int32 QuadsPerSection = Settings.SectionSizeQuads;
	const int32 SectionCountX = Settings.ComponentCountX * Settings.SectionsPerComponent;
	const int32 SectionCountY = Settings.ComponentCountY * Settings.SectionsPerComponent;
	const float SizeX = static_cast<float>(QuadsPerSection * SectionCountX);
	const float SizeY = static_cast<float>(QuadsPerSection * SectionCountY);

	const FMatrix LocalToWorld = FTransform(Settings.Rotation, Settings.Location, Settings.Scale).GetLocalMatrix();
	auto ToWorld = [&LocalToWorld](float X, float Y)
	{
		return LocalToWorld.TransformPosition(FVector(X, Y, 0.0f));
	};

	const FVector4 ComponentColor(0.2f, 1.0f, 0.3f, 1.0f);
	const FVector4 SectionColor(0.1f, 0.45f, 0.15f, 1.0f);

	// 섹션 경계마다 선을 긋는다. 컴포넌트 경계(섹션 SectionsPerComponent개마다)는 밝은 색이다.
	for (int32 i = 0; i <= SectionCountX; ++i)
	{
		const float X = static_cast<float>(i * QuadsPerSection);
		const bool bComponentEdge = (i % Settings.SectionsPerComponent) == 0;
		Lines.AddLine(ToWorld(X, 0.0f), ToWorld(X, SizeY), bComponentEdge ? ComponentColor : SectionColor);
	}
	for (int32 j = 0; j <= SectionCountY; ++j)
	{
		const float Y = static_cast<float>(j * QuadsPerSection);
		const bool bComponentEdge = (j % Settings.SectionsPerComponent) == 0;
		Lines.AddLine(ToWorld(0.0f, Y), ToWorld(SizeX, Y), bComponentEdge ? ComponentColor : SectionColor);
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

	// TODO: 하이트맵 파일 Import -> 해상도 맞추기 -> ALandscape 스폰 -> Landscape->Import(HeightData)

	//확장자를 알아내서, png로 처리할지 raw로 처리할지를 가름
	FString Ext = FPaths::GetExtension(Settings.HeightmapFilePath,false);

	const std::filesystem::path WidePath = FPaths::FromUtf8(Settings.HeightmapFilePath);

	// 파일을 고를 때 패널이 확인해 둔 해상도. 포맷 Import가 실제 크기와 비교한다.
	const FLandscapeFileResolution ExpectedResolution(static_cast<uint32>(Settings.HeightmapWidth),
	                                                  static_cast<uint32>(Settings.HeightmapHeight));

	FLandscapeImportData<uint16> HeightData;

	if (_stricmp(Ext.c_str(), "png") == 0)
	{
		FLandscapeHeightFileFormat_Png Format;
		HeightData = Format.Import(WidePath.c_str(), ExpectedResolution);
	}
	else if (_stricmp(Ext.c_str(), "raw") == 0 || _stricmp(Ext.c_str(), "r16") == 0)
	{
		FLandscapeHeightmapFileFormat_Raw Format;
		HeightData = Format.Import(WidePath.c_str(), ExpectedResolution);
	}
	else
	{
		KRS_LOG(Error, "지원하지 않는 하이트맵 포맷: '{}'", Settings.HeightmapFilePath);
		return;
	}

	if (HeightData.ResultCode == ELandscapeImportResult::Error)
	{
		KRS_LOG(Error, "하이트맵 임포트 실패: '{}' ({})", Settings.HeightmapFilePath, HeightData.ErrorMessage);
		return;
	}

	//해상도
	const int32 FileX = Settings.HeightmapWidth;
	const int32 FileY = Settings.HeightmapHeight;
	const int32 TargetX = Settings.GetOverallResolutionX(); // Q * N + 1
	const int32 TargetY = Settings.GetOverallResolutionY();

	TArray<uint16> LandscapeHeights;
	if (FileX == TargetX && FileY == TargetY)
	{
		LandscapeHeights = std::move(HeightData.Data); // 그대로 쓴다
	}
	else
	{
		// 크기가 다르다 → 맞춘다 (언리얼 ExpandOffset 방식)
		LandscapeHeights.SetNum(TargetX * TargetY);
		for (int32 y = 0; y < TargetY; ++y)
			for (int32 x = 0; x < TargetX; ++x)
			{
				const int32 SrcX = (std::min)(x, FileX - 1); // 모자라면 가장자리 값으로 채움
				const int32 SrcY = (std::min)(y, FileY - 1); // 남으면 자연히 잘려 나감
				LandscapeHeights[y * TargetX + x] = HeightData.Data[SrcY * FileX + SrcX];
			}
	}

	//ALandscape 스폰,임포트
	UWorld* World = GEditor ? GEditor->GetEditorWorld() : nullptr;
	if (!World)
	{
		KRS_LOG(Error, "랜드스케이프를 만들 에디터 월드가 없다.");
		return;
	}

	const FTransform Transform(Settings.Rotation, Settings.Location, Settings.Scale);
	ALandscape* Landscape = World->SpawnActor<ALandscape>(NAME_None, &Transform);
	if (!Landscape)
	{
		KRS_LOG(Error, "ALandscape 스폰 실패");
		return;
	}

	Landscape->Import(LandscapeHeights,
	                  Settings.SectionSizeQuads,
	                  Settings.SectionsPerComponent,
	                  Settings.ComponentCountX,
	                  Settings.ComponentCountY);
	//Landscape->SetLandscapeMaterial(Settings.Material);

}
