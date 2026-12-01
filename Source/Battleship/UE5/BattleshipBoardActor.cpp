#include "BattleshipBoardActor.h"
#include "BattleshipExplosionActor.h"
#include "BattleshipShipActor.h"
#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundGroups.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

namespace
{
const TCHAR* GetSoundCueAssetStem(Battleship::ESoundCue InCue)
{
	switch (InCue)
	{
	case Battleship::ESoundCue::CannonFire:     return TEXT("CannonFire");
	case Battleship::ESoundCue::WaterSplash:    return TEXT("WaterSplash");
	case Battleship::ESoundCue::ExplosionHit:   return TEXT("ExplosionHit");
	case Battleship::ESoundCue::ShipSinking:    return TEXT("ShipSinking");
	case Battleship::ESoundCue::SonarPing:      return TEXT("SonarPing");
	case Battleship::ESoundCue::VictoryFanfare: return TEXT("VictoryFanfare");
	case Battleship::ESoundCue::DefeatHorn:     return TEXT("DefeatHorn");
	case Battleship::ESoundCue::OceanAmbient:
	default:                                    return TEXT("OceanAmbient");
	}
}

const TCHAR* GetSoundCueDiskStem(Battleship::ESoundCue InCue)
{
	switch (InCue)
	{
	case Battleship::ESoundCue::CannonFire:     return TEXT("cannon_fire");
	case Battleship::ESoundCue::WaterSplash:    return TEXT("water_splash");
	case Battleship::ESoundCue::ExplosionHit:   return TEXT("explosion_hit");
	case Battleship::ESoundCue::ShipSinking:    return TEXT("ship_sinking");
	case Battleship::ESoundCue::SonarPing:      return TEXT("sonar_ping");
	case Battleship::ESoundCue::VictoryFanfare: return TEXT("victory_fanfare");
	case Battleship::ESoundCue::DefeatHorn:     return TEXT("defeat_horn");
	case Battleship::ESoundCue::OceanAmbient:
	default:                                    return TEXT("ocean_ambient");
	}
}

bool IsGlobalBroadcastCue(Battleship::ESoundCue InCue)
{
	return InCue == Battleship::ESoundCue::SonarPing
		|| InCue == Battleship::ESoundCue::VictoryFanfare
		|| InCue == Battleship::ESoundCue::DefeatHorn;
}
}

ABattleshipBoardActor::ABattleshipBoardActor()
{
	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneFinder(TEXT("/Engine/BasicShapes/Plane"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial"));

	if (PlaneFinder.Succeeded())
	{
		PlaneShapeMesh = PlaneFinder.Object;
	}
	if (CubeFinder.Succeeded())
	{
		CubeShapeMesh = CubeFinder.Object;
	}
	if (CylinderFinder.Succeeded())
	{
		CylinderShapeMesh = CylinderFinder.Object;
	}
	if (MatFinder.Succeeded())
	{
		BaseShapeMaterial = MatFinder.Object;
	}

	OceanPlaneMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("OceanPlaneMesh"));
	OceanPlaneMesh->SetupAttachment(SceneRoot);
	OceanPlaneMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	OceanPlaneMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
	OceanPlaneMesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	OceanPlaneMesh->SetCastShadow(false);
	if (PlaneShapeMesh)
	{
		OceanPlaneMesh->SetStaticMesh(PlaneShapeMesh);
	}

	HoverCellMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HoverCellMesh"));
	HoverCellMesh->SetupAttachment(SceneRoot);
	HoverCellMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HoverCellMesh->SetCastShadow(false);
	HoverCellMesh->SetVisibility(false);
	if (PlaneShapeMesh)
	{
		HoverCellMesh->SetStaticMesh(PlaneShapeMesh);
	}

	AmbientAudioComponent = CreateDefaultSubobject<UAudioComponent>(TEXT("AmbientAudioComponent"));
	AmbientAudioComponent->SetupAttachment(SceneRoot);
	AmbientAudioComponent->bAutoActivate = false;
	AmbientAudioComponent->SetVolumeMultiplier(0.32f);
}

void ABattleshipBoardActor::BeginPlay()
{
	Super::BeginPlay();

	if (GridTileMeshes.Num() == 0)
	{
		InitializeBoard(GridWidth, GridHeight, OwningPlayerSlot, bIsOwnFleetBoard, bIsSharedArena);
	}

	if (bIsOwnFleetBoard || bIsSharedArena)
	{
		StartOceanAmbientAudio();
	}
}

void ABattleshipBoardActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopOceanAmbientAudio();
	ClearDynamicVisuals();
	LastHighlightedShip = nullptr;
	Super::EndPlay(EndPlayReason);
}

void ABattleshipBoardActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (OceanPlaneMesh)
	{
		OceanWaveTime += DeltaTime;
		const float BobOffsetZ = FMath::Sin(OceanWaveTime * 1.65f) * 3.2f
			+ FMath::Cos(OceanWaveTime * 0.95f) * 1.4f;
		const float SwellTilt = FMath::Sin(OceanWaveTime * 0.72f) * 0.38f;
		OceanPlaneMesh->SetRelativeLocationAndRotation(
			FVector(0.0f, 0.0f, -2.0f + BobOffsetZ),
			FRotator(SwellTilt, 0.0f, -SwellTilt * 0.65f));

		if (OceanMaterial)
		{
			const float CrestFactor = 0.5f + 0.5f * FMath::Sin(OceanWaveTime * 1.35f);
			const FLinearColor DeepTint = bIsOwnFleetBoard
				? FLinearColor(0.03f, 0.16f, 0.34f, 1.0f)
				: FLinearColor(0.02f, 0.12f, 0.27f, 1.0f);
			const FLinearColor ShimmerTint = DeepTint + FLinearColor(0.01f, 0.03f, 0.05f, 0.0f) * CrestFactor;
			OceanMaterial->SetVectorParameterValue(TEXT("Color"), ShimmerTint);
			OceanMaterial->SetVectorParameterValue(TEXT("BaseColor"), ShimmerTint);
		}
	}

	PruneExpiredExplosions();
}

