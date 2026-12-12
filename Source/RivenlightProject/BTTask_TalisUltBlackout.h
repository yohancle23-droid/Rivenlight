#pragma once

#include "CoreMinimal.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BTTask_TalisUltBlackout.generated.h"

class UNiagaraSystem;
class UParticleSystem;

// 암막난격의 "암막(은신)" 구간 (T-49b, FX는 T-49f 1차).
// 화면을 어둡게 하고 HideSeconds만큼 기다린 뒤, 반드시 원래대로 돌려 놓고 성공으로 끝난다.
// 도중에 BT가 이 태스크를 끊어도(중단) 같은 복원 코드가 실행된다.
//
// 연출 (레퍼런스: 어두운 눈밭에서 빛이 깜빡이고, 보스는 빛줄기와 윤곽으로만 보이다가 빛이 쏟아지며 나타남)
//   - 어두워지는 동안 일정 간격으로 화면이 번쩍 밝아졌다 돌아온다 (빛 깜빡임) + 번개 FX
//   - 보스 몸에 빛줄기 FX를 붙여 둔다 (보스는 기본적으로 숨기지 않는다)
//   - 끝날 때 하얗게 번쩍이며 나타난다
// 시작과 끝 시각을 로그와 화면에 찍어서 실제로 몇 초였는지 숫자로 확인할 수 있다.
UCLASS(meta = (DisplayName = "Talis Ult Blackout (암막: 어두워짐 + FX)"))
class RIVENLIGHTPROJECT_API UBTTask_TalisUltBlackout : public UBTTaskNode
{
	GENERATED_BODY()

public:
	UBTTask_TalisUltBlackout();

	// 숨어 있는 시간 (초). 기획서의 "암막 후 3초에 돌격"
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult", meta = (ClampMin = "0.1"))
	float HideSeconds = 4.f;

	// 화면이 어두워지는 정도 (0~1, 1이면 완전히 까맣다)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float DarkAlpha = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult", meta = (ClampMin = "0.0"))
	float FadeInSeconds = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult", meta = (ClampMin = "0.0"))
	float FadeOutSeconds = 0.2f;

	// 보스를 완전히 숨길지. 기본은 끔: 어둠 속에서 윤곽이 희미하게 보여야 한다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	bool bHideBoss = true;

	// 시작과 끝을 화면에도 띄운다 (로그는 항상 남는다)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	bool bShowDebugMessage = true;

	// ---- 조명 (세상은 어둡게, 보스만 빛을 받게) ----
	// 암막 동안 맵 조명(방향광, 점광, 스폿광, 스카이라이트)을 원래의 몇 배로 낮출지 (0이면 완전 암흑)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Light", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float WorldLightScale = 0.08f;

	// ---- 보스 몸체 번쩍임 (2026-12-12 정정: 몸 전체가 하얗게 빛나야 한다) ----
	// 보스에게 붙이는 흰 점조명. 어둠 속에서 껌뻑일 때마다 보스를 잠깐 보이게 하고 이 빛으로 몸과 바닥을 하얗게 밝힌다.
	// 밝기(cd). 0이면 번쩍임 없음. 몸이 덜 하얗게 보이면 올리고, 너무 날아가면 내린다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash", meta = (ClampMin = "0.0"))
	float FlashLightIntensity = 150000.f;

	// 달려드는(나타나는) 순간의 밝기(cd). 껌뻑임보다 세게
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash", meta = (ClampMin = "0.0"))
	float RevealLightIntensity = 300000.f;

	// 빛이 닿는 반경(cm). 보스 주변 바닥이 같이 밝아지는 범위
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash", meta = (ClampMin = "0.0"))
	float FlashLightRadius = 1100.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash")
	FLinearColor FlashLightColor = FLinearColor(1.f, 0.96f, 0.94f);

	// 빛 위치: 보스에서 플레이어 쪽으로 이만큼(cm) 나오고, 이만큼(cm) 위에 둔다. 몸 안에 두면 앞면이 안 밝아진다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash")
	float FlashLightForwardCm = 160.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash")
	float FlashLightHeightCm = 120.f;

	// 한 번 껌뻑일 때 보스가 보이는 시간 (초)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash", meta = (ClampMin = "0.05"))
	float FlashSeconds = 0.32f;

	// 달려들 때 최대 밝기를 유지하는 시간 (초). 이후 남은 시간 동안 풀린다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Flash", meta = (ClampMin = "0.0"))
	float RevealLightHoldSeconds = 0.5f;

