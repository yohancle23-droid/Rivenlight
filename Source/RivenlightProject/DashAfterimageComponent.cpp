#include "DashAfterimageComponent.h"
#include "RivenSoundSubsystem.h"
#include "GameFramework/Pawn.h"

#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "TableValueLibrary.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	// 이보다 빠르면 대시가 아니라 순간이동(부활, 위치 재설정)으로 보고 잔상을 남기지 않는다
	constexpr float TeleportSpeed = 20000.f;
	const FName ColorParam(TEXT("Color"));
	const FName OpacityParam(TEXT("Opacity"));
}

UDashAfterimageComponent::UDashAfterimageComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// 애니메이션이 이번 프레임 자세를 다 계산한 뒤에 자세를 복사한다
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultMat(TEXT("/Game/Characters/PlayerAnims/FX/M_DashAfterimage.M_DashAfterimage"));
	if (DefaultMat.Succeeded())
	{
		GhostMaterial = DefaultMat.Object;
	}
}

void UDashAfterimageComponent::BeginPlay()
{
	Super::BeginPlay();
	bHasLastLocation = false;

	// 숙이기 전 메시 자리를 기억해 둔다 (다 펴면 정확히 이 자리로 돌린다)
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			LeanMesh = Mesh;
			BaseMeshRelLoc = Mesh->GetRelativeLocation();
			BaseMeshRelRot = Mesh->GetRelativeRotation().Quaternion();
			bHaveLeanBase = true;
		}
	}

	if (!GhostMaterial)
	{
		UE_LOG(LogTemp, Warning, TEXT("[잔상] 재질이 없음 -> 잔상을 남기지 않음 (M_DashAfterimage 확인)"));
	}
}

void UDashAfterimageComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UNiagaraComponent* Smoke = SmokeComp.Get())
	{
		Smoke->DestroyComponent();
	}
	DestroyAllGhosts();
	Super::EndPlay(EndPlayReason);
}

void UDashAfterimageComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World || DeltaTime <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	const FVector Loc = Owner->GetActorLocation();

	if (bHasLastLocation)
	{
		// 대시는 블루프린트가 Set Actor Location으로 옮겨서 이동 부품의 속도가 0으로 나온다. 그래서 위치 차이로 잰다
		const float Speed = FVector::Dist2D(Loc, LastLocation) / DeltaTime;
		const float Threshold = Tune(TEXT("GHOST_SPEED"), DefaultSpeedThreshold);
		const bool bFastNow = Speed >= Threshold && Speed < TeleportSpeed;

		UpdateSmoke(bFastNow, Speed, Loc - LastLocation);

		if (bFastNow)
		{
			if (!bInDash)
			{
				bInDash = true;
				// 플레이어 대시일 때만 소리 (보스 돌진은 공격 쪽에서 낸다)
				if (const APawn* DashPawn = Cast<APawn>(Owner))
				{
					if (DashPawn->IsPlayerControlled())
					{
						URivenSoundSubsystem::Play(this, TEXT("PlayerDash"));
					}
				}
				GhostsThisDash = 0;
				PeakSpeedThisDash = 0.f;
				LastSpawnSeconds = -1.0;
			}
			PeakSpeedThisDash = FMath::Max(PeakSpeedThisDash, Speed);

			const float Interval = Tune(TEXT("GHOST_INTERVAL"), DefaultInterval);
			if (LastSpawnSeconds < 0.0 || Now - LastSpawnSeconds >= Interval)
			{
				SpawnGhost();
				LastSpawnSeconds = Now;
				++GhostsThisDash;
			}
		}
		else if (bInDash)
		{
			bInDash = false;
			UE_LOG(LogTemp, Log, TEXT("[잔상] 대시 끝  잔상 %d개  최고 속도 %.0fcm/s (기준 %.0f)"),
				GhostsThisDash, PeakSpeedThisDash, Threshold);
		}
	}

	LastLocation = Loc;
	bHasLastLocation = true;

	UpdateLean(DeltaTime);
	UpdateGhosts(Now);
}