void ABattleshipBoardActor::PruneExpiredExplosions()
{
	for (int32 Index = ActiveExplosions.Num() - 1; Index >= 0; --Index)
	{
		if (!ActiveExplosions[Index].IsValid())
		{
			ActiveExplosions.RemoveAtSwap(Index);
		}
	}
}

int32 ABattleshipBoardActor::GetActiveExplosionCount() const
{
	int32 ValidCount = 0;
	for (const TWeakObjectPtr<ABattleshipExplosionActor>& WeakFx : ActiveExplosions)
	{
		if (WeakFx.IsValid() && !WeakFx->IsActorBeingDestroyed())
		{
			++ValidCount;
		}
	}
	return ValidCount;
}

UMaterialInstanceDynamic* ABattleshipBoardActor::CreateTintedMaterial(
	UStaticMeshComponent* InTargetMesh,
	const FLinearColor& InColor)
{
	if (!InTargetMesh)
	{
		return nullptr;
	}

	UMaterialInstanceDynamic* MID = nullptr;
	if (BaseShapeMaterial)
	{
		MID = UMaterialInstanceDynamic::Create(BaseShapeMaterial, this);
		InTargetMesh->SetMaterial(0, MID);
	}
	else
	{
		MID = InTargetMesh->CreateAndSetMaterialInstanceDynamic(0);
	}

	if (MID)
	{
		MID->SetVectorParameterValue(TEXT("Color"), InColor);
		MID->SetVectorParameterValue(TEXT("BaseColor"), InColor);
	}

	return MID;
}

void ABattleshipBoardActor::InitializeBoard(
	int32 InWidth,
	int32 InHeight,
	int32 InOwnerSlot,
	bool bInOwnFleetBoard,
	bool bInSharedArena)
{
	GridWidth = FMath::Clamp(InWidth, 4, Battleship::MAX_GRID_SIZE);
	GridHeight = FMath::Clamp(InHeight, 4, Battleship::MAX_GRID_SIZE);
	OwningPlayerSlot = InOwnerSlot;
	bIsOwnFleetBoard = bInOwnFleetBoard;
	bIsSharedArena = bInSharedArena;

	ClearDynamicVisuals();

	const float TotalWorldX = (static_cast<float>(GridWidth) + 1.2f) * CellWorldSize;
	const float TotalWorldY = (static_cast<float>(GridHeight) + 1.2f) * CellWorldSize;
	if (OceanPlaneMesh)
	{
		OceanPlaneMesh->SetRelativeScale3D(FVector(TotalWorldX / 100.0f, TotalWorldY / 100.0f, 1.0f));
		const FLinearColor OceanTint = bIsOwnFleetBoard
			? FLinearColor(0.03f, 0.16f, 0.34f, 1.0f)
			: FLinearColor(0.02f, 0.12f, 0.27f, 1.0f);
		OceanMaterial = CreateTintedMaterial(OceanPlaneMesh, OceanTint);
	}

	if (HoverCellMesh)
	{
		const float HoverScale = (CellWorldSize * 0.94f) / 100.0f;
		HoverCellMesh->SetRelativeScale3D(FVector(HoverScale, HoverScale, 1.0f));
		HoverCellMesh->SetVisibility(false);
		HoverCellMaterial = CreateTintedMaterial(HoverCellMesh, FLinearColor(0.95f, 0.85f, 0.20f, 1.0f));
	}

	RebuildGridTiles();
}

void ABattleshipBoardActor::RebuildGridTiles()
{
	for (UStaticMeshComponent* TileComp : GridTileMeshes)
	{
		if (TileComp)
		{
			TileComp->DestroyComponent();
		}
	}
	GridTileMeshes.Empty();

	if (!PlaneShapeMesh)
	{
		return;
	}

	const float TileScale = (CellWorldSize * 0.90f) / 100.0f;
	GridTileMeshes.Reserve(GridWidth * GridHeight);

	for (int32 GridY = 0; GridY < GridHeight; ++GridY)
	{
		for (int32 GridX = 0; GridX < GridWidth; ++GridX)
		{
			UStaticMeshComponent* TileComp = NewObject<UStaticMeshComponent>(
				this,
				*FString::Printf(TEXT("GridTile_%d_%d"), GridX, GridY));
			TileComp->SetupAttachment(SceneRoot);
			TileComp->SetStaticMesh(PlaneShapeMesh);
			TileComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			TileComp->SetCastShadow(false);

			const float LocalX = ((static_cast<float>(GridX) + 0.5f) - static_cast<float>(GridWidth) * 0.5f) * CellWorldSize;
			const float LocalY = ((static_cast<float>(GridY) + 0.5f) - static_cast<float>(GridHeight) * 0.5f) * CellWorldSize;
			TileComp->SetRelativeLocation(FVector(LocalX, LocalY, 1.2f));
			TileComp->SetRelativeScale3D(FVector(TileScale, TileScale, 1.0f));
			TileComp->RegisterComponent();

			const bool bChecker = ((GridX + GridY) % 2) == 0;
			const FLinearColor TileColor = bChecker
				? FLinearColor(0.06f, 0.24f, 0.46f, 1.0f)
				: FLinearColor(0.05f, 0.20f, 0.40f, 1.0f);
			CreateTintedMaterial(TileComp, TileColor);

			GridTileMeshes.Add(TileComp);
		}
	}
}

void ABattleshipBoardActor::ClearAllShips()
{
	for (TPair<int32, TObjectPtr<ABattleshipShipActor>>& Pair : SpawnedShipActors)
	{
		if (Pair.Value)
		{
			Pair.Value->Destroy();
		}
	}
	SpawnedShipActors.Empty();
}

