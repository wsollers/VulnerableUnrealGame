#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "BattleshipUE5Types.h"
#include "BattleshipHUD.generated.h"

class UBattleshipP2PSubsystem;
class UFont;

UCLASS()
class BATTLESHIP_API ABattleshipHUD : public AHUD
{
	GENERATED_BODY()

public:
	ABattleshipHUD();

	virtual void DrawHUD() override;
	virtual void NotifyHitBoxClick(FName BoxName) override;

	FString FormatCombatFeedEntry(const ANSICHAR* RawFeedMessage) const;
	FString FormatCommanderScoreRow(int32 Rank, const ANSICHAR* CallsignUtf8, int32 Ships, int32 Hits) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|HUD")
	void DispatchHudQuickMacro(const FString& MacroString);

	UFUNCTION(BlueprintCallable, Category = "Battleship|HUD")
	void ExecuteAllowedCameraPreset(int32 PresetId);

	UFUNCTION(BlueprintCallable, Category = "Battleship|HUD")
	void SetHudSelectedTargetSlot(int32 InTargetSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|HUD")
	int32 GetHudSelectedTargetSlot() const { return HudSelectedTargetSlot; }

	UFUNCTION(BlueprintPure, Category = "Battleship|HUD")
	bool IsHudPlacementVertical() const { return bHudPlacementVertical; }

	UFUNCTION(BlueprintPure, Category = "Battleship|HUD")
	int32 GetHudSelectedShipTypeIndex() const { return HudSelectedShipTypeIndex; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|HUD")
	FString LocalCommanderCallsign = TEXT("Commander");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|HUD")
	int32 DefaultHostPort = 27777;

private:
	UBattleshipP2PSubsystem* ResolveP2PSubsystem() const;
	UFont* ResolveHudFont(bool bLargeTitle = false) const;
	void SyncWorldBoardActors(int32 InTargetOpponentSlot) const;
	void TriggerWorldSoundCue(int32 InCueIndex) const;
	void SyncPeerFeedAndMacros();

	void DrawPanelFrame(
		float InX,
		float InY,
		float InWidth,
		float InHeight,
		const FLinearColor& InFillColor,
		const FLinearColor& InBorderColor);

	void DrawInteractiveButton(
		FName InBoxName,
		const FString& InLabel,
		float InX,
		float InY,
		float InWidth,
		float InHeight,
		const FLinearColor& InFillColor,
		const FLinearColor& InBorderColor,
		const FLinearColor& InTextColor = FLinearColor::White,
		float InTextScale = 1.0f);

	void DrawTopStatusBanner(UBattleshipP2PSubsystem* InSubsystem, float InScreenW);
	void DrawLobbyPanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH);
	void DrawPlacementPanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH);
	void DrawBattlePanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH);
	void DrawGameOverPanel(UBattleshipP2PSubsystem* InSubsystem, float InScreenW, float InScreenH);

	int32 SelectedLobbyRuleIndex = 0;
	int32 HudSelectedTargetSlot = 1;
	int32 HudSelectedShipTypeIndex = 0;
	int32 ActiveCameraPresetIndex = 0;
	bool bHudPlacementVertical = false;

	int32 ProcessedChatCount = 0;
	FString PendingPeerMacroCommand;
	FString LastHudBannerNotice;
	TArray<FString> CustomCombatFeedLines;
};
