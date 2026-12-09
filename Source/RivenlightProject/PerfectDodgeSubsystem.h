#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "PerfectDodgeSubsystem.generated.h"

class ACharacter;
class UNiagaraSystem;
class UNiagaraComponent;
class UAnimMontage;
class UCameraComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class USkeletalMeshComponent;
class UPrimitiveComponent;

// 극한 회피 + 그림자 밟기 (T-39). 맵이 열리면 자동으로 생기고, 블루프린트는 건드리지 않는다.
//
// 전조 두 겹
//   1) 모든 패턴: 보스 몽타주의 판정 구간(ANS_TraceWindow)을 코드가 직접 읽어서, 타격 AXE_LEAD초 전부터 타격이 끝날 때까지
//      보스가 든 무기(도끼)가 붉게 빛나게 한다. 무기만 복사한 붉은 잔상을 계속 겹쳐서 만든다.
//   2) 극한 회피용: 공격이 시작될 때 타마다 TELEGRAPH_CHANCE(%)로 굴려 당첨된 타 중 하나만(한 공격에 최대 1타)
//      타격 LEAD초 전에 보스 머리 쪽에 붉은 십자 섬광이 번쩍인다.
// 판정: 십자 전조가 뜬 타에서만. 플레이어가 극한 회피 키(Left Shift, 대시는 Space)를 누르는 순간 몽타주 위치가 (타격 시작 - PRE) ~ (타격 시작 + POST) 안이고
//       거리가 RANGE 안이면 성공.
// 성공: 세상 느리게(플레이어는 제 속도) + 흑백 + 글자 + 푸른 몸 빛(잔상) + 푸른 전기 + 고리 + 빛줄기
//       + 그 공격이 끝날 때까지(그림자 밟기를 쓰면 그 연출까지) 무적.
// 그림자 밟기: 성공 후 COUNTER_SECONDS 안에 공격하면 지금 있는 쪽에서 보스 앞으로 파고들고,
//       속도선(흰색+검은 그림자 줄기)·흑백·가장자리 어둡게·시야각·전기 연출을 STEP_FX_SECONDS 동안 건다.
//       보스에게는 행동 속도 감소 + 받는 피해 증가 디버프.
//       레퍼런스(나혼렙 어라이즈): "이동 속도 감소 3초, 방어력 60% 감소 15초", 등 뒤가 아니라 앞에서 파고든다.
//
// 표(DT_System) 줄. 없으면 코드 기본값. 앞머리는 전부 PERFECT_DODGE_
//   AXE_LEAD / AXE_OPACITY      도끼 빛이 타격 몇 초 전에 켜지는지 / 진하기
//   TELEGRAPH_CHANCE            타마다 십자 전조 후보가 될 확률 (%)
//   TELEGRAPH_LEAD / TELEGRAPH_SECONDS  십자 섬광을 타격 몇 초 전에 / 몇 초 동안
//   PRE, POST                   판정 구간 (타격 시작 기준 앞/뒤, 초)
//   RANGE                       판정 거리 (cm)
//   DASH_SPEED                  (안 씀) 예전에 대시 속도로 판정할 때 쓰던 값. 지금은 Left Shift 입력으로 판정
//   SLOW_SCALE / SLOW_SECONDS   세상 느리기 배율 / 실제 시간(초)
//   PLAYER_RATE                 느린 동안 플레이어 속도 (1 = 평소 속도)
//   GRAY                        흑백 세기 (1 = 완전 흑백)
//   INVULN_MAX_SECONDS          무적 최대 시간 (실제 초, 안전장치)
//   COUNTER_SECONDS             그림자 밟기 입력 받는 시간 (실제 초)
//   STEP_STOP / STEP_SECONDS    보스 앞 몇 cm에 멈출지 / 파고드는 시간
//   STEP_FX_SECONDS             그림자 밟기 연출 시간
//   STEP_VIGNETTE / STEP_FOV_PUNCH  화면 가장자리 어둡기 / 시야각 변화량(도). 음수면 줄어들어 확대되는 느낌
//   STEP_SHAKE_ROT / STEP_SHAKE_LOC / STEP_SHAKE_SECONDS  카메라 흔들림 회전(도) / 이동(cm) / 가라앉는 시간(초)
//   DEBUFF_SLOW_SCALE / DEBUFF_SLOW_SECONDS      보스 행동 속도 배율 / 시간(초)
//   DEBUFF_DAMAGE_MULT / DEBUFF_DAMAGE_SECONDS   보스가 받는 피해 배율 / 시간(초)
//   NIAGARA / NIAGARA_SCALE     극한 회피 성공 때 팩 번개 이펙트를 터뜨릴지(1/0) / 크기 배율
//   DEBUG                       1이면 화면에 판정 결과 글자 (촬영 땐 0)
UCLASS()
class RIVENLIGHTPROJECT_API UPerfectDodgeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;

	// 그림자 밟기 입력 시간 안이면 보스 앞으로 파고들고 디버프를 건다. 했으면 true
	bool TryShadowStep(ACharacter* Player);

	// 그림자 밟기 디버프로 Target이 받는 피해 배율 (디버프 없으면 1)
	float GetDamageTakenMult(const AActor* Target) const;

	// 갑옷 파괴 줌: 블루프린트 히트스톱이 가끔 줌 없이 지나가서, 같은 시야각 줌(BREAK_FOV_PUNCH_ANGLE)을 C++로도 건다.
	// 블루프린트 줌이 이미 걸려 있으면 겹치지 않고 더 좁은 쪽만 쓴다. 유지 시간은 실제 시간 기준
	void StartBreakZoom(UCameraComponent* Cam);

	// 지금 극한 회피 무적 중인가
	UFUNCTION(BlueprintPure, Category = "Perfect Dodge")
	bool IsPerfectDodgeActive() const { return bInvulnerable; }

	// 시험용: 판정과 상관없이 지금 바로 극한 회피 연출 / 그림자 밟기를 터뜨린다 (콘솔 PD.Dodge, PD.Shadow)
	UFUNCTION(BlueprintCallable, Category = "Perfect Dodge")
	void DebugDodge();
	UFUNCTION(BlueprintCallable, Category = "Perfect Dodge")
	void DebugShadowStep();


protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FHitWin
	{
		float Start = 0.f;
		float End = 0.f;
	};

	// 보스 찾기와 공격 읽기
	TWeakObjectPtr<ACharacter> Boss;
	double LastBossSearch = -100.0;
	ACharacter* FindBoss(double Now);
	// 몽타주 안의 ANS_TraceWindow 구간을 읽어 둔다 (몽타주마다 한 번)
	TMap<const UAnimMontage*, TArray<FHitWin>> WindowCache;
	const TArray<FHitWin>& GetWindows(const UAnimMontage* Montage);
	// 보스가 판정 구간이 있는 몽타주를 재생 중이면 true
	bool GetBossAttack(ACharacter* InBoss, UAnimMontage*& OutMontage, float& OutPos, const TArray<FHitWin>*& OutWins);

	// 대시 감지
	FVector LastPlayerLoc = FVector::ZeroVector;
	bool bHasLastLoc = false;
	bool bPlayerDashing = false;
	void UpdateDashDetect(ACharacter* Player, ACharacter* InBoss, float DeltaTime, double Now);
	void OnDashStart(ACharacter* Player, ACharacter* InBoss, double Now);
	void BeginPerfectDodge(ACharacter* Player, UAnimMontage* Montage, float Pos, double Now);

	// 보스 몸 방향: 공격 준비 중과 연타 사이에는 플레이어를 따라 돌고, 타격 직전~타격 중과 마지막 타격 뒤(후딜)에는 고정 (T-43)
	void UpdateBossFacing(ACharacter* InBoss, ACharacter* Player, float DeltaTime);
	bool bFacingOverride = false; // 보스 자동 회전을 잠시 꺼 둔 상태

	// 전조
	TWeakObjectPtr<UAnimMontage> TeleMontage;
	float TeleLastPos = -1.f;
	int32 ChosenWin = -1;        // 이번 공격에서 십자 전조가 뜰 타 (-1 = 없음)
	bool bCrossShown = false;
	double LastAxeGhost = 0.0;
	bool bLoggedAxe = false;	void UpdateTelegraph(ACharacter* InBoss, double Now);
	void PickChosenWindow(const UAnimMontage* Montage, const TArray<FHitWin>& Wins);

	// 성공 효과
	bool bInvulnerable = false;
	bool bPrevCanBeDamaged = true;
	TWeakObjectPtr<ACharacter> InvulnPlayer;
	TWeakObjectPtr<UAnimMontage> InvulnMontage;
	float InvulnLastPos = 0.f;      // 회피한 공격이 처음부터 다시 틀어졌는지 보는 값
	double InvulnHoldUntil = 0.0;   // 그 공격이 먼저 끝나도 최소 이때까지는 무적 (그림자 밟기용)
	double InvulnCapSeconds = 0.0;

	// 방어막: 무적 중에 보스 공격이 닿는 순간 한 타에 한 번 번쩍인다 (T-47)
	void UpdateShield(ACharacter* InBoss);
	TWeakObjectPtr<UAnimMontage> ShieldMontage;
	int32 ShieldWin = -1;
	float ShieldLastPos = -1.f;
	TMap<TWeakObjectPtr<UStaticMeshComponent>, FVector> ShieldWeaponPrev;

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

	// 몸 빛(잔상 겹치기) + 푸른 구체
	TWeakObjectPtr<ACharacter> GlowPlayer;
	double BodyGlowUntil = 0.0;
	double LastBodyGhost = 0.0;
	FLinearColor BodyGlowColor = FLinearColor(0.6f, 1.6f, 4.f, 1.f);

	void BeginDodgeBody(ACharacter* Player, double Now, float Seconds, const FLinearColor& Color);
	void UpdateDodgeBody(double Now);

	// 극한 회피 동안 진짜 몸과 무기를 숨기고, 푸른 흰 복사본이 그 자리를 대신한다 (몸 전체가 푸르게 보이게)
	bool bBodyHidden = false;
	TWeakObjectPtr<USkeletalMeshComponent> HiddenMesh;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> HiddenWeapons;
	void RestoreBody();

	double CounterUntil = 0.0;

	// 그림자 밟기 파고들기
	bool bStepping = false;
	TWeakObjectPtr<ACharacter> StepPlayer;
	FVector StepFrom = FVector::ZeroVector;
	FVector StepTo = FVector::ZeroVector;
	double StepStart = 0.0;
	float StepSeconds = 0.12f;
	void UpdateStep(double Now);

	// 그림자 밟기 화면 연출: 속도선 + 가장자리 어둡게 + 시야각 + 모션 블러
	TWeakObjectPtr<UCameraComponent> StepFxCamera;
	bool bStepFxOn = false;
	double StepFxStart = 0.0;
	double StepFxEnd = 0.0;
	float BaseFov = 90.f;
	// 카메라 흔들림: 시작·파고든 순간에 세게 치고 줄어든다. 끝나면 원래 위치로 되돌림
	FVector BaseCamLoc = FVector::ZeroVector;
	FRotator BaseCamRot = FRotator::ZeroRotator;
	double ShakeKickAt = 0.0;
	bool bPrevVignetteOverride = false;
	float PrevVignette = 0.4f;
	bool bPrevBlurOverride = false;
	float PrevBlur = 0.5f;
	// 카메라 추가 오프셋은 한 곳에서 합쳐서 건다 (흔들림 + 갑옷 파괴 줌). AddAdditiveOffset이 누적되므로 매 프레임 비우고 한 번만 얹음
	FTransform PendingShake = FTransform::Identity;
	TWeakObjectPtr<UCameraComponent> BreakZoomCam;
	bool bBreakZoom = false;
	double BreakZoomStart = 0.0;
	TWeakObjectPtr<UCameraComponent> AdditiveCam;
	void ApplyCameraAdditive(double Now);

	// 극한 회피 중 빛 번짐 (블룸): 흑백 연출과 같은 때에 켜고 끈다
	bool bPrevBloomOverride = false;
	float PrevBloomIntensity = 0.675f;
	bool bPrevBloomThreshOverride = false;
	float PrevBloomThreshold = -1.f;

	void BeginStepFx(ACharacter* Player, double Now, float Seconds);
	void UpdateStepFx(double Now);
	void EndStepFx();

	// 그림자 밟기 디버프
	TWeakObjectPtr<ACharacter> DebuffBoss;
	double BossSlowUntil = 0.0;
	double DamageDebuffUntil = 0.0;
	bool bBossSlowOn = false;


	// 번개 팩 이펙트: 월드가 열릴 때 미리 읽어 둔다 (처음 터질 때 컴파일로 끊기지 않게)
	UPROPERTY()
	TObjectPtr<UNiagaraSystem> LightningSys;   // 이름은 옛날 그대로, 지금은 몸 오라 시스템
	TWeakObjectPtr<UNiagaraComponent> AuraComp;

	// 무적 동안 보스 트레이스가 못 찾게 바꿔 둔 오브젝트 타입 (끝나면 되돌림)
	struct FSwappedType
	{
		TWeakObjectPtr<UPrimitiveComponent> Comp;
		TEnumAsByte<ECollisionChannel> Prev = ECC_Pawn;
	};
	TArray<FSwappedType> SwappedTypes;
	void HideFromTraces(ACharacter* Player);
	void RestoreTraceTypes();

	void UpdateEffects(ACharacter* InBoss, double Now);
	void EndInvuln();
	void EndSlow();
	void EndGray();
	void ShowLabel(const FVector& Location, const FString& Text, const FLinearColor& Color, const FLinearColor& Outline) const;
	void DebugLine(const FString& Msg, const FColor& Color) const;
};
