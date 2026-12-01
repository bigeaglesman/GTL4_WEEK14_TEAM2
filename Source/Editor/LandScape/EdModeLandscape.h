#pragma once

#include "Editor/LandScape/LandscapeEditorTypes.h"

class FLineBatcher;

// Landscape 에디터 모드의 상태와 동작을 맡는다.
// 설정(UISettings)의 주인이며, 패널은 이 객체를 참조해 설정을 편집하고 동작을 요청한다.
class FEdModeLandscape
{
public:
	FEdModeLandscape() = default;
	~FEdModeLandscape() = default;

	FEdModeLandscape(const FEdModeLandscape&) = delete;
	FEdModeLandscape& operator=(const FEdModeLandscape&) = delete;

	FLandscapeImportSettings& GetUISettings() { return UISettings; }
	const FLandscapeImportSettings& GetUISettings() const { return UISettings; }

	// 현재 UISettings로 하이트맵을 임포트해 랜드스케이프를 만든다.
	void ImportLandscape();
	const FString& GetLastImportError() const { return LastImportError; }

	// 새 랜드스케이프 미리보기. 패널이 "관리 > 신규" 화면을 그리는 동안만 켠다.
	void SetNewLandscapePreviewVisible(bool bVisible) { bNewLandscapePreviewVisible = bVisible; }
	bool IsNewLandscapePreviewVisible() const { return bNewLandscapePreviewVisible; }
	// 지금 설정으로 만들어질 영역을 그린다. 컴포넌트 경계는 밝게, 섹션 경계는 어둡게 그린다.
	// ImportLandscape가 액터를 스폰하는 위치·회전·스케일과 같은 변환을 쓴다.
	void DrawNewLandscapePreview(FLineBatcher& Lines) const;

private:
	FLandscapeImportSettings UISettings;
	FString LastImportError;
	bool bNewLandscapePreviewVisible = false;
};
