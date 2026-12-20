#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BossFxSubsystem.generated.h"

class ACharacter;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UNiagaraComponent;

// 보스 연출 두 가지 (T-58). 맵이 열리면 자동으로 생기고, 블루프린트는 건드리지 않는다.
//
// 1) 도끼가 바닥을 찍는 순간 땅 갈리기
//    보스가 든 무기(스태틱 메시)의 가장 낮은 점이 바닥 가까이에서 빠르게 내려오면 "찍었다"고 보고,
//    그 자리에 균열 자국(납작한 선 조각들) + 비스듬히 솟은 바닥 석판 + 돌 파편이 나온다. 지형을 실제로 파지는 않는다.
//    몽타주 이름에 기대지 않고 도끼 움직임을 보므로 일반 공격과 암막난격 내려찍기에 모두 걸린다.
//
// 2) 갑옷 파괴 순간 (보스의 bool 변수 bArmorBroken이 켜지는 순간)
//    어깨 갑옷 칸을 안 보이게 하고, 어깨에서 갑옷 파편이 튀고, 갑옷이 깨져 있는 동안 어깨에 보라색 FX가 붙는다.
//    갑옷 모델이 실제로 쪼개지지는 않는다. 어깨 밑이 비어 구멍이 보이는지는 시험(T-58)으로 확인한다.
//
// 콘솔(PIE): BossFx.Slam = 땅 갈리기 바로 터뜨리기, BossFx.Break = 갑옷 파괴 연출 켜기/끄기(껐다 켰다)
//
// 표(DT_System) 줄. 없으면 코드 기본값. 앞머리는 전부 BOSSFX_
//   SLAM_ON(1)  SLAM_MIN_SPEED(450 cm/s)  SLAM_NEAR(22 cm)  SLAM_COOLDOWN(0.45 초)
//   SLAM_CRACK_COUNT(9)  SLAM_CRACK_SCALE(1)  SLAM_SLAB_COUNT(6)  SLAM_SLAB_SCALE(1)  SLAM_DEBRIS_SCALE(1)  SLAM_LIFE(8 초)
//   ARMOR_ON(1)  ARMOR_HIDE_SHOULDER(1)  ARMOR_SHARDS(12, 어깨 하나당)  ARMOR_SHARD_SCALE(1)  ARMOR_PURPLE_SCALE(0.8)
UCLASS()
class RIVENLIGHTPROJECT_API UBossFxSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;

	void DebugSlam();
	void DebugBreak();

private:
	ACharacter* FindBoss(double Now);

	// ---- 땅 갈리기 ----
	void UpdateGroundSlam(ACharacter* B, float DeltaTime);
	void SpawnGroundSlam(ACharacter* B, const FVector& Center);
	FVector SnapToGround(const FVector& P, float ZFallback, const AActor* Ignore) const;

	// ---- 갑옷 파괴 ----
	void UpdateArmor(ACharacter* B);
	void OnArmorBroken(ACharacter* B);
	void OnArmorRestored(ACharacter* B);
	void SpawnShards(const FVector& From, const FVector& Out, int32 Count, float Scale);

	// 보여 주기만 하는 조각(석판, 균열). 솟아오르고, 한동안 있다가, 땅속으로 가라앉아 사라진다
	struct FPiece
	{
		TWeakObjectPtr<AActor> Actor;
		double Born = 0.0;
		float Rise = 0.f;
		float Life = 8.f;
		float Sink = 0.9f;
		float SinkDepth = 40.f;
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
	};
	void AddPiece(AActor* A, float Rise, float Life, float SinkDepth, const FVector& Start, const FVector& End);
	void UpdatePieces();

	TWeakObjectPtr<ACharacter> Boss;
	double LastBossSearch = -10.0;

	TMap<TWeakObjectPtr<UStaticMeshComponent>, FVector> WeaponLowPrev;
	TMap<TWeakObjectPtr<UStaticMeshComponent>, bool> WeaponWasNear;
	double LastSlamTime = -10.0;
	TArray<FPiece> Pieces;

	bool bHaveBroken = false;
	bool bPrevBroken = false;
	bool bForceBroken = false;
	bool bLoggedSlots = false;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> SavedMaterials; // 어깨 칸을 숨기기 전 원래 재질 (칸 번호 순서로 같은 길이)
	TArray<int32> HiddenSlots;
	TArray<TWeakObjectPtr<UNiagaraComponent>> PurpleFx;
};
