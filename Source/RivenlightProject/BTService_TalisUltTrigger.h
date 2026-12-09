#pragma once

#include "CoreMinimal.h"
#include "BehaviorTree/BTService.h"
#include "BTService_TalisUltTrigger.generated.h"

// 암막난격 발동 검사기 (T-49).
// 보스의 HP 비율을 주기적으로 읽어서, 정해 둔 지점 아래로 내려가면 블랙보드 키 bUltPending을 켠다.
//   UltCount == 0 이고 HP <= FirstThreshold  -> 첫 번째 발동 표시
//   UltCount == 1 이고 HP <= SecondThreshold -> 두 번째 발동 표시
// 사용 횟수(UltCount)는 암막난격이 끝날 때 BTT_TalisUltFinish가 올린다. 그래서 총 2회만 발동한다.
// 보스 블루프린트(BP_TalisRibbon)는 수정하지 않고, 변수 HP / MaxHP를 이름으로 읽는다.
UCLASS(meta = (DisplayName = "Talis Ult Trigger (HP 암막난격 발동 검사)"))
class RIVENLIGHTPROJECT_API UBTService_TalisUltTrigger : public UBTService
{
	GENERATED_BODY()

public:
	UBTService_TalisUltTrigger();

	// 첫 번째 발동 HP 비율 (0.4 = 40%)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FirstThreshold = 0.4f;

	// 두 번째 발동 HP 비율 (0.2 = 20%)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SecondThreshold = 0.2f;

	// 보스 블루프린트의 현재 체력 / 최대 체력 변수 이름
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	FName HpVariableName = TEXT("HP");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	FName MaxHpVariableName = TEXT("MaxHP");

	// 블랙보드 키 이름
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	FName PendingKeyName = TEXT("bUltPending");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	FName CountKeyName = TEXT("UltCount");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	FName DeadKeyName = TEXT("IsDead");

	// 변수를 못 찾았을 때 / 발동했을 때 화면에 글자를 띄운다
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	bool bShowDebugMessage = true;

	// 시험용: 보스 HP 퍼센트와 사용 횟수를 화면 왼쪽 위에 계속 보여 준다 (촬영 때는 끈다)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ult")
	bool bShowHpLine = true;

protected:
	virtual void TickNode(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;
	virtual FString GetStaticDescription() const override;

private:
	static constexpr uint64 HpLineKey = 770031;
	static bool ReadNumberVariable(const UObject* Object, FName VariableName, double& OutValue);
	bool bWarned = false;
};
