#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "DashAfterimageComponent.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UNiagaraSystem;
class UNiagaraComponent;

// 플레이어 블루프린트에 붙이는 부품. 대시할 때 지나간 자리에 빛나는 잔상을 남긴다 (T-34).
//
// 대시 판단: 몸이 PLAYER_DASH_GHOST_SPEED(cm/s)보다 빠르게 움직이면 대시 중으로 본다.
//   대시 블루프린트를 건드리지 않으려고 속도로 판단한다 (대시는 타임라인으로 0.2초에 350cm = 초당 1750cm).
// 잔상: 그 순간 캐릭터 자세를 복사한 몸(PoseableMesh)과 들고 있는 칼(스태틱 메시)을 그 자리에 남기고,
//   빛나는 반투명 재질(M_DashAfterimage)을 입혀 PLAYER_DASH_GHOST_LIFE초 동안 사라지게 한다.
//
// 표(DT_System)에 아래 줄이 있으면 그 값을 쓰고, 없으면 여기 기본값을 쓴다.
//   PLAYER_DASH_GHOST_SPEED     이 속도(cm/s) 이상이면 대시로 본다
//   PLAYER_DASH_GHOST_INTERVAL  잔상을 남기는 간격 (초)
//   PLAYER_DASH_GHOST_LIFE      잔상이 사라지는 데 걸리는 시간 (초)
//   PLAYER_DASH_GHOST_OPACITY   잔상 처음 진하기 (0~1)
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class RIVENLIGHTPROJECT_API UDashAfterimageComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UDashAfterimageComponent();

	// 잔상 재질. 비워 두면 /Game/Characters/PlayerAnims/FX/M_DashAfterimage 를 쓴다.
	// 재질에 Color(벡터), Opacity(스칼라) 파라미터가 있어야 한다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage")
	TObjectPtr<UMaterialInterface> GhostMaterial;

	// 잔상 색 (1보다 크면 더 밝게 빛난다)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage")
	FLinearColor GhostColor = FLinearColor(0.6f, 2.0f, 4.0f, 1.f);

	// 들고 있는 칼 같은 스태틱 메시도 잔상에 넣기
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage")
	bool bIncludeAttachedStaticMeshes = true;

	// 한 번에 남아 있을 수 있는 잔상 최대 개수
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage")
	int32 MaxGhosts = 16;

	// 표에 값이 없을 때 쓰는 기본값
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultSpeedThreshold = 1200.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultInterval = 0.03f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultLife = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultOpacity = 0.8f;

	// ---- 대시 중 몸 숙이기 (T-35) ----
	// 대시 중에는 몸 전체를 골반 높이를 축으로 앞으로 숙인다. 모션 없이 메시 기울기만 바꾼다.
	// 표: PLAYER_DASH_LEAN_DEGREES(숙이는 각도), PLAYER_DASH_LEAN_IN_SECONDS(숙이는 데 걸리는 시간),
	//     PLAYER_DASH_LEAN_OUT_SECONDS(다시 펴는 데 걸리는 시간)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Lean")
	bool bLeanDuringDash = true;

	// 숙이는 축 높이 (메시 발밑에서 cm). 골반 근처
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Lean")
	float LeanPivotHeight = 95.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultLeanDegrees = 15.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultLeanInSeconds = 0.04f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Default")
	float DefaultLeanOutSeconds = 0.15f;

	// 표(DT_System)에서 값을 읽을 때 붙이는 앞머리. 플레이어 PLAYER_DASH_, 보스 BOSS_DASH_
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage")
	FString TablePrefix = TEXT("PLAYER_DASH_");

	// 대시하는 동안 몸에서 뒤로 흩날리는 연기 (비워 두면 연기 없음). 보스는 NS_BossDashSmoke (T-38)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Smoke")
	TObjectPtr<UNiagaraSystem> DashSmoke;

	// 이 속도(cm/s) 이상일 때만 연기를 켠다. 표 줄: <앞머리>SMOKE_SPEED
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Smoke")
	float DefaultSmokeSpeed = 2000.f;

	// 연기 뿜는 방향 보정(도). 연기가 앞으로 나가면 180으로. 표 줄: <앞머리>SMOKE_YAW
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Dash Afterimage|Smoke")
	float DefaultSmokeYaw = 0.f;

	// 지금 자세로 잔상 하나를 바로 남긴다 (블루프린트에서 직접 부를 때)
	UFUNCTION(BlueprintCallable, Category = "Dash Afterimage")
	void SpawnGhost();

	// 색, 진하기, 수명을 직접 정해서 잔상을 남긴다 (극한 회피 연출, T-39). Opacity·Life가 0 이하면 표 값을 쓴다.
	// bWeaponsOnly면 몸은 숨기고 들고 있는 무기(스태틱 메시)만 남긴다 = 무기만 빛나 보이게. 복사된 무기 개수를 돌려준다
	int32 SpawnGhostEx(const FLinearColor& Color, float Opacity, float Life, bool bWeaponsOnly);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	struct FGhost
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UMaterialInstanceDynamic> Mid;
		double BornSeconds = 0.0;
		float Life = 0.35f;
		float StartOpacity = 0.8f;
	};

	TArray<FGhost> Ghosts;
	FVector LastLocation = FVector::ZeroVector;
	bool bHasLastLocation = false;
	bool bInDash = false;
	double LastSpawnSeconds = -1.0;
	int32 GhostsThisDash = 0;
	float PeakSpeedThisDash = 0.f;

	// 몸 숙이기
	TWeakObjectPtr<USceneComponent> LeanMesh;
	FVector BaseMeshRelLoc = FVector::ZeroVector;
	FQuat BaseMeshRelRot = FQuat::Identity;
	bool bHaveLeanBase = false;
	float LeanAlpha = 0.f;
	void UpdateLean(float DeltaTime);

	// 연기
	TWeakObjectPtr<UNiagaraComponent> SmokeComp;
	bool bSmokeOn = false;
	void UpdateSmoke(bool bDashFast, float Speed, const FVector& MoveDelta);

	// TablePrefix + Suffix 줄을 표에서 읽고, 없으면 Default
	float Tune(const TCHAR* Suffix, float Default) const;

	void UpdateGhosts(double Now);
	void DestroyAllGhosts();
};
