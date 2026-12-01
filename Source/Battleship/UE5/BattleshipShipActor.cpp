#include "BattleshipShipActor.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/ConstructorHelpers.h"
#include <cstdio>
#include <cstring>

namespace
{
FLinearColor GetCommanderHullColor(int32 InSlot)
{
	static const FLinearColor SlotPalette[Battleship::MAX_PLAYERS] = {
		FLinearColor(0.30f, 0.36f, 0.42f, 1.0f),
		FLinearColor(0.42f, 0.31f, 0.30f, 1.0f),
		FLinearColor(0.28f, 0.40f, 0.34f, 1.0f),
		FLinearColor(0.40f, 0.37f, 0.27f, 1.0f),
		FLinearColor(0.35f, 0.31f, 0.43f, 1.0f),
		FLinearColor(0.27f, 0.39f, 0.42f, 1.0f),
		FLinearColor(0.43f, 0.34f, 0.28f, 1.0f),
		FLinearColor(0.36f, 0.36f, 0.38f, 1.0f)
	};

	const int32 WrappedSlot = ((InSlot % Battleship::MAX_PLAYERS) + Battleship::MAX_PLAYERS) % Battleship::MAX_PLAYERS;
	return SlotPalette[WrappedSlot];
}

const TCHAR* GetShipObjFilename(Battleship::EShipType InType)
{
	switch (InType)
	{
	case Battleship::EShipType::Carrier:    return TEXT("Carrier.obj");
	case Battleship::EShipType::Battleship: return TEXT("Battleship.obj");
	case Battleship::EShipType::Cruiser:    return TEXT("Cruiser.obj");
	case Battleship::EShipType::Submarine:  return TEXT("Submarine.obj");
	case Battleship::EShipType::Destroyer:
	default:                                return TEXT("Destroyer.obj");
	}
}
}

ABattleshipShipActor::ABattleshipShipActor()
{
	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	ShipPivot = CreateDefaultSubobject<USceneComponent>(TEXT("ShipPivot"));
	ShipPivot->SetupAttachment(SceneRoot);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube"));
	if (CubeFinder.Succeeded())
	{
		CubeShapeMesh = CubeFinder.Object;
	}

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder"));
	if (CylinderFinder.Succeeded())
	{
		CylinderShapeMesh = CylinderFinder.Object;
	}

	static ConstructorHelpers::FObjectFinder<UStaticMesh> ConeFinder(TEXT("/Engine/BasicShapes/Cone"));
	if (ConeFinder.Succeeded())
	{
		ConeShapeMesh = ConeFinder.Object;
	}

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial"));
	if (MatFinder.Succeeded())
	{
		BaseShapeMaterial = MatFinder.Object;
	}

	IdleWavePhase = FMath::FRandRange(0.0f, 2.0f * PI);
	FMemory::Memzero(ParsedHullVerts, sizeof(ParsedHullVerts));
	FMemory::Memzero(DeckMarkers, sizeof(DeckMarkers));
}

void ABattleshipShipActor::ClearShipMeshParts()
{
	for (UStaticMeshComponent* Comp : ShipMeshParts)
	{
		if (Comp)
		{
			Comp->DestroyComponent();
		}
	}
	ShipMeshParts.Empty();
	PartMaterials.Empty();
}

UStaticMesh* ABattleshipShipActor::TryLoadImportedShipMesh(Battleship::EShipType InType) const
{
	if (CustomShipMeshOverride)
	{
		return CustomShipMeshOverride;
	}

	FString AssetPath;
	switch (InType)
	{
	case Battleship::EShipType::Carrier:
		AssetPath = TEXT("/Game/Meshes/SM_Carrier");
		break;
	case Battleship::EShipType::Battleship:
		AssetPath = TEXT("/Game/Meshes/SM_Battleship");
		break;
	case Battleship::EShipType::Cruiser:
		AssetPath = TEXT("/Game/Meshes/SM_Cruiser");
		break;
	case Battleship::EShipType::Submarine:
		AssetPath = TEXT("/Game/Meshes/SM_Submarine");
		break;
	case Battleship::EShipType::Destroyer:
	default:
		AssetPath = TEXT("/Game/Meshes/SM_Destroyer");
		break;
	}

	if (FPackageName::DoesPackageExist(AssetPath))
	{
		const FString ObjectPath = AssetPath + TEXT(".") + FPackageName::GetShortName(AssetPath);
		return LoadObject<UStaticMesh>(nullptr, *ObjectPath);
	}

	return nullptr;
}

