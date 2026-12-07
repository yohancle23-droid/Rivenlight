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

	// 약공격 콤보 몽타주 (순서대로 1타, 2타, 3타). 채워 두면 Light Montage 대신 이걸 쓴다.
	// 공격 중에 왼클릭을 다시 누르면 다음 타를 예약하고, 지금 타의 히트박스가 꺼진 뒤 이어 준다.
	// 표: PLAYER_LIGHT_COMBO_INPUT_OPEN(예약 받기 시작 시점, 초), PLAYER_LIGHT_COMBO_DELAY(히트박스 꺼진 뒤 이어지기까지, 초),
	//     PLAYER_LIGHT_FINISH_POWER(마지막 타 위력 배율)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack")
	TArray<TObjectPtr<UAnimMontage>> LightComboMontages;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Default")
	float DefaultLightFinishPower = 1.5f;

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

	// 보스에게 줄 데미지 = 기본 데미지(표) x 위력 배율(표), 치명타면 x 치명타 배수. Take Damage의 Damage Amount에 꽂는다
	UFUNCTION(BlueprintPure, Category = "Player Attack", meta = (DisplayName = "Get Attack Damage"))
	float GetAttackDamage() const;

	// 히트박스 부품 이름 (BP 컴포넌트 패널의 이름). 히트박스가 켜지는 순간마다 "이번 구간에 맞힌 대상" 목록을 비운다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Hit")
	FName HitboxComponentName = TEXT("Hitbox");

	// 같은 대상을 다시 맞힐 수 있게 되는 최소 간격 (초). 히트박스 켜짐을 못 읽을 때를 대비한 보조 규칙
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Hit")
	float SameTargetRehitSeconds = 0.25f;

	// 히트박스가 무언가에 겹쳤을 때 부른다. 이번 공격 구간에서 이 대상을 처음 맞힌 거면 true, 이미 맞힌 대상이면 false.
	// Branch 조건에 꽂아서 true일 때만 Take Damage를 부른다
	UFUNCTION(BlueprintCallable, Category = "Player Attack", meta = (DisplayName = "Try Register Hit"))
	bool TryRegisterHit(AActor* OtherActor, UPrimitiveComponent* OtherComp);

	// 지금 강공격 중인가
	UFUNCTION(BlueprintPure, Category = "Player Attack")
	bool IsHeavyAttack() const { return bCurrentIsHeavy; }

	// ---- 치명타 + 데미지 숫자 (T-27) ----
	// Try Register Hit가 true를 돌려줄 때 치명타를 굴리고, Get Attack Damage가 그 결과(치명타면 배수 적용)를 돌려준다.
	// 확률: 갑옷 파괴 노출 중 = DT_System BREAK_CRIT_CHANCE(%), 평소 = PLAYER_CRIT_CHANCE(%). 배수 = PLAYER_CRIT_MULT
	// 노출 시간 = 보스의 갑옷 변수가 켜진 순간부터 BREAK_EXPOSURE_SECONDS 동안 (보스 BP와 같은 줄을 읽는다)

	// 보스 블루프린트에서 "갑옷이 깨졌다"를 담는 bool 변수 이름
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Critical")
	FName ArmorBrokenVariableName = TEXT("bArmorBroken");

	// 보스 블루프린트에서 "받는 피해 배수"를 담는 변수 이름. 데미지 숫자를 실제로 들어간 값으로 보여 주려고 읽는다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Critical")
	FName DamageTakenMultVariableName = TEXT("DefenseMult");

	// 맞힌 자리에 데미지 숫자 띄우기
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Attack|Critical")
	bool bShowDamageNumbers = true;

	// 마지막으로 맞힌 타격이 치명타였나
	UFUNCTION(BlueprintPure, Category = "Player Attack")
	bool WasLastHitCritical() const { return bLastHitCritical; }

	UFUNCTION(BlueprintCallable, Category = "Player Attack")
	bool StartLightAttack();

	UFUNCTION(BlueprintCallable, Category = "Player Attack")
	bool StartHeavyAttack();

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	// 이번 공격 구간에 이미 맞힌 대상과 마지막으로 맞힌 시각
	TMap<TWeakObjectPtr<AActor>, double> HitThisWindow;
	TWeakObjectPtr<UPrimitiveComponent> HitboxComp;
	bool bHitboxWasOn = false;
	int32 WindowIndex = 0;
	int32 IgnoredCount = 0;

	UPrimitiveComponent* FindHitbox();
	bool IsHitboxOn();
	void StartNewWindow(const TCHAR* Reason);
	void PlaySwingSound() const;   // 히트박스가 켜지는 순간 휘두르는 소리

	// 치명타 (T-27)
	float PendingDamage = -1.f;      // 이번 타격에 줄 데미지 (Try Register Hit에서 정함)
	bool bLastHitCritical = false;
	TMap<TWeakObjectPtr<AActor>, bool> LastArmorBroken;
	TMap<TWeakObjectPtr<AActor>, double> ExposureEndSeconds;
	bool bWarnedMissingArmorVar = false;

	float GetBaseDamage() const;
	void CheckArmorBreak(AActor* Target);
	bool IsExposed(AActor* Target) const;
	float ReadDamageTakenMult(AActor* Target) const;
	FVector GetFloaterLocation(AActor* Target) const;

	float CurrentPower = 1.f;
	bool bCurrentIsHeavy = false;
	TWeakObjectPtr<UAnimMontage> PlayingMontage;
	TWeakObjectPtr<UInputComponent> BoundInputComponent;
	FTimerHandle LightEndTimer;

	void TryBindInput();
	void StartLightAttackFromInput();
	void StartHeavyAttackFromInput();
	bool StartAttack(bool bHeavy, int32 ComboStep);

	// 약공격 콤보
	int32 LightComboIndex = 0;          // 지금 몇 번째 타인가 (0 = 1타)
	bool bComboQueued = false;          // 다음 타 예약됨
	bool bHitboxClosedThisAttack = false;
	float HitboxClosedPos = 0.f;        // 이번 타에서 히트박스가 꺼진 몽타주 시간
	int32 GetLightComboCount() const;
	UAnimMontage* GetLightMontage(int32 Step) const;
	bool IsAttacking() const;
	void HandleLightEnd();
	void DebugPrint(const FString& Msg, const FColor& Color) const;

	UFUNCTION()
	void HandlePawnRestarted(APawn* Pawn);
};
