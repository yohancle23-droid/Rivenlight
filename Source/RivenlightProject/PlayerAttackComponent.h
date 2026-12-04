#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "InputCoreTypes.h"
#include "PlayerAttackComponent.generated.h"

class UInputAction;
class UAnimMontage;

// 플레이어 블루프린트에 붙이는 부품. 약공격/강공격을 나눈다.
//
//   왼클릭(LightAttackAction) = 약공격: 몽타주를 틀고 LightEndSeconds에서 끊는다 (1타만)
//   우클릭(HeavyAttackKey)    = 강공격: 몽타주를 끝까지 튼다 (2타), 위력 배율이 크다
//
// 위력 배율은 블루프린트의 데미지 줄에서 "Get Attack Power"로 읽어 데미지에 곱한다.
// 보스 그로기 게이지는 받은 데미지에 비례해 쌓이므로(StaggerPerDamage) 같이 커진다.
//
// 표(DT_System)에 아래 줄이 있으면 그 값을 쓰고, 없으면 여기 기본값을 쓴다.
//   PLAYER_LIGHT_END_TIME  약공격을 끊는 시간 (초)
//   PLAYER_LIGHT_POWER     약공격 위력 배율
//   PLAYER_HEAVY_POWER     강공격 위력 배율
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class RIVENLIGHTPROJECT_API UPlayerAttackComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPlayerAttackComponent();

	// 약공격 입력 (IA_Attack)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	TObjectPtr<UInputAction> LightAttackAction;

	// 강공격 키. HeavyAttackAction을 넣으면 그걸 쓰고, 비워 두면 이 키를 쓴다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	FKey HeavyAttackKey = EKeys::RightMouseButton;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	TObjectPtr<UInputAction> HeavyAttackAction;

	// 약공격 몽타주. 비워 두면 강공격 몽타주를 쓰고 LightEndSeconds에서 끊는다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	TObjectPtr<UAnimMontage> LightMontage;

	// 강공격 몽타주 (MM_Attack_01_Montage)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	TObjectPtr<UAnimMontage> HeavyMontage;

	// 표에 값이 없을 때 쓰는 기본값
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Default")
	float DefaultLightEndSeconds = 0.9f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Default")
	float DefaultLightPower = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Default")
	float DefaultHeavyPower = 1.5f;

	// 약공격을 끊을 때 다음 동작으로 섞이는 시간 (초)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	float LightBlendOutSeconds = 0.25f;

	// 확인용 화면 글자
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Debug")
	bool bDrawDebug = true;

	// 기본 데미지를 읽을 DT_Character 줄 이름 (AttackDamageToBoss 칸)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	FName CharacterRowId = TEXT("CHAR_PLAYER_KATANA");

	// 표에 기본 데미지가 없을 때 (원래 노드에 적혀 있던 100)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Default")
	float DefaultBaseDamage = 100.f;

	// 지금 하고 있는(또는 마지막으로 한) 공격의 위력 배율
	UFUNCTION(BlueprintPure, Category = "Player Attack", meta = (DisplayName = "Get Attack Power"))
	float GetAttackPower() const { return CurrentPower; }

	// 보스에게 줄 데미지 = 기본 데미지(표) x 위력 배율(표). Take Damage의 Damage Amount에 꽂는다
	UFUNCTION(BlueprintPure, Category = "Player Attack", meta = (DisplayName = "Get Attack Damage"))
	float GetAttackDamage() const;

	// 지금 강공격 중인가
	UFUNCTION(BlueprintPure, Category = "Player Attack")
	bool IsHeavyAttack() const { return bCurrentIsHeavy; }

	UFUNCTION(BlueprintCallable, Category = "Player Attack")
	bool StartLightAttack();

	UFUNCTION(BlueprintCallable, Category = "Player Attack")
	bool StartHeavyAttack();

protected:
	virtual void BeginPlay() override;

private:
	float CurrentPower = 1.f;
	bool bCurrentIsHeavy = false;
	TWeakObjectPtr<UAnimMontage> PlayingMontage;
	TWeakObjectPtr<UInputComponent> BoundInputComponent;
	FTimerHandle LightEndTimer;

	void TryBindInput();
	void StartLightAttackFromInput();
	void StartHeavyAttackFromInput();
	bool StartAttack(bool bHeavy);
	bool IsAttacking() const;
	void HandleLightEnd();
	void DebugPrint(const FString& Msg, const FColor& Color) const;

	UFUNCTION()
	void HandlePawnRestarted(APawn* Pawn);
};