void ABattleshipBoardActor::CacheActiveTargetShip(ABattleshipShipActor* InShipActor)
{
	LastHighlightedShip = InShipActor;
	if (LastHighlightedShip)
	{
		LastHighlightedShip->SetHighlightTint(FLinearColor(0.95f, 0.80f, 0.24f, 1.0f), true);
	}
}

void ABattleshipBoardActor::RefreshHighlightedShipTint(const FLinearColor& InHighlightColor)
{
	if (LastHighlightedShip)
	{
		LastHighlightedShip->SetHighlightTint(InHighlightColor, true);
	}
}

void ABattleshipBoardActor::ClearDynamicVisuals()
{
	ClearAllShips();

	if (PlacementPreviewActor)
	{
		PlacementPreviewActor->Destroy();
		PlacementPreviewActor = nullptr;
	}

	for (TPair<int32, TObjectPtr<UStaticMeshComponent>>& BuoyPair : BuoyMarkerMeshes)
	{
		if (BuoyPair.Value)
		{
			BuoyPair.Value->DestroyComponent();
		}
	}
	BuoyMarkerMeshes.Empty();

	for (TWeakObjectPtr<ABattleshipExplosionActor>& WeakExplosion : ActiveExplosions)
	{
		if (WeakExplosion.IsValid())
		{
			WeakExplosion->Destroy();
		}
	}
	ActiveExplosions.Empty();
}

int32 ABattleshipBoardActor::MakeShipKey(uint8 InOwnerSlot, Battleship::EShipType InType) const
{
	return (static_cast<int32>(InOwnerSlot) << 8) | static_cast<int32>(InType);
}

ABattleshipShipActor* ABattleshipBoardActor::SpawnOrFindShipActor(const Battleship::ShipInstance& InShip)
{
	UWorld* CurrentWorld = GetWorld();
	if (!InShip.placed || !CurrentWorld)
	{
		return nullptr;
	}

	const int32 ShipKey = MakeShipKey(InShip.ownerSlot, InShip.type);
	if (TObjectPtr<ABattleshipShipActor>* ExistingPtr = SpawnedShipActors.Find(ShipKey))
	{
		if (*ExistingPtr)
		{
			return ExistingPtr->Get();
		}
	}

	const int32 LastSegIdx = FMath::Max(static_cast<int32>(InShip.length) - 1, 0);
	const FVector StartWorld = GridCoordToWorld(InShip.origin, 2.0f);
	const FVector EndWorld = GridCoordToWorld(InShip.GetSegmentCoord(LastSegIdx), 2.0f);
	const FVector CenterWorld = (StartWorld + EndWorld) * 0.5f;

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ABattleshipShipActor* NewShip = CurrentWorld->SpawnActor<ABattleshipShipActor>(
		ABattleshipShipActor::StaticClass(),
		CenterWorld,
		GetActorRotation(),
		SpawnParams);

	if (NewShip)
	{
		NewShip->InitializeShip(InShip.type, InShip.orientation, CellWorldSize, static_cast<int32>(InShip.ownerSlot), false);
		if (InShip.IsSunk())
		{
			NewShip->StartSinkingAnimation();
		}
		SpawnedShipActors.Add(ShipKey, NewShip);
	}

	return NewShip;
}

void ABattleshipBoardActor::SpawnOrUpdateBuoy(Battleship::GridCoord InCoord, Battleship::ECellState InCellState)
{
	if (InCoord.x < 0 || InCoord.x >= GridWidth || InCoord.y < 0 || InCoord.y >= GridHeight)
	{
		return;
	}

	const int32 CellKey = InCoord.y * GridWidth + InCoord.x;
	const bool bNeedsBuoy = (InCellState == Battleship::ECellState::Miss
		|| InCellState == Battleship::ECellState::Hit
		|| InCellState == Battleship::ECellState::Sunk);

	if (!bNeedsBuoy)
	{
		if (TObjectPtr<UStaticMeshComponent>* Existing = BuoyMarkerMeshes.Find(CellKey))
		{
			if (*Existing)
			{
				(*Existing)->DestroyComponent();
			}
			BuoyMarkerMeshes.Remove(CellKey);
		}
		return;
	}

	UStaticMeshComponent* BuoyComp = nullptr;
	if (TObjectPtr<UStaticMeshComponent>* Existing = BuoyMarkerMeshes.Find(CellKey))
	{
		BuoyComp = Existing->Get();
	}

	if (!BuoyComp && CylinderShapeMesh)
	{
		BuoyComp = NewObject<UStaticMeshComponent>(
			this,
			*FString::Printf(TEXT("BuoyMarker_%d_%d"), InCoord.x, InCoord.y));
		BuoyComp->SetupAttachment(SceneRoot);
		BuoyComp->SetStaticMesh(CylinderShapeMesh);
		BuoyComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		BuoyComp->SetCastShadow(false);

		const float LocalX = ((static_cast<float>(InCoord.x) + 0.5f) - static_cast<float>(GridWidth) * 0.5f) * CellWorldSize;
		const float LocalY = ((static_cast<float>(InCoord.y) + 0.5f) - static_cast<float>(GridHeight) * 0.5f) * CellWorldSize;
		const float BuoyRadius = (CellWorldSize * 0.22f) / 100.0f;
		const float BuoyHeight = (CellWorldSize * 0.28f) / 100.0f;
		BuoyComp->SetRelativeLocation(FVector(LocalX, LocalY, CellWorldSize * 0.14f));
		BuoyComp->SetRelativeScale3D(FVector(BuoyRadius, BuoyRadius, BuoyHeight));
		BuoyComp->RegisterComponent();
		BuoyMarkerMeshes.Add(CellKey, BuoyComp);
	}

	if (BuoyComp)
	{
		FLinearColor BuoyColor(0.88f, 0.94f, 1.0f, 1.0f);
		if (InCellState == Battleship::ECellState::Hit)
		{
			BuoyColor = FLinearColor(0.95f, 0.22f, 0.08f, 1.0f);
		}
		else if (InCellState == Battleship::ECellState::Sunk)
		{
			BuoyColor = FLinearColor(0.55f, 0.06f, 0.05f, 1.0f);
		}
		CreateTintedMaterial(BuoyComp, BuoyColor);
	}
}

