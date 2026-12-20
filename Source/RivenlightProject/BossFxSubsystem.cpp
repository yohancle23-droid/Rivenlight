#include "BossFxSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Components/PointLightComponent.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/ParticleSystem.h"
#include "TableValueLibrary.h"

namespace BossFx
{
	// 이 글자가 클래스 이름에 있으면 보스 (PerfectDodgeSubsystem과 같은 기준)
	const TCHAR* BossClassKeyword = TEXT("TalisRibbon");
	const FName ArmorBrokenVar(TEXT("bArmorBroken"));

	const TCHAR* CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* ShapeMatPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
	const TCHAR* GlowMatPath = TEXT("/Game/Characters/PlayerAnims/FX/M_DashAfterimage.M_DashAfterimage");

	float Tune(const TCHAR* Suffix, float Default)
	{
		return UTableValueLibrary::GetTuning(FName(*(FString(TEXT("BOSSFX_")) + Suffix)), Default);
	}

	bool IsLeftName(const FString& Lower)
	{
		return Lower.EndsWith(TEXT("_l")) || Lower.EndsWith(TEXT(".l")) || Lower.Contains(TEXT("_l_")) || Lower.Contains(TEXT("left"));
	}
	bool IsRightName(const FString& Lower)
	{
		return Lower.EndsWith(TEXT("_r")) || Lower.EndsWith(TEXT(".r")) || Lower.Contains(TEXT("_r_")) || Lower.Contains(TEXT("right"));
	}

	// 뼈 이름에 글자가 들어 있고 해당 쪽인 첫 뼈. 앞 글자일수록 우선
	FName FindBone(const USkeletalMeshComponent* Mesh, bool bLeft)
	{
		static const TCHAR* Keys[] = { TEXT("clavicle"), TEXT("shoulder"), TEXT("upperarm") };
		const int32 Num = Mesh ? Mesh->GetNumBones() : 0;
		for (const TCHAR* Key : Keys)
		{
			for (int32 i = 0; i < Num; ++i)
			{
				const FName Name = Mesh->GetBoneName(i);
				const FString Lower = Name.ToString().ToLower();
				if (Lower.Contains(Key) && (bLeft ? IsLeftName(Lower) : IsRightName(Lower)))
				{
					return Name;
				}
			}
		}
		return NAME_None;
	}