void UDashAfterimageComponent::UpdateLean(float DeltaTime)
{
	USceneComponent* Mesh = LeanMesh.Get();
	if (!bHaveLeanBase || !Mesh)
	{
		return;
	}

	const float Target = (bLeanDuringDash && bInDash) ? 1.f : 0.f;
	if (Target == 0.f && LeanAlpha == 0.f)
	{
		return; // 숙이지 않을 때는 메시를 건드리지 않는다
	}

	const float Seconds = Target > LeanAlpha
		? Tune(TEXT("LEAN_IN_SECONDS"), DefaultLeanInSeconds)
		: Tune(TEXT("LEAN_OUT_SECONDS"), DefaultLeanOutSeconds);
	LeanAlpha = FMath::FInterpConstantTo(LeanAlpha, Target, DeltaTime, 1.f / FMath::Max(Seconds, 0.01f));

	if (LeanAlpha <= 0.f)
	{
		LeanAlpha = 0.f;
		Mesh->SetRelativeLocationAndRotation(BaseMeshRelLoc, BaseMeshRelRot);
		return;
	}

	// 캐릭터 기준으로 앞(+X)으로 숙인다 = 피치를 아래로. 골반 높이를 축으로 돌려 발이 뒤로 빠지게 한다
	const float Degrees = Tune(TEXT("LEAN_DEGREES"), DefaultLeanDegrees);
	const float Eased = FMath::InterpEaseOut(0.f, 1.f, LeanAlpha, 2.f);
	const FQuat Lean = FRotator(-Degrees * Eased, 0.f, 0.f).Quaternion();
	const FVector Pivot = BaseMeshRelLoc + FVector(0.f, 0.f, LeanPivotHeight);
	const FVector NewLoc = Pivot + Lean.RotateVector(BaseMeshRelLoc - Pivot);
	Mesh->SetRelativeLocationAndRotation(NewLoc, Lean * BaseMeshRelRot);
}

void UDashAfterimageComponent::SpawnGhost()
{
	SpawnGhostEx(GhostColor, 0.f, 0.f, false);
}

int32 UDashAfterimageComponent::SpawnGhostEx(const FLinearColor& Color, float OpacityIn, float LifeIn, bool bWeaponsOnly)
{
	int32 WeaponsCopied = 0;
	AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World || !GhostMaterial)
	{
		return 0;
	}

	USkeletalMeshComponent* Src = nullptr;
	if (const ACharacter* Character = Cast<ACharacter>(Owner))
	{
		Src = Character->GetMesh();
	}
	if (!Src)
	{
		Src = Owner->FindComponentByClass<USkeletalMeshComponent>();
	}
	if (!Src || !Src->GetSkinnedAsset())
	{
		return 0;
	}

	// 오래된 잔상부터 지워 개수 제한을 지킨다
	while (Ghosts.Num() >= FMath::Max(1, MaxGhosts))
	{
		if (AActor* Old = Ghosts[0].Actor.Get())
		{
			Old->Destroy();
		}
		Ghosts.RemoveAt(0);
	}

	const FTransform MeshXform = Src->GetComponentTransform();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	AActor* GhostActor = World->SpawnActor<AActor>(AActor::StaticClass(), MeshXform, Params);
	if (!GhostActor)
	{
		return 0;
	}

	const float Life = FMath::Max(0.05f, LifeIn > 0.f ? LifeIn : Tune(TEXT("GHOST_LIFE"), DefaultLife));
	const float Opacity = FMath::Clamp(OpacityIn > 0.f ? OpacityIn : Tune(TEXT("GHOST_OPACITY"), DefaultOpacity), 0.f, 1.f);

	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(GhostMaterial, GhostActor);
	Mid->SetVectorParameterValue(ColorParam, Color);
	Mid->SetScalarParameterValue(OpacityParam, Opacity);

	// 몸: 지금 자세를 그대로 복사해 굳힌다
	UPoseableMeshComponent* Body = NewObject<UPoseableMeshComponent>(GhostActor, TEXT("GhostBody"));
	Body->SetSkinnedAssetAndUpdate(Src->GetSkinnedAsset());
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetCastShadow(false);
	GhostActor->SetRootComponent(Body);
	Body->RegisterComponent();
	Body->SetWorldTransform(MeshXform);
	Body->CopyPoseFromSkeletalComponent(Src);
	for (int32 i = 0; i < Body->GetNumMaterials(); ++i)
	{
		Body->SetMaterial(i, Mid);
	}
	if (bWeaponsOnly)
	{
		Body->SetVisibility(false, false); // 몸은 숨기고, 붙은 무기 복사본만 보이게 (자식은 따로 보임 설정)
	}

	// 칼: 몸에 붙어 있고 보이는 스태틱 메시를 같은 자리에 복사한다
	if (bIncludeAttachedStaticMeshes)
	{
		TArray<UStaticMeshComponent*> StaticMeshes;
		Owner->GetComponents<UStaticMeshComponent>(StaticMeshes);
		for (UStaticMeshComponent* SMC : StaticMeshes)
		{
			if (!SMC || !SMC->GetStaticMesh() || !SMC->IsVisible() || !SMC->IsAttachedTo(Src))
			{
				continue;
			}
			UStaticMeshComponent* Copy = NewObject<UStaticMeshComponent>(GhostActor);
			Copy->SetStaticMesh(SMC->GetStaticMesh());
			Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Copy->SetCastShadow(false);
			Copy->SetupAttachment(Body);
			Copy->RegisterComponent();
			Copy->SetWorldTransform(SMC->GetComponentTransform());
			for (int32 i = 0; i < Copy->GetNumMaterials(); ++i)
			{
				Copy->SetMaterial(i, Mid);
			}
			++WeaponsCopied;
		}
	}

	// 혹시 Tick이 멈춰도 남지 않게 수명을 걸어 둔다
	GhostActor->SetLifeSpan(Life + 0.5f);

	FGhost G;
	G.Actor = GhostActor;
	G.Mid = Mid;
	G.BornSeconds = World->GetTimeSeconds();
	G.Life = Life;
	G.StartOpacity = Opacity;
	Ghosts.Add(G);
	return WeaponsCopied;
}

