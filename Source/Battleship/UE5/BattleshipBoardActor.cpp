#include "BattleshipBoardActor.h"
#include "BattleshipExplosionActor.h"
#include "BattleshipShipActor.h"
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
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
const TCHAR* GetSoundCueStem(Battleship::ESoundCue InCue)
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
}

void ABattleshipBoardActor::BeginPlay()
{
	Super::BeginPlay();

	if (GridTileMeshes.Num() == 0)
	{
		InitializeBoard(GridWidth, GridHeight, OwningPlayerSlot, bIsOwnFleetBoard, bIsSharedArena);
	}
}

void ABattleshipBoardActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearDynamicVisuals();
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
		OceanPlaneMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -2.0f + BobOffsetZ));
	}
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

void ABattleshipBoardActor::ClearDynamicVisuals()
{
	for (TPair<int32, TObjectPtr<ABattleshipShipActor>>& Pair : SpawnedShipActors)
	{
		if (Pair.Value)
		{
			Pair.Value->Destroy();
		}
	}
	SpawnedShipActors.Empty();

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
}

int32 ABattleshipBoardActor::MakeShipKey(uint8 InOwnerSlot, Battleship::EShipType InType) const
{
	return (static_cast<int32>(InOwnerSlot) << 8) | static_cast<int32>(InType);
}

ABattleshipShipActor* ABattleshipBoardActor::SpawnOrFindShipActor(const Battleship::ShipInstance& InShip)
{
	if (!InShip.placed || !GetWorld())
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

	ABattleshipShipActor* NewShip = GetWorld()->SpawnActor<ABattleshipShipActor>(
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
	if (!GetWorld())
	{
		return nullptr;
	}

	const FVector ImpactWorld = GridCoordToWorld(InCoord, 8.0f);
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	ABattleshipExplosionActor* Explosion = GetWorld()->SpawnActor<ABattleshipExplosionActor>(
		ABattleshipExplosionActor::StaticClass(),
		ImpactWorld,
		FRotator::ZeroRotator,
		SpawnParams);

	if (Explosion)
	{
		Explosion->InitializeEffect(bInWaterSplash, InIntensityScale);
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
	const bool bIsMiss = (InRecord.outcome == Battleship::EShotOutcome::Miss);
	const bool bIsSunk = (InRecord.outcome == Battleship::EShotOutcome::Sunk
		|| InRecord.outcome == Battleship::EShotOutcome::PlayerEliminated);

	const float BlastScale = bIsSunk ? 1.45f : 1.0f;
	SpawnExplosionAtCell(InRecord.coord, bIsMiss, BlastScale);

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
	if (!bInVisible || !GetWorld())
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
		PlacementPreviewActor = GetWorld()->SpawnActor<ABattleshipShipActor>(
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
	const float SafeCellSize = FMath::Max(CellWorldSize, 1.0f);

	const float GridFloatX = (LocalPos.X / SafeCellSize) + static_cast<float>(GridWidth) * 0.5f;
	const float GridFloatY = (LocalPos.Y / SafeCellSize) + static_cast<float>(GridHeight) * 0.5f;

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
	const FString PackagePath = FString::Printf(TEXT("/Game/Audio/SW_%s"), GetSoundCueStem(InCue));
	if (FPackageName::DoesPackageExist(PackagePath))
	{
		const FString ObjectPath = PackagePath + TEXT(".") + FPackageName::GetShortName(PackagePath);
		return LoadObject<USoundWave>(nullptr, *ObjectPath);
	}
	return nullptr;
}

bool ABattleshipBoardActor::TryLoadWavFilePCM(
	Battleship::ESoundCue InCue,
	TArray<uint8>& OutPcmData,
	int32& OutSampleRate,
	int32& OutChannels) const
{
	const FString WavFilePath = FPaths::Combine(
		FPaths::ProjectContentDir(),
		TEXT("Audio"),
		FString::Printf(TEXT("%s.wav"), GetSoundCueStem(InCue)));

	TArray<uint8> RawBytes;
	if (!FPaths::FileExists(WavFilePath) || !FFileHelper::LoadFileToArray(RawBytes, *WavFilePath))
	{
		return false;
	}

	if (RawBytes.Num() < 44)
	{
		return false;
	}

	if (FMemory::Memcmp(RawBytes.GetData(), "RIFF", 4) != 0
		|| FMemory::Memcmp(RawBytes.GetData() + 8, "WAVE", 4) != 0)
	{
		return false;
	}

	int32 Offset = 12;
	uint16 NumChannels = 1;
	uint32 SampleRate = 22050;
	uint16 BitsPerSample = 16;

	while (Offset + 8 <= RawBytes.Num())
	{
		const uint8* ChunkPtr = RawBytes.GetData() + Offset;
		uint32 ChunkSize = 0;
		FMemory::Memcpy(&ChunkSize, ChunkPtr + 4, sizeof(uint32));

		if (FMemory::Memcmp(ChunkPtr, "fmt ", 4) == 0 && Offset + 8 + 16 <= RawBytes.Num())
		{
			FMemory::Memcpy(&NumChannels, ChunkPtr + 10, sizeof(uint16));
			FMemory::Memcpy(&SampleRate, ChunkPtr + 12, sizeof(uint32));
			FMemory::Memcpy(&BitsPerSample, ChunkPtr + 22, sizeof(uint16));
		}
		else if (FMemory::Memcmp(ChunkPtr, "data", 4) == 0)
		{
			const int32 DataOffset = Offset + 8;
			const int32 AvailableBytes = FMath::Min(static_cast<int32>(ChunkSize), RawBytes.Num() - DataOffset);
			if (AvailableBytes > 0 && BitsPerSample == 16)
			{
				OutPcmData.SetNumUninitialized(AvailableBytes);
				FMemory::Memcpy(OutPcmData.GetData(), RawBytes.GetData() + DataOffset, AvailableBytes);
				OutSampleRate = static_cast<int32>(SampleRate);
				OutChannels = FMath::Max(static_cast<int32>(NumChannels), 1);
				return true;
			}
			return false;
		}

		Offset += 8 + static_cast<int32>((ChunkSize + 1u) & ~1u);
	}

	return false;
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
	case Battleship::ESoundCue::OceanAmbient:   DurationSec = 0.80f; break;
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
			const float Env = FMath::Sin(PI * NormT);
			WaveSample = NextNoise() * Env * 0.22f;
			break;
		}
		}

		const int32 Quantized = FMath::Clamp(FMath::RoundToInt(WaveSample * 26000.0f), -32767, 32767);
		OutSamples[Idx] = static_cast<int16>(Quantized);
	}
}

