#include "RivenSoundSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "PerfectDodgeSubsystem.h"
#include "Sound/SoundWave.h"
#include "TableValueLibrary.h"

namespace RivenSound
{
	float Tune(const TCHAR* Key, float Default)
	{
		return UTableValueLibrary::GetTuning(FName(Key), Default);
	}

	// 음악과 앰비 파일 (SFX_ 가 아닌 것)
	const TCHAR* MusicFile = TEXT("MUS_Throne");
	const TCHAR* AmbFile = TEXT("AMB_Room");
}

using namespace RivenSound;

// 암막난격처럼 음악을 잠깐 빼야 할 때 쓰는 스위치 (헤더를 바꾸지 않으려고 파일 안에 둔다)
namespace RivenMusic
{
	static bool bHold = false;
	static float Gate = 1.f;
	static float Boost = 1.f;   // 암막난격에서 음악이 돌아올 때 키우는 배율
	static bool bWasHold = false;
	void SetHold(bool bNewHold) { bHold = bNewHold; }
	void SetBoost(float NewBoost) { Boost = NewBoost; }
}

void URivenSoundSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	RivenMusic::bHold = false; // 이전 플레이에서 빠진 채로 남지 않게
	RivenMusic::Gate = 1.f;
	RivenMusic::Boost = 1.f;
	RivenMusic::bWasHold = false;

	// 볼륨은 "평소엔 작게, 강조할 때만 크게". 파일은 전부 피크 -3dBFS로 맞춰 들어 있으므로 여기 숫자가 그대로 크기 차이가 된다.
	auto Def = [this](const TCHAR* Id, std::initializer_list<const TCHAR*> Files, float Vol, bool bEmphasis = false, float Jitter = 0.03f)
	{
		FSfxDef D;
		for (const TCHAR* F : Files)
		{
			D.Assets.Add(FName(F));
		}
		D.Volume = Vol;
		D.bEmphasis = bEmphasis;
		D.PitchJitter = Jitter;
		Defs.Add(FName(Id), D);
	};

	// 강조: 극한 회피 성공, 갑옷 파괴
	Def(TEXT("DodgeSuccess"), {TEXT("DodgeSuccess")}, 0.80f, true, 0.f);
	Def(TEXT("ArmorBreakMetal"), {TEXT("ArmorBreakMetal")}, 0.75f, true, 0.02f);
	Def(TEXT("ArmorBreakImpact"), {TEXT("ArmorBreakImpact")}, 0.80f, true, 0.f);
	// 극한 회피 주변
	Def(TEXT("SlowIn"), {TEXT("SlowIn")}, 0.45f, false, 0.f);
	Def(TEXT("SlowOut"), {TEXT("SlowOut")}, 0.30f, false, 0.f);
	Def(TEXT("ShadowStep"), {TEXT("ShadowStep")}, 0.45f);
	Def(TEXT("CrossWarn"), {TEXT("CrossWarn")}, 0.40f, false, 0.f);
	Def(TEXT("ArmorFlash"), {TEXT("ArmorFlash")}, 0.30f);
	// 보스
	Def(TEXT("AxeSwing"), {TEXT("AxeSwing")}, 0.35f, false, 0.05f);
	Def(TEXT("AxeSlam"), {TEXT("AxeSlam")}, 0.50f);
	Def(TEXT("BossCharge"), {TEXT("BossChargeA"), TEXT("BossChargeB")}, 0.40f);
	// 암막난격: 번쩍일 때 천둥(귀 아프지 않게 작게), 어둠 속 으르렁, 내려찍을 때 돌 파편
	Def(TEXT("Thunder"), {TEXT("ThunderA"), TEXT("ThunderB")}, 0.22f, false, 0.06f);
	Def(TEXT("BossGrowl"), {TEXT("BossGrowl")}, 0.55f, false, 0.f);
	Def(TEXT("RockDebris"), {TEXT("RockDebrisA"), TEXT("RockDebrisB"), TEXT("RockDebrisC"), TEXT("RockDebrisD")}, 0.40f, false, 0.05f);
	// 플레이어가 보스를 칠 때 (평소엔 작게)
	Def(TEXT("HitArmor"), {TEXT("HitArmor")}, 0.35f, false, 0.06f);
	Def(TEXT("HitExposed"), {TEXT("HitExposed")}, 0.40f, false, 0.06f);
	// 플레이어가 맞을 때
	Def(TEXT("PlayerHitLight"), {TEXT("PlayerHitLight")}, 0.40f);
	Def(TEXT("PlayerHitHeavy"), {TEXT("PlayerHitHeavy")}, 0.55f);
	Def(TEXT("PlayerGrunt"), {TEXT("PlayerGrunt")}, 0.30f, false, 0.05f);
	// 플레이어 동작 (아주 작게)
	Def(TEXT("LightSwing1"), {TEXT("LightSwingA")}, 0.22f, false, 0.05f);
	Def(TEXT("LightSwing2"), {TEXT("LightSwingB")}, 0.22f, false, 0.05f);
	Def(TEXT("LightSwing3"), {TEXT("LightSwingC")}, 0.22f, false, 0.05f);
	Def(TEXT("HeavySwing"), {TEXT("HeavySwingA"), TEXT("HeavySwingB")}, 0.30f, false, 0.04f);
	Def(TEXT("PlayerDash"), {TEXT("PlayerDash")}, 0.20f, false, 0.05f);
}

