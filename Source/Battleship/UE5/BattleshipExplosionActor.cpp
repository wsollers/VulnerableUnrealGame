#include "BattleshipExplosionActor.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
FLinearColor BlendLinearColor(const FLinearColor& ColorA, const FLinearColor& ColorB, float Alpha)
{
	const float ClampedAlpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
	return ColorA + (ColorB - ColorA) * ClampedAlpha;
}
}

ABattleshipExplosionActor::ABattleshipExplosionActor()
{
	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial"));

	if (MatFinder.Succeeded())
	{
		BaseShapeMaterial = MatFinder.Object;
	}

	CoreSphereMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CoreSphereMesh"));
	CoreSphereMesh->SetupAttachment(SceneRoot);
	CoreSphereMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CoreSphereMesh->SetCastShadow(false);
	if (SphereFinder.Succeeded())
	{
		CoreSphereMesh->SetStaticMesh(SphereFinder.Object);
	}

	ShockwaveRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ShockwaveRingMesh"));
	ShockwaveRingMesh->SetupAttachment(SceneRoot);
	ShockwaveRingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ShockwaveRingMesh->SetCastShadow(false);
	ShockwaveRingMesh->SetRelativeScale3D(FVector(0.35f, 0.35f, 0.025f));
	if (CylinderFinder.Succeeded())
	{
		ShockwaveRingMesh->SetStaticMesh(CylinderFinder.Object);
	}

	DebrisMeshes.Reserve(NUM_DEBRIS_PIECES);
	for (int32 Idx = 0; Idx < NUM_DEBRIS_PIECES; ++Idx)
	{
		UStaticMeshComponent* DebrisComp = CreateDefaultSubobject<UStaticMeshComponent>(
			*FString::Printf(TEXT("DebrisCube_%d"), Idx));
		DebrisComp->SetupAttachment(SceneRoot);
		DebrisComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		DebrisComp->SetCastShadow(false);
		DebrisComp->SetRelativeScale3D(FVector(0.10f, 0.10f, 0.10f));
		if (CubeFinder.Succeeded())
		{
			DebrisComp->SetStaticMesh(CubeFinder.Object);
		}
		DebrisMeshes.Add(DebrisComp);
	}

	FlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("FlashLight"));
	FlashLight->SetupAttachment(SceneRoot);
	FlashLight->SetRelativeLocation(FVector(0.0f, 0.0f, 45.0f));
	FlashLight->SetIntensity(8000.0f);
	FlashLight->SetAttenuationRadius(650.0f);
	FlashLight->SetCastShadows(false);
}

void ABattleshipExplosionActor::BeginPlay()
{
	Super::BeginPlay();

	SetLifeSpan(TotalLifetimeSeconds);
	if (!bVisualStateInitialized)
	{
		SetupVisualState();
	}
}

void ABattleshipExplosionActor::InitializeEffect(bool bWaterSplash, float IntensityScale)
{
	bIsWaterSplash = bWaterSplash;
	EffectScale = FMath::Max(IntensityScale, 0.25f);
	ElapsedSeconds = 0.0f;
	SetLifeSpan(TotalLifetimeSeconds);
	SetupVisualState();
}

