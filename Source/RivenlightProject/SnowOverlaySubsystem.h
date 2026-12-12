#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SnowOverlaySubsystem.generated.h"

class SWidget;

// 유적 맵 분위기용 눈 (T-50). 맵에서 계속 내린다.
// 에셋 없이 C++로 화면 위에 눈송이를 그린다 (화면 기준이라 월드에는 쌓이지 않는다).
// 눈송이마다 깊이가 달라서 가까운 것은 크고 빠르고 밝고, 먼 것은 작고 느리고 흐리다. 옆으로 바람이 분다.
// 기본은 끔(2026-12-12, 눈 품질이 마음에 안 들어 뺌). 콘솔: riven.Snow 0 = 끔, 1 = 유적 맵만, 2 = 모든 맵
UCLASS()
class RIVENLIGHTPROJECT_API USnowOverlaySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	TSharedPtr<SWidget> Overlay;
};
