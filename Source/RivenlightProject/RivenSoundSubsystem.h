#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RivenSoundSubsystem.generated.h"

class USoundWave;
class UAudioComponent;

// 효과음 + 앰비 + 음악 (T-40). 맵이 열리면 자동으로 생기고, 블루프린트는 건드리지 않는다.
//
// 원칙: 음악과 앰비는 아주 작게 깔기만 하고, 효과음도 평소엔 작게. 극한 회피 성공과 갑옷 파괴 같은 강조 순간만 크게 틀고,
//       그때는 음악이 잠깐 더 내려간다(덕킹).
//
// 소리 파일은 /Game/Audio/SFX, /Game/Audio/AMB, /Game/Audio/MUS 에 있어야 한다. 없으면 조용히 넘어간다(로그에 한 번만 알림).
//
// 표(DT_System) 줄. 없으면 코드 기본값
//   SOUND_MASTER      전체 볼륨 배율 (1)
//   SOUND_SFX         효과음 배율 (1)
//   SOUND_MUSIC       음악 볼륨 (0.10)
//   SOUND_AMB         앰비 볼륨 (0.16)
//   SOUND_DUCK        강조 효과음이 나올 때 음악이 내려가는 배율 (0.35)
//   SOUND_DUCK_SECONDS 강조 효과음 뒤 음악이 낮게 머무는 시간 (1.6, 실제 초)
//   SOUND_PLAYER_HIT  플레이어가 맞는 소리 배율 (1)
// 콘솔: RL.Music (음악 켜기/끄기), RL.Amb (앰비 켜기/끄기)
UCLASS()
class RIVENLIGHTPROJECT_API URivenSoundSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;

	// 효과음 하나. Id는 SFX_ 뒤 이름 (예: DodgeSuccess). 변주가 여럿이면 무작위로 하나. DelaySeconds는 실제 시간 기준
	static void Play(const UObject* WorldContext, FName Id, float VolumeScale = 1.f, float DelaySeconds = 0.f);

	void PlayInternal(FName Id, float VolumeScale, float DelaySeconds);

	void ToggleMusic();
	void ToggleAmbience();

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FSfxDef
	{
		TArray<FName> Assets;     // SFX_ 뒤 파일 이름들 (변주)
		float Volume = 0.3f;
		float PitchJitter = 0.03f;
		bool bEmphasis = false;   // 크게 틀고 음악을 낮춘다
	};
	TMap<FName, FSfxDef> Defs;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<USoundWave>> Waves;
	TSet<FName> Warned;
	USoundWave* GetWave(const TCHAR* Folder, FName Name);

	struct FPending
	{
		double At = 0.0;
		FName Id;
		float Volume = 1.f;
	};
	TArray<FPending> Pending;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> MusicComp;
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AmbComp;
	bool bMusicOn = true;
	bool bAmbOn = true;
	double DuckUntil = 0.0;
	float DuckCur = 1.f;
	double LastTickReal = 0.0;
	void StartBeds();
	void UpdateBeds(double Now);

	// 플레이어가 맞은 순간 감지 (피격 몽타주가 시작되면)
	bool bWasHit = false;
	void UpdatePlayerHit();
};
