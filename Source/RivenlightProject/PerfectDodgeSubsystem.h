#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "PerfectDodgeSubsystem.generated.h"

class ACharacter;
class UAnimMontage;
class UCameraComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMeshComponent;

// 극한 회피 + 그림자 밟기 (T-39). 맵이 열리면 자동으로 생기고, 블루프린트는 건드리지 않는다.
//
// 대상 타격: 보스 일반 공격 1타·2타, 돌진 공격 1타. 판정 구간 기본값은 몽타주의 ANS_TraceWindow 위치(에디터에서 읽음).
// 전조: 공격이 시작될 때 그 공격의 타마다 TELEGRAPH_CHANCE(%)로 굴려, 당첨된 타 중 하나만 전조를 띄운다 (한 공격에 최대 1타).
//       타격 시작 LEAD초 전에 보스 몸을 붉게 빛나게 하고(덧씌우는 재질), 공격 지점에 붉은 십자 섬광을 화면에 그린다. 에셋 없이 코드로.
// 판정: 전조가 뜬 타에서만. 플레이어 대시가 시작되는 순간 몽타주 위치가 (타격 시작 - PRE) ~ (타격 시작 + POST) 안이고
//       거리가 RANGE 안이면 성공. 대시 판단은 잔상과 같은 방식(위치 차이로 잰 속도).
// 성공: 세상 느리게(플레이어는 제 속도) + 화면 흑백 + "극한 회피" 글자 + 그 타격이 끝날 때까지 무적.
//       무적은 엔진 기본 기능(Can Be Damaged 끄기)을 써서 피해 이벤트 자체가 오지 않게 한다.
// 그림자 밟기: 성공 후 COUNTER_SECONDS 안에 공격하면 지금 있는 쪽에서 보스 앞으로 빠르게 파고들고(흑백 다시),
//       보스에게 디버프를 건다. 행동 속도 감소 + 받는 피해 증가.
//       레퍼런스(나혼렙 어라이즈): "이동 속도 감소 3초, 방어력 60% 감소 15초", 등 뒤로 가지 않고 앞에서 파고든다.
//
// 표(DT_System) 줄. 없으면 코드 기본값. 앞머리는 전부 PERFECT_DODGE_
//   NORMAL_HIT1_START/END, NORMAL_HIT2_START/END, DASH_HIT1_START/END   타격 구간 (몽타주 초)
//   TELEGRAPH_CHANCE        타마다 전조 후보가 될 확률 (%)
//   TELEGRAPH_LEAD / TELEGRAPH_SECONDS / TELEGRAPH_OPACITY  전조를 타격 몇 초 전에 / 몇 초 동안 / 몸 빛 진하기
//   PRE, POST               판정 구간 (타격 시작 기준 앞/뒤, 초)
//   RANGE                   판정 거리 (cm)
//   DASH_SPEED              이 속도(cm/s) 이상이면 대시로 본다
//   SLOW_SCALE / SLOW_SECONDS  세상 느리기 배율 / 실제 시간(초)
//   PLAYER_RATE             느린 동안 플레이어 속도 (1 = 평소 속도)
//   GRAY                    흑백 세기 (1 = 완전 흑백)
//   INVULN_MAX_SECONDS      무적 최대 시간 (실제 초, 안전장치)
//   COUNTER_SECONDS         그림자 밟기 입력 받는 시간 (실제 초)
//   STEP_STOP / STEP_SECONDS / STEP_GRAY_SECONDS  보스 앞 몇 cm에 멈출지 / 파고드는 시간 / 다시 흑백 시간
//   STEP_VIGNETTE / STEP_FOV_PUNCH                화면 가장자리 어둡기 / 시야각 넓히는 양(도)
//   DEBUFF_SLOW_SCALE / DEBUFF_SLOW_SECONDS      보스 행동 속도 배율 / 시간(초)
//   DEBUFF_DAMAGE_MULT / DEBUFF_DAMAGE_SECONDS   보스가 받는 피해 배율 / 시간(초)
//   DEBUG                   1이면 화면에 판정 결과 글자 (촬영 땐 0)
UCLASS()
class RIVENLIGHTPROJECT_API UPerfectDodgeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;

	// 그림자 밟기 입력 시간 안이면 보스 앞으로 파고들고 디버프를 건다. 했으면 true
	bool TryShadowStep(ACharacter* Player);

	// 그림자 밟기 디버프로 Target이 받는 피해 배율 (디버프 없으면 1)
	float GetDamageTakenMult(const AActor* Target) const;

	// 지금 극한 회피 무적 중인가
	UFUNCTION(BlueprintPure, Category = "Perfect Dodge")
	bool IsPerfectDodgeActive() const { return bInvulnerable; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	// 보스 찾기
	TWeakObjectPtr<ACharacter> Boss;
	double LastBossSearch = -100.0;
	ACharacter* FindBoss(double Now);
	// 보스가 판정 대상 공격 중이면 몽타주와 재생 위치
	bool GetBossAttack(ACharacter* InBoss, UAnimMontage*& OutMontage, float& OutPos) const;
	bool GetHitWindow(int32 HitIndex, float& OutStart, float& OutEnd) const;

	// 대시 감지
	FVector LastPlayerLoc = FVector::ZeroVector;
	bool bHasLastLoc = false;
	bool bPlayerDashing = false;
	void UpdateDashDetect(ACharacter* Player, ACharacter* InBoss, float DeltaTime, double Now);
	void OnDashStart(ACharacter* Player, ACharacter* InBoss, double Now);
	void BeginPerfectDodge(ACharacter* Player, UAnimMontage* Montage, float HitEnd, double Now);

	// 전조: 공격 하나마다 뽑은 타 + 몸 빛
	UPROPERTY()
	TObjectPtr<UMaterialInterface> GlowMaterial;
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> GlowMid;
	bool bTriedLoadGlow = false;
	TWeakObjectPtr<UAnimMontage> TeleMontage;
	float TeleLastPos = -1.f;
	int32 TeleChosenHit = -1;     // 이번 공격에서 전조가 뜰 타 (-1 = 없음)
	bool bTeleShown = false;
	TWeakObjectPtr<UMeshComponent> GlowMesh;
	TWeakObjectPtr<UMaterialInterface> PrevOverlay;
	bool bGlowOn = false;
	double GlowStart = 0.0;
	double GlowEnd = 0.0;
	// 극한 회피 성공 때 플레이어 몸 빛 (파랑)
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> PlayerGlowMid;
	TWeakObjectPtr<UMeshComponent> PlayerGlowMesh;
	TWeakObjectPtr<UMaterialInterface> PlayerPrevOverlay;
	bool bPlayerGlowOn = false;
	double PlayerGlowStart = 0.0;
	double PlayerGlowEnd = 0.0;
	void BeginPlayerGlow(ACharacter* Player, double Now, float Seconds);
	void EndPlayerGlow();
	bool EnsureGlowMaterial();

	void UpdateTelegraph(ACharacter* InBoss, double Now);
	void PickTelegraphHit(UAnimMontage* Montage);
	void StartTelegraph(ACharacter* InBoss, double Now);
	void EndGlow();

	// 성공 효과
	bool bInvulnerable = false;
	bool bPrevCanBeDamaged = true;
	TWeakObjectPtr<ACharacter> InvulnPlayer;
	TWeakObjectPtr<UAnimMontage> InvulnMontage;
	float InvulnEndPos = 0.f;
	double InvulnCapSeconds = 0.0;

	bool bSlowOn = false;
	float SlowScale = 1.f;
	double SlowEnd = 0.0;
	TWeakObjectPtr<ACharacter> SlowPlayer;

	TWeakObjectPtr<UCameraComponent> GrayCamera;
	bool bGrayOn = false;
	double GrayStart = 0.0;
	double GrayEnd = 0.0;
	bool bPrevSatOverride = false;
	FVector4 PrevSaturation = FVector4(1.f, 1.f, 1.f, 1.f);
	void BeginGray(ACharacter* Player, double Now, float Seconds);

	double CounterUntil = 0.0;

	// 그림자 밟기 파고들기
	bool bStepping = false;
	TWeakObjectPtr<ACharacter> StepPlayer;
	FVector StepFrom = FVector::ZeroVector;
	FVector StepTo = FVector::ZeroVector;
	double StepStart = 0.0;
	float StepSeconds = 0.12f;
	void UpdateStep(double Now);

	// 그림자 밟기 화면 연출: 속도선 + 가장자리 어둡게 + 시야각 넓혔다 돌리기
	TWeakObjectPtr<UCameraComponent> StepFxCamera;
	bool bStepFxOn = false;
	double StepFxStart = 0.0;
	double StepFxEnd = 0.0;
	float BaseFov = 90.f;
	bool bPrevVignetteOverride = false;
	float PrevVignette = 0.4f;
	void BeginStepFx(ACharacter* Player, double Now, float Seconds);
	void UpdateStepFx(double Now);
	void EndStepFx();

	// 그림자 밟기 디버프
	TWeakObjectPtr<ACharacter> DebuffBoss;
	double BossSlowUntil = 0.0;
	double DamageDebuffUntil = 0.0;
	bool bBossSlowOn = false;

	void UpdateEffects(ACharacter* InBoss, double Now);
	void EndInvuln();
	void EndSlow();
	void EndGray();
	void ShowLabel(const FVector& Location, const FString& Text, const FLinearColor& Color) const;
	void DebugLine(const FString& Msg, const FColor& Color) const;
};
