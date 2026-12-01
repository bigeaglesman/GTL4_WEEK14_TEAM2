#pragma once

#include "Core/EngineString.h"
#include "Editor/EditorUI/EditorPanel.h"
#include "Editor/LandScape/LandscapeFileFormatInterface.h"

class FEdModeLandscape;

enum class ELandscapeMode : uint8
{
	Manage,
	Sculpt,
	Paint
};

enum class ELandscapeManageTool : uint8
{
	New
};

enum class ELandscapeCreateSubTab : uint8
{
	CreateNew,
	ImportFromFile
};

class FLandScapePanel : public IEditorPanel
{
public:
	FLandScapePanel() = default;
	~FLandScapePanel() override = default;

	FLandScapePanel(const FLandScapePanel&) = delete;
	FLandScapePanel& operator=(const FLandScapePanel&) = delete;

	bool Init() override;
	void Tick(float DeltaTime) override;
	void OnRender() override;

	const char* GetPanelName() const override { return "Landscape"; }
	bool IsFocused() const override { return bFocused; }

	// 설정과 동작은 EdMode가 소유한다. 패널은 참조만 한다.
	void SetEdMode(FEdModeLandscape* InEdMode) { EdMode = InEdMode; }

private:
	void DrawModeBar();
	void DrawManageSection();
	void DrawNewLandscapeSection();
	void DrawPropertyLabel(const char* Label);
	void BrowseHeightmapFile();
	void DrawSampleDataSettings();
	void DrawTexturePath(const char* Label, FString& Path, bool bSplatMap = false);
	void BrowseTextureFile(FString& Path, bool bSplatMap);
	void UseSamplePreset();
	void UpdateHeightmapResolutionFromFile(const FString& FilePath);
	void FitToData();

	bool bFocused = false;
	ELandscapeMode CurrentMode = ELandscapeMode::Manage;
	ELandscapeManageTool CurrentManageTool = ELandscapeManageTool::New;
	ELandscapeCreateSubTab CurrentCreateSubTab = ELandscapeCreateSubTab::ImportFromFile;

	FEdModeLandscape* EdMode = nullptr;
	char HeightmapPathBuffer[512] = {};
	// 현재 파일로 가능한 하이트맵 해상도. PNG는 1개, RAW는 파일 크기로 계산한 후보들. 비어 있으면 파일을 읽지 못한 것이다.
	TArray<FLandscapeFileResolution> HeightmapResolutionCandidates;
};