	AActor* SpawnBare(UWorld* World)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		return World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	}

	const TCHAR* EmberMatPath = TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial");

	// 갑옷이 깨진 어깨에서만 보라 불빛과 불씨가 나온다 (갑옷이 깨져 있는 동안)
	FName GEmitBone[2];
	bool GEmitting = false;
	double GNextEmit = 0.0;
	TArray<TWeakObjectPtr<UPointLightComponent>> GGlow;

	bool GLinger = false; // 노출이 끝나 보스가 원래 상태로 돌아간 뒤에도 깨진 어깨에 남는 약한 보라 새어 나옴
	const TCHAR* MetalFxPath = TEXT("/Game/Realistic_Starter_VFX_Pack_Vol2/Particles/Destruction/P_Destruction_Metal.P_Destruction_Metal");

	void ClearGlow()
	{
		GEmitting = false;
		GLinger = false;
		for (const TWeakObjectPtr<UPointLightComponent>& L : GGlow)
		{
			if (UPointLightComponent* Light = L.Get())
			{
				Light->DestroyComponent();
			}
		}
		GGlow.Reset();
	}

	// 갑옷 파편: 물리 엔진에 맡기지 않고 직접 움직인다 (포물선 + 바닥에서 튕김). 바닥 판정이 어긋나도 항상 보인다
	struct FFlyShard
	{
		TWeakObjectPtr<AActor> Actor;
		FVector Vel = FVector::ZeroVector;
		FVector Spin = FVector::ZeroVector; // 도/초
		double Born = 0.0;
		float Life = 5.f;
		float FloorZ = 0.f;
		float Half = 2.f;
		bool bRest = false;
	};
	TArray<FFlyShard> GFly;

	void UpdateFly(UWorld* World, float Dt, const AActor* Ignore)
	{
		const double Now = World->GetTimeSeconds();
		for (int32 i = GFly.Num() - 1; i >= 0; --i)
		{
			FFlyShard& F = GFly[i];
			AActor* A = F.Actor.Get();
			if (!A)
			{
				GFly.RemoveAtSwap(i);
				continue;
			}
			const float T = float(Now - F.Born);
			if (T > F.Life)
			{
				A->Destroy();
				GFly.RemoveAtSwap(i);
				continue;
			}
			if (T > F.Life - 0.5f)
			{
				A->SetActorScale3D(A->GetActorScale3D() * FMath::Max(0.f, 1.f - Dt * 4.f)); // 마지막 0.5초에 줄어들며 사라진다
			}
			if (F.bRest)
			{
				continue;
			}
			F.Vel.Z -= 980.f * Dt;
			FVector Loc = A->GetActorLocation() + F.Vel * Dt;
			float Floor = F.FloorZ;
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(BossFxShard), false, Ignore);
			if (World->LineTraceSingleByObjectType(Hit, Loc + FVector(0.f, 0.f, 60.f), Loc - FVector(0.f, 0.f, 120.f), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
			{
				Floor = FMath::Max(Floor, Hit.ImpactPoint.Z);
			}
			if (Loc.Z - F.Half < Floor)
			{
				Loc.Z = Floor + F.Half;
				F.Vel.Z = -F.Vel.Z * 0.35f;
				F.Vel.X *= 0.6f;
				F.Vel.Y *= 0.6f;
				F.Spin *= 0.6f;
				if (FMath::Abs(F.Vel.Z) < 90.f)
				{
					F.bRest = true;
				}
			}
			A->SetActorLocation(Loc);
			A->AddActorWorldRotation(FQuat(FRotator(F.Spin.X, F.Spin.Y, F.Spin.Z) * Dt));
		}
	}

	void SpawnFlyShards(UWorld* World, const FVector& From, const FVector& Out, int32 Count, float PurpleChance,
		float SizeMin, float SizeMax, float SpeedMul, float LifeMin, float LifeMax, float FloorZ, const FLinearColor& BodyColor)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, CubePath);
		UMaterialInterface* MetalBase = LoadObject<UMaterialInterface>(nullptr, ShapeMatPath);
		UMaterialInterface* GlowBase = LoadObject<UMaterialInterface>(nullptr, EmberMatPath);
		if (!World || !Cube || Count <= 0)
		{
			return;
		}
		for (int32 i = 0; i < Count; ++i)
		{
			AActor* A = SpawnBare(World);
			UStaticMeshComponent* C = A ? NewObject<UStaticMeshComponent>(A) : nullptr;
			if (!C)
			{
				continue;
			}
			C->SetStaticMesh(Cube);
			C->SetMobility(EComponentMobility::Movable);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetCastShadow(false);
			A->SetRootComponent(C);
			const bool bPurple = FMath::FRand() < PurpleChance;
			UMaterialInterface* Base = bPurple && GlowBase ? GlowBase : MetalBase;
			if (Base)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, A);
				Mid->SetVectorParameterValue(TEXT("Color"), bPurple ? FLinearColor(3.f, 0.4f, 8.f, 1.f) : BodyColor);
				C->SetMaterial(0, Mid);
			}
			const float L = FMath::FRandRange(SizeMin, SizeMax);
			const float Thick = FMath::Max(1.2f, L * FMath::FRandRange(0.1f, 0.2f));
			C->SetWorldScale3D(FVector(L, L * FMath::FRandRange(0.35f, 0.8f), Thick) / 100.f);
			C->SetWorldLocationAndRotation(From + FMath::VRand() * 14.f, FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f)));
			C->RegisterComponent();

			FFlyShard F;
			F.Actor = A;
			F.Vel = (Out * FMath::FRandRange(350.f, 900.f) + FVector(0.f, 0.f, FMath::FRandRange(350.f, 800.f)) + FMath::VRand() * 120.f) * SpeedMul;
			F.Spin = FMath::VRand() * FMath::FRandRange(300.f, 1000.f);
			F.Born = World->GetTimeSeconds();
			F.Life = FMath::FRandRange(LifeMin, LifeMax);
			F.FloorZ = FloorZ;
			F.Half = FMath::Max(1.5f, Thick * 0.5f);
			GFly.Add(F);
		}
	}

	// 위로 떠오르는 작은 보라 불씨 하나 (엔진 기본 상자 + 엔진 기본 발광 재질, 프로젝트 에셋 없음)
	void SpawnEmber(UWorld* World, const FVector& At, const FVector& Vel, float Size, float Life)
	{
		static TWeakObjectPtr<UStaticMesh> Cube;
		static TWeakObjectPtr<UMaterialInterface> Mat;
		if (!Cube.IsValid()) { Cube = LoadObject<UStaticMesh>(nullptr, CubePath); }
		if (!Mat.IsValid()) { Mat = LoadObject<UMaterialInterface>(nullptr, EmberMatPath); }
		AActor* A = Cube.IsValid() ? SpawnBare(World) : nullptr;
		UStaticMeshComponent* C = A ? NewObject<UStaticMeshComponent>(A) : nullptr;
		if (!C)
		{
			return;
		}
		C->SetStaticMesh(Cube.Get());
		C->SetMobility(EComponentMobility::Movable);
		A->SetRootComponent(C);
		if (Mat.IsValid())
		{
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Mat.Get(), A);
			Mid->SetVectorParameterValue(TEXT("Color"), FLinearColor(4.f, 0.5f, 10.f, 1.f)); // 밝은 보라 (HDR)
			C->SetMaterial(0, Mid);
		}
		C->SetWorldScale3D(FVector(Size / 100.f));
		C->SetWorldLocationAndRotation(At, FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f)));
		C->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetCastShadow(false);
		C->RegisterComponent();
		C->SetEnableGravity(false);
		C->SetLinearDamping(1.2f);
		C->SetSimulatePhysics(true);
		C->SetPhysicsLinearVelocity(Vel);
		C->SetPhysicsAngularVelocityInDegrees(FMath::VRand() * 400.f);
		A->SetLifeSpan(Life);
	}

	// 어느 어깨가 깨졌나. ARMOR_SIDE: 0=보스의 오른쪽(기획서 아이콘에서 왼쪽 위 칸), 1=보스의 왼쪽, 2=양쪽. 번호 s는 0=왼쪽 뼈, 1=오른쪽 뼈
	bool SideOn(int32 s)
	{
		const int32 Mode = FMath::RoundToInt(Tune(TEXT("ARMOR_SIDE"), 0.f));
		return Mode == 2 || (Mode == 0 && s == 1) || (Mode == 1 && s == 0);
	}

	// 깨진 어깨에서 매 프레임: 보라 불빛이 숨쉬듯 깜박이고, 짧은 간격으로 불씨가 떠오른다
	void EmitGlow(UWorld* World, ACharacter* B)
	{
		USkeletalMeshComponent* Mesh = B->GetMesh();
		if (!Mesh)
		{
			return;
		}
		const double Now = World->GetTimeSeconds();
		for (const TWeakObjectPtr<UPointLightComponent>& L : GGlow)
		{
			if (UPointLightComponent* Light = L.Get())
			{
				Light->SetIntensity((3500.f + 1800.f * FMath::Sin(float(Now) * 9.f)) * (GLinger ? 0.4f : 1.f));
			}
		}
		if (Now < GNextEmit)
		{
			return;
		}
		GNextEmit = Now + (GLinger ? 0.22 : 0.06);
		const FVector Body = B->GetActorLocation();
		for (int32 s = 0; s < 2; ++s)
		{
			if (!SideOn(s))
			{
				continue;
			}
			const FVector Side = (s == 0 ? -1.f : 1.f) * B->GetActorRightVector();
			const FVector Bone = !GEmitBone[s].IsNone() ? Mesh->GetBoneLocation(GEmitBone[s]) : Body + Side * 55.f + FVector(0.f, 0.f, 70.f);
			const FVector Out = ((Bone - Body).GetSafeNormal2D() * 0.6f + Side * 0.4f).GetSafeNormal();
			const FVector At = Bone + Out * 22.f + FMath::VRand() * 14.f;
			SpawnEmber(World, At, FVector(0.f, 0.f, FMath::FRandRange(110.f, 260.f)) + Out * FMath::FRandRange(20.f, 90.f) + FMath::VRand() * 50.f,
				FMath::FRandRange(2.5f, 6.f), FMath::FRandRange(0.7f, 1.3f));
		}
	}

	// 코드로만 만든 조각들을 From에서 Out 쪽으로 튀긴다 (엔진 기본 상자만 쓴다, 프로젝트 에셋 없음).
	// 크기는 센티미터. 보라 조각은 색이 밝고 일부는 보라 불빛을 달고 날아간다.
	void SpawnChips(UWorld* World, const FVector& From, const FVector& Out, int32 Count, float PurpleChance,
		float SizeMin, float SizeMax, float SpeedMul, float LifeMin, float LifeMax, const FLinearColor& BodyColor)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, CubePath);
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, ShapeMatPath);
		if (!World || !Cube || Count <= 0)
		{
			return;
		}
		int32 Lights = 0;
		for (int32 i = 0; i < Count; ++i)
		{
			AActor* A = SpawnBare(World);
			UStaticMeshComponent* C = A ? NewObject<UStaticMeshComponent>(A) : nullptr;
			if (!C)
			{
				continue;
			}
			C->SetStaticMesh(Cube);
			C->SetMobility(EComponentMobility::Movable);
			A->SetRootComponent(C);
			const bool bPurple = FMath::FRand() < PurpleChance;
			if (Base)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, A);
				Mid->SetVectorParameterValue(TEXT("Color"), bPurple ? FLinearColor(0.55f, 0.12f, 1.f, 1.f) : BodyColor);
				C->SetMaterial(0, Mid);
			}
			// 길쭉하고 얇은 쇳조각
			const float L = FMath::FRandRange(SizeMin, SizeMax);
			C->SetWorldScale3D(FVector(L, L * FMath::FRandRange(0.35f, 0.8f), FMath::Max(1.2f, L * FMath::FRandRange(0.1f, 0.2f))) / 100.f);
			C->SetWorldLocationAndRotation(From + FMath::VRand() * 14.f, FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f)));
			C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			C->SetCollisionObjectType(ECC_WorldDynamic);
			C->SetCollisionResponseToAllChannels(ECR_Ignore);
			C->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block); // 바닥과만 부딪친다. 플레이어와 카메라는 밀지 않는다
			C->SetCastShadow(false);
			C->RegisterComponent();
			if (bPurple && Lights < 3)
			{
				++Lights;
				UPointLightComponent* Light = NewObject<UPointLightComponent>(A);
				Light->SetupAttachment(C);
				Light->SetLightColor(FLinearColor(0.6f, 0.15f, 1.f));
				Light->SetIntensity(4000.f);
				Light->SetAttenuationRadius(260.f);
				Light->SetCastShadows(false);
				Light->RegisterComponent();
			}
			C->SetSimulatePhysics(true);
			C->SetUseCCD(true);
			C->SetPhysicsLinearVelocity((Out * FMath::FRandRange(350.f, 900.f) + FVector(0.f, 0.f, FMath::FRandRange(350.f, 800.f)) + FMath::VRand() * 120.f) * SpeedMul);
			C->SetPhysicsAngularVelocityInDegrees(FMath::VRand() * FMath::FRandRange(300.f, 1000.f));
			A->SetLifeSpan(FMath::FRandRange(LifeMin, LifeMax));
		}
	}
}

