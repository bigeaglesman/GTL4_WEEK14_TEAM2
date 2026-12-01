#include "EnginePCH.h"
#include "Editor/LandScape/LandScapePanel.h"
#include "Editor/LandScape/EdModeLandscape.h"

#include "Core/EngineLog.h"
#include "Core/Misc/Paths.h"
#include "Asset/AssetUtils.h"
#include "Asset/AssetManager.h"
#include "Editor/Details/PropertyEditor.h"
#include "Editor/EditorUI/EditorStyle.h"
#include <stb_image.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace
{
	// 2의 거듭제곱만 둔다. SectionsPerComponent(1, 2)를 곱해도 2의 거듭제곱이라 컴포넌트 Q가 LOD 간격으로 나누어떨어진다
	constexpr int32 GSectionSizeOptions[] = {8, 16, 32, 64, 128, 256};
	constexpr int32 GSectionsPerComponentOptions[] = {1, 2};
	// RAW 해상도 후보로 인정할 최대 가로:세로 비율. 이보다 길쭉한 조합은 하이트맵으로 보지 않는다.
	constexpr uint64 GMaxRawAspectRatio = 4;
}

bool FLandScapePanel::Init()
{
	return true;
}

void FLandScapePanel::Tick(float DeltaTime)
{
}

void FLandScapePanel::OnRender()
{
	if (!IsOpen())
	{
		bFocused = false;
		if (EdMode)
		{
			EdMode->SetNewLandscapePreviewVisible(false);
		}
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(EditorStyle::Scale(360.0f), EditorStyle::Scale(640.0f)), ImGuiCond_FirstUseEver);
	ImGui::Begin(GetPanelName(), GetOpenFlag());
	bFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

	if (!EdMode)
	{
		ImGui::TextDisabled("Landscape 에디터 모드가 연결되지 않았다.");
		ImGui::End();
		return;
	}

	DrawModeBar();
	ImGui::Separator();

	// "관리 > 신규 > 파일에서 임포트" 화면에서 하이트맵을 읽어 둔 동안만 만들어질 지형을 보여 준다.
	// 파일이 없으면 그릴 높이가 없으므로 끈다
	EdMode->SetNewLandscapePreviewVisible(CurrentMode == ELandscapeMode::Manage &&
	                                      CurrentManageTool == ELandscapeManageTool::New &&
	                                      CurrentCreateSubTab == ELandscapeCreateSubTab::ImportFromFile &&
	                                      EdMode->HasImportHeightData());

	switch (CurrentMode)
	{
	case ELandscapeMode::Manage:
		DrawManageSection();
		break;
	case ELandscapeMode::Sculpt:
		ImGui::TextDisabled("스컬프팅 모드는 준비 중이다.");
		break;
	case ELandscapeMode::Paint:
		ImGui::TextDisabled("페인트 모드는 준비 중이다.");
		break;
	}

	ImGui::End();
}

void FLandScapePanel::DrawModeBar()
{
	const float ButtonWidth = EditorStyle::Scale(84.0f);
	const float ButtonHeight = EditorStyle::Scale(26.0f);

	auto DrawModeButton = [&](const char* Label, ELandscapeMode Mode)
	{
		const bool bSelected = (CurrentMode == Mode);
		EditorStyle::PushSelectedButton(bSelected);
		if (ImGui::Button(Label, ImVec2(ButtonWidth, ButtonHeight)))
		{
			CurrentMode = Mode;
		}
		EditorStyle::PopSelectedButton(bSelected);
	};

	DrawModeButton("관리", ELandscapeMode::Manage);
	ImGui::SameLine();
	DrawModeButton("스컬프팅", ELandscapeMode::Sculpt);
	ImGui::SameLine();
	DrawModeButton("페인트", ELandscapeMode::Paint);
}

