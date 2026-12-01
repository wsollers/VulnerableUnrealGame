#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BattleshipExplosionActor.generated.h"

class USceneComponent;
class UStaticMeshComponent;
class UPointLightComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

UCLASS()
class BATTLESHIP_API ABattleshipExplosionActor : public AActor
{
	GENERATED_BODY()

public:
	static constexpr int32 NUM_DEBRIS_PIECES = 8;

	ABattleshipExplosionActor();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|VFX")
	void InitializeEffect(bool bWaterSplash, float IntensityScale = 1.0f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|VFX")
	bool bIsWaterSplash = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|VFX")
	float TotalLifetimeSeconds = 1.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|VFX")
	float LightFlashDurationSeconds = 0.6f;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|VFX")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|VFX")
	TObjectPtr<UStaticMeshComponent> CoreSphereMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|VFX")
	TObjectPtr<UStaticMeshComponent> ShockwaveRingMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|VFX")
	TArray<TObjectPtr<UStaticMeshComponent>> DebrisMeshes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|VFX")
	TObjectPtr<UPointLightComponent> FlashLight;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> BaseShapeMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> CoreMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> ShockwaveMaterial;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> DebrisMaterials;

private:
	void SetupVisualState();

	TArray<FVector> DebrisPositions;
	TArray<FVector> DebrisVelocities;
	TArray<FRotator> DebrisAngularSpeeds;

	float ElapsedSeconds = 0.0f;
	float EffectScale = 1.0f;
	float InitialLightIntensity = 8000.0f;
	float BallisticGravity = 680.0f;
	bool bVisualStateInitialized = false;
};