int32 ABattleshipShipActor::ImportCustomHullObjData(const ANSICHAR* ObjText)
{
	if (!ObjText)
	{
		return 0;
	}

	int32 VertCount = 0;
	const ANSICHAR* Cursor = ObjText;
	while (*Cursor != '\0')
	{
		while (*Cursor == ' ' || *Cursor == '\t' || *Cursor == '\r')
		{
			++Cursor;
		}

		if (Cursor[0] == 'v' && (Cursor[1] == ' ' || Cursor[1] == '\t'))
		{
			float VX = 0.0f;
			float VY = 0.0f;
			float VZ = 0.0f;
			if (std::sscanf(Cursor + 2, "%f %f %f", &VX, &VY, &VZ) == 3)
			{
				ParsedHullVerts[VertCount++] = FVector(VX, VZ, VY) * CellWorldSize;
			}
		}

		while (*Cursor != '\0' && *Cursor != '\n')
		{
			++Cursor;
		}
		if (*Cursor == '\n')
		{
			++Cursor;
		}
	}

	ParsedHullVertCount = VertCount;
	if (VertCount > 0)
	{
		CustomHullBounds = FBox(ParsedHullVerts, VertCount);
	}

	return VertCount;
}

int32 ABattleshipShipActor::ParseBoundedDeckMarkers(const TArray<FString>& Lines)
{
	int32 MarkerCount = 0;
	for (const FString& RawLine : Lines)
	{
		if (MarkerCount >= MaxMarkers)
		{
			break;
		}

		FString TrimmedLine = RawLine.TrimStartAndEnd();
		if (TrimmedLine.StartsWith(TEXT("v ")))
		{
			TArray<FString> Tokens;
			TrimmedLine.ParseIntoArrayWS(Tokens);
			if (Tokens.Num() >= 4 && MarkerCount < MaxMarkers)
			{
				const float MX = FCString::Atof(*Tokens[1]);
				const float MY = FCString::Atof(*Tokens[2]);
				const float MZ = FCString::Atof(*Tokens[3]);
				if (MY > 0.18f)
				{
					DeckMarkers[MarkerCount++] = FVector(MX, MZ, MY) * CellWorldSize;
				}
			}
		}
	}

	DeckMarkerCount = MarkerCount;
	return MarkerCount;
}

void ABattleshipShipActor::TryLoadDiskHullMetadata(Battleship::EShipType InType)
{
	const FString StandardObjPath = FPaths::Combine(
		FPaths::ProjectContentDir(),
		TEXT("Meshes"),
		GetShipObjFilename(InType));

	TArray<FString> ObjLines;
	if (FPaths::FileExists(StandardObjPath) && FFileHelper::LoadFileToStringArray(ObjLines, *StandardObjPath))
	{
		ParseBoundedDeckMarkers(ObjLines);
	}

	const FString CustomHullPath = FPaths::Combine(
		FPaths::ProjectContentDir(),
		TEXT("Meshes"),
		TEXT("Custom"),
		GetShipObjFilename(InType));

	FString CustomObjSource;
	if (FPaths::FileExists(CustomHullPath) && FFileHelper::LoadFileToString(CustomObjSource, *CustomHullPath))
	{
		ImportCustomHullObjData(TCHAR_TO_UTF8(*CustomObjSource));
	}
}

