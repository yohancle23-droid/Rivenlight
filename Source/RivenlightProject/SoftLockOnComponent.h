#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "InputCoreTypes.h"
#include "SoftLockOnComponent.generated.h"

class UInputAction;
class UInputComponent;
class UDamageType;
class UAnimMontage;

// 락온 부품. 플레이어 블루프린트에 붙인다. BP 노드 연결 없음.
//
// 1) 소프트 락온 (몸 보정)
//   공격 입력 순간 -> 반경 안의 가장 가까운 적(락온 중이면 락온 대상) 쪽으로 몸을 빠르게 돌린다
//   피격 몽타주 시작 순간 -> 같은 방식으로 적 쪽으로 몸을 돌린다
//   (데미지는 프로젝트 인터페이스 BPI.TakeDamage로 들어와 C++에서 못 듣기 때문에, 피격 몽타주 시작을 신호로 쓴다)
// 2) 카메라 락온 (토글 키, 기본 휠 클릭)
//   켜면 카메라가 대상을 따라가고 대상 머리 위에 표시가 뜬다. 다시 누르거나 멀어지면 풀린다
//
// 하지 않는 일
//   이동 중 몸 보정 (옆걸음 애니가 없어서 미끄러져 보임). 락온 중에도 몸은 이동 방향을 본다
//   대시 방향 (회피는 플레이어 입력이 우선)
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class RIVENLIGHTPROJECT_API USoftLockOnComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USoftLockOnComponent();

	// ---------- 대상 찾기 ----------

	// 이 거리(cm) 안에 있는 적만 대상으로 삼는다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float LockOnRadiusCm = 1500.f;

	// 비어 있으면 플레이어가 아닌 모든 폰이 대상. 값을 넣으면 이 태그가 있는 액터만 대상
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	FName TargetTag;

	// ---------- 소프트 락온 (몸 보정) ----------

	// 몸을 돌리는 속도 (도/초). 클수록 빨리 돈다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float TurnSpeedDegPerSec = 900.f;

	// 이 시간(초)이 지나면 다 못 돌았어도 보정을 멈춘다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float MaxTurnSeconds = 0.25f;

	// 끄면 몸 보정을 전혀 하지 않는다 (A/B 비교용)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	bool bEnabled = true;

	// 공격 입력 액션 (IA_Attack). 넣어 두면 공격 키를 누를 때마다 몸 보정
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Soft Lock On")
	TObjectPtr<UInputAction> AttackAction;

	// 켜면 맞았을 때(피격 몽타주 시작) 적 쪽으로 돈다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	bool bFaceAttackerOnDamage = true;

	// 피격 몽타주 목록. 비어 있으면 이름에 "Hit"가 들어간 몽타주를 피격으로 본다 (예: MM_Player_Hit)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Soft Lock On")
	TArray<TObjectPtr<UAnimMontage>> HitMontages;

	// ---------- 카메라 락온 (토글) ----------

	// 카메라 락온 켜고 끄는 키. 입력 액션을 넣으면 그쪽이 우선
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock On Camera")
	FKey LockOnKey = EKeys::MiddleMouseButton;

	// 카메라 락온 입력 액션 (선택). 넣으면 LockOnKey 대신 이걸 쓴다
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock On Camera")
	TObjectPtr<UInputAction> LockOnAction;

	// 락온 중 대상이 이 거리(cm)보다 멀어지면 자동으로 풀린다. 0이면 거리로는 안 풀린다
	// (탈리스 리본전은 1대1 아레나라 기본 0: 멀어져도 계속 보스를 본다)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float BreakDistanceCm = 0.f;

	// 카메라 락온을 켤 때 대상을 찾는 거리(cm). 0이면 거리 상관없이 가장 가까운 적
	// (공격할 때 몸 돌리는 반경 LockOnRadiusCm과 따로. 멀리서도 락온은 켤 수 있게)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float CameraLockOnRadiusCm = 0.f;

	// 카메라가 대상을 따라가는 빠르기. 클수록 딱 붙는다 (4 = 명조처럼 한 박자 늦게 따라옴, 영상에서 렉처럼 보여 6으로 올림 2026-12-12)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float CameraInterpSpeed = 6.f;

	// 카메라가 겨누는 높이 (대상 중심 기준 cm). 음수 = 발 쪽을 겨눠서 카메라가 위에서 내려다본다
	// (보스가 크고 가까우면 중심을 겨눌 때 카메라가 아래로 깔려 하늘을 보게 됨)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float LookAtHeightCm = -100.f;

	// 카메라 위아래 각도 범위 (도). 락온 중에는 이 범위 밖으로 안 간다. 최대값이 0 이하면 절대 올려다보지 않음
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float MinPitchDeg = -35.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float MaxPitchDeg = -8.f;

	// 대상과 이 거리(cm)보다 가까우면 좌우 방향 갱신을 멈춘다 (딱 붙었을 때 카메라가 빙글빙글 도는 것 방지)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float MinYawUpdateDistanceCm = 200.f;

	// 락온 중 마우스로 카메라 돌리기를 막는다 (마우스와 락온이 서로 카메라를 당기는 것 방지)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	bool bIgnoreLookInputWhileLocked = true;

	// 조준점 위치 (대상 중심에서 위로 cm). 명조처럼 몸통 가운데에 띄운다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float MarkerHeightCm = 40.f;

	// 조준점 원 크기. 카메라에서 10m 떨어져 있을 때의 반지름(cm). 거리에 맞춰 늘려서 화면에서는 늘 같은 크기로 보인다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	float MarkerRadiusAt10m = 22.f;

	// 조준점 원 색 (안쪽 마름모는 흰색)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lock On Camera")
	FColor MarkerColor = FColor(235, 200, 90);

	// ---------- 확인용 ----------

	// 켜면 대상 선, 돌기 전(노랑)/후(초록·빨강) 방향 화살표, 화면 왼쪽 위에 판정 글자를 출력한다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On|Debug")
	bool bDrawDebug = false;

	// 회전이 끝난 뒤 이 시간(초)만큼 더 지켜보고 최종 방향을 판정한다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On|Debug")
	float DebugWatchSeconds = 0.5f;

	// 최종 남은 각도가 이 값(도) 이하면 "보스를 봄"으로 판정
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On|Debug")
	float DebugPassAngleDeg = 15.f;

	// 확인용 (Draw Debug 켜져 있을 때만). 적이 한 프레임에 이 거리(cm) 넘게 움직이면
	// 그 순간의 프레임 시간·몽타주·BT 태스크를 화면과 로그에 남긴다 (보스 순간이동 원인 찾기)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On|Debug")
	bool bWatchEnemyJumps = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On|Debug")
	float JumpWatchThresholdCm = 300.f;

	// ---------- 호출용 ----------

	// 공격 입력 순간. 락온 대상(없으면 반경 안 가장 가까운 적) 쪽으로 돌기 시작하고 true
	UFUNCTION(BlueprintCallable, Category = "Soft Lock On")
	bool FaceTarget();

	// 지정한 액터 쪽으로 돌기 시작하고 true
	UFUNCTION(BlueprintCallable, Category = "Soft Lock On")
	bool FaceActor(AActor* Target);

	// 지금 반경 안에서 가장 가까운 적 (없으면 None)
	UFUNCTION(BlueprintPure, Category = "Soft Lock On")
	AActor* FindTarget() const;

	// 카메라 락온 켜기/끄기
	UFUNCTION(BlueprintCallable, Category = "Lock On Camera")
	void ToggleLockOn();

	UFUNCTION(BlueprintPure, Category = "Lock On Camera")
	AActor* GetLockedTarget() const { return LockedTarget.Get(); }

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	// 몸 보정 상태
	TWeakObjectPtr<AActor> TurnTarget;
	float TurnElapsed = 0.f;
	FString TurnReason;

	// 카메라 락온 상태
	TWeakObjectPtr<AActor> LockedTarget;
	TWeakObjectPtr<AController> LookIgnoredController; // 마우스 막기를 건 컨트롤러 (풀 때 되돌림)
	void SetLookInputBlocked(bool bBlock);

	// 확인용 상태
	bool bWatching = false;        // 회전은 끝났고 최종 방향을 지켜보는 중
	float WatchElapsed = 0.f;
	bool bHasLastSetYaw = false;
	float LastSetYaw = 0.f;        // 지난 프레임에 내가 넣은 방향
	int32 OverrideCount = 0;       // 내가 넣은 방향을 다른 곳이 바꾼 횟수

	// 입력 연결 (빙의 후 입력 부품이 생기면 다시 연결)
	TWeakObjectPtr<UInputComponent> BoundInputComponent;
	void TryBindInput();
	void HandleAttackStarted();
	void HandleLockOnPressed();

	bool StartTurn(AActor* Target, const TCHAR* Reason);
	void StopTurn();
	void SetLockedTarget(AActor* NewTarget, const TCHAR* Reason);
	void TickTurn(float DeltaTime);
	void TickLockOn(float DeltaTime);
	void RefreshTickEnabled();
	bool IsHitMontage(const UAnimMontage* Montage) const;
	AActor* FindNearestWithin(float RadiusCm) const; // RadiusCm <= 0 이면 거리 제한 없음

	void DebugArrow(const FColor& Color) const;
	void DebugPrint(const FString& Msg, const FColor& Color) const;

	// 확인용: 적 순간이동 감시
	TMap<TWeakObjectPtr<AActor>, FVector> LastEnemyLocations;
	bool ShouldWatchJumps() const { return bDrawDebug && bWatchEnemyJumps; }
	void TickJumpWatch(float DeltaTime);

	UFUNCTION()
	void HandlePawnRestarted(APawn* Pawn);

	UFUNCTION()
	void HandleMontageStarted(UAnimMontage* Montage);

	UFUNCTION()
	void HandleTakeAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser);
};