	// ---- 안광 (2026-12-12): 어둠 속에서 눈만 빛난다 ----
	// 보스를 숨겨도 보이도록 눈은 따로 만든 액터에 붙인다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Eye")
	bool bEyeGlow = true;

	// 눈 색. 도끼 궤적과 겹치지 않는 푸른색
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Eye")
	FLinearColor EyeColor = FLinearColor(0.15f, 0.6f, 1.f);

	// 눈 발광 세기 (높일수록 번짐이 커진다)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Eye", meta = (ClampMin = "0.0"))
	float EyeGlowStrength = 30.f;

	// 눈 하나의 지름 (cm)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Eye", meta = (ClampMin = "0.5"))
	float EyeSizeCm = 4.f;

	// head 뼈 기준 눈 위치 (cm). X=앞, Y=두 눈 사이 절반, Z=위
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Eye")
	FVector EyeOffsetCm = FVector(20.f, 6.f, 12.f);

	// ---- FX ----
	// 어두운 동안 빛이 깜빡이는 간격 (초, 최소~최대 사이 무작위)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX", meta = (ClampMin = "0.1"))
	FVector2D FlickerInterval = FVector2D(0.6, 1.2);

	// 깜빡일 때 화면이 얼마나 밝아지는지 (1이면 어두워짐이 거의 사라짐)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FlickerStrength = 0.f;

	// ---- 나타남 (빛이 쏟아지며 풀림) ----
	// 숨은 구간이 끝난 뒤 이어지는 시간 (초). 보스가 나타나고 맵 조명이 치솟았다가 서서히 원래대로 풀린다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Reveal", meta = (ClampMin = "0.2"))
	float RevealSeconds = 1.6f;

	// 치솟는 조명 밝기 (원래 밝기의 몇 배). 높일수록 하얗게 날아간다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Reveal", meta = (ClampMin = "1.0"))
	float FloodPeak = 1.5f;

	// 조명이 치솟는 데 걸리는 시간 (초)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Reveal", meta = (ClampMin = "0.05"))
	float FloodRiseSeconds = 0.25f;

	// 나타날 때 화면 전체에 얹는 흰 막 정도 (기본 0=끔). 화면이 아니라 보스 몸이 빛나야 해서 쓰지 않는다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Reveal", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float RevealFlashAlpha = 0.f;

	// 나타날 때 화면을 덮는 빛의 색 (카잔 레퍼런스: 분홍빛이 도는 따뜻한 흰색)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|Reveal")
	FLinearColor RevealFlashColor = FLinearColor(1.f, 0.88f, 0.85f);

	// 보스 몸에 붙이는 빛줄기 FX (비어 있으면 안 붙임)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX")
	TSoftObjectPtr<UNiagaraSystem> StreakFx;

	// 깜빡일 때 보스 근처에 떨어뜨리는 번개 FX (비어 있으면 안 함)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX")
	TSoftObjectPtr<UNiagaraSystem> BoltFx;

	// 번개가 떨어지는 반경 (cm)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX", meta = (ClampMin = "0.0"))
	float BoltRadius = 350.f;

	// ---- 받은 에셋(Cascade 파티클) 연결 (2026-12-12) ----
	// 숨어 있는 동안 보스 위치에 계속 붙어 있는 연기 (비어 있으면 안 함)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX Cascade")
	TSoftObjectPtr<UParticleSystem> HideCloudFx;

	// 빛이 껌뻑일 때마다 보스 위치에서 한 번 터지는 FX (연기 + 푸른 빛 + 불티 + 작은 번개)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX Cascade")
	TSoftObjectPtr<UParticleSystem> FlickerBurstFx;

	// 휙 나타나는 순간 한 번 터지는 FX
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX Cascade")
	TSoftObjectPtr<UParticleSystem> RevealBurstFx;

	// FX 크기 배율 (껌뻑일 때 / 나타날 때)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX Cascade", meta = (ClampMin = "0.1"))
	float FlickerBurstScale = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX Cascade", meta = (ClampMin = "0.1"))
	float RevealBurstScale = 2.5f;

	// 보스 위치에서 FX를 띄우는 높이 (cm). 몸통 가운데쯤
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult|FX Cascade")
	float FxHeightCm = 100.f;

protected:
	virtual EBTNodeResult::Type ExecuteTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) override;
	virtual EBTNodeResult::Type AbortTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) override;
	virtual void TickTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;
	virtual void OnTaskFinished(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, EBTNodeResult::Type TaskResult) override;
	virtual uint16 GetInstanceMemorySize() const override;
	virtual FString GetStaticDescription() const override;

private:
	void Restore(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, const TCHAR* Why);
};