UStaticMeshComponent* ABattleshipShipActor::AddShapePart(
	const FName& PartName,
	UStaticMesh* InMesh,
	const FVector& RelativePos,
	const FRotator& RelativeRot,
	const FVector& RelativeScale3D,
	const FLinearColor& PartColor)
{
	if (!InMesh || !ShipPivot)
	{
		return nullptr;
	}

	UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, PartName);
	Comp->SetupAttachment(ShipPivot);
	Comp->SetStaticMesh(InMesh);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->SetRelativeLocation(RelativePos);
	Comp->SetRelativeRotation(RelativeRot);
	Comp->SetRelativeScale3D(RelativeScale3D);
	Comp->RegisterComponent();

	UMaterialInstanceDynamic* MID = nullptr;
	if (BaseShapeMaterial)
	{
		MID = UMaterialInstanceDynamic::Create(BaseShapeMaterial, this);
		Comp->SetMaterial(0, MID);
	}
	else
	{
		MID = Comp->CreateAndSetMaterialInstanceDynamic(0);
	}

	if (MID)
	{
		MID->SetVectorParameterValue(TEXT("Color"), PartColor);
		MID->SetVectorParameterValue(TEXT("BaseColor"), PartColor);
		PartMaterials.Add(MID);
	}

	ShipMeshParts.Add(Comp);
	return Comp;
}

