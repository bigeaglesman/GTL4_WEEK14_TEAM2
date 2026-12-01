#include "EnginePCH.h"
#include "Editor/EditorUI/EditorStyle.h"
#include "Editor/LevelEditor/LevelEditorTab.h"
#include "Editor/LandScape/LandScapePanel.h"
#include "Editor/KurisuEd/EditorFileUtils.h"
#include "Asset/FbxImporter/FbxMeshBake.h"
#include "Editor/EditorUI/EditorPanel.h"
#include <algorithm>
#include <filesystem>

// 레벨 에디터 패널끼리만 도킹되게 하는 윈도우 클래스 ID. 레벨 에디터 탭은 하나뿐이라 고정 이름을 쓴다.
static const ImGuiID PanelClassId = ImHashStr("LevelEditorPanelClass");

FLevelEditorTab::FLevelEditorTab()
{
	OnLevelLoaded.Add([this](std::string_view Path)
	                  { FLevelEditorTab::UpdateTabName(Path); });

	Toolbar.SetModeBinding(
	    [this]() { return CurrentMode; },
	    [this](ELevelEditorMode Mode) { SetEditorMode(Mode); });

	FLevelEditorTab::UpdateTabName(FEditorFileUtils::CurrentScenePath);
}

void FLevelEditorTab::DrawMenuBar()
{
	////////////////////////////////////////////////////////////
	// File 탭
	////////////////////////////////////////////////////////////

	if (EditorStyle::BeginMenuBarMenu("File"))
	{
		if (ImGui::MenuItem("New Scene"))
		{
			OnNewScene.Broadcast();
		}
		if (ImGui::MenuItem("Open Scene..."))
		{
			OnOpenScene.Broadcast();
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Save"))
		{
			OnSaveScene.Broadcast();
		}
		if (ImGui::MenuItem("Save As..."))
		{
			OnSaveSceneAs.Broadcast();
		}

		ImGui::Separator();

		if (ImGui::BeginMenu("Import FBX"))
		{
			if (ImGui::MenuItem("Static Mesh..."))
			{
				OnImportFbx.Broadcast(EFbxImportMode::Static);
			}
			if (ImGui::MenuItem("Skeletal Mesh..."))
			{
				OnImportFbx.Broadcast(EFbxImportMode::Skeletal);
			}
			ImGui::EndMenu();
		}

		ImGui::EndMenu();
	}

	////////////////////////////////////////////////////////////
	// Edit 탭
	////////////////////////////////////////////////////////////

	if (EditorStyle::BeginMenuBarMenu("Edit"))
	{
		const bool bCanUndo = CanUndoQuery && CanUndoQuery();
		const bool bCanRedo = CanRedoQuery && CanRedoQuery();
		const char* UndoAction = (bCanUndo && GetUndoLabelQuery) ? GetUndoLabelQuery() : "";
		const char* RedoAction = (bCanRedo && GetRedoLabelQuery) ? GetRedoLabelQuery() : "";
		const FString UndoLabel = (UndoAction && UndoAction[0]) ? std::format("Undo {}", UndoAction) : FString("Undo");
		const FString RedoLabel = (RedoAction && RedoAction[0]) ? std::format("Redo {}", RedoAction) : FString("Redo");
		if (ImGui::MenuItem(UndoLabel.c_str(), "Ctrl+Z", false, bCanUndo))
		{
			OnUndo.Broadcast();
		}
		if (ImGui::MenuItem(RedoLabel.c_str(), "Ctrl+Y", false, bCanRedo))
		{
			OnRedo.Broadcast();
		}
		ImGui::EndMenu();
	}

	////////////////////////////////////////////////////////////
	// Window 탭
	////////////////////////////////////////////////////////////

	EditorDock::DrawWindowMenu(Panels);

	////////////////////////////////////////////////////////////
	// Build 탭
	////////////////////////////////////////////////////////////

	if (EditorStyle::BeginMenuBarMenu("Build"))
	{
		// NavMesh for the editor world's terrain + static meshes; saved with the scene as <Scene>.navdata.
		if (ImGui::MenuItem("Build Paths"))
		{
			OnBuildNavigation.Broadcast();
		}
		ImGui::Separator();
		const bool bCanPackage = !IsPackaging || !IsPackaging();
		if (ImGui::MenuItem("Package Game (Release)", nullptr, false, bCanPackage))
		{
			OnPackageGame.Broadcast();
		}
		ImGui::EndMenu();
	}
}

void FLevelEditorTab::Tick(float DeltaTime)
{
	for (auto& Panel : Panels)
		Panel->Tick(DeltaTime);
}

void FLevelEditorTab::OnRender(bool bActive)
{
	BottomBar.BeginFrame(bActive);

	if (bActive)
	{
		const ImGuiIO& IO = ImGui::GetIO();
		if (IO.KeyShift && !IO.KeyCtrl && !IO.KeyAlt && !IO.WantTextInput)
		{
			if (ImGui::IsKeyPressed(ImGuiKey_1, false))
				SetEditorMode(ELevelEditorMode::Select);
			else if (ImGui::IsKeyPressed(ImGuiKey_2, false))
				SetEditorMode(ELevelEditorMode::LandScape);
		}
		Toolbar.Draw();
	}

	const ImVec2 TabWinPos = ImGui::GetWindowPos();
	const float StatusBarHeight = FBottomDrawerBar::GetHeight();

	if (bUseDockSpace && (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable))
	{
		// 부모 창이 달라져도 기존 패널 도킹 ID는 유지한다.
		const ImGuiID DockSpaceId = ImHashStr("EngineDockingSpace", 0, ImHashStr("DockingSpace"));
		ImGuiDockNodeFlags Flags = bPassthruCentralNode
		                               ? ImGuiDockNodeFlags_PassthruCentralNode
		                               : ImGuiDockNodeFlags_None;
		if (!bActive)
			Flags |= ImGuiDockNodeFlags_KeepAliveOnly;

		const float DockHeight = bActive
		                             ? std::max(1.0f, ImGui::GetContentRegionAvail().y - StatusBarHeight - ImGui::GetStyle().ItemSpacing.y)
		                             : 0.0f;
		const ImGuiWindowClass DockSpaceClass = EditorDock::MakeDockSpaceClass(PanelClassId);
		ImGui::DockSpace(DockSpaceId, ImVec2(0.0f, DockHeight), Flags, &DockSpaceClass);
	}

	if (bActive)
	{
		// 레벨 에디터 패널은 창을 각자 Begin하므로, 여기서 다음 창의 클래스를 미리 지정한다.
		const ImGuiWindowClass PanelClass = EditorDock::MakePanelClass(PanelClassId);
		for (auto& Panel : Panels)
		{
			if (!Panel->IsOpen())
				continue;

			ImGui::SetNextWindowClass(&PanelClass);
			Panel->OnRender();
			// 패널이 창을 열지 않고 돌아오면 지정한 클래스가 엉뚱한 창에 붙지 않게 지운다.
			GImGui->NextWindowData.HasFlags &= ~ImGuiNextWindowDataFlags_HasWindowClass;
		}

		// 패널의 X 버튼이나 Window 메뉴로 직접 여닫은 경우에도 현재 모드를 패널 상태와 일치시킨다.
		if (LandScapePanel)
		{
			const bool bPanelOpen = LandScapePanel->IsOpen();
			if (bPanelOpen != (CurrentMode == ELevelEditorMode::LandScape))
			{
				SetEditorMode(bPanelOpen ? ELevelEditorMode::LandScape : ELevelEditorMode::Select);
			}
		}

		BottomBar.Draw(TabWinPos);
	}
}

void FLevelEditorTab::ResetLayout()
{
	EditorDock::ReopenPanels(Panels);
	if (LandScapePanel)
	{
		LandScapePanel->SetOpen(CurrentMode == ELevelEditorMode::LandScape);
	}
}

void FLevelEditorTab::SetLandScapePanel(FLandScapePanel* InLandScapePanel)
{
	LandScapePanel = InLandScapePanel;
	if (LandScapePanel)
	{
		LandScapePanel->SetOpen(CurrentMode == ELevelEditorMode::LandScape);
	}
}

void FLevelEditorTab::SetEditorMode(ELevelEditorMode InMode)
{
	const bool bModeChanged = (CurrentMode != InMode);
	CurrentMode = InMode;
	if (LandScapePanel)
	{
		LandScapePanel->SetOpen(CurrentMode == ELevelEditorMode::LandScape);
	}
	if (bModeChanged)
	{
		OnEditorModeChanged.Broadcast(CurrentMode);
	}
}

void FLevelEditorTab::SetDockSpaceOptions(bool bEnabled, bool bPassthru)
{
	bUseDockSpace = bEnabled;
	bPassthruCentralNode = bPassthru;
}

void FLevelEditorTab::UpdateTabName(std::string_view InPath)
{
	const FString LevelName = InPath.empty()
	                              ? "EmptyLevel"
	                              : std::filesystem::path(InPath).filename().string();
	TabName = LevelName + " (LevelEditor)###LevelEditor";
}
