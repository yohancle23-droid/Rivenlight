#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SoftLockOnComponent.generated.h"

class UInputAction;
class UInputComponent;
class UDamageType;

// 소프트 락온 A단계 (몸 보정). 플레이어 블루프린트에 붙이는 부품.
// BP에서 노드를 잇지 않는다. 부품을 붙이고 AttackAction에 IA_Attack만 넣으면 스스로 연결된다.
//
// 하는 일
//   공격 입력 순간 (FaceTarget)   -> 반경 안의 가장 가까운 적 쪽으로 몸을 빠르게 돌린다
//   맞은 순간 (FaceActor)         -> 때린 대상 쪽으로 몸을 돌린다
// 하지 않는 일
//   이동 중에는 보정하지 않는다 (옆걸음 애니가 없어서 미끄러져 보임)
//   대시 방향은 건드리지 않는다 (회피는 플레이어 입력이 우선)
//   카메라는 건드리지 않는다 (B단계, 범위 밖)
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class RIVENLIGHTPROJECT_API USoftLockOnComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USoftLockOnComponent();

	// 이 거리(cm) 안에 있는 적만 대상으로 삼는다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float LockOnRadiusCm = 1500.f;

	// 몸을 돌리는 속도 (도/초). 클수록 빨리 돈다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float TurnSpeedDegPerSec = 900.f;

	// 이 시간(초)이 지나면 다 못 돌았어도 보정을 멈춘다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float MaxTurnSeconds = 0.25f;

	// 비어 있으면 플레이어가 아닌 모든 폰이 대상. 값을 넣으면 이 태그가 있는 액터만 대상
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	FName TargetTag;

	// 끄면 FaceTarget/FaceActor를 불러도 아무것도 하지 않는다 (A/B 비교용)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	bool bEnabled = true;

	// 확인용. 켜면 대상까지 하늘색 선, 돌기 전 방향(노랑)·끝난 뒤 방향(초록) 화살표,
	// 화면 왼쪽 위에 "남은 각도 / 다른 곳이 몸 방향을 덮어쓴 횟수 / 판정"을 출력한다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	bool bDrawDebug = false;

	// 확인용. 회전이 끝난 뒤 이 시간(초)만큼 더 지켜보고 최종 방향을 판정한다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float DebugWatchSeconds = 0.5f;

	// 확인용. 최종 남은 각도가 이 값(도) 이하면 "보스를 봄"으로 판정
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	float DebugPassAngleDeg = 15.f;

	// 공격 입력 액션 (IA_Attack). 넣어 두면 공격 키를 누를 때마다 FaceTarget이 자동으로 불린다
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Soft Lock On")
	TObjectPtr<UInputAction> AttackAction;

	// 켜면 데미지를 받을 때 때린 쪽으로 자동으로 돈다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soft Lock On")
	bool bFaceAttackerOnDamage = true;

	// 공격 입력 순간에 부른다. 반경 안 적이 있으면 그쪽으로 돌기 시작하고 true
	UFUNCTION(BlueprintCallable, Category = "Soft Lock On")
	bool FaceTarget();

	// 맞은 순간에 부른다. 때린 액터(Damage Causer 등) 쪽으로 돌기 시작하고 true
	UFUNCTION(BlueprintCallable, Category = "Soft Lock On")
	bool FaceActor(AActor* Target);

	// 지금 반경 안에서 가장 가까운 적 (없으면 None)
	UFUNCTION(BlueprintPure, Category = "Soft Lock On")
	AActor* FindTarget() const;

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	TWeakObjectPtr<AActor> TurnTarget;
	float TurnElapsed = 0.f;

	// 확인용 상태
	bool bWatching = false;        // 회전은 끝났고 최종 방향을 지켜보는 중
	float WatchElapsed = 0.f;
	bool bHasLastSetYaw = false;
	float LastSetYaw = 0.f;        // 지난 프레임에 내가 넣은 방향
	int32 OverrideCount = 0;       // 내가 넣은 방향을 다른 곳이 바꾼 횟수
	void DebugArrow(const FColor& Color) const;
	void DebugPrint(const FString& Msg, const FColor& Color) const;

	// 입력 연결 (빙의 후 입력 부품이 생기면 다시 연결)
	TWeakObjectPtr<UInputComponent> BoundInputComponent;
	void TryBindAttackInput();
	void HandleAttackStarted();

	UFUNCTION()
	void HandlePawnRestarted(APawn* Pawn);

	UFUNCTION()
	void HandleTakeAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser);

	bool StartTurn(AActor* Target);
	void StopTurn();
};