using namespace BossFx;

TStatId UBossFxSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBossFxSubsystem, STATGROUP_Tickables);
}

bool UBossFxSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBossFxSubsystem::Deinitialize()
{
	if (ACharacter* B = Boss.Get())
	{
		OnArmorRestored(B);
	}
	ClearGlow();
	GFly.Reset();
	Super::Deinitialize();
}

ACharacter* UBossFxSubsystem::FindBoss(double Now)
{
	if (Boss.IsValid())
	{
		return Boss.Get();
	}
	if (Now - LastBossSearch < 1.0)
	{
		return nullptr;
	}
	LastBossSearch = Now;
	for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
	{
		if (It->GetClass()->GetName().Contains(BossClassKeyword))
		{
			Boss = *It;
			return *It;
		}
	}
	return nullptr;
}

void UBossFxSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	ACharacter* B = FindBoss(FPlatformTime::Seconds());
	if (B)
	{
		UpdateGroundSlam(B, DeltaTime);
		UpdateArmor(B);
	}
	UpdatePieces();
	UpdateFly(World, DeltaTime, B);
	if (B && GEmitting)
	{
		EmitGlow(World, B);
	}
}

// ---------------- 콘솔 (시험용) ----------------

static FAutoConsoleCommandWithWorld GBossSlamCmd(TEXT("BossFx.Slam"), TEXT("땅 갈리기 연출을 보스 앞에 바로 터뜨린다"),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (UBossFxSubsystem* Sub = World ? World->GetSubsystem<UBossFxSubsystem>() : nullptr)
		{
			Sub->DebugSlam();
		}
	}));
