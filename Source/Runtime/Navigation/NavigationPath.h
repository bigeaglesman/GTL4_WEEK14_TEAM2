#pragma once

#include "Containers/Array.h"
#include "Core/Types.h"
#include "Math/Vector.h"

// FindPath가 구한 경로 하나. UE의 FNavigationPath에서 지금 필요한 것만 남겼다.
// 경로 자체만 담고, "지금 어느 점으로 가고 있는가" 같은 따르는 쪽의 상태는 담지 않는다
// (UE도 그건 경로가 아니라 UPathFollowingComponent가 가진다).
struct FNavigationPath
{
	// FindPath가 준 경로 점. [0]은 시작점을 내비메시에 옮긴 점이고 마지막이 도착점이다
	TArray<FVector> PathPoints;
	// 클릭한 최종 목적지(내비메시 위). 부분 경로면 마지막 점과 다를 수 있다
	FVector GoalLocation;
	// 목적지까지는 못 가고 가장 가까운 곳까지만 가는 경로인가 (ENavPathResult::PartialPath)
	bool bIsPartial = false;

	// 이동할 수 있는 경로인가. 점이 하나뿐이면 시작과 끝이 같은 점이라 이미 도착한 것이다
	bool IsValid() const { return PathPoints.Num() > 1; }

	void Reset()
	{
		PathPoints.Empty();
		GoalLocation = FVector();
		bIsPartial = false;
	}
};
