#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "DamageFloaterSubsystem.generated.h"

class SConstraintCanvas;
class SPerfectDodgeKey;
class SWidget;
class UTexture2D;
struct FSlateBrush;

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

	// WorldLocation 위에 글자를 띄운다 (극한 회피, 그림자 밟기 같은 이름). 한글 글꼴 사용 (T-39)
	void ShowLabel(FVector WorldLocation, const FString& Text, FLinearColor Color, FLinearColor OutlineColor);

	// WorldLocation에 화면을 가로지르는 십자 섬광을 그린다 (보스 공격 전조, T-39)
	void ShowCrossFlare(FVector WorldLocation, FLinearColor Color, float LifeSeconds, bool bHorizontalOnly = false);

	// WorldLocation에서 사방으로 퍼지는 전기 번개 줄기 (극한 회피·그림자 밟기, T-39)
	void ShowLightning(FVector WorldLocation, FLinearColor Color, float LifeSeconds);

	// WorldLocation(발밑)에 바닥처럼 납작한 고리가 퍼진다 (극한 회피, T-39)
	void ShowRing(FVector WorldLocation, FLinearColor Color, float LifeSeconds, bool bUpright = false);

	// WorldLocation에 푸른 육각형 방어막이 번쩍인다 (극한 회피 무적 중에 공격이 닿는 순간, T-47)
	void ShowShield(FVector WorldLocation, FLinearColor Color, float LifeSeconds);

	// 화면 전체에 바깥에서 가운데로 몰리는 흰 속도선 (그림자 밟기, T-39)
	void ShowSpeedLines(float LifeSeconds);

	// 화면 오른쪽 아래에 극한 회피 키(Left Shift) 아이콘이 항상 떠 있고, 이 함수를 부르면 LifeSeconds초 동안
	// 밝게 깜빡인다. "지금 눌러라"는 극한 회피 신호 (T-39). 아이콘 파일: Content/UI/Icons/Key_LeftShift.png
	void ShowDashPrompt(float LifeSeconds);

	// 그림자 밟기: 캐릭터 둘레와 화면 가장자리에 검은 그림자 연기가 피어오른다 (T-39)
	void ShowShadowSmoke(FVector WorldLocation, float LifeSeconds);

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
		float Rise = 55.f;         // 떠오르는 거리
		float PopFrom = 1.35f;     // 처음 튀는 크기
		float PopTime = 0.08f;     // 튀었다가 제 크기로 돌아오는 시간 (수명 비율)
		bool bNoStack = false;     // 데미지 숫자처럼 위로 밀리지 않는다 (섬광)
		TSharedPtr<SWidget> Widget;
	};

	TArray<TSharedPtr<FFloater>> Floaters;

	// 화면 전체 효과 (속도선)
	struct FScreenFx
	{
		TSharedPtr<SWidget> Widget;
		double StartSeconds = 0.0;
		float LifeSeconds = 0.5f;
	};
	TArray<FScreenFx> ScreenFxs;
	TSharedPtr<SConstraintCanvas> Canvas;

	bool EnsureCanvas();

	// 극한 회피 키 아이콘 (항상 표시)
	void EnsureKeyIcon();
	TSharedPtr<SPerfectDodgeKey> KeyIcon;
	TSharedPtr<FSlateBrush> KeyBrush;
	UPROPERTY()
	TObjectPtr<UTexture2D> KeyTexture;
	bool bKeyIconFailed = false;
};