static FAutoConsoleCommandWithWorld GBossBreakCmd(TEXT("BossFx.Break"), TEXT("갑옷 파괴 연출(어깨 숨김, 파편, 보라 FX)을 켜고 끈다. 한 번 치면 켜지고 한 번 더 치면 꺼진다"),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (UBossFxSubsystem* Sub = World ? World->GetSubsystem<UBossFxSubsystem>() : nullptr)
		{
			Sub->DebugBreak();
		}
	}));

static FAutoConsoleCommand GBossClearCmd(TEXT("BossFx.Clear"), TEXT("깨진 어깨에 남은 보라 불빛과 불씨를 끈다"),
	FConsoleCommandDelegate::CreateLambda([]() { BossFx::ClearGlow(); }));

void UBossFxSubsystem::DebugSlam()
{
	ACharacter* B = FindBoss(FPlatformTime::Seconds() + 100.0);
	if (!B)
	{
		UE_LOG(LogTemp, Warning, TEXT("[땅갈림] 보스를 못 찾음"));
		return;
	}
	SpawnGroundSlam(B, B->GetActorLocation() + B->GetActorForwardVector() * 220.f);
}

void UBossFxSubsystem::DebugBreak()
{
	bForceBroken = !bForceBroken;
	UE_LOG(LogTemp, Log, TEXT("[갑옷파편] 시험용 갑옷 파괴 %s"), bForceBroken ? TEXT("켬") : TEXT("끔"));
}

// ---------------- 조각 관리 ----------------

void UBossFxSubsystem::AddPiece(AActor* A, float Rise, float Life, float SinkDepth, const FVector& Start, const FVector& End)
{
	if (!A)
	{
		return;
	}
	FPiece P;
	P.Actor = A;
	P.Born = GetWorld()->GetTimeSeconds();
	P.Rise = Rise;
	P.Life = Life;
	P.SinkDepth = SinkDepth;
	P.Start = Start;
	P.End = End;
	Pieces.Add(P);
}

void UBossFxSubsystem::UpdatePieces()
{
	const double Now = GetWorld()->GetTimeSeconds();
	for (int32 i = Pieces.Num() - 1; i >= 0; --i)
	{
		FPiece& P = Pieces[i];
		AActor* A = P.Actor.Get();
		if (!A)
		{
			Pieces.RemoveAtSwap(i);
			continue;
		}
		const float T = float(Now - P.Born);
		FVector Loc = P.End;
		if (P.Rise > 0.f && T < P.Rise)
		{
			const float U = 1.f - FMath::Pow(1.f - T / P.Rise, 3.f); // 처음에 확 솟고 끝에서 멈춘다
			Loc = FMath::Lerp(P.Start, P.End, U);
		}
		else if (T > P.Life)
		{
			const float S = (T - P.Life) / P.Sink;
			if (S >= 1.f)
			{
				A->Destroy();
				Pieces.RemoveAtSwap(i);
				continue;
			}
			Loc = P.End - FVector(0.f, 0.f, P.SinkDepth * S);
		}
		A->SetActorLocation(Loc);
	}
}