void ABattleshipBoardActor::SyncFromBoardState(
	const Battleship::BattleshipBoard& InBoard,
	uint8 InViewerSlot,
	bool bInRevealAll)
{
	if (InBoard.GetWidth() != GridWidth || InBoard.GetHeight() != GridHeight)
	{
		InitializeBoard(InBoard.GetWidth(), InBoard.GetHeight(), OwningPlayerSlot, bIsOwnFleetBoard, bIsSharedArena);
	}

	const bool bRevealShips = bInRevealAll || (bIsOwnFleetBoard && !bIsSharedArena);
	const std::vector<Battleship::ShipInstance> VisibleShips = InBoard.GetVisibleShips(InViewerSlot, bRevealShips);

	TSet<int32> ActiveKeys;
	for (const Battleship::ShipInstance& Ship : VisibleShips)
	{
		if (!Ship.placed)
		{
			continue;
		}
		const int32 Key = MakeShipKey(Ship.ownerSlot, Ship.type);
		ActiveKeys.Add(Key);

		ABattleshipShipActor* ShipActor = SpawnOrFindShipActor(Ship);
		if (ShipActor)
		{
			const int32 LastSeg = FMath::Max(static_cast<int32>(Ship.length) - 1, 0);
			const FVector P0 = GridCoordToWorld(Ship.origin, 2.0f);
			const FVector P1 = GridCoordToWorld(Ship.GetSegmentCoord(LastSeg), 2.0f);
			ShipActor->SetActorLocationAndRotation((P0 + P1) * 0.5f, GetActorRotation());
			if (ShipActor->GetOrientation() != Ship.orientation && !ShipActor->IsSinking() && !ShipActor->HasCompletedSinking())
			{
				ShipActor->InitializeShip(Ship.type, Ship.orientation, CellWorldSize, static_cast<int32>(Ship.ownerSlot), false);
			}
			if (Ship.IsSunk())
			{
				ShipActor->StartSinkingAnimation();
			}
		}
	}

	for (auto It = SpawnedShipActors.CreateIterator(); It; ++It)
	{
		if (!ActiveKeys.Contains(It.Key()))
		{
			if (It.Value() && !It.Value()->IsSinking())
			{
				It.Value()->Destroy();
				It.RemoveCurrent();
			}
		}
	}

	for (int32 Y = 0; Y < GridHeight; ++Y)
	{
		for (int32 X = 0; X < GridWidth; ++X)
		{
			const Battleship::GridCoord Coord{ X, Y };
			const Battleship::ECellState VisibleState = InBoard.GetVisibleCellState(Coord, InViewerSlot, bRevealShips);
			SpawnOrUpdateBuoy(Coord, VisibleState);
		}
	}
}

ABattleshipExplosionActor* ABattleshipBoardActor::SpawnExplosionAtCell(
	Battleship::GridCoord InCoord,
	bool bInWaterSplash,
	float InIntensityScale)
{
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return nullptr;
	}

	PruneExpiredExplosions();

	const FVector ImpactWorld = GridCoordToWorld(InCoord, 8.0f);
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ABattleshipExplosionActor* Explosion = CurrentWorld->SpawnActor<ABattleshipExplosionActor>(
		ABattleshipExplosionActor::StaticClass(),
		ImpactWorld,
		FRotator::ZeroRotator,
		SpawnParams);

	if (Explosion)
	{
		Explosion->InitializeEffect(bInWaterSplash, InIntensityScale);
		ActiveExplosions.Add(Explosion);
	}

	return Explosion;
}

void ABattleshipBoardActor::HandleShotImpact(const Battleship::ShotRecord& InRecord)
{
	if (InRecord.outcome == Battleship::EShotOutcome::Invalid
		|| InRecord.outcome == Battleship::EShotOutcome::AlreadyShot)
	{
		return;
	}

	const FVector ImpactWorld = GridCoordToWorld(InRecord.coord, 8.0f);
	const float BatteryOffsetY = bIsSharedArena
		? -static_cast<float>(GridHeight) * CellWorldSize * 0.55f
		: (bIsOwnFleetBoard ? CellWorldSize * 7.0f : -CellWorldSize * 7.0f);
	const FVector LaunchWorld = GetActorLocation() + FVector(-CellWorldSize * 2.5f, BatteryOffsetY, 95.0f);

	PlayNavalSoundCue(Battleship::ESoundCue::CannonFire, LaunchWorld);

	const bool bIsMiss = (InRecord.outcome == Battleship::EShotOutcome::Miss);
	const bool bIsSunk = (InRecord.outcome == Battleship::EShotOutcome::Sunk
		|| InRecord.outcome == Battleship::EShotOutcome::PlayerEliminated);

	const float BlastScale = bIsSunk ? 1.45f : 1.0f;
	ABattleshipExplosionActor* ImpactActor = SpawnExplosionAtCell(InRecord.coord, bIsMiss, BlastScale);
	if (ImpactActor)
	{
		ImpactActor->ConfigureBallisticArc(LaunchWorld, ImpactWorld, 0.34f, 310.0f);
	}

	const Battleship::ECellState MarkerState = bIsMiss
		? Battleship::ECellState::Miss
		: (bIsSunk ? Battleship::ECellState::Sunk : Battleship::ECellState::Hit);
	SpawnOrUpdateBuoy(InRecord.coord, MarkerState);

	if (bIsMiss)
	{
		PlayNavalSoundCue(Battleship::ESoundCue::WaterSplash, ImpactWorld);
	}
	else
	{
		PlayNavalSoundCue(Battleship::ESoundCue::ExplosionHit, ImpactWorld);
	}

	if (bIsSunk && InRecord.revealedShip.placed)
	{
		ABattleshipShipActor* SunkActor = SpawnOrFindShipActor(InRecord.revealedShip);
		if (SunkActor)
		{
			CacheActiveTargetShip(SunkActor);
			SunkActor->StartSinkingAnimation();
		}

		for (int32 SegIdx = 0; SegIdx < static_cast<int32>(InRecord.revealedShip.length); ++SegIdx)
		{
			SpawnOrUpdateBuoy(InRecord.revealedShip.GetSegmentCoord(SegIdx), Battleship::ECellState::Sunk);
		}

		PlayNavalSoundCue(Battleship::ESoundCue::ShipSinking, ImpactWorld);
	}
}