void ABattleshipExplosionActor::SetupVisualState()
{
	bVisualStateInitialized = true;

	auto MakeDynamicMat = [this](UStaticMeshComponent* TargetMesh) -> UMaterialInstanceDynamic*
	{
		if (!TargetMesh)
		{
			return nullptr;
		}
		if (BaseShapeMaterial)
		{
			UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(BaseShapeMaterial, this);
			TargetMesh->SetMaterial(0, MID);
			return MID;
		}
		return TargetMesh->CreateAndSetMaterialInstanceDynamic(0);
	};

	CoreMaterial = MakeDynamicMat(CoreSphereMesh);
	ShockwaveMaterial = MakeDynamicMat(ShockwaveRingMesh);

	DebrisMaterials.Empty(NUM_DEBRIS_PIECES);
	DebrisPositions.SetNum(NUM_DEBRIS_PIECES);
	DebrisVelocities.SetNum(NUM_DEBRIS_PIECES);
	DebrisAngularSpeeds.SetNum(NUM_DEBRIS_PIECES);

	const FLinearColor InitialCoreColor = bIsWaterSplash
		? FLinearColor(0.94f, 0.98f, 1.0f, 1.0f)
		: FLinearColor(1.0f, 0.95f, 0.25f, 1.0f);

	const FLinearColor InitialRingColor = bIsWaterSplash
		? FLinearColor(0.75f, 0.92f, 1.0f, 1.0f)
		: FLinearColor(1.0f, 0.55f, 0.12f, 1.0f);

	const FLinearColor DebrisColor = bIsWaterSplash
		? FLinearColor(0.80f, 0.95f, 1.0f, 1.0f)
		: FLinearColor(0.22f, 0.18f, 0.15f, 1.0f);

	if (CoreMaterial)
	{
		CoreMaterial->SetVectorParameterValue(TEXT("Color"), InitialCoreColor);
		CoreMaterial->SetVectorParameterValue(TEXT("BaseColor"), InitialCoreColor);
	}

	if (ShockwaveMaterial)
	{
		ShockwaveMaterial->SetVectorParameterValue(TEXT("Color"), InitialRingColor);
		ShockwaveMaterial->SetVectorParameterValue(TEXT("BaseColor"), InitialRingColor);
	}

	for (int32 Idx = 0; Idx < NUM_DEBRIS_PIECES; ++Idx)
	{
		UStaticMeshComponent* DebrisComp = DebrisMeshes[Idx];
		UMaterialInstanceDynamic* DebrisMID = MakeDynamicMat(DebrisComp);
		if (DebrisMID)
		{
			DebrisMID->SetVectorParameterValue(TEXT("Color"), DebrisColor);
			DebrisMID->SetVectorParameterValue(TEXT("BaseColor"), DebrisColor);
		}
		DebrisMaterials.Add(DebrisMID);

		const float AngleRad = (2.0f * PI * static_cast<float>(Idx) / static_cast<float>(NUM_DEBRIS_PIECES))
			+ FMath::FRandRange(-0.22f, 0.22f);
		const float RadialSpeed = (bIsWaterSplash
			? FMath::FRandRange(120.0f, 220.0f)
			: FMath::FRandRange(190.0f, 340.0f)) * EffectScale;
		const float UpwardSpeed = (bIsWaterSplash
			? FMath::FRandRange(260.0f, 410.0f)
			: FMath::FRandRange(240.0f, 430.0f)) * EffectScale;

		DebrisPositions[Idx] = FVector(0.0f, 0.0f, 10.0f);
		DebrisVelocities[Idx] = FVector(
			FMath::Cos(AngleRad) * RadialSpeed,
			FMath::Sin(AngleRad) * RadialSpeed,
			UpwardSpeed);
		DebrisAngularSpeeds[Idx] = FRotator(
			FMath::FRandRange(-320.0f, 320.0f),
			FMath::FRandRange(-320.0f, 320.0f),
			FMath::FRandRange(-320.0f, 320.0f));

		if (DebrisComp)
		{
			const float PieceScale = (bIsWaterSplash ? 0.09f : 0.12f) * EffectScale;
			DebrisComp->SetRelativeLocation(DebrisPositions[Idx]);
			DebrisComp->SetRelativeScale3D(FVector(PieceScale));
		}
	}

	if (FlashLight)
	{
		InitialLightIntensity = (bIsWaterSplash ? 2600.0f : 9000.0f) * EffectScale;
		const FLinearColor LightColor = bIsWaterSplash
			? FLinearColor(0.55f, 0.85f, 1.0f, 1.0f)
			: FLinearColor(1.0f, 0.62f, 0.18f, 1.0f);
		FlashLight->SetLightColor(LightColor);
		FlashLight->SetIntensity(InitialLightIntensity);
		FlashLight->SetVisibility(true);
	}
}

void ABattleshipExplosionActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	ElapsedSeconds += DeltaTime;
	const float SafeLifetime = FMath::Max(TotalLifetimeSeconds, 0.1f);
	if (ElapsedSeconds >= SafeLifetime)
	{
		Destroy();
		return;
	}

	const float LifeAlpha = FMath::Clamp(ElapsedSeconds / SafeLifetime, 0.0f, 1.0f);

	if (CoreSphereMesh)
	{
		const float ExpandAlpha = FMath::InterpEaseOut(0.0f, 1.0f, FMath::Clamp(LifeAlpha * 1.5f, 0.0f, 1.0f), 2.4f);
		const float FadeShrink = (LifeAlpha > 0.72f)
			? FMath::Lerp(1.0f, 0.15f, (LifeAlpha - 0.72f) / 0.28f)
			: 1.0f;

		if (bIsWaterSplash)
		{
			const float RadiusScale = FMath::Lerp(0.18f, 0.95f, ExpandAlpha) * FadeShrink * EffectScale;
			const float HeightScale = FMath::Lerp(0.25f, 1.55f, ExpandAlpha) * FadeShrink * EffectScale;
			CoreSphereMesh->SetRelativeScale3D(FVector(RadiusScale, RadiusScale, HeightScale));
			CoreSphereMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 28.0f * ExpandAlpha));
		}
		else
		{
			const float SphereScale = FMath::Lerp(0.24f, 1.75f, ExpandAlpha) * FadeShrink * EffectScale;
			CoreSphereMesh->SetRelativeScale3D(FVector(SphereScale));
			CoreSphereMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 35.0f * LifeAlpha));
		}
	}

	if (CoreMaterial)
	{
		FLinearColor CurrentCoreColor;
		if (bIsWaterSplash)
		{
			const FLinearColor WhiteFoam(0.95f, 0.98f, 1.0f, 1.0f);
			const FLinearColor AquaSpray(0.30f, 0.68f, 0.92f, 1.0f);
			const FLinearColor DeepMist(0.10f, 0.25f, 0.44f, 1.0f);
			CurrentCoreColor = (LifeAlpha < 0.40f)
				? BlendLinearColor(WhiteFoam, AquaSpray, LifeAlpha / 0.40f)
				: BlendLinearColor(AquaSpray, DeepMist, (LifeAlpha - 0.40f) / 0.60f);
		}
		else
		{
			const FLinearColor BrightYellow(1.0f, 0.95f, 0.22f, 1.0f);
			const FLinearColor FieryOrange(1.0f, 0.36f, 0.04f, 1.0f);
			const FLinearColor DarkSmoke(0.11f, 0.11f, 0.12f, 1.0f);
			CurrentCoreColor = (LifeAlpha < 0.35f)
				? BlendLinearColor(BrightYellow, FieryOrange, LifeAlpha / 0.35f)
				: BlendLinearColor(FieryOrange, DarkSmoke, (LifeAlpha - 0.35f) / 0.65f);
		}

		CoreMaterial->SetVectorParameterValue(TEXT("Color"), CurrentCoreColor);
		CoreMaterial->SetVectorParameterValue(TEXT("BaseColor"), CurrentCoreColor);
	}

	if (ShockwaveRingMesh)
	{
		const float RingAlpha = FMath::InterpEaseOut(0.0f, 1.0f, LifeAlpha, 2.0f);
		const float MaxRingScale = (bIsWaterSplash ? 2.35f : 3.10f) * EffectScale;
		const float RingXY = FMath::Lerp(0.25f, MaxRingScale, RingAlpha);
		const float RingZ = FMath::Lerp(0.035f, 0.004f, LifeAlpha);
		ShockwaveRingMesh->SetRelativeScale3D(FVector(RingXY, RingXY, RingZ));
		ShockwaveRingMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 3.0f));
	}

	if (ShockwaveMaterial)
	{
		const FLinearColor RingStart = bIsWaterSplash
			? FLinearColor(0.82f, 0.95f, 1.0f, 1.0f)
			: FLinearColor(1.0f, 0.52f, 0.10f, 1.0f);
		const FLinearColor RingEnd = bIsWaterSplash
			? FLinearColor(0.06f, 0.20f, 0.38f, 1.0f)
			: FLinearColor(0.14f, 0.14f, 0.15f, 1.0f);
		const FLinearColor RingColor = BlendLinearColor(RingStart, RingEnd, LifeAlpha);
		ShockwaveMaterial->SetVectorParameterValue(TEXT("Color"), RingColor);
		ShockwaveMaterial->SetVectorParameterValue(TEXT("BaseColor"), RingColor);
	}

	for (int32 Idx = 0; Idx < DebrisMeshes.Num(); ++Idx)
	{
		UStaticMeshComponent* DebrisComp = DebrisMeshes[Idx];
		if (!DebrisComp)
		{
			continue;
		}

		DebrisVelocities[Idx].Z -= BallisticGravity * DeltaTime;
		DebrisPositions[Idx] += DebrisVelocities[Idx] * DeltaTime;
		DebrisComp->SetRelativeLocation(DebrisPositions[Idx]);
		DebrisComp->AddLocalRotation(DebrisAngularSpeeds[Idx] * DeltaTime);

		if (DebrisPositions[Idx].Z < -25.0f)
		{
			DebrisComp->SetVisibility(false);
		}
	}

	if (FlashLight)
	{
		const float SafeLightDur = FMath::Max(LightFlashDurationSeconds, 0.05f);
		if (ElapsedSeconds < SafeLightDur)
		{
			const float LightAlpha = FMath::Clamp(ElapsedSeconds / SafeLightDur, 0.0f, 1.0f);
			const float DecayFactor = FMath::Square(1.0f - LightAlpha);
			FlashLight->SetIntensity(InitialLightIntensity * DecayFactor);
		}
		else
		{
			FlashLight->SetIntensity(0.0f);
			FlashLight->SetVisibility(false);
		}
	}
}