FVector UBossFxSubsystem::SnapToGround(const FVector& P, float ZFallback, const AActor* Ignore) const
{
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BossFxGround), false, Ignore);
	FCollisionObjectQueryParams Objects(ECC_WorldStatic);
	if (GetWorld()->LineTraceSingleByObjectType(Hit, P + FVector(0.f, 0.f, 80.f), P - FVector(0.f, 0.f, 200.f), Objects, Params))
	{
		return FVector(P.X, P.Y, Hit.ImpactPoint.Z);
	}
	return FVector(P.X, P.Y, ZFallback);
}

// ---------------- 땅 갈리기 ----------------

void UBossFxSubsystem::UpdateGroundSlam(ACharacter* B, float DeltaTime)
{
	if (Tune(TEXT("SLAM_ON"), 0.f) <= 0.f || DeltaTime < 0.0001f)
	{
		return;
	}
	UWorld* World = GetWorld();
	const float MinSpeed = Tune(TEXT("SLAM_MIN_SPEED"), 1100.f);
	const float Near = Tune(TEXT("SLAM_NEAR"), 14.f);
	const float Cooldown = Tune(TEXT("SLAM_COOLDOWN"), 1.0f);
	const float Vertical = Tune(TEXT("SLAM_VERTICAL"), 0.7f); // 움직임 중 아래로 향하는 몫. 옆으로 휘두르는 건 걸러낸다

	TArray<UStaticMeshComponent*> Weapons;
	B->GetComponents<UStaticMeshComponent>(Weapons);
	for (UStaticMeshComponent* W : Weapons)
	{
		if (!W || !W->GetStaticMesh() || !W->IsAttachedTo(B->GetMesh()))
		{
			continue;
		}
		// 무기 상자의 여덟 모서리 중 가장 낮은 점 = 도끼날이 바닥에 닿는 점으로 본다
		const FBox Box = W->GetStaticMesh()->GetBounds().GetBox();
		FVector Low(0.f, 0.f, TNumericLimits<float>::Max());
		for (int32 c = 0; c < 8; ++c)
		{
			const FVector Corner((c & 1) ? Box.Max.X : Box.Min.X, (c & 2) ? Box.Max.Y : Box.Min.Y, (c & 4) ? Box.Max.Z : Box.Min.Z);
			const FVector Wp = W->GetComponentTransform().TransformPosition(Corner);
			if (Wp.Z < Low.Z)
			{
				Low = Wp;
			}
		}

		const FVector* Prev = WeaponLowPrev.Find(W);
		const FVector Move = Prev ? (*Prev - Low) / DeltaTime : FVector::ZeroVector;
		const float DownSpeed = Move.Z;
		const bool bStraightDown = DownSpeed >= Vertical * Move.Size();
		WeaponLowPrev.Add(W, Low);

		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BossFxSlam), false, B);
		FCollisionObjectQueryParams Objects(ECC_WorldStatic);
		const bool bGround = World->LineTraceSingleByObjectType(Hit, Low + FVector(0.f, 0.f, 60.f), Low - FVector(0.f, 0.f, 160.f), Objects, Params);
		const bool bNear = bGround && (Low.Z - Hit.ImpactPoint.Z) <= Near;
		bool& bWasNear = WeaponWasNear.FindOrAdd(W);
		const double Now = World->GetTimeSeconds();
		if (bNear && !bWasNear && DownSpeed >= MinSpeed && bStraightDown && Now - LastSlamTime >= Cooldown)
		{
			LastSlamTime = Now;
			UE_LOG(LogTemp, Log, TEXT("[땅갈림] 도끼 %s 바닥 찍음 (내려오는 속도 %.0fcm/s)"), *W->GetName(), DownSpeed);
			SpawnGroundSlam(B, FVector(Low.X, Low.Y, Hit.ImpactPoint.Z));
		}
		bWasNear = bNear;
	}
}