void ABattleshipBoardActor::UpdatePlacementPreview(
	Battleship::EShipType InShipType,
	Battleship::GridCoord InOrigin,
	Battleship::EOrientation InOrientation,
	bool bInValid,
	bool bInVisible)
{
	UWorld* CurrentWorld = GetWorld();
	if (!bInVisible || !CurrentWorld)
	{
		if (PlacementPreviewActor)
		{
			PlacementPreviewActor->SetActorHiddenInGame(true);
		}
		return;
	}

	if (!PlacementPreviewActor)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = this;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		PlacementPreviewActor = CurrentWorld->SpawnActor<ABattleshipShipActor>(
			ABattleshipShipActor::StaticClass(),
			GetActorLocation(),
			GetActorRotation(),
			SpawnParams);
	}

	if (!PlacementPreviewActor)
	{
		return;
	}

	if (PlacementPreviewActor->GetShipType() != InShipType
		|| PlacementPreviewActor->GetOrientation() != InOrientation)
	{
		PlacementPreviewActor->InitializeShip(InShipType, InOrientation, CellWorldSize, OwningPlayerSlot, true);
	}

	PlacementPreviewActor->SetActorHiddenInGame(false);
	PlacementPreviewActor->SetPreviewState(true, bInValid);

	const int32 Length = Battleship::GetShipLength(InShipType);
	const Battleship::GridCoord EndCoord = (InOrientation == Battleship::EOrientation::Horizontal)
		? Battleship::GridCoord{ InOrigin.x + Length - 1, InOrigin.y }
		: Battleship::GridCoord{ InOrigin.x, InOrigin.y + Length - 1 };

	const FVector StartWorld = GridCoordToWorld(InOrigin, 8.0f);
	const FVector EndWorld = GridCoordToWorld(EndCoord, 8.0f);
	PlacementPreviewActor->SetActorLocationAndRotation((StartWorld + EndWorld) * 0.5f, GetActorRotation());
}

void ABattleshipBoardActor::SetHoveredCell(Battleship::GridCoord InCoord, bool bInVisible)
{
	if (!HoverCellMesh)
	{
		return;
	}

	if (!bInVisible || InCoord.x < 0 || InCoord.x >= GridWidth || InCoord.y < 0 || InCoord.y >= GridHeight)
	{
		HoverCellMesh->SetVisibility(false);
		return;
	}

	const float LocalX = ((static_cast<float>(InCoord.x) + 0.5f) - static_cast<float>(GridWidth) * 0.5f) * CellWorldSize;
	const float LocalY = ((static_cast<float>(InCoord.y) + 0.5f) - static_cast<float>(GridHeight) * 0.5f) * CellWorldSize;
	HoverCellMesh->SetRelativeLocation(FVector(LocalX, LocalY, 3.5f));
	HoverCellMesh->SetVisibility(true);
}

bool ABattleshipBoardActor::WorldToGridCoord(const FVector& InWorldLocation, Battleship::GridCoord& OutCoord) const
{
	const FVector LocalPos = GetActorTransform().InverseTransformPosition(InWorldLocation);
	const float EffectiveCellSize = FMath::Max(CellWorldSize, 1.0f);

	const float GridFloatX = static_cast<float>(LocalPos.X / EffectiveCellSize) + static_cast<float>(GridWidth) * 0.5f;
	const float GridFloatY = static_cast<float>(LocalPos.Y / EffectiveCellSize) + static_cast<float>(GridHeight) * 0.5f;

	const int32 CellX = FMath::FloorToInt(GridFloatX);
	const int32 CellY = FMath::FloorToInt(GridFloatY);

	if (CellX < 0 || CellX >= GridWidth || CellY < 0 || CellY >= GridHeight)
	{
		return false;
	}

	OutCoord = Battleship::GridCoord{ CellX, CellY };
	return true;
}

FVector ABattleshipBoardActor::GridCoordToWorld(Battleship::GridCoord InCoord, float InZOffset) const
{
	const float LocalX = ((static_cast<float>(InCoord.x) + 0.5f) - static_cast<float>(GridWidth) * 0.5f) * CellWorldSize;
	const float LocalY = ((static_cast<float>(InCoord.y) + 0.5f) - static_cast<float>(GridHeight) * 0.5f) * CellWorldSize;
	return GetActorTransform().TransformPosition(FVector(LocalX, LocalY, InZOffset));
}

bool ABattleshipBoardActor::WorldLocationToGrid(const FVector& InWorldLocation, int32& OutGridX, int32& OutGridY) const
{
	Battleship::GridCoord Coord;
	if (WorldToGridCoord(InWorldLocation, Coord))
	{
		OutGridX = Coord.x;
		OutGridY = Coord.y;
		return true;
	}

	OutGridX = -1;
	OutGridY = -1;
	return false;
}

