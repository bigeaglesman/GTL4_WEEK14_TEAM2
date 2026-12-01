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

	// UISettings의 파일 경로·해상도로 하이트맵을 읽어 ImportLandscape_Data에 둔다 (UE FLandscapeEditorObject::ImportLandscape_Data).
	// 패널이 파일이나 해상도를 바꿀 때 부른다. 실패하면 캐시를 비우고 false를 돌려준다.
	bool RefreshImportHeightData();
	bool HasImportHeightData() const { return !ImportLandscape_Data.IsEmpty(); }

	// 새 랜드스케이프 미리보기. 패널이 "파일에서 임포트" 화면에서 하이트맵을 읽어 둔 동안만 켠다.
	void SetNewLandscapePreviewVisible(bool bVisible) { bNewLandscapePreviewVisible = bVisible; }
	bool IsNewLandscapePreviewVisible() const { return bNewLandscapePreviewVisible; }
	// 지금 설정으로 만들어질 지형의 섹션 경계선을 하이트맵 높이를 따라 그린다. 컴포넌트 경계는 밝게, 섹션 경계는 어둡게 그린다.
	// ImportLandscape가 액터를 스폰하는 위치·회전·스케일과 같은 변환을 쓴다.
	void DrawNewLandscapePreview(FLineBatcher& Lines) const;

private:
	// 전체 격자 좌표 (x, y)의 높이. 파일보다 큰 영역은 가장자리 값으로 채운다 (ImportLandscape의 크기 맞추기와 같은 규칙)
	uint16 GetImportHeight(int32 X, int32 Y) const;

	FLandscapeImportSettings UISettings;
	FString LastImportError;
	bool bNewLandscapePreviewVisible = false;

	// 마지막으로 읽은 하이트맵 원본과 그 크기
	TArray<uint16> ImportLandscape_Data;
	int32 ImportDataWidth = 0;
	int32 ImportDataHeight = 0;
};