void UBossFxSubsystem::SpawnGroundSlam(ACharacter* B, const FVector& Center)
{
	UWorld* World = GetWorld();
	const double Now = World->GetTimeSeconds();
	const float Life = Tune(TEXT("SLAM_LIFE"), 8.f);

	// 1) 균열 자국: 납작한 검은 조각을 이어 붙여 갈라진 선을 만든다 (조각 하나하나가 바닥 높이를 따라간다)
	const int32 CrackCount = FMath::Clamp(FMath::RoundToInt(Tune(TEXT("SLAM_CRACK_COUNT"), 9.f)), 0, 24);
	const float CrackScale = Tune(TEXT("SLAM_CRACK_SCALE"), 1.f);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, CubePath);
	if (Cube && CrackCount > 0 && CrackScale > 0.f)
	{
		AActor* A = SpawnBare(World);
		UInstancedStaticMeshComponent* Inst = A ? NewObject<UInstancedStaticMeshComponent>(A) : nullptr;
		if (Inst)
		{
			Inst->SetStaticMesh(Cube);
			Inst->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Inst->SetCastShadow(false);
			Inst->SetMobility(EComponentMobility::Movable);
			if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, ShapeMatPath))
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, A);
				Mid->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.012f, 0.01f, 0.014f, 1.f));
				Inst->SetMaterial(0, Mid);
			}
			A->SetRootComponent(Inst);
			Inst->RegisterComponent();

			// 한 줄기의 균열을 조각 단위로 뻗는다
			auto AddSegment = [&](const FVector& From, const FVector& To, float Width)
			{
				const FVector P0 = SnapToGround(From, Center.Z, B) + FVector(0.f, 0.f, 0.7f);
				const FVector P1 = SnapToGround(To, Center.Z, B) + FVector(0.f, 0.f, 0.7f);
				const FVector Along = P1 - P0;
				const float Len = Along.Size();
				if (Len < 1.f)
				{
					return;
				}
				Inst->AddInstance(FTransform(Along.Rotation(), (P0 + P1) * 0.5f, FVector((Len + Width * 0.5f) / 100.f, Width / 100.f, 0.012f)), true);
			};
			for (int32 k = 0; k < CrackCount; ++k)
			{
				float Yaw = 360.f * k / CrackCount + FMath::FRandRange(-14.f, 14.f);
				float Remaining = FMath::FRandRange(130.f, 270.f) * CrackScale;
				float Width = FMath::FRandRange(7.f, 11.f) * CrackScale;
				FVector Pos = Center + FRotator(0.f, Yaw, 0.f).Vector() * (14.f * CrackScale); // 가운데는 비워 둔다
				while (Remaining > 0.f && Width >= 1.5f)
				{
					const float Seg = FMath::Min(Remaining, FMath::FRandRange(28.f, 46.f) * CrackScale);
					Yaw += FMath::FRandRange(-28.f, 28.f);
					const FVector Next = Pos + FRotator(0.f, Yaw, 0.f).Vector() * Seg;
					AddSegment(Pos, Next, Width);
					if (Width > 4.f && FMath::FRand() < 0.28f)
					{
						const float BYaw = Yaw + (FMath::RandBool() ? 1.f : -1.f) * FMath::FRandRange(35.f, 60.f);
						AddSegment(Pos, Pos + FRotator(0.f, BYaw, 0.f).Vector() * FMath::FRandRange(30.f, 60.f) * CrackScale, Width * 0.55f);
					}
					Pos = Next;
					Remaining -= Seg;
					Width *= 0.82f;
				}
			}
			AddPiece(A, 0.f, Life, 6.f, Center, Center);
		}
	}

	// 2) 비스듬히 솟은 바닥 석판
	const int32 SlabCount = FMath::Clamp(FMath::RoundToInt(Tune(TEXT("SLAM_SLAB_COUNT"), 6.f)), 0, 16);
	const float SlabScale = Tune(TEXT("SLAM_SLAB_SCALE"), 1.f);
	UMaterialInterface* SlabMat = LoadObject<UMaterialInterface>(nullptr, ShapeMatPath);
	if (Cube && SlabCount > 0 && SlabScale > 0.f)
	{
		const FBoxSphereBounds Bounds = Cube->GetBounds();
		for (int32 i = 0; i < SlabCount; ++i)
		{
			const float Ang = 360.f * i / SlabCount + FMath::FRandRange(-25.f, 25.f);
			const FVector Base = SnapToGround(Center + FRotator(0.f, Ang, 0.f).Vector() * FMath::FRandRange(70.f, 190.f) * SlabScale, Center.Z, B);
			const float XY = FMath::FRandRange(0.7f, 1.3f) * SlabScale; // 석판 하나가 70~130cm 넓이의 납작한 판
			const float Z = FMath::FRandRange(0.22f, 0.4f) * SlabScale;
			const FVector Scale3(XY, XY * FMath::FRandRange(0.7f, 1.1f), Z);
			const float Thick = Bounds.BoxExtent.Z * Z * 2.f;

			AActor* A = SpawnBare(World);
			if (!A)
			{
				continue;
			}
			USceneComponent* Root = NewObject<USceneComponent>(A);
			A->SetRootComponent(Root);
			Root->RegisterComponent();
			UStaticMeshComponent* Visual = NewObject<UStaticMeshComponent>(A);
			Visual->SetStaticMesh(Cube);
			if (SlabMat)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(SlabMat, A);
				const float G = FMath::FRandRange(0.07f, 0.13f);
				Mid->SetVectorParameterValue(TEXT("Color"), FLinearColor(G, G, G * 1.08f, 1.f));
				Visual->SetMaterial(0, Mid);
			}
			Visual->SetCastShadow(false);
			Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Visual->SetupAttachment(Root);
			Visual->SetRelativeScale3D(Scale3);
			Visual->SetRelativeLocation(-Bounds.Origin * Scale3);
			Visual->RegisterComponent();
			// 안쪽 모서리가 위로 들린 채 바깥으로 기울어진다
			A->SetActorRotation(FRotator(-FMath::FRandRange(15.f, 35.f), Ang + FMath::FRandRange(-15.f, 15.f), FMath::FRandRange(-12.f, 12.f)));
			const FVector End = Base + FVector(0.f, 0.f, Thick * 0.3f);
			const FVector Start = End - FVector(0.f, 0.f, Thick * 2.2f);
			A->SetActorLocation(Start);
			AddPiece(A, 0.14f, Life + FMath::FRandRange(-1.f, 1.f), Thick * 2.f, Start, End);
		}
	}

	// 3) 돌 조각이 사방으로 튄다
	const float DebrisScale = Tune(TEXT("SLAM_DEBRIS_SCALE"), 1.f);
	if (DebrisScale > 0.f)
	{
		SpawnChips(World, Center + FVector(0.f, 0.f, 8.f), FVector(0.f, 0.f, 0.2f), FMath::RoundToInt(14.f * DebrisScale),
			0.f, 6.f, 16.f, 0.7f, 1.2f, 2.2f, FLinearColor(0.1f, 0.1f, 0.11f, 1.f));
	}
	UE_LOG(LogTemp, Log, TEXT("[땅갈림] 균열 %d줄기 + 석판 %d개 (%.1f초 뒤 가라앉음)"), CrackCount, SlabCount, Life);
}

