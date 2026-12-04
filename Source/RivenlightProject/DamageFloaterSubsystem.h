#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "DamageFloaterSubsystem.generated.h"

class SConstraintCanvas;
class SWidget;

// 맞힌 자리에 데미지 숫자를 띄운다 (T-27).
// 에셋 없이 C++로 화면 위에 글자를 그린다. 글꼴은 엔진에 들어 있는 Roboto Black Italic.
// 일반 타격은 흰색, 치명타는 주황색에 크게 + "CRITICAL" + 뒤에 뾰족한 폭발 모양(코드로 그림).
// 연타로 같은 자리에 새 숫자가 뜨면 앞 숫자는 위로 밀려 쌓인다.
// 숫자는 위로 떠오르며 사라진다. 히트스톱(시간 정지) 중에도 실제 시간 기준으로 움직인다.
UCLASS()
class RIVENLIGHTPROJECT_API UDamageFloaterSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	// WorldLocation 위에 Damage 숫자를 띄운다
	UFUNCTION(BlueprintCallable, Category = "Damage Floater", meta = (DisplayName = "Show Damage Number"))
	void ShowDamage(FVector WorldLocation, float Damage, bool bCritical);

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FFloater
	{
		FVector WorldLocation = FVector::ZeroVector;
		double StartSeconds = 0.0;
		float LifeSeconds = 1.f;
		bool bCritical = false;
		FVector2D Jitter = FVector2D::ZeroVector;
		FVector2D Position = FVector2D(-1000.0, -1000.0);
		float StackTarget = 0.f;   // 뒤에 새 숫자가 뜰 때마다 위로 밀려 올라갈 거리
		float StackOffset = 0.f;   // 지금까지 밀려 올라간 거리 (부드럽게 따라감)
		TSharedPtr<SWidget> Widget;
	};

	TArray<TSharedPtr<FFloater>> Floaters;
	TSharedPtr<SConstraintCanvas> Canvas;

	bool EnsureCanvas();
};
