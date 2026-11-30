#pragma once

enum ePortString : uint32_t {
    // PCOptions
    PS_DisplayMode = 0,
    PS_FrameRate,
    PS_Reflections,
    PS_VSync,
    PS_FullScreen,
    PS_Borderless,
    PS_Windowed,
    PS_Unlimited,
    PS_High,
    PS_Default,
    PS_DrawDistance,
    PS_Low,
    PS_Ultra,
    PS_HDRDisplay,
    PS_SmoothLOD,

    // Mods Manager
    PS_ModsFolderEmpty,
    PS_ModEnabled,
    PS_ModDisabled,
    PS_ModBuiltIn,
    PS_ModFiles,
    PS_ModMountedOnMap,
    PS_ModRows,
    PS_ModStrings,

    // Input templates
    PS_InputTemplatePrompt,
    PS_InputTemplateDefaultsPrompt,

    // OpenTDU options
    PS_OpenTDUOptions,
    PS_OpenTDUControlsHelp,
    PS_OpenTDUGameSettingsHelp,
    PS_OpenTDUVideoHelp,
    PS_Quality,
    PS_HDR,
    PS_HDRPaperWhite,
    PS_HDRPeakBrightness,
    PS_HDRHighlights,
    PS_SoftHighlights,
    PS_Auto,
    PS_Mods,
    PS_OpenTDUModsHelp,
    PS_ModStatus,

    // Custom Race
    PS_CustomRace,
    PS_CustomRaceEventType,
    PS_CustomRaceVehicleClass,
    PS_CustomRaceLaps,
    PS_CustomRaceOpponents,
    PS_CustomRacePrompt,
    PS_CustomRacePromptActive,
    PS_CustomRaceTraffic,
    PS_CustomRaceCops,
    PS_CustomRaceHelpActive,

    // OpenTDU controls (action labels match kInputActionBindings)
    PS_ActionHeadlights,
    PS_ActionIndicatorLeft,
    PS_ActionIndicatorRight,
    PS_ActionHazards,
    PS_ActionWalkForward,
    PS_ActionWalkBackward,
    PS_ActionWalkLeft,
    PS_ActionWalkRight,
    PS_ActionWalkRun,
    PS_ActionWalkCrouch,
    PS_ActionWalkInteract,
    PS_ActionWalkLookLeft,
    PS_ActionWalkLookRight,
    PS_ActionWalkLookUp,
    PS_ActionWalkLookDown,
    PS_ControlsVehicle,
    PS_ControlsWalkMode,

    // OpenTDU game settings
    PS_AlwaysWalkInInteriors,
    PS_CalibratedCustomPaint,
    PS_MaxVisiblePlayers,
    PS_RestartRequiredPrompt,

    PS_Count
};

const char *GetPortString( const ePortString id );
uint64_t GetPortStringHashcode( const ePortString id );
// Localized port string with that hashcode, or null if it is not one
const char *FindPortString( const uint64_t hashcode );
