#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/BattleshipTypes.h"
#include "BattleshipShipActor.generated.h"

class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

UCLASS()
class BATTLESHIP_API ABattleshipShipActor : public AActor
{
	GENERATED_BODY()

public:
	static constexpr int32 MaxMarkers = 32;

	ABattleshipShipActor();

	virtual void Tick(float DeltaTime) override;

	void InitializeShip(
		Battleship::EShipType InShipType,
		Battleship::EOrientation InOrientation,
		float InCellWorldSize,
		int32 InOwnerSlot,
		bool bInPreviewMode = false);

	void SetPreviewState(bool bInPreview, bool bInPlacementValid);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Ship")
	void SetHighlightTint(const FLinearColor& InTintColor, bool bEnableHighlight);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Ship")
	void StartSinkingAnimation();

	UFUNCTION(BlueprintPure, Category = "Battleship|Ship")
	bool IsSinking() const { return bIsSinking; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Ship")
	bool HasCompletedSinking() const { return bSinkingComplete; }

	int32 ImportCustomHullObjData(const ANSICHAR* ObjText);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Ship")
	int32 ParseBoundedDeckMarkers(const TArray<FString>& Lines);

	Battleship::EShipType GetShipType() const { return ShipType; }
	Battleship::EOrientation GetOrientation() const { return Orientation; }
	int32 GetOwnerSlot() const { return OwnerSlot; }
	int32 GetDeckMarkerCount() const { return DeckMarkerCount; }
	FBox GetImportedHullBounds() const { return CustomHullBounds; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Ship")
	TObjectPtr<UStaticMesh> CustomShipMeshOverride;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Ship")
	float SinkingDurationSeconds = 2.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Ship")
	float SinkingRollDegrees = 32.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Ship")
	float SinkingBowDownPitchDegrees = 25.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Ship")
	float SinkingSubmergeDepth = 175.0f;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Ship")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Ship")
	TObjectPtr<USceneComponent> ShipPivot;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CubeShapeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CylinderShapeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> ConeShapeMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> BaseShapeMaterial;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ShipMeshParts;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> PartMaterials;

private:
	void ClearShipMeshParts();
	UStaticMesh* TryLoadImportedShipMesh(Battleship::EShipType InType) const;
	void TryLoadDiskHullMetadata(Battleship::EShipType InType);
	UStaticMeshComponent* AddShapePart(
		const FName& PartName,
		UStaticMesh* InMesh,
		const FVector& RelativePos,
		const FRotator& RelativeRot,
		const FVector& RelativeScale3D,
		const FLinearColor& PartColor);
	void ApplyTintToAllParts(const FLinearColor& InColor);

	Battleship::EShipType ShipType = Battleship::EShipType::Destroyer;
	Battleship::EOrientation Orientation = Battleship::EOrientation::Horizontal;
	float CellWorldSize = 120.0f;
	int32 OwnerSlot = 0;

	bool bIsPreview = false;
	bool bIsPlacementValid = true;
	bool bIsHighlighted = false;
	bool bIsSinking = false;
	bool bSinkingComplete = false;
	float SinkingElapsedSeconds = 0.0f;
	float IdleWavePhase = 0.0f;
	FLinearColor PrimaryHullColor = FLinearColor(0.32f, 0.36f, 0.40f, 1.0f);
	FLinearColor ActiveHighlightColor = FLinearColor(0.85f, 0.78f, 0.25f, 1.0f);

	FVector ParsedHullVerts[256];
	int32 ParsedHullVertCount = 0;
	FBox CustomHullBounds = FBox(EForceInit::ForceInit);

	FVector DeckMarkers[MaxMarkers];
	int32 DeckMarkerCount = 0;
};