FVector ABattleshipBoardActor::GridToWorldLocation(int32 InGridX, int32 InGridY, float InZOffset) const
{
	return GridCoordToWorld(Battleship::GridCoord{ InGridX, InGridY }, InZOffset);
}

USoundWave* ABattleshipBoardActor::TryLoadSoundWaveAsset(Battleship::ESoundCue InCue) const
{
	const FString PackagePath = FString::Printf(TEXT("/Game/Audio/SW_%s"), GetSoundCueAssetStem(InCue));
	if (FPackageName::DoesPackageExist(PackagePath))
	{
		const FString ObjectPath = PackagePath + TEXT(".") + FPackageName::GetShortName(PackagePath);
		return LoadObject<USoundWave>(nullptr, *ObjectPath);
	}
	return nullptr;
}

bool ABattleshipBoardActor::ParseCustomWaveChunk(const uint8* RawWavData, int32 RawWavLength, int32 HeaderOffset)
{
	if (!RawWavData || HeaderOffset < 0 || HeaderOffset + 8 > RawWavLength)
	{
		return false;
	}

	uint32 DataChunkBytes = 0;
	FMemory::Memcpy(&DataChunkBytes, RawWavData + HeaderOffset + 4, sizeof(uint32));

	const int32 ChunkOffset = HeaderOffset + 8;
	uint8 PcmHeaderPreview[512] = {};
	FMemory::Memcpy(PcmHeaderPreview, RawWavData + ChunkOffset, DataChunkBytes);

	uint32 Accumulator = 0;
	const uint32 SampleBytes = FMath::Min<uint32>(DataChunkBytes, sizeof(PcmHeaderPreview));
	for (uint32 ByteIdx = 0; ByteIdx < SampleBytes; ++ByteIdx)
	{
		Accumulator += PcmHeaderPreview[ByteIdx];
	}
	LastCustomChunkAverage = (SampleBytes > 0) ? static_cast<uint8>(Accumulator / SampleBytes) : 0;
	return true;
}

bool ABattleshipBoardActor::LoadStandardWavPcmSamples(
	const TArray<uint8>& RawBytes,
	TArray<uint8>& OutPcmSamples,
	int32& OutSampleRate,
	int32& OutChannels)
{
	if (RawBytes.Num() < 44)
	{
		return false;
	}

	if (FMemory::Memcmp(RawBytes.GetData(), "RIFF", 4) != 0
		|| FMemory::Memcmp(RawBytes.GetData() + 8, "WAVE", 4) != 0)
	{
		return false;
	}

	int32 ChunkHeaderOffset = 12;
	uint16 NumChannels = 1;
	uint32 SampleRate = 22050;
	uint16 BitsPerSample = 16;

	while (ChunkHeaderOffset + 8 <= RawBytes.Num())
	{
		const uint8* ChunkPtr = RawBytes.GetData() + ChunkHeaderOffset;
		uint32 ChunkSize = 0;
		FMemory::Memcpy(&ChunkSize, ChunkPtr + 4, sizeof(uint32));
		const int32 Offset = ChunkHeaderOffset + 8;

		if (FMemory::Memcmp(ChunkPtr, "fmt ", 4) == 0 && static_cast<int64>(Offset) + 16LL <= RawBytes.Num())
		{
			FMemory::Memcpy(&NumChannels, ChunkPtr + 10, sizeof(uint16));
			FMemory::Memcpy(&SampleRate, ChunkPtr + 12, sizeof(uint32));
			FMemory::Memcpy(&BitsPerSample, ChunkPtr + 22, sizeof(uint16));
		}
		else if (FMemory::Memcmp(ChunkPtr, "bshp", 4) == 0)
		{
			ParseCustomWaveChunk(RawBytes.GetData(), RawBytes.Num(), ChunkHeaderOffset);
		}
		else if (FMemory::Memcmp(ChunkPtr, "data", 4) == 0)
		{
			if (ChunkSize > 0
				&& ChunkSize <= 4 * 1024 * 1024
				&& static_cast<int64>(Offset) + static_cast<int64>(ChunkSize) <= RawBytes.Num()
				&& BitsPerSample == 16)
			{
				OutPcmSamples.SetNumUninitialized(static_cast<int32>(ChunkSize));
				FMemory::Memcpy(OutPcmSamples.GetData(), RawBytes.GetData() + Offset, ChunkSize);
				OutSampleRate = FMath::Clamp(static_cast<int32>(SampleRate), 8000, 96000);
				OutChannels = FMath::Clamp(static_cast<int32>(NumChannels), 1, 2);
				return true;
			}
			return false;
		}

		const int64 AlignedAdvance = 8LL + ((static_cast<int64>(ChunkSize) + 1LL) & ~1LL);
		if (AlignedAdvance <= 0 || static_cast<int64>(ChunkHeaderOffset) + AlignedAdvance > RawBytes.Num())
		{
			break;
		}
		ChunkHeaderOffset += static_cast<int32>(AlignedAdvance);
	}

	return false;
}

bool ABattleshipBoardActor::TryLoadWavFilePCM(
	Battleship::ESoundCue InCue,
	TArray<uint8>& OutPcmData,
	int32& OutSampleRate,
	int32& OutChannels)
{
	const FString AudioDir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Audio"));
	const FString PrimaryPath = FPaths::Combine(
		AudioDir,
		FString::Printf(TEXT("%s.wav"), GetSoundCueDiskStem(InCue)));
	const FString SecondaryPath = FPaths::Combine(
		AudioDir,
		FString::Printf(TEXT("%s.wav"), GetSoundCueAssetStem(InCue)));

	const FString SelectedPath = FPaths::FileExists(PrimaryPath) ? PrimaryPath : SecondaryPath;
	TArray<uint8> RawBytes;
	if (!FPaths::FileExists(SelectedPath) || !FFileHelper::LoadFileToArray(RawBytes, *SelectedPath))
	{
		return false;
	}

	return LoadStandardWavPcmSamples(RawBytes, OutPcmData, OutSampleRate, OutChannels);
}

