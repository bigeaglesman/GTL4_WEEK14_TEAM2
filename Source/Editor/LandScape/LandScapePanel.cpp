#include "EnginePCH.h"
#include "Editor/LandScape/LandScapePanel.h"

#include "Core/EngineLog.h"
#include "Core/Misc/Paths.h"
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
	constexpr int32 GSectionSizeOptions[] = {7, 15, 31, 63, 127, 255};
	constexpr int32 GSectionsPerComponentOptions[] = {1, 2};
	constexpr int32 GHeightmapResolutionPresets[] = {128, 256, 512, 1024, 2048, 4096};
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
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(EditorStyle::Scale(360.0f), EditorStyle::Scale(640.0f)), ImGuiCond_FirstUseEver);
	ImGui::Begin(GetPanelName(), GetOpenFlag());
	bFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

	DrawModeBar();
	ImGui::Separator();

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

	ImGui::Spacing();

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
				ImportSettings.HeightmapFilePath = HeightmapPathBuffer;
			}
			ImGui::SameLine();
			if (ImGui::Button("...##BrowseHeightmap", ImVec2(BrowseWidth, 0.0f)))
			{
				BrowseHeightmapFile();
			}

			// 하이트맵 해상도
			DrawPropertyLabel("하이트맵 해상도");
			char ResolutionLabel[64];
			std::snprintf(ResolutionLabel, sizeof(ResolutionLabel), "%dx%d",
			              ImportSettings.HeightmapWidth, ImportSettings.HeightmapHeight);
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##HeightmapResolution", ResolutionLabel))
			{
				for (const int32 Preset : GHeightmapResolutionPresets)
				{
					char ItemLabel[64];
					std::snprintf(ItemLabel, sizeof(ItemLabel), "%dx%d", Preset, Preset);
					const bool bSelected = (ImportSettings.HeightmapWidth == Preset && ImportSettings.HeightmapHeight == Preset);
					if (ImGui::Selectable(ItemLabel, bSelected))
					{
						ImportSettings.HeightmapWidth = Preset;
						ImportSettings.HeightmapHeight = Preset;
					}
					if (bSelected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
			}
		}

		// 머티리얼
		DrawPropertyLabel("머티리얼");
		FPropertyEditor::DrawMaterialSlot(ImportSettings.Material, "LandscapeMaterial",
		                                  [this](UMaterial* Picked)
		                                  {
			                                  ImportSettings.Material = Picked;
		                                  });

		// 위치 / 회전 / 스케일
		FPropertyEditor::DrawVector3("위치", ImportSettings.Location.V, 0.0f);
		FPropertyEditor::DrawRotator("회전", ImportSettings.Rotation);
		FPropertyEditor::DrawVector3("스케일", ImportSettings.Scale.V, 100.0f);

		// 섹션 크기
		DrawPropertyLabel("섹션 크기");
		char SectionSizeLabel[64];
		std::snprintf(SectionSizeLabel, sizeof(SectionSizeLabel), "%dx%d 쿼드",
		              ImportSettings.SectionSizeQuads, ImportSettings.SectionSizeQuads);
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##SectionSize", SectionSizeLabel))
		{
			for (const int32 Quads : GSectionSizeOptions)
			{
				char ItemLabel[64];
				std::snprintf(ItemLabel, sizeof(ItemLabel), "%dx%d 쿼드", Quads, Quads);
				const bool bSelected = (ImportSettings.SectionSizeQuads == Quads);
				if (ImGui::Selectable(ItemLabel, bSelected))
				{
					ImportSettings.SectionSizeQuads = Quads;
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
		              ImportSettings.SectionsPerComponent, ImportSettings.SectionsPerComponent);
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##SectionsPerComponent", SectionsPerCompLabel))
		{
			for (const int32 Sections : GSectionsPerComponentOptions)
			{
				char ItemLabel[64];
				std::snprintf(ItemLabel, sizeof(ItemLabel), "%dx%d 섹션", Sections, Sections);
				const bool bSelected = (ImportSettings.SectionsPerComponent == Sections);
				if (ImGui::Selectable(ItemLabel, bSelected))
				{
					ImportSettings.SectionsPerComponent = Sections;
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
		if (ImGui::InputInt("##ComponentCountX", &ImportSettings.ComponentCountX, 0, 0))
		{
			ImportSettings.ComponentCountX = std::clamp(ImportSettings.ComponentCountX, 1, 64);
		}
		ImGui::SameLine();
		ImGui::TextUnformatted("x");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(HalfInputWidth);
		if (ImGui::InputInt("##ComponentCountY", &ImportSettings.ComponentCountY, 0, 0))
		{
			ImportSettings.ComponentCountY = std::clamp(ImportSettings.ComponentCountY, 1, 64);
		}

		// 전체 해상도 (읽기 전용)
		DrawPropertyLabel("전체 해상도");
		char OverallResX[32], OverallResY[32];
		std::snprintf(OverallResX, sizeof(OverallResX), "%d", ImportSettings.GetOverallResolutionX());
		std::snprintf(OverallResY, sizeof(OverallResY), "%d", ImportSettings.GetOverallResolutionY());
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
		std::snprintf(TotalComponentsBuf, sizeof(TotalComponentsBuf), "%d", ImportSettings.GetTotalComponents());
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
		KRS_LOG(Info, "Landscape Import requested: file='{}', heightmap={}x{}, overall={}x{}, components={}x{} ({})",
		        ImportSettings.HeightmapFilePath,
		        ImportSettings.HeightmapWidth,
		        ImportSettings.HeightmapHeight,
		        ImportSettings.GetOverallResolutionX(),
		        ImportSettings.GetOverallResolutionY(),
		        ImportSettings.ComponentCountX,
		        ImportSettings.ComponentCountY,
		        ImportSettings.GetTotalComponents());
		OnImportLandscape.Broadcast(ImportSettings);
	}
}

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
	wchar_t FilePath[32768] = {};
	OPENFILENAMEW Dialog = {};
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.hwndOwner = GetActiveWindow();
	Dialog.lpstrFile = FilePath;
	Dialog.nMaxFile = static_cast<DWORD>(std::size(FilePath));
	Dialog.lpstrFilter = L"Heightmap Files (*.png;*.raw;*.r16;*.bmp;*.tga)\0*.png;*.raw;*.r16;*.bmp;*.tga\0All Files (*.*)\0*.*\0";
	Dialog.lpstrTitle = L"Select Heightmap File";
	Dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (!GetOpenFileNameW(&Dialog))
	{
		return;
	}

	const auto Utf8 = std::filesystem::path(FilePath).generic_u8string();
	ImportSettings.HeightmapFilePath.assign(Utf8.begin(), Utf8.end());
	std::snprintf(HeightmapPathBuffer, sizeof(HeightmapPathBuffer), "%s", ImportSettings.HeightmapFilePath.c_str());
	UpdateHeightmapResolutionFromFile(ImportSettings.HeightmapFilePath);
}

void FLandScapePanel::UpdateHeightmapResolutionFromFile(const FString& FilePath)
{
	int32 Width = 0;
	int32 Height = 0;
	int32 Channels = 0;
	if (stbi_info(FilePath.c_str(), &Width, &Height, &Channels) && Width > 0 && Height > 0)
	{
		ImportSettings.HeightmapWidth = Width;
		ImportSettings.HeightmapHeight = Height;
		return;
	}

	// .raw / .r16 (16-bit 또는 8-bit 정사각 하이트맵 크기 추정)
	std::error_code Ec;
	const uint64 FileSize = std::filesystem::file_size(FPaths::FromUtf8(FilePath), Ec);
	if (!Ec && FileSize > 0)
	{
		const double Sqrt16 = std::sqrt(static_cast<double>(FileSize / 2));
		const int32 Side16 = static_cast<int32>(std::llround(Sqrt16));
		if (static_cast<uint64>(Side16) * static_cast<uint64>(Side16) * 2 == FileSize)
		{
			ImportSettings.HeightmapWidth = Side16;
			ImportSettings.HeightmapHeight = Side16;
			return;
		}
		const double Sqrt8 = std::sqrt(static_cast<double>(FileSize));
		const int32 Side8 = static_cast<int32>(std::llround(Sqrt8));
		if (static_cast<uint64>(Side8) * static_cast<uint64>(Side8) == FileSize)
		{
			ImportSettings.HeightmapWidth = Side8;
			ImportSettings.HeightmapHeight = Side8;
		}
	}
}

void FLandScapePanel::FitToData()
{
	const int32 QuadsPerComponent = (std::max)(1, ImportSettings.SectionSizeQuads * ImportSettings.SectionsPerComponent);
	ImportSettings.ComponentCountX = std::clamp((ImportSettings.HeightmapWidth + QuadsPerComponent - 1) / QuadsPerComponent, 1, 64);
	ImportSettings.ComponentCountY = std::clamp((ImportSettings.HeightmapHeight + QuadsPerComponent - 1) / QuadsPerComponent, 1, 64);
}
