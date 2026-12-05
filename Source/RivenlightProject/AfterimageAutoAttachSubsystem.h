#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "AfterimageAutoAttachSubsystem.generated.h"

class AActor;

// 보스(BP_TalisRibbon)에 붉은 대시 잔상 부품을 코드로 자동으로 붙인다 (T-37).
// 보스 블루프린트 파일을 열거나 고치지 않기 위해, 게임이 시작될 때와
// 새 액터가 생길 때 클래스 이름을 보고 DashAfterimageComponent를 달아 준다.
// 붙이는 값: 붉은색, 몸 숙이기 끔, 표 앞머리 BOSS_DASH_
UCLASS()
class RIVENLIGHTPROJECT_API UAfterimageAutoAttachSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void TryAttach(AActor* Actor);

	FDelegateHandle SpawnedHandle;
};