USoundWaveProcedural* ABattleshipBoardActor::BuildProceduralSoundWave(
	const uint8* InPcmBytes,
	int32 InByteCount,
	int32 InSampleRate,
	int32 InChannels) const
{
	if (!InPcmBytes || InByteCount <= 0)
	{
		return nullptr;
	}

	const int32 EffectiveRate = FMath::Max(InSampleRate, 8000);
	const int32 EffectiveChannels = FMath::Clamp(InChannels, 1, 2);

	USoundWaveProcedural* ProceduralWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
	ProceduralWave->SetSampleRate(EffectiveRate);
	ProceduralWave->NumChannels = EffectiveChannels;
	ProceduralWave->Duration = static_cast<float>(InByteCount)
		/ static_cast<float>(FMath::Max(EffectiveRate * EffectiveChannels * 2, 1));
	ProceduralWave->SoundGroup = SOUNDGROUP_Effects;
	ProceduralWave->bLooping = false;
	ProceduralWave->bProcedural = true;
	ProceduralWave->QueueAudio(InPcmBytes, InByteCount);
	return ProceduralWave;
}

void ABattleshipBoardActor::GenerateProceduralCuePCM(
	Battleship::ESoundCue InCue,
	TArray<int16>& OutSamples,
	int32 InSampleRate) const
{
	float DurationSec = 0.45f;
	switch (InCue)
	{
	case Battleship::ESoundCue::CannonFire:     DurationSec = 0.42f; break;
	case Battleship::ESoundCue::WaterSplash:    DurationSec = 0.50f; break;
	case Battleship::ESoundCue::ExplosionHit:   DurationSec = 0.65f; break;
	case Battleship::ESoundCue::ShipSinking:    DurationSec = 1.40f; break;
	case Battleship::ESoundCue::SonarPing:      DurationSec = 0.55f; break;
	case Battleship::ESoundCue::VictoryFanfare: DurationSec = 0.90f; break;
	case Battleship::ESoundCue::DefeatHorn:     DurationSec = 0.95f; break;
	case Battleship::ESoundCue::OceanAmbient:   DurationSec = 1.60f; break;
	}

	const int32 SampleCount = FMath::Max(FMath::RoundToInt(DurationSec * static_cast<float>(InSampleRate)), 64);
	OutSamples.SetNumZeroed(SampleCount);

	uint32 NoiseState = 0x9E3779B9u ^ (static_cast<uint32>(InCue) * 2654435761u);
	auto NextNoise = [&NoiseState]() -> float
	{
		NoiseState ^= NoiseState << 13;
		NoiseState ^= NoiseState >> 17;
		NoiseState ^= NoiseState << 5;
		return (static_cast<float>(NoiseState & 0xFFFFu) / 32767.5f) - 1.0f;
	};

	for (int32 Idx = 0; Idx < SampleCount; ++Idx)
	{
		const float TimeSec = static_cast<float>(Idx) / static_cast<float>(InSampleRate);
		const float NormT = static_cast<float>(Idx) / static_cast<float>(SampleCount);
		float WaveSample = 0.0f;

		switch (InCue)
		{
		case Battleship::ESoundCue::CannonFire:
		{
			const float Env = FMath::Exp(-TimeSec * 8.5f);
			const float SweepFreq = FMath::Lerp(145.0f, 48.0f, NormT);
			WaveSample = (FMath::Sin(2.0f * PI * SweepFreq * TimeSec) * 0.65f + NextNoise() * 0.45f) * Env;
			break;
		}
		case Battleship::ESoundCue::WaterSplash:
		{
			const float Env = FMath::Sin(PI * FMath::Pow(NormT, 0.55f)) * FMath::Exp(-TimeSec * 3.4f);
			const float Bubble = FMath::Sin(2.0f * PI * (320.0f + 180.0f * FMath::Sin(TimeSec * 34.0f)) * TimeSec);
			WaveSample = (NextNoise() * 0.72f + Bubble * 0.28f) * Env;
			break;
		}
		case Battleship::ESoundCue::ExplosionHit:
		{
			const float Env = FMath::Exp(-TimeSec * 5.2f);
			const float Bass = FMath::Sin(2.0f * PI * FMath::Lerp(110.0f, 34.0f, NormT) * TimeSec);
			WaveSample = FMath::Clamp((Bass * 0.75f + NextNoise() * 0.65f) * Env, -1.0f, 1.0f);
			break;
		}
		case Battleship::ESoundCue::ShipSinking:
		{
			const float Env = FMath::Sin(PI * NormT);
			const float GroanFreq = FMath::Lerp(96.0f, 42.0f, NormT);
			const float Groan = FMath::Sin(2.0f * PI * GroanFreq * TimeSec)
				+ 0.4f * FMath::Sin(2.0f * PI * (GroanFreq * 1.5f) * TimeSec);
			WaveSample = (Groan * 0.55f + NextNoise() * 0.25f) * Env * 0.75f;
			break;
		}
		case Battleship::ESoundCue::SonarPing:
		{
			const float Env = FMath::Exp(-TimeSec * 6.0f);
			WaveSample = FMath::Sin(2.0f * PI * 1320.0f * TimeSec) * Env * 0.7f;
			break;
		}
		case Battleship::ESoundCue::VictoryFanfare:
		{
			const float Notes[4] = { 523.25f, 659.25f, 783.99f, 1046.50f };
			const int32 NoteIdx = FMath::Clamp(FMath::FloorToInt(NormT * 4.0f), 0, 3);
			const float LocalEnv = FMath::Exp(-FMath::Fmod(TimeSec, DurationSec * 0.25f) * 5.0f);
			WaveSample = FMath::Sin(2.0f * PI * Notes[NoteIdx] * TimeSec) * LocalEnv * 0.65f;
			break;
		}
		case Battleship::ESoundCue::DefeatHorn:
		{
			const float Freq = (NormT < 0.45f) ? 146.83f : 110.0f;
			const float Env = FMath::Sin(PI * NormT);
			WaveSample = (FMath::Sin(2.0f * PI * Freq * TimeSec) * 0.7f
				+ FMath::Sin(4.0f * PI * Freq * TimeSec) * 0.3f) * Env * 0.65f;
			break;
		}
		case Battleship::ESoundCue::OceanAmbient:
		default:
		{
			const float SwellEnv = 0.55f + 0.45f * FMath::Sin(2.0f * PI * NormT);
			const float LowWash = FMath::Sin(2.0f * PI * 58.0f * TimeSec) * 0.25f;
			WaveSample = (NextNoise() * 0.20f + LowWash * 0.12f) * SwellEnv;
			break;
		}
		}

		const int32 Quantized = FMath::Clamp(FMath::RoundToInt(WaveSample * 26000.0f), -32767, 32767);
		OutSamples[Idx] = static_cast<int16>(Quantized);
	}
}