void ABattleshipShipActor::InitializeShip(
	Battleship::EShipType InShipType,
	Battleship::EOrientation InOrientation,
	float InCellWorldSize,
	int32 InOwnerSlot,
	bool bInPreviewMode)
{
	ShipType = InShipType;
	Orientation = InOrientation;
	CellWorldSize = FMath::Max(InCellWorldSize, 20.0f);
	OwnerSlot = InOwnerSlot;
	bIsPreview = bInPreviewMode;
	bIsHighlighted = false;
	bIsSinking = false;
	bSinkingComplete = false;
	SinkingElapsedSeconds = 0.0f;

	ClearShipMeshParts();
	SetActorHiddenInGame(false);
	TryLoadDiskHullMetadata(ShipType);

	const float YawDeg = (Orientation == Battleship::EOrientation::Vertical) ? 90.0f : 0.0f;
	ShipPivot->SetRelativeLocationAndRotation(FVector::ZeroVector, FRotator(0.0f, YawDeg, 0.0f));

	PrimaryHullColor = GetCommanderHullColor(OwnerSlot);
	const FLinearColor DeckColor = PrimaryHullColor * 0.78f;
	const FLinearColor SuperstructureColor = PrimaryHullColor * 1.18f;
	const FLinearColor TurretColor = FLinearColor(0.20f, 0.22f, 0.25f, 1.0f);

	const int32 CellLength = Battleship::GetShipLength(ShipType);
	const float FullLength = static_cast<float>(CellLength) * CellWorldSize * 0.88f;
	const float UnitScale = 0.01f;

	if (UStaticMesh* ImportedMesh = TryLoadImportedShipMesh(ShipType))
	{
		const FBox BoundingBox = ImportedMesh->GetBoundingBox();
		const FVector MeshSize = BoundingBox.GetSize();
		const float ClampedMeshLen = FMath::Max(static_cast<float>(MeshSize.X), 1.0f);
		const float UniformScale = FullLength / ClampedMeshLen;
		AddShapePart(
			TEXT("ImportedShipHull"),
			ImportedMesh,
			FVector(0.0f, 0.0f, 8.0f),
			FRotator::ZeroRotator,
			FVector(UniformScale),
			PrimaryHullColor);
	}
	else
	{
		switch (ShipType)
		{
		case Battleship::EShipType::Carrier:
		{
			AddShapePart(
				TEXT("CarrierHull"),
				CubeShapeMesh,
				FVector(0.0f, 0.0f, CellWorldSize * 0.12f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.92f * UnitScale, CellWorldSize * 0.54f * UnitScale, CellWorldSize * 0.24f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("CarrierFlightDeck"),
				CubeShapeMesh,
				FVector(0.0f, 0.0f, CellWorldSize * 0.27f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.99f * UnitScale, CellWorldSize * 0.76f * UnitScale, CellWorldSize * 0.07f * UnitScale),
				DeckColor);

			AddShapePart(
				TEXT("CarrierIsland"),
				CubeShapeMesh,
				FVector(-FullLength * 0.12f, CellWorldSize * 0.24f, CellWorldSize * 0.43f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.20f * UnitScale, CellWorldSize * 0.18f * UnitScale, CellWorldSize * 0.26f * UnitScale),
				SuperstructureColor);

			AddShapePart(
				TEXT("CarrierRadarMast"),
				CylinderShapeMesh,
				FVector(-FullLength * 0.14f, CellWorldSize * 0.24f, CellWorldSize * 0.64f),
				FRotator::ZeroRotator,
				FVector(CellWorldSize * 0.06f * UnitScale, CellWorldSize * 0.06f * UnitScale, CellWorldSize * 0.18f * UnitScale),
				TurretColor);
			break;
		}

		case Battleship::EShipType::Battleship:
		{
			AddShapePart(
				TEXT("BattleshipHull"),
				CubeShapeMesh,
				FVector(-FullLength * 0.03f, 0.0f, CellWorldSize * 0.13f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.88f * UnitScale, CellWorldSize * 0.58f * UnitScale, CellWorldSize * 0.26f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("BattleshipProw"),
				ConeShapeMesh,
				FVector(FullLength * 0.44f, 0.0f, CellWorldSize * 0.14f),
				FRotator(-90.0f, 0.0f, 0.0f),
				FVector(CellWorldSize * 0.26f * UnitScale, CellWorldSize * 0.56f * UnitScale, FullLength * 0.16f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("BattleshipSuperstructure"),
				CubeShapeMesh,
				FVector(-FullLength * 0.04f, 0.0f, CellWorldSize * 0.36f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.30f * UnitScale, CellWorldSize * 0.36f * UnitScale, CellWorldSize * 0.22f * UnitScale),
				SuperstructureColor);

			const float TurretOffsets[3] = { FullLength * 0.26f, -FullLength * 0.27f, FullLength * 0.13f };
			const float TurretHeights[3] = { CellWorldSize * 0.30f, CellWorldSize * 0.30f, CellWorldSize * 0.36f };
			for (int32 Idx = 0; Idx < 3; ++Idx)
			{
				AddShapePart(
					*FString::Printf(TEXT("BattleshipTurret_%d"), Idx),
					CylinderShapeMesh,
					FVector(TurretOffsets[Idx], 0.0f, TurretHeights[Idx]),
					FRotator::ZeroRotator,
					FVector(CellWorldSize * 0.26f * UnitScale, CellWorldSize * 0.26f * UnitScale, CellWorldSize * 0.11f * UnitScale),
					TurretColor);

				const float BarrelDir = (Idx == 1) ? -1.0f : 1.0f;
				AddShapePart(
					*FString::Printf(TEXT("BattleshipBarrel_%d"), Idx),
					CubeShapeMesh,
					FVector(TurretOffsets[Idx] + BarrelDir * CellWorldSize * 0.18f, 0.0f, TurretHeights[Idx] + CellWorldSize * 0.02f),
					FRotator::ZeroRotator,
					FVector(CellWorldSize * 0.28f * UnitScale, CellWorldSize * 0.09f * UnitScale, CellWorldSize * 0.04f * UnitScale),
					TurretColor);
			}
			break;
		}

		case Battleship::EShipType::Cruiser:
		{
			AddShapePart(
				TEXT("CruiserHull"),
				CubeShapeMesh,
				FVector(0.0f, 0.0f, CellWorldSize * 0.11f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.90f * UnitScale, CellWorldSize * 0.48f * UnitScale, CellWorldSize * 0.22f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("CruiserBridge"),
				CubeShapeMesh,
				FVector(FullLength * 0.04f, 0.0f, CellWorldSize * 0.30f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.28f * UnitScale, CellWorldSize * 0.30f * UnitScale, CellWorldSize * 0.18f * UnitScale),
				SuperstructureColor);

			AddShapePart(
				TEXT("CruiserFunnel"),
				CylinderShapeMesh,
				FVector(-FullLength * 0.10f, 0.0f, CellWorldSize * 0.44f),
				FRotator(-10.0f, 0.0f, 0.0f),
				FVector(CellWorldSize * 0.14f * UnitScale, CellWorldSize * 0.14f * UnitScale, CellWorldSize * 0.20f * UnitScale),
				DeckColor);

			AddShapePart(
				TEXT("CruiserForeTurret"),
				CylinderShapeMesh,
				FVector(FullLength * 0.28f, 0.0f, CellWorldSize * 0.26f),
				FRotator::ZeroRotator,
				FVector(CellWorldSize * 0.22f * UnitScale, CellWorldSize * 0.22f * UnitScale, CellWorldSize * 0.09f * UnitScale),
				TurretColor);
			break;
		}

		case Battleship::EShipType::Submarine:
		{
			AddShapePart(
				TEXT("SubmarinePressureHull"),
				CylinderShapeMesh,
				FVector(0.0f, 0.0f, CellWorldSize * 0.10f),
				FRotator(90.0f, 0.0f, 0.0f),
				FVector(CellWorldSize * 0.38f * UnitScale, CellWorldSize * 0.38f * UnitScale, FullLength * 0.78f * UnitScale),
				DeckColor);

			AddShapePart(
				TEXT("SubmarineBowCone"),
				ConeShapeMesh,
				FVector(FullLength * 0.43f, 0.0f, CellWorldSize * 0.10f),
				FRotator(-90.0f, 0.0f, 0.0f),
				FVector(CellWorldSize * 0.38f * UnitScale, CellWorldSize * 0.38f * UnitScale, FullLength * 0.18f * UnitScale),
				DeckColor);

			AddShapePart(
				TEXT("SubmarineSail"),
				CubeShapeMesh,
				FVector(FullLength * 0.08f, 0.0f, CellWorldSize * 0.30f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.22f * UnitScale, CellWorldSize * 0.16f * UnitScale, CellWorldSize * 0.24f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("SubmarinePeriscope"),
				CylinderShapeMesh,
				FVector(FullLength * 0.10f, 0.0f, CellWorldSize * 0.47f),
				FRotator::ZeroRotator,
				FVector(CellWorldSize * 0.04f * UnitScale, CellWorldSize * 0.04f * UnitScale, CellWorldSize * 0.14f * UnitScale),
				TurretColor);
			break;
		}

		case Battleship::EShipType::Destroyer:
		default:
		{
			AddShapePart(
				TEXT("DestroyerHull"),
				CubeShapeMesh,
				FVector(-FullLength * 0.04f, 0.0f, CellWorldSize * 0.10f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.84f * UnitScale, CellWorldSize * 0.42f * UnitScale, CellWorldSize * 0.20f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("DestroyerBow"),
				ConeShapeMesh,
				FVector(FullLength * 0.42f, 0.0f, CellWorldSize * 0.10f),
				FRotator(-90.0f, 0.0f, 0.0f),
				FVector(CellWorldSize * 0.20f * UnitScale, CellWorldSize * 0.42f * UnitScale, FullLength * 0.18f * UnitScale),
				PrimaryHullColor);

			AddShapePart(
				TEXT("DestroyerBridge"),
				CubeShapeMesh,
				FVector(FullLength * 0.05f, 0.0f, CellWorldSize * 0.26f),
				FRotator::ZeroRotator,
				FVector(FullLength * 0.28f * UnitScale, CellWorldSize * 0.26f * UnitScale, CellWorldSize * 0.16f * UnitScale),
				SuperstructureColor);

			AddShapePart(
				TEXT("DestroyerForeGun"),
				CylinderShapeMesh,
				FVector(FullLength * 0.27f, 0.0f, CellWorldSize * 0.23f),
				FRotator::ZeroRotator,
				FVector(CellWorldSize * 0.18f * UnitScale, CellWorldSize * 0.18f * UnitScale, CellWorldSize * 0.08f * UnitScale),
				TurretColor);
			break;
		}
		}
	}

	if (bIsPreview)
	{
		SetPreviewState(true, bIsPlacementValid);
	}
}

void ABattleshipShipActor::SetPreviewState(bool bInPreview, bool bInPlacementValid)
{
	bIsPreview = bInPreview;
	bIsPlacementValid = bInPlacementValid;

	if (bIsPreview)
	{
		const FLinearColor PreviewColor = bIsPlacementValid
			? FLinearColor(0.12f, 0.85f, 0.32f, 0.65f)
			: FLinearColor(0.92f, 0.16f, 0.14f, 0.65f);
		ApplyTintToAllParts(PreviewColor);
	}
	else if (bIsHighlighted)
	{
		ApplyTintToAllParts(ActiveHighlightColor);
	}
	else
	{
		ApplyTintToAllParts(PrimaryHullColor);
	}
}

void ABattleshipShipActor::SetHighlightTint(const FLinearColor& InTintColor, bool bEnableHighlight)
{
	bIsHighlighted = bEnableHighlight;
	ActiveHighlightColor = InTintColor;

	if (!bIsSinking && !bIsPreview)
	{
		ApplyTintToAllParts(bIsHighlighted ? ActiveHighlightColor : PrimaryHullColor);
	}
}

void ABattleshipShipActor::ApplyTintToAllParts(const FLinearColor& InColor)
{
	for (UMaterialInstanceDynamic* MID : PartMaterials)
	{
		if (MID)
		{
			MID->SetVectorParameterValue(TEXT("Color"), InColor);
			MID->SetVectorParameterValue(TEXT("BaseColor"), InColor);
		}
	}
}

void ABattleshipShipActor::StartSinkingAnimation()
{
	if (bIsSinking || bSinkingComplete)
	{
		return;
	}

	bIsSinking = true;
	SinkingElapsedSeconds = 0.0f;
}

void ABattleshipShipActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (!ShipPivot)
	{
		return;
	}

	const float BaseYaw = (Orientation == Battleship::EOrientation::Vertical) ? 90.0f : 0.0f;

	if (bIsSinking)
	{
		SinkingElapsedSeconds += DeltaTime;
		const float EffectiveDuration = FMath::Max(SinkingDurationSeconds, 0.1f);
		const float RawAlpha = FMath::Clamp(SinkingElapsedSeconds / EffectiveDuration, 0.0f, 1.0f);
		const float SmoothAlpha = FMath::SmoothStep(0.0f, 1.0f, RawAlpha);
		const float SubmergeAlpha = FMath::Pow(RawAlpha, 1.35f);

		const float CurrentRoll = FMath::Lerp(0.0f, SinkingRollDegrees, SmoothAlpha);
		const float CurrentPitch = FMath::Lerp(0.0f, -SinkingBowDownPitchDegrees, SmoothAlpha);
		const float CurrentZ = FMath::Lerp(0.0f, -SinkingSubmergeDepth, SubmergeAlpha);

		ShipPivot->SetRelativeLocationAndRotation(
			FVector(0.0f, 0.0f, CurrentZ),
			FRotator(CurrentPitch, BaseYaw, CurrentRoll));

		const FLinearColor SinkingTint = FLinearColor::LerpUsingHSV(
			PrimaryHullColor,
			FLinearColor(0.09f, 0.10f, 0.11f, 1.0f),
			SmoothAlpha * 0.85f);
		ApplyTintToAllParts(SinkingTint);

		if (RawAlpha >= 1.0f)
		{
			bIsSinking = false;
			bSinkingComplete = true;
			SetActorHiddenInGame(true);
		}
		return;
	}

	if (!bSinkingComplete && !bIsPreview)
	{
		IdleWavePhase += DeltaTime * 1.75f;
		const float GentleRoll = FMath::Sin(IdleWavePhase) * 1.6f;
		const float GentlePitch = FMath::Cos(IdleWavePhase * 0.8f) * 0.9f;
		const float GentleHeave = FMath::Sin(IdleWavePhase * 1.2f) * 2.2f;

		ShipPivot->SetRelativeLocationAndRotation(
			FVector(0.0f, 0.0f, GentleHeave),
			FRotator(GentlePitch, BaseYaw, GentleRoll));
	}
}
