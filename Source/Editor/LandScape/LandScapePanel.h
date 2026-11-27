#pragma once

#include "Core/Delegate/Delegate.h"
#include "Core/EngineString.h"
#include "Editor/EditorUI/EditorPanel.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"

class UMaterial;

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

struct FLandscapeImportSettings
{
	FString HeightmapFilePath;
	int32 HeightmapWidth = 2048;
	int32 HeightmapHeight = 2048;
	UMaterial* Material = nullptr;

	FVector Location = FVector(0.0f, 0.0f, 0.0f);
	FRotator Rotation = FRotator(0.0f, 0.0f, 0.0f);
	FVector Scale = FVector(100.0f, 100.0f, 100.0f);

	int32 SectionSizeQuads = 63;
	int32 SectionsPerComponent = 1;
	int32 ComponentCountX = 8;
	int32 ComponentCountY = 8;

	int32 GetOverallResolutionX() const
	{
		return SectionSizeQuads * SectionsPerComponent * ComponentCountX + 1;
	}

	int32 GetOverallResolutionY() const
	{
		return SectionSizeQuads * SectionsPerComponent * ComponentCountY + 1;
	}

	int32 GetTotalComponents() const
	{
		return ComponentCountX * ComponentCountY;
	}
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

	const FLandscapeImportSettings& GetImportSettings() const { return ImportSettings; }
	TDelegate<const FLandscapeImportSettings&> OnImportLandscape;

private:
	void DrawModeBar();
	void DrawManageSection();
	void DrawNewLandscapeSection();
	void DrawPropertyLabel(const char* Label);
	void BrowseHeightmapFile();
	void UpdateHeightmapResolutionFromFile(const FString& FilePath);
	void FitToData();

	bool bFocused = false;
	ELandscapeMode CurrentMode = ELandscapeMode::Manage;
	ELandscapeManageTool CurrentManageTool = ELandscapeManageTool::New;
	ELandscapeCreateSubTab CurrentCreateSubTab = ELandscapeCreateSubTab::ImportFromFile;

	FLandscapeImportSettings ImportSettings;
	char HeightmapPathBuffer[512] = {};
};
