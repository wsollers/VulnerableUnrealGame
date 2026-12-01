#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/BattleshipBoard.h"
#include "Core/BattleshipTypes.h"
#include "BattleshipBoardActor.generated.h"

class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USoundWave;
class ABattleshipShipActor;
class ABattleshipExplosionActor;

UCLASS()
class BATTLESHIP_API ABattleshipBoardActor : public AActor
{
	GENERATED_BODY()

public:
	ABattleshipBoardActor();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;

	void InitializeBoard(
		int32 InWidth,
		int32 InHeight,
		int32 InOwnerSlot,
		bool bInOwnFleetBoard,
		bool bInSharedArena);

	void ClearDynamicVisuals();

	void SyncFromBoardState(
		const Battleship::BattleshipBoard& InBoard,
		uint8 InViewerSlot,
		bool bInRevealAll = false);

	void HandleShotImpact(const Battleship::ShotRecord& InRecord);

	ABattleshipExplosionActor* SpawnExplosionAtCell(
		Battleship::GridCoord InCoord,
		bool bInWaterSplash,
		float InIntensityScale = 1.0f);

	void UpdatePlacementPreview(
		Battleship::EShipType InShipType,
		Battleship::GridCoord InOrigin,
		Battleship::EOrientation InOrientation,
		bool bInValid,
		bool bInVisible);

	void SetHoveredCell(Battleship::GridCoord InCoord, bool bInVisible);

	bool WorldToGridCoord(const FVector& InWorldLocation, Battleship::GridCoord& OutCoord) const;
	FVector GridCoordToWorld(Battleship::GridCoord InCoord, float InZOffset = 0.0f) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Board")
	bool WorldLocationToGrid(const FVector& InWorldLocation, int32& OutGridX, int32& OutGridY) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Board")
	FVector GridToWorldLocation(int32 InGridX, int32 InGridY, float InZOffset = 0.0f) const;

	void PlayNavalSoundCue(Battleship::ESoundCue InCue, const FVector& InWorldLocation);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Audio")
	void PlaySoundCueByIndex(int32 InCueIndex);

	void SetOwningPlayerSlot(int32 InSlot) { OwningPlayerSlot = InSlot; }
	int32 GetOwningPlayerSlot() const { return OwningPlayerSlot; }
	int32 GetGridWidth() const { return GridWidth; }
	int32 GetGridHeight() const { return GridHeight; }
	bool IsOwnFleetBoard() const { return bIsOwnFleetBoard; }
	bool IsSharedArenaBoard() const { return bIsSharedArena; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	float CellWorldSize = 120.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	int32 GridWidth = Battleship::STANDARD_GRID_SIZE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	int32 GridHeight = Battleship::STANDARD_GRID_SIZE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	int32 OwningPlayerSlot = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	bool bIsOwnFleetBoard = true;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	bool bIsSharedArena = false;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	TObjectPtr<UStaticMeshComponent> OceanPlaneMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Board")
	TObjectPtr<UStaticMeshComponent> HoverCellMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PlaneShapeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CubeShapeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CylinderShapeMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> BaseShapeMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> OceanMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> HoverCellMaterial;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> GridTileMeshes;

	UPROPERTY()
	TMap<int32, TObjectPtr<UStaticMeshComponent>> BuoyMarkerMeshes;

	UPROPERTY()
	TMap<int32, TObjectPtr<ABattleshipShipActor>> SpawnedShipActors;

	UPROPERTY()
	TObjectPtr<ABattleshipShipActor> PlacementPreviewActor;

private:
	void RebuildGridTiles();
	void SpawnOrUpdateBuoy(Battleship::GridCoord InCoord, Battleship::ECellState InCellState);
	ABattleshipShipActor* SpawnOrFindShipActor(const Battleship::ShipInstance& InShip);
	int32 MakeShipKey(uint8 InOwnerSlot, Battleship::EShipType InType) const;
	UMaterialInstanceDynamic* CreateTintedMaterial(UStaticMeshComponent* InTargetMesh, const FLinearColor& InColor);
	USoundWave* TryLoadSoundWaveAsset(Battleship::ESoundCue InCue) const;
	bool TryLoadWavFilePCM(Battleship::ESoundCue InCue, TArray<uint8>& OutPcmData, int32& OutSampleRate, int32& OutChannels) const;
	void GenerateProceduralCuePCM(Battleship::ESoundCue InCue, TArray<int16>& OutSamples, int32 InSampleRate) const;

	float OceanWaveTime = 0.0f;
	TMap<int32, double> LastCuePlayTimestamp;
};