bool URivenSoundSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URivenSoundSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(URivenSoundSubsystem, STATGROUP_Tickables);
}

USoundWave* URivenSoundSubsystem::GetWave(const TCHAR* Folder, FName Name)
{
	if (TObjectPtr<USoundWave>* Found = Waves.Find(Name))
	{
		return Found->Get();
	}
	const FString Path = FString::Printf(TEXT("/Game/Audio/%s/%s.%s"), Folder, *Name.ToString(), *Name.ToString());
	USoundWave* Wave = LoadObject<USoundWave>(nullptr, *Path, nullptr, LOAD_NoWarn);
	if (!Wave && !Warned.Contains(Name))
	{
		Warned.Add(Name);
		UE_LOG(LogTemp, Warning, TEXT("[소리] %s 없음 -> 이 소리는 건너뜀 (Content/Audio/%s 에 임포트했는지 확인)"), *Path, Folder);
	}
	Waves.Add(Name, Wave);
	return Wave;
}

void URivenSoundSubsystem::Play(const UObject* WorldContext, FName Id, float VolumeScale, float DelaySeconds)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (URivenSoundSubsystem* Sub = World ? World->GetSubsystem<URivenSoundSubsystem>() : nullptr)
	{
		Sub->PlayInternal(Id, VolumeScale, DelaySeconds);
	}
}

void URivenSoundSubsystem::PlayInternal(FName Id, float VolumeScale, float DelaySeconds)
{
	const double Now = FPlatformTime::Seconds();
	if (DelaySeconds > 0.f)
	{
		FPending P;
		P.At = Now + DelaySeconds;
		P.Id = Id;
		P.Volume = VolumeScale;
		Pending.Add(P);
		return;
	}

	const FSfxDef* D = Defs.Find(Id);
	if (!D || D->Assets.Num() == 0)
	{
		return;
	}
	const FName Asset = FName(*(FString(TEXT("SFX_")) + D->Assets[FMath::RandRange(0, D->Assets.Num() - 1)].ToString()));
	USoundWave* Wave = GetWave(TEXT("SFX"), Asset);
	if (!Wave)
	{
		return;
	}
	const float Vol = D->Volume * VolumeScale * Tune(TEXT("SOUND_MASTER"), 1.f) * Tune(TEXT("SOUND_SFX"), 1.f);
	const float Pitch = 1.f + FMath::FRandRange(-D->PitchJitter, D->PitchJitter);
	UGameplayStatics::PlaySound2D(this, Wave, Vol, Pitch);

	if (D->bEmphasis)
	{
		DuckUntil = Now + Tune(TEXT("SOUND_DUCK_SECONDS"), 1.6f);
	}
}

// ---------------- 앰비와 음악 ----------------

void URivenSoundSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	StartBeds();
}

void URivenSoundSubsystem::StartBeds()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (USoundWave* Amb = GetWave(TEXT("AMB"), AmbFile))
	{
		Amb->bLooping = true;
		AmbComp = UGameplayStatics::CreateSound2D(World, Amb, 1.f, 1.f, 0.f, nullptr, false, false);
		if (AmbComp)
		{
			AmbComp->SetVolumeMultiplier(Tune(TEXT("SOUND_MASTER"), 1.f) * Tune(TEXT("SOUND_AMB"), 0.16f));
			AmbComp->FadeIn(2.f, 1.f);
		}
	}
	if (USoundWave* Mus = GetWave(TEXT("MUS"), MusicFile))
	{
		Mus->bLooping = false;
		MusicComp = UGameplayStatics::CreateSound2D(World, Mus, 1.f, 1.f, 0.f, nullptr, false, false);
		if (MusicComp)
		{
			MusicComp->SetVolumeMultiplier(Tune(TEXT("SOUND_MASTER"), 1.f) * Tune(TEXT("SOUND_MUSIC"), 0.10f));
			MusicComp->FadeIn(3.f, 1.f);
		}
	}
}

