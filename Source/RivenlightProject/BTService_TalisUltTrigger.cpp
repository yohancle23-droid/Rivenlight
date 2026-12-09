#include "BTService_TalisUltTrigger.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/Pawn.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogUltTrigger, Log, All);

UBTService_TalisUltTrigger::UBTService_TalisUltTrigger()
{
	NodeName = TEXT("Talis Ult Trigger");
	Interval = 0.2f;
	RandomDeviation = 0.f;
	bNotifyBecomeRelevant = false;
	bNotifyCeaseRelevant = false;
}

FString UBTService_TalisUltTrigger::GetStaticDescription() const
{
	return FString::Printf(TEXT("HP %.0f%% 이하에서 1회, %.0f%% 이하에서 1회 %s를 켠다 (총 2회)"),
		FirstThreshold * 100.f, SecondThreshold * 100.f, *PendingKeyName.ToString());
}

bool UBTService_TalisUltTrigger::ReadNumberVariable(const UObject* Object, FName VariableName, double& OutValue)
{
	if (!Object)
	{
		return false;
	}
	const FProperty* Prop = Object->GetClass()->FindPropertyByName(VariableName);
	const FNumericProperty* Num = Prop ? CastField<FNumericProperty>(Prop) : nullptr;
	if (!Num)
	{
		return false;
	}
	const void* Ptr = Num->ContainerPtrToValuePtr<void>(Object);
	OutValue = Num->IsFloatingPoint() ? Num->GetFloatingPointPropertyValue(Ptr) : static_cast<double>(Num->GetSignedIntPropertyValue(Ptr));
	return true;
}

void UBTService_TalisUltTrigger::TickNode(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
	Super::TickNode(OwnerComp, NodeMemory, DeltaSeconds);

	UBlackboardComponent* BB = OwnerComp.GetBlackboardComponent();
	const AAIController* AI = OwnerComp.GetAIOwner();
	const APawn* Pawn = AI ? AI->GetPawn() : nullptr;
	if (!BB || !Pawn)
	{
		return;
	}

	// 죽었거나 이미 발동 표시가 켜져 있으면 할 일이 없다
	if (BB->GetValueAsBool(DeadKeyName) || BB->GetValueAsBool(PendingKeyName))
	{
		return;
	}

	double Hp = 0.0;
	double MaxHp = 0.0;
	if (!ReadNumberVariable(Pawn, HpVariableName, Hp) || !ReadNumberVariable(Pawn, MaxHpVariableName, MaxHp) || MaxHp <= 0.0)
	{
		if (!bWarned)
		{
			bWarned = true;
			const FString Msg = FString::Printf(TEXT("[UltTrigger] %s에서 변수 %s / %s를 읽지 못함"),
				*GetNameSafe(Pawn), *HpVariableName.ToString(), *MaxHpVariableName.ToString());
			UE_LOG(LogUltTrigger, Warning, TEXT("%s"), *Msg);
			if (bShowDebugMessage && GEngine)
			{
				GEngine->AddOnScreenDebugMessage(-1, 8.f, FColor::Red, Msg);
			}
		}
		return;
	}

	const float Ratio = static_cast<float>(Hp / MaxHp);
	const int32 Count = BB->GetValueAsInt(CountKeyName);

	const bool bFirst = (Count == 0 && Ratio <= FirstThreshold);
	const bool bSecond = (Count == 1 && Ratio <= SecondThreshold);
	if (bFirst || bSecond)
	{
		BB->SetValueAsBool(PendingKeyName, true);
		const FString Msg = FString::Printf(TEXT("[UltTrigger] 암막난격 발동 표시 ON (HP %.0f%%, 사용 횟수 %d)"), Ratio * 100.f, Count);
		UE_LOG(LogUltTrigger, Log, TEXT("%s"), *Msg);
		if (bShowDebugMessage && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 5.f, FColor::Yellow, Msg);
		}
	}
}