// ---------------- 갑옷 파괴 ----------------

void UBossFxSubsystem::UpdateArmor(ACharacter* B)
{
	bool bBroken = bForceBroken;
	if (const FBoolProperty* Prop = FindFProperty<FBoolProperty>(B->GetClass(), ArmorBrokenVar))
	{
		bBroken |= Prop->GetPropertyValue_InContainer(B);
	}
	if (!bHaveBroken)
	{
		bHaveBroken = true;
		bPrevBroken = bBroken; // 시작할 때 이미 켜져 있으면 터뜨리지 않는다
		return;
	}
	if (bBroken && !bPrevBroken)
	{
		OnArmorBroken(B);
	}
	else if (!bBroken && bPrevBroken)
	{
		OnArmorRestored(B);
	}
	bPrevBroken = bBroken;
}

void UBossFxSubsystem::SpawnShards(const FVector& From, const FVector& Out, int32 Count, float Scale)
{
	if (Count <= 0 || Scale <= 0.f)
	{
		return;
	}
	// 큰 갑옷 조각 (14~38cm): 밝은 쇳빛에 40%는 보라빛
	const float FloorZ = SnapToGround(From, From.Z - 250.f, nullptr).Z;
	SpawnFlyShards(GetWorld(), From, Out, Count, 0.4f, 14.f * Scale, 38.f * Scale, 1.f, 5.f, 8.f, FloorZ, FLinearColor(0.32f, 0.32f, 0.38f, 1.f));
	// 작은 부스러기 (4~9cm): 더 빠르게 튀고 금방 사라진다
	SpawnFlyShards(GetWorld(), From, Out, Count * 2, 0.5f, 4.f * Scale, 9.f * Scale, 1.4f, 2.f, 3.5f, FloorZ, FLinearColor(0.2f, 0.2f, 0.24f, 1.f));
}