void URivenSoundSubsystem::UpdateBeds(double Now)
{
	// 강조 효과음 뒤에는 음악이 잠깐 내려갔다가 천천히 돌아온다 (내려갈 땐 빠르게, 올라올 땐 느리게)
	const float DuckTarget = Now < DuckUntil ? FMath::Clamp(Tune(TEXT("SOUND_DUCK"), 0.35f), 0.f, 1.f) : 1.f;
	const float Dt = float(FMath::Clamp(Now - LastTickReal, 0.0, 0.2));
	const float Rate = DuckTarget < DuckCur ? 6.f : 0.8f;
	DuckCur = FMath::FInterpConstantTo(DuckCur, DuckTarget, Dt, Rate);

	const float Master = Tune(TEXT("SOUND_MASTER"), 1.f);
	// 뺄 때는 0.4초, 다시 넣을 때는 바로. 키웠던 음악은 천천히 제 크기로 돌아온다
	const float GateTarget = RivenMusic::bHold ? 0.f : RivenMusic::Boost;
	const float GateRate = RivenMusic::bHold ? 2.5f : (GateTarget > RivenMusic::Gate ? 12.f : 1.f);
	RivenMusic::Gate = FMath::FInterpConstantTo(RivenMusic::Gate, GateTarget, Dt, GateRate);
	if (RivenMusic::bWasHold && !RivenMusic::bHold && MusicComp && !MusicComp->IsPlaying()) // 그 사이 곡이 끝났으면 다시 튼다
	{
		MusicComp->Play();
	}
	RivenMusic::bWasHold = RivenMusic::bHold;
	if (MusicComp)
	{
		MusicComp->SetVolumeMultiplier(bMusicOn ? Master * Tune(TEXT("SOUND_MUSIC"), 0.10f) * DuckCur * FMath::Max(RivenMusic::Gate, 0.002f) : 0.f);
	}
	if (AmbComp)
	{
		AmbComp->SetVolumeMultiplier(bAmbOn ? Master * Tune(TEXT("SOUND_AMB"), 0.16f) : 0.f);
	}
}

void URivenSoundSubsystem::ToggleMusic()
{
	bMusicOn = !bMusicOn;
}

void URivenSoundSubsystem::ToggleAmbience()
{
	bAmbOn = !bAmbOn;
}

static FAutoConsoleCommandWithWorld GRLMusicCmd(TEXT("RL.Music"), TEXT("음악 켜기/끄기"),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (URivenSoundSubsystem* Sub = World ? World->GetSubsystem<URivenSoundSubsystem>() : nullptr)
		{
			Sub->ToggleMusic();
		}
	}));
static FAutoConsoleCommandWithWorld GRLAmbCmd(TEXT("RL.Amb"), TEXT("앰비 켜기/끄기"),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (URivenSoundSubsystem* Sub = World ? World->GetSubsystem<URivenSoundSubsystem>() : nullptr)
		{
			Sub->ToggleAmbience();
		}
	}));

// ---------------- 플레이어가 맞는 소리 ----------------

void URivenSoundSubsystem::UpdatePlayerHit()
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	const ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	const USkeletalMeshComponent* Mesh = Player ? Player->GetMesh() : nullptr;
	const UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	const UAnimMontage* M = Anim ? Anim->GetCurrentActiveMontage() : nullptr;

	// 피격 몽타주(MM_Player_Hit)가 막 시작됐을 때 한 번
	const bool bHitNow = M && M->GetName().Contains(TEXT("Player_Hit"));
	if (bHitNow && !bWasHit)
	{
		// 보스가 돌진 공격 중이면 강하게, 아니면 약하게
		bool bHeavy = false;
		for (TActorIterator<ACharacter> It(World); It; ++It)
		{
			if (It->GetClass()->GetName().Contains(TEXT("TalisRibbon")))
			{
				const UAnimInstance* BA = It->GetMesh() ? It->GetMesh()->GetAnimInstance() : nullptr;
				const UAnimMontage* BM = BA ? BA->GetCurrentActiveMontage() : nullptr;
				bHeavy = BM && BM->GetName().Contains(TEXT("Dash"));
				// 맞은 기록: 무적 중에 맞으면 여기에 "무적 중"으로 남는다
				const UPerfectDodgeSubsystem* Dodge = World->GetSubsystem<UPerfectDodgeSubsystem>();
				UE_LOG(LogTemp, Log, TEXT("[피격] 보스 %s %.2f초  극한회피 %s"),
					BM ? *BM->GetName() : TEXT("(공격 없음)"), BM ? BA->Montage_GetPosition(BM) : 0.f,
					Dodge && Dodge->IsPerfectDodgeActive() ? TEXT("무적 중") : TEXT("무적 아님"));
				break;
			}
		}
		const float Scale = Tune(TEXT("SOUND_PLAYER_HIT"), 1.f);
		PlayInternal(bHeavy ? TEXT("PlayerHitHeavy") : TEXT("PlayerHitLight"), Scale, 0.f);
		if (FMath::FRand() < 0.7f)
		{
			PlayInternal(TEXT("PlayerGrunt"), Scale, 0.06f);
		}
	}
	bWasHit = bHitNow;
}

void URivenSoundSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const double Now = FPlatformTime::Seconds();   // 느려진 동안에도 실제 시간 기준

	for (int32 i = Pending.Num() - 1; i >= 0; --i)
	{
		if (Now >= Pending[i].At)
		{
			const FPending P = Pending[i];
			Pending.RemoveAt(i);
			PlayInternal(P.Id, P.Volume, 0.f);
		}
	}
	UpdateBeds(Now);
	UpdatePlayerHit();
	LastTickReal = Now;
}

void URivenSoundSubsystem::Deinitialize()
{
	if (MusicComp)
	{
		MusicComp->Stop();
	}
	if (AmbComp)
	{
		AmbComp->Stop();
	}
	Super::Deinitialize();
}