void UDashAfterimageComponent::UpdateGhosts(double Now)
{
	for (int32 i = Ghosts.Num() - 1; i >= 0; --i)
	{
		FGhost& G = Ghosts[i];
		AActor* A = G.Actor.Get();
		const float Age = float(Now - G.BornSeconds);
		if (!A || Age >= G.Life)
		{
			if (A)
			{
				A->Destroy();
			}
			Ghosts.RemoveAt(i);
			continue;
		}
		if (UMaterialInstanceDynamic* Mid = G.Mid.Get())
		{
			// 처음엔 진하고 점점 빨리 사라지게 (1-t)^2
			const float T = 1.f - Age / G.Life;
			Mid->SetScalarParameterValue(OpacityParam, G.StartOpacity * T * T);
		}
	}
}

void UDashAfterimageComponent::DestroyAllGhosts()
{
	for (FGhost& G : Ghosts)
	{
		if (AActor* A = G.Actor.Get())
		{
			A->Destroy();
		}
	}
	Ghosts.Reset();
}

float UDashAfterimageComponent::Tune(const TCHAR* Suffix, float Default) const
{
	return UTableValueLibrary::GetTuning(FName(*(TablePrefix + Suffix)), Default);
}

void UDashAfterimageComponent::UpdateSmoke(bool bDashFast, float Speed, const FVector& MoveDelta)
{
	if (!DashSmoke)
	{
		return;
	}

	const bool bWant = bDashFast && Speed >= Tune(TEXT("SMOKE_SPEED"), DefaultSmokeSpeed);
	UNiagaraComponent* Smoke = SmokeComp.Get();

	if (bWant)
	{
		if (!Smoke)
		{
			AActor* Owner = GetOwner();
			USceneComponent* Root = Owner ? Owner->GetRootComponent() : nullptr;
			if (!Root)
			{
				return;
			}
			// 몸 가운데(캡슐 중심)에 붙이고, 방향은 매 틱 이동 반대쪽으로 맞춘다
			Smoke = UNiagaraFunctionLibrary::SpawnSystemAttached(DashSmoke, Root, NAME_None,
				FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, false, false);
			if (!Smoke)
			{
				return;
			}
			Smoke->SetUsingAbsoluteRotation(true);
			SmokeComp = Smoke;
		}

		const FVector Dir = MoveDelta.GetSafeNormal2D();
		if (!Dir.IsNearlyZero())
		{
			FRotator Back = (-Dir).Rotation();
			Back.Yaw += Tune(TEXT("SMOKE_YAW"), DefaultSmokeYaw);
			Smoke->SetWorldRotation(Back);
		}

		if (!bSmokeOn)
		{
			Smoke->Activate(true);
			bSmokeOn = true;
		}
	}
	else if (bSmokeOn && Smoke)
	{
		// 새로 뿜는 것만 멈추고, 이미 나온 연기는 자연스럽게 사라지게 둔다
		Smoke->Deactivate();
		bSmokeOn = false;
	}
}