void UBossFxSubsystem::OnArmorBroken(ACharacter* B)
{
	if (Tune(TEXT("ARMOR_ON"), 1.f) <= 0.f)
	{
		return;
	}
	USkeletalMeshComponent* Mesh = B->GetMesh();
	if (!Mesh)
	{
		return;
	}
	const FName LBone = FindBone(Mesh, true);
	const FName RBone = FindBone(Mesh, false);
	UE_LOG(LogTemp, Log, TEXT("[갑옷파편] 갑옷 파괴 -> 어깨 뼈 왼쪽=%s 오른쪽=%s (뼈 %d개)"), *LBone.ToString(), *RBone.ToString(), Mesh->GetNumBones());
	if (LBone.IsNone() || RBone.IsNone())
	{
		FString Names;
		for (int32 i = 0; i < Mesh->GetNumBones() && i < 60; ++i)
		{
			Names += Mesh->GetBoneName(i).ToString() + TEXT(" ");
		}
		UE_LOG(LogTemp, Warning, TEXT("[갑옷파편] 어깨 뼈를 못 찾음. 뼈 이름(앞 60개): %s"), *Names);
	}

	const FVector Body = B->GetActorLocation();
	const FVector Right = B->GetActorRightVector();
	TArray<FVector> Shoulders;
	TArray<FName> Bones;
	Shoulders.Add(!LBone.IsNone() ? Mesh->GetBoneLocation(LBone) : Body - Right * 55.f + FVector(0.f, 0.f, 70.f));
	Bones.Add(LBone);
	Shoulders.Add(!RBone.IsNone() ? Mesh->GetBoneLocation(RBone) : Body + Right * 55.f + FVector(0.f, 0.f, 70.f));
	Bones.Add(RBone);

	// 1) 어깨 갑옷 칸을 숨긴다 (재질 칸 이름에 shoulder/pauldron/spaulder가 들어간 칸)
	TArray<FName> SlotNames = Mesh->GetMaterialSlotNames();
	if (!bLoggedSlots)
	{
		bLoggedSlots = true;
		FString All;
		for (int32 i = 0; i < SlotNames.Num(); ++i)
		{
			All += FString::Printf(TEXT("[%d]%s "), i, *SlotNames[i].ToString());
		}
		UE_LOG(LogTemp, Log, TEXT("[갑옷파편] 보스 재질 칸 %d개: %s"), SlotNames.Num(), *All);
	}
	if (Tune(TEXT("ARMOR_HIDE_SHOULDER"), 1.f) > 0.f && HiddenSlots.Num() == 0)
	{
		UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, GlowMatPath);
		SavedMaterials.Reset();
		for (int32 i = 0; i < SlotNames.Num(); ++i)
		{
			SavedMaterials.Add(Mesh->GetMaterial(i));
		}
		for (int32 i = 0; Glow && i < SlotNames.Num(); ++i)
		{
			const FString Lower = SlotNames[i].ToString().ToLower();
			if (Lower.Contains(TEXT("shoulder")) || Lower.Contains(TEXT("pauldron")) || Lower.Contains(TEXT("spaulder")))
			{
				UMaterialInstanceDynamic* Hide = UMaterialInstanceDynamic::Create(Glow, this);
				Hide->SetScalarParameterValue(TEXT("Opacity"), 0.f); // 안 보이게 (대시 잔상 재질의 투명도 0)
				Mesh->SetMaterial(i, Hide);
				HiddenSlots.Add(i);
			}
		}
		UE_LOG(LogTemp, Log, TEXT("[갑옷파편] 어깨 칸 %d개 숨김"), HiddenSlots.Num());
		if (HiddenSlots.Num() == 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("[갑옷파편] 이름에 shoulder/pauldron/spaulder가 든 재질 칸이 없어 숨기지 못함 (위 재질 칸 이름을 보고 키워드를 고친다)"));
		}
	}

	// 2) 어깨마다 갑옷 파편 (전부 코드로 만든 조각, 에셋 없음)
	const int32 Shards = FMath::Clamp(FMath::RoundToInt(Tune(TEXT("ARMOR_SHARDS"), 16.f)), 0, 40);
	const float ShardScale = Tune(TEXT("ARMOR_SHARD_SCALE"), 1.f);
	for (int32 s = 0; s < 2; ++s)
	{
		if (!SideOn(s))
		{
			continue;
		}
		const FVector Out = ((Shoulders[s] - Body).GetSafeNormal2D() + FVector(0.f, 0.f, 0.3f)).GetSafeNormal();
		SpawnShards(Shoulders[s], Out, Shards, ShardScale);
	}
	UE_LOG(LogTemp, Log, TEXT("[갑옷파편] 어깨마다 큰 조각 %d개 + 부스러기 %d개"), Shards, Shards * 2);

	// 쇳조각이 튀는 파티클 (프로젝트에 있는 P_Destruction_Metal), 깨진 어깨 위치에서만
	if (UParticleSystem* MetalFx = LoadObject<UParticleSystem>(nullptr, MetalFxPath))
	{
		for (int32 s = 0; s < 2; ++s)
		{
			if (SideOn(s))
			{
				UGameplayStatics::SpawnEmitterAtLocation(GetWorld(), MetalFx, Shoulders[s], FRotator::ZeroRotator, FVector(1.2f), true);
			}
		}
	}

	// 3) 깨진 어깨에만 보라 불빛 + 떠오르는 불씨 (갑옷이 깨져 있는 동안 EmitGlow가 계속 낸다)
	ClearGlow();
	for (int32 s = 0; s < 2; ++s)
	{
		GEmitBone[s] = Bones[s];
		if (!SideOn(s))
		{
			continue;
		}
		UPointLightComponent* Light = NewObject<UPointLightComponent>(B);
		if (!Bones[s].IsNone())
		{
			Light->SetupAttachment(Mesh, Bones[s]);
		}
		else
		{
			Light->SetupAttachment(B->GetRootComponent());
			Light->SetRelativeLocation(Mesh->GetComponentTransform().InverseTransformPosition(Shoulders[s]));
		}
		Light->SetLightColor(FLinearColor(0.6f, 0.15f, 1.f));
		Light->SetIntensity(3500.f);
		Light->SetAttenuationRadius(240.f);
		Light->SetCastShadows(false);
		Light->RegisterComponent();
		GGlow.Add(Light);
	}
	GNextEmit = 0.0;
	GEmitting = true;
}

void UBossFxSubsystem::OnArmorRestored(ACharacter* B)
{
	USkeletalMeshComponent* Mesh = B ? B->GetMesh() : nullptr;
	if (Mesh)
	{
		for (int32 Slot : HiddenSlots)
		{
			if (SavedMaterials.IsValidIndex(Slot))
			{
				Mesh->SetMaterial(Slot, SavedMaterials[Slot]);
			}
		}
	}
	// 20초가 끝나 갑옷이 다시 생기면 보라 FX도 같이 꺼진다
	ClearGlow();
	HiddenSlots.Reset();
	SavedMaterials.Reset();
	for (const TWeakObjectPtr<UNiagaraComponent>& Fx : PurpleFx)
	{
		if (UNiagaraComponent* C = Fx.Get())
		{
			C->Deactivate();
			C->DestroyComponent();
		}
	}
	PurpleFx.Reset();
}