void FLandScapePanel::DrawManageSection()
{
	const bool bNewSelected = (CurrentManageTool == ELandscapeManageTool::New);
	EditorStyle::PushSelectedButton(bNewSelected);
	if (ImGui::Button("신규", ImVec2(EditorStyle::Scale(64.0f), EditorStyle::Scale(36.0f))))
	{
		CurrentManageTool = ELandscapeManageTool::New;
	}
	EditorStyle::PopSelectedButton(bNewSelected);

	ImGui::Separator();

	if (CurrentManageTool == ELandscapeManageTool::New)
	{
		DrawNewLandscapeSection();
	}
}

void FLandScapePanel::DrawNewLandscapeSection()
{
	if (!ImGui::CollapsingHeader("새 랜드스케이프", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	FLandscapeImportSettings& Settings = EdMode->GetUISettings();

	const float SubTabWidth = EditorStyle::Scale(116.0f);
	const float SubTabHeight = EditorStyle::Scale(24.0f);
	const float TotalSubTabWidth = SubTabWidth * 2.0f + ImGui::GetStyle().ItemSpacing.x;
	const float AvailX = ImGui::GetContentRegionAvail().x;
	if (AvailX > TotalSubTabWidth)
	{
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (AvailX - TotalSubTabWidth) * 0.5f);
	}

	auto DrawSubTab = [&](const char* Label, ELandscapeCreateSubTab Tab)
	{
		const bool bSelected = (CurrentCreateSubTab == Tab);
		EditorStyle::PushSelectedButton(bSelected);
		if (ImGui::Button(Label, ImVec2(SubTabWidth, SubTabHeight)))
		{
			CurrentCreateSubTab = Tab;
		}
		EditorStyle::PopSelectedButton(bSelected);
	};

	DrawSubTab("새로 생성", ELandscapeCreateSubTab::CreateNew);
	ImGui::SameLine();
	DrawSubTab("파일에서 임포트", ELandscapeCreateSubTab::ImportFromFile);

	//ImGui::Spacing();
	//if (CurrentCreateSubTab == ELandscapeCreateSubTab::ImportFromFile && ImGui::Button("검증용 샘플 사용"))
	//{
	//	UseSamplePreset();
	//}

	if (FPropertyEditor::BeginPropertyGrid("LandscapeNewGrid"))
	{
		if (CurrentCreateSubTab == ELandscapeCreateSubTab::ImportFromFile)
		{
			// 하이트맵 파일
			DrawPropertyLabel("하이트맵 파일");
			const float BrowseWidth = EditorStyle::Scale(30.0f);
			const float SpacingX = ImGui::GetStyle().ItemSpacing.x;
			ImGui::SetNextItemWidth((std::max)(1.0f, ImGui::GetContentRegionAvail().x - BrowseWidth - SpacingX));
			if (ImGui::InputTextWithHint("##HeightmapFile", "하이트맵 경로를 선택하세요", HeightmapPathBuffer, sizeof(HeightmapPathBuffer)))
			{
				Settings.HeightmapFilePath = HeightmapPathBuffer;
			}
			// 직접 입력한 경로는 입력을 마친 뒤에 해상도 후보를 다시 계산한다.
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				UpdateHeightmapResolutionFromFile(Settings.HeightmapFilePath);
			}
			ImGui::SameLine();
			if (ImGui::Button("...##BrowseHeightmap", ImVec2(BrowseWidth, 0.0f)))
			{
				BrowseHeightmapFile();
			}

			// 하이트맵 해상도: 파일에서 가능한 후보만 고를 수 있다. 후보가 1개 이하면 고칠 수 없다.
			DrawPropertyLabel("하이트맵 해상도");
			char ResolutionLabel[64];
			if (HeightmapResolutionCandidates.IsEmpty())
			{
				std::snprintf(ResolutionLabel, sizeof(ResolutionLabel), "파일을 선택하세요");
			}
			else
			{
				std::snprintf(ResolutionLabel, sizeof(ResolutionLabel), "%dx%d",
				              Settings.HeightmapWidth, Settings.HeightmapHeight);
			}
			const bool bResolutionFixed = HeightmapResolutionCandidates.Num() <= 1;
			ImGui::BeginDisabled(bResolutionFixed);
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##HeightmapResolution", ResolutionLabel))
			{
				for (const FLandscapeFileResolution& Candidate : HeightmapResolutionCandidates)
				{
					const int32 CandidateWidth = static_cast<int32>(Candidate.Width);
					const int32 CandidateHeight = static_cast<int32>(Candidate.Height);
					char ItemLabel[64];
					std::snprintf(ItemLabel, sizeof(ItemLabel), "%dx%d", CandidateWidth, CandidateHeight);
					const bool bSelected = (Settings.HeightmapWidth == CandidateWidth && Settings.HeightmapHeight == CandidateHeight);
					if (ImGui::Selectable(ItemLabel, bSelected))
					{
						Settings.HeightmapWidth = CandidateWidth;
						Settings.HeightmapHeight = CandidateHeight;
						// RAW는 해상도에 따라 같은 바이트가 다른 모양이 되므로 크기를 다시 맞추고 다시 읽는다
						FitToData();
						EdMode->RefreshImportHeightData();
					}
					if (bSelected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
			}
			ImGui::EndDisabled();
		}

		if (CurrentCreateSubTab == ELandscapeCreateSubTab::ImportFromFile)
		{
			DrawSampleDataSettings();
		}

		// 머티리얼
		DrawPropertyLabel(Settings.HasSplatMap() ? "공통 조명 머티리얼" : "머티리얼");
		FPropertyEditor::DrawMaterialSlot(Settings.Material, "LandscapeMaterial",
		                                  [this](UMaterial* Picked)
		                                  {
			                                  EdMode->GetUISettings().Material = Picked;
		                                  });
		if (!Settings.Material)
		{
			DrawPropertyLabel("기본 머티리얼");
			ImGui::TextWrapped("머티리얼 미지정: 엔진 기본 머티리얼을 사용합니다.");
		}

		DrawPropertyLabel("재질 반복 크기 (XY)");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputFloat2("##TileWorldSize", Settings.TileWorldSize.V, "%.2f");
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("텍스처 한 번이 차지하는 월드 크기입니다. 두 값 모두 양수여야 합니다.");
		DrawPropertyLabel("재질 UV 오프셋");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputFloat2("##TilingOffset", Settings.TilingOffset.V, "%.3f");

		// 위치 / 회전 / 스케일
		FPropertyEditor::DrawVector3("위치", Settings.Location.V, 0.0f);
		FPropertyEditor::DrawRotator("회전", Settings.Rotation);
		FPropertyEditor::DrawVector3("스케일", Settings.Scale.V, 100.0f);

		// 섹션 크기
		DrawPropertyLabel("섹션 크기");
		char SectionSizeLabel[64];
		std::snprintf(SectionSizeLabel, sizeof(SectionSizeLabel), "%dx%d 쿼드",
		              Settings.SectionSizeQuads, Settings.SectionSizeQuads);
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##SectionSize", SectionSizeLabel))
		{
			for (const int32 Quads : GSectionSizeOptions)
			{
				char ItemLabel[64];
				std::snprintf(ItemLabel, sizeof(ItemLabel), "%dx%d 쿼드", Quads, Quads);
				const bool bSelected = (Settings.SectionSizeQuads == Quads);
				if (ImGui::Selectable(ItemLabel, bSelected))
				{
					Settings.SectionSizeQuads = Quads;
					// 하이트맵을 고른 상태면 바뀐 섹션 크기로 컴포넌트 수를 다시 맞춘다
					if (EdMode->HasImportHeightData())
						FitToData();
				}
				if (bSelected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}

		// 컴포넌트별 섹션
		DrawPropertyLabel("컴포넌트별 섹션");
		char SectionsPerCompLabel[64];
		std::snprintf(SectionsPerCompLabel, sizeof(SectionsPerCompLabel), "%dx%d 섹션",
		              Settings.SectionsPerComponent, Settings.SectionsPerComponent);
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##SectionsPerComponent", SectionsPerCompLabel))
		{
			for (const int32 Sections : GSectionsPerComponentOptions)
			{
				char ItemLabel[64];
				std::snprintf(ItemLabel, sizeof(ItemLabel), "%dx%d 섹션", Sections, Sections);
				const bool bSelected = (Settings.SectionsPerComponent == Sections);
				if (ImGui::Selectable(ItemLabel, bSelected))
				{
					Settings.SectionsPerComponent = Sections;
					if (EdMode->HasImportHeightData())
						FitToData();
				}
				if (bSelected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}

		// 컴포넌트 수
		DrawPropertyLabel("컴포넌트 수");
		const float CrossWidth = ImGui::CalcTextSize("x").x;
		const float SpacingX = ImGui::GetStyle().ItemSpacing.x;
		const float HalfInputWidth = (std::max)(1.0f, (ImGui::GetContentRegionAvail().x - CrossWidth - SpacingX * 2.0f) * 0.5f);
		ImGui::SetNextItemWidth(HalfInputWidth);
		if (ImGui::InputInt("##ComponentCountX", &Settings.ComponentCountX, 0, 0))
		{
			Settings.ComponentCountX = std::clamp(Settings.ComponentCountX, 1, 64);
		}
		ImGui::SameLine();
		ImGui::TextUnformatted("x");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(HalfInputWidth);
		if (ImGui::InputInt("##ComponentCountY", &Settings.ComponentCountY, 0, 0))
		{
			Settings.ComponentCountY = std::clamp(Settings.ComponentCountY, 1, 64);
		}

		// 전체 해상도 (읽기 전용)
		DrawPropertyLabel("전체 해상도");
		char OverallResX[32], OverallResY[32];
		std::snprintf(OverallResX, sizeof(OverallResX), "%d", Settings.GetOverallResolutionX());
		std::snprintf(OverallResY, sizeof(OverallResY), "%d", Settings.GetOverallResolutionY());
		ImGui::BeginDisabled();
		ImGui::SetNextItemWidth(HalfInputWidth);
		ImGui::InputText("##OverallResX", OverallResX, sizeof(OverallResX), ImGuiInputTextFlags_ReadOnly);
		ImGui::SameLine();
		ImGui::TextUnformatted("x");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(HalfInputWidth);
		ImGui::InputText("##OverallResY", OverallResY, sizeof(OverallResY), ImGuiInputTextFlags_ReadOnly);
		ImGui::EndDisabled();

		// 총 컴포넌트 (읽기 전용)
		DrawPropertyLabel("총 컴포넌트");
		char TotalComponentsBuf[32];
		std::snprintf(TotalComponentsBuf, sizeof(TotalComponentsBuf), "%d", Settings.GetTotalComponents());
		ImGui::BeginDisabled();
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputText("##TotalComponents", TotalComponentsBuf, sizeof(TotalComponentsBuf), ImGuiInputTextFlags_ReadOnly);
		ImGui::EndDisabled();

		FPropertyEditor::EndPropertyGrid();
	}

	ImGui::Spacing();

	// 하단 우측 액션 버튼
	const float FitButtonWidth = EditorStyle::Scale(108.0f);
	const float ImportButtonWidth = EditorStyle::Scale(84.0f);
	const float ButtonHeight = EditorStyle::Scale(26.0f);
	const float RightBlockWidth = FitButtonWidth + ImportButtonWidth + ImGui::GetStyle().ItemSpacing.x;
	const float RightOffset = ImGui::GetContentRegionAvail().x - RightBlockWidth;
	if (RightOffset > 0.0f)
	{
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + RightOffset);
	}

	if (ImGui::Button("데이터에 맞추기", ImVec2(FitButtonWidth, ButtonHeight)))
	{
		FitToData();
	}
	ImGui::SameLine();
	if (ImGui::Button("임포트", ImVec2(ImportButtonWidth, ButtonHeight)))
	{
		EdMode->ImportLandscape();
	}
	if (!EdMode->GetLastImportError().empty())
	{
		ImGui::Spacing();
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.4f, 0.3f, 1.0f));
		ImGui::TextWrapped("%s", EdMode->GetLastImportError().c_str());
		ImGui::PopStyleColor();
	}
}

void FLandScapePanel::DrawSampleDataSettings()
{
	FLandscapeImportSettings& Settings = EdMode->GetUISettings();
	DrawTexturePath("SplatMap (RGBA, 선택)", Settings.SplatMapFilePath, true);
	DrawPropertyLabel("재질 사용");
	if (!Settings.HasSplatMap())
	{
		ImGui::TextWrapped("단일 머티리얼 사용 (미지정 시 기본 머티리얼). 4개 레이어 텍스처는 사용하지 않습니다.");
		return;
	}
	ImGui::TextWrapped("SplatMap으로 4개 레이어를 혼합합니다.");
	DrawPropertyLabel("채널 순서");
	ImGui::TextWrapped("R=풀, G=흙, B=바위, A=모래 (A도 가중치)");
	constexpr const char* LayerLabels[] = {"R · 풀", "G · 흙", "B · 바위", "A · 모래"};
	for (int32 Layer = 0; Layer < FLandscapeSampleData::LayerCount; ++Layer)
	{
		ImGui::PushID(Layer);
		DrawPropertyLabel(LayerLabels[Layer]);
		ImGui::TextUnformatted(Settings.Layers[Layer].Name.c_str());
		DrawPropertyLabel("레이어 머티리얼");
		FPropertyEditor::DrawMaterialSlot(Settings.Layers[Layer].Material, "LayerMaterial",
		    [&Settings, Layer](UMaterial* Picked) { Settings.Layers[Layer].Material = Picked; });
		if (!Settings.Layers[Layer].Material)
		{
			DrawPropertyLabel("기본값");
			ImGui::TextWrapped("미지정: 엔진 기본 머티리얼 사용");
		}
		ImGui::PopID();
	}
}

void FLandScapePanel::DrawTexturePath(const char* Label, FString& Path, bool bSplatMap)
{
	ImGui::PushID(Label);
	DrawPropertyLabel(Label);
	char PathBuffer[4096] = {};
	std::snprintf(PathBuffer, sizeof(PathBuffer), "%s", Path.c_str());
	const float BrowseWidth = EditorStyle::Scale(30.0f);
	const float ButtonCount = bSplatMap ? 2.0f : 1.0f;
	ImGui::SetNextItemWidth((std::max)(1.0f, ImGui::GetContentRegionAvail().x -
	    ButtonCount * (BrowseWidth + ImGui::GetStyle().ItemSpacing.x)));
	if (ImGui::InputTextWithHint("##Path", bSplatMap ? "비우면 단일 머티리얼 사용" : "텍스처 파일 경로", PathBuffer, sizeof(PathBuffer)))
	{
		Path = PathBuffer;
	}
	ImGui::SameLine();
	if (ImGui::Button("...##Browse", ImVec2(BrowseWidth, 0.0f)))
	{
		BrowseTextureFile(Path, bSplatMap);
	}
	if (bSplatMap)
	{
		ImGui::SameLine();
		if (ImGui::Button("X##Clear", ImVec2(BrowseWidth, 0.0f)))
			Path.clear();
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("SplatMap을 해제하고 단일 머티리얼을 사용합니다.");
	}
	ImGui::PopID();
}

void FLandScapePanel::BrowseTextureFile(FString& Path, bool bSplatMap)
{
	wchar_t FilePath[32768] = {};
	OPENFILENAMEW Dialog = {};
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.hwndOwner = GetActiveWindow();
	Dialog.lpstrFile = FilePath;
	Dialog.nMaxFile = static_cast<DWORD>(std::size(FilePath));
	Dialog.lpstrFilter = bSplatMap
	    ? L"RGBA PNG (*.png)\0*.png\0All Files (*.*)\0*.*\0"
	    : L"Texture Files (*.png;*.dds;*.jpg;*.jpeg;*.tga;*.bmp)\0*.png;*.dds;*.jpg;*.jpeg;*.tga;*.bmp\0All Files (*.*)\0*.*\0";
	Dialog.lpstrTitle = bSplatMap ? L"Select RGBA SplatMap" : L"Select Layer Texture";
	Dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (GetOpenFileNameW(&Dialog))
	{
		Path = FPaths::ToUtf8(std::filesystem::path(FilePath));
	}
}

//void FLandScapePanel::UseSamplePreset()
//{
//	FLandscapeImportSettings& Settings = EdMode->GetUISettings();
//	const FString Root = "Engine/Landscape/Samples/";
//	Settings.HeightmapFilePath = Root + "Heightmap.png";
//	Settings.SplatMapFilePath = Root + "SplatMap.png";
//	Settings.SectionSizeQuads = 64;
//	Settings.SectionsPerComponent = 1;
//	Settings.ComponentCountX = 8;
//	Settings.ComponentCountY = 8;
//	Settings.HeightmapWidth = 513;
//	Settings.HeightmapHeight = 513;
//	Settings.TileWorldSize = FVector2(1000.0f, 1000.0f);
//	Settings.TilingOffset = FVector2{};
//	constexpr const char* LayerNames[] = {"Grass", "Dirt", "Rock", "Sand"};
//	for (int32 Layer = 0; Layer < FLandscapeSampleData::LayerCount; ++Layer)
//	{
//		FLandscapeLayerSource& Source = Settings.Layers[Layer];
//		Source.Name = LayerNames[Layer];
//		Source.Material = UAssetManager::Get().LoadMaterial(Root + Source.Name + ".mat");
//	}
//	std::snprintf(HeightmapPathBuffer, sizeof(HeightmapPathBuffer), "%s", Settings.HeightmapFilePath.c_str());
//	UpdateHeightmapResolutionFromFile(Settings.HeightmapFilePath);
//}

void FLandScapePanel::DrawPropertyLabel(const char* Label)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(Label);
	ImGui::TableSetColumnIndex(1);
}

void FLandScapePanel::BrowseHeightmapFile()
{
	FLandscapeImportSettings& Settings = EdMode->GetUISettings();
	wchar_t FilePath[32768] = {};
	OPENFILENAMEW Dialog = {};
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.hwndOwner = GetActiveWindow();
	Dialog.lpstrFile = FilePath;
	Dialog.nMaxFile = static_cast<DWORD>(std::size(FilePath));
	Dialog.lpstrFilter = L"Heightmap Files (*.png;*.raw;*.r16)\0*.png;*.raw;*.r16\0All Files (*.*)\0*.*\0";
	Dialog.lpstrTitle = L"Select Heightmap File";
	Dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (!GetOpenFileNameW(&Dialog))
	{
		return;
	}

	const auto Utf8 = std::filesystem::path(FilePath).generic_u8string();
	Settings.HeightmapFilePath.assign(Utf8.begin(), Utf8.end());
	std::snprintf(HeightmapPathBuffer, sizeof(HeightmapPathBuffer), "%s", Settings.HeightmapFilePath.c_str());
	UpdateHeightmapResolutionFromFile(Settings.HeightmapFilePath);
}

void FLandScapePanel::UpdateHeightmapResolutionFromFile(const FString& FilePath)
{
	FLandscapeImportSettings& Settings = EdMode->GetUISettings();
	HeightmapResolutionCandidates.Empty();
	const FString ResolvedPath = FAssetUtils::ResolveAssetFilePath(FilePath);

	// PNG 등 이미지: 헤더의 해상도 하나뿐이다.
	int32 Width = 0;
	int32 Height = 0;
	int32 Channels = 0;
	if (stbi_info(ResolvedPath.c_str(), &Width, &Height, &Channels) && Width > 0 && Height > 0)
	{
		HeightmapResolutionCandidates.Add(FLandscapeFileResolution(static_cast<uint32>(Width), static_cast<uint32>(Height)));
	}
	else
	{
		// .raw / .r16: 헤더가 없으므로 16bit 픽셀 수(파일 크기 / 2)를 W x H로 나누는 조합이 후보다.
		std::error_code Ec;
		const uint64 FileSize = std::filesystem::file_size(FPaths::FromUtf8(ResolvedPath), Ec);
		if (!Ec && FileSize > 0 && FileSize % 2 == 0)
		{
			const uint64 PixelCount = FileSize / 2;
			const uint64 Side = static_cast<uint64>(std::sqrt(static_cast<double>(PixelCount)));

			// 정사각형을 맨 앞에 두고, 그 다음 가로가 긴 조합과 세로가 긴 조합을 넣는다.
			for (uint64 Short = Side + 1; Short-- > 1;)
			{
				if (PixelCount % Short != 0)
				{
					continue;
				}
				const uint64 Long = PixelCount / Short;
				if (Long < Short || Long > Short * GMaxRawAspectRatio)
				{
					continue;
				}
				HeightmapResolutionCandidates.Add(FLandscapeFileResolution(static_cast<uint32>(Long), static_cast<uint32>(Short)));
				if (Long != Short)
				{
					HeightmapResolutionCandidates.Add(FLandscapeFileResolution(static_cast<uint32>(Short), static_cast<uint32>(Long)));
				}
			}
		}
	}

	if (HeightmapResolutionCandidates.IsEmpty())
	{
		// 읽을 수 없는 파일이면 이전 파일의 미리보기가 남지 않게 캐시를 비운다
		EdMode->RefreshImportHeightData();
		return;
	}

	// 지금 설정이 후보에 있으면 유지하고, 없으면 첫 후보(정사각형 우선)로 바꾼다.
	bool bKeepResolution = false;
	for (const FLandscapeFileResolution& Candidate : HeightmapResolutionCandidates)
	{
		if (Settings.HeightmapWidth == static_cast<int32>(Candidate.Width) &&
		    Settings.HeightmapHeight == static_cast<int32>(Candidate.Height))
		{
			bKeepResolution = true;
			break;
		}
	}
	if (!bKeepResolution)
	{
		Settings.HeightmapWidth = static_cast<int32>(HeightmapResolutionCandidates[0].Width);
		Settings.HeightmapHeight = static_cast<int32>(HeightmapResolutionCandidates[0].Height);
	}

	// 파일과 해상도가 정해졌으니 컴포넌트 수를 파일에 맞추고 미리보기용 높이를 읽는다.
	// UE도 임포트 파일을 고르면 크기를 자동으로 고른다 (ChooseBestComponentSizeForImport). 섹션 크기는 사용자가 고른 값을 유지한다
	FitToData();
	EdMode->RefreshImportHeightData();
}

void FLandScapePanel::FitToData()
{
	FLandscapeImportSettings& Settings = EdMode->GetUISettings();
	// 컴포넌트는 정점이 아니라 쿼드 단위로 나눈다. 정점 W개 = 쿼드 W - 1개이고, 컴포넌트 N개는 N * Q + 1 정점이다.
	// 정점 수로 나누면 1025(= 16 * 64 + 1)가 17칸이 되어, 파일보다 64칸 넓고 남는 줄이 가장자리 높이로 채워진다
	const int32 QuadsPerComponent = (std::max)(1, Settings.SectionSizeQuads * Settings.SectionsPerComponent);
	const int32 QuadsX = (std::max)(Settings.HeightmapWidth - 1, 1);
	const int32 QuadsY = (std::max)(Settings.HeightmapHeight - 1, 1);
	Settings.ComponentCountX = std::clamp((QuadsX + QuadsPerComponent - 1) / QuadsPerComponent, 1, 64);
	Settings.ComponentCountY = std::clamp((QuadsY + QuadsPerComponent - 1) / QuadsPerComponent, 1, 64);
}
