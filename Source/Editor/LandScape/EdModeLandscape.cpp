#include "EnginePCH.h"
#include "Editor/LandScape/EdModeLandscape.h"
#include "Core/EngineLog.h"
#include "LandscapeSampleLoader.h"
#include "Editor/KurisuEd/Editor.h"          
#include "Editor/KurisuEd/EditorEngine.h"
#include "GameFramework/Actor/LandscapeActor.h"
#include "Landscape/LandscapeUVParams.h"
#include "Math/Transform.h"
#include "Render/LineBatcher.h"
#include "Render/Material.h"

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
	LastImportError.clear();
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