void ABattleshipBoardActor::PlayNavalSoundCue(Battleship::ESoundCue InCue, const FVector& InWorldLocation)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const int32 CueKey = static_cast<int32>(InCue);
	const double NowSec = World->GetTimeSeconds();
	if (const double* LastPlayed = LastCuePlayTimestamp.Find(CueKey))
	{
		if ((NowSec - *LastPlayed) < 0.05)
		{
			return;
		}
	}
	LastCuePlayTimestamp.Add(CueKey, NowSec);

	if (USoundWave* ImportedWave = TryLoadSoundWaveAsset(InCue))
	{
		UGameplayStatics::PlaySoundAtLocation(this, ImportedWave, InWorldLocation);
		return;
	}

	TArray<uint8> WavPcmData;
	int32 WavSampleRate = 22050;
	int32 WavChannels = 1;
	if (TryLoadWavFilePCM(InCue, WavPcmData, WavSampleRate, WavChannels))
	{
		USoundWaveProcedural* WavProcedural = NewObject<USoundWaveProcedural>(GetTransientPackage());
		WavProcedural->SetSampleRate(WavSampleRate);
		WavProcedural->NumChannels = WavChannels;
		WavProcedural->Duration = static_cast<float>(WavPcmData.Num())
			/ static_cast<float>(FMath::Max(WavSampleRate * WavChannels * 2, 1));
		WavProcedural->SoundGroup = SOUNDGROUP_Effects;
		WavProcedural->bLooping = false;
		WavProcedural->QueueAudio(WavPcmData.GetData(), WavPcmData.Num());
		UGameplayStatics::PlaySoundAtLocation(this, WavProcedural, InWorldLocation);
		return;
	}

	constexpr int32 ProceduralSampleRate = 22050;
	TArray<int16> GeneratedSamples;
	GenerateProceduralCuePCM(InCue, GeneratedSamples, ProceduralSampleRate);
	if (GeneratedSamples.Num() > 0)
	{
		USoundWaveProcedural* ProceduralWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
		ProceduralWave->SetSampleRate(ProceduralSampleRate);
		ProceduralWave->NumChannels = 1;
		ProceduralWave->Duration = static_cast<float>(GeneratedSamples.Num()) / static_cast<float>(ProceduralSampleRate);
		ProceduralWave->SoundGroup = SOUNDGROUP_Effects;
		ProceduralWave->bLooping = false;
		ProceduralWave->QueueAudio(
			reinterpret_cast<const uint8*>(GeneratedSamples.GetData()),
			GeneratedSamples.Num() * static_cast<int32>(sizeof(int16)));
		UGameplayStatics::PlaySoundAtLocation(this, ProceduralWave, InWorldLocation);
	}
}

void ABattleshipBoardActor::PlaySoundCueByIndex(int32 InCueIndex)
{
	const int32 ClampedIndex = FMath::Clamp(InCueIndex, 0, 7);
	PlayNavalSoundCue(static_cast<Battleship::ESoundCue>(ClampedIndex), GetActorLocation());
}