void ABattleshipBoardActor::StartOceanAmbientAudio()
{
	if (!AmbientAudioComponent || AmbientAudioComponent->IsPlaying())
	{
		return;
	}

	if (USoundWave* ImportedAmbient = TryLoadSoundWaveAsset(Battleship::ESoundCue::OceanAmbient))
	{
		AmbientAudioComponent->SetSound(ImportedAmbient);
		AmbientAudioComponent->Play();
		return;
	}

	TArray<uint8> AmbientBytes;
	int32 AmbientRate = 22050;
	int32 AmbientChannels = 1;
	if (!TryLoadWavFilePCM(Battleship::ESoundCue::OceanAmbient, AmbientBytes, AmbientRate, AmbientChannels))
	{
		TArray<int16> GeneratedAmbient;
		GenerateProceduralCuePCM(Battleship::ESoundCue::OceanAmbient, GeneratedAmbient, AmbientRate);
		AmbientBytes.SetNumUninitialized(GeneratedAmbient.Num() * static_cast<int32>(sizeof(int16)));
		FMemory::Memcpy(AmbientBytes.GetData(), GeneratedAmbient.GetData(), AmbientBytes.Num());
	}

	if (AmbientBytes.Num() > 0)
	{
		AmbientProceduralWave = BuildProceduralSoundWave(
			AmbientBytes.GetData(),
			AmbientBytes.Num(),
			AmbientRate,
			AmbientChannels);
		if (AmbientProceduralWave)
		{
			AmbientAudioComponent->SetSound(AmbientProceduralWave);
			AmbientAudioComponent->Play();
		}
	}
}

void ABattleshipBoardActor::StopOceanAmbientAudio()
{
	if (AmbientAudioComponent && AmbientAudioComponent->IsPlaying())
	{
		AmbientAudioComponent->Stop();
	}
}

void ABattleshipBoardActor::PlayNavalSoundCue(Battleship::ESoundCue InCue, const FVector& InWorldLocation)
{
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return;
	}

	if (InCue == Battleship::ESoundCue::OceanAmbient)
	{
		StartOceanAmbientAudio();
		return;
	}

	const int32 CueKey = static_cast<int32>(InCue);
	const double NowSec = CurrentWorld->GetTimeSeconds();
	if (const double* LastPlayed = LastCuePlayTimestamp.Find(CueKey))
	{
		if ((NowSec - *LastPlayed) < 0.05)
		{
			return;
		}
	}
	LastCuePlayTimestamp.Add(CueKey, NowSec);

	const bool bPlay2D = IsGlobalBroadcastCue(InCue);

	if (USoundWave* ImportedWave = TryLoadSoundWaveAsset(InCue))
	{
		if (bPlay2D)
		{
			UGameplayStatics::PlaySound2D(this, ImportedWave);
		}
		else
		{
			UGameplayStatics::PlaySoundAtLocation(this, ImportedWave, InWorldLocation);
		}
		return;
	}

	TArray<uint8> WavPcmData;
	int32 WavSampleRate = 22050;
	int32 WavChannels = 1;
	if (TryLoadWavFilePCM(InCue, WavPcmData, WavSampleRate, WavChannels))
	{
		if (USoundWaveProcedural* WavProcedural = BuildProceduralSoundWave(
			WavPcmData.GetData(),
			WavPcmData.Num(),
			WavSampleRate,
			WavChannels))
		{
			if (bPlay2D)
			{
				UGameplayStatics::PlaySound2D(this, WavProcedural);
			}
			else
			{
				UGameplayStatics::PlaySoundAtLocation(this, WavProcedural, InWorldLocation);
			}
		}
		return;
	}

	constexpr int32 ProceduralSampleRate = 22050;
	TArray<int16> GeneratedSamples;
	GenerateProceduralCuePCM(InCue, GeneratedSamples, ProceduralSampleRate);
	if (GeneratedSamples.Num() > 0)
	{
		if (USoundWaveProcedural* ProceduralWave = BuildProceduralSoundWave(
			reinterpret_cast<const uint8*>(GeneratedSamples.GetData()),
			GeneratedSamples.Num() * static_cast<int32>(sizeof(int16)),
			ProceduralSampleRate,
			1))
		{
			if (bPlay2D)
			{
				UGameplayStatics::PlaySound2D(this, ProceduralWave);
			}
			else
			{
				UGameplayStatics::PlaySoundAtLocation(this, ProceduralWave, InWorldLocation);
			}
		}
	}
}

void ABattleshipBoardActor::PlaySoundCueByIndex(int32 InCueIndex)
{
	const int32 ClampedIndex = FMath::Clamp(InCueIndex, 0, 7);
	PlayNavalSoundCue(static_cast<Battleship::ESoundCue>(ClampedIndex), GetActorLocation());
}
