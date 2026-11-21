#include "shared.h"
#include "opentdu_gameplay_settings.h"

#include "database/port_strings.h"
#include "flash/implementation/flash_player.h"
#include "game/first_person_mode.h"
#include "game/vehicle/vehicle_base.h"
#include "flash/modal_message_box.h"
#include "online/p2p_limits.h"
#include "player_data/opentdu_settings.h"
#include "tdu_instance.h"

#include <iterator>
#include <string>

bool OpenTDUGameplaySettings::Settings::operator==(
    const Settings &other ) const {
    return bAlwaysWalk == other.bAlwaysWalk &&
           bCalibratedCustomPaint == other.bCalibratedCustomPaint &&
           MaxVisiblePlayers == other.MaxVisiblePlayers;
}

OpenTDUGameplaySettings::Settings OpenTDUGameplaySettings::CaptureSettings() {
    Settings settings;
    settings.bAlwaysWalk = FirstPersonMode::bAlwaysWalk;
    settings.bCalibratedCustomPaint = VehicleBase::bCalibratedDeluxePaint;
    settings.MaxVisiblePlayers = OpenTDUSettings::GetMaxVisiblePlayers();
    return settings;
}

void OpenTDUGameplaySettings::RestoreSettings( const Settings &settings ) {
    FirstPersonMode::bAlwaysWalk = settings.bAlwaysWalk;
    VehicleBase::bCalibratedDeluxePaint = settings.bCalibratedCustomPaint;
    OpenTDUSettings::SetMaxVisiblePlayers( settings.MaxVisiblePlayers );
}

// 0 = retail pools (about 10 cars)
static constexpr int32_t kMaxVisiblePlayersChoices[] = { 0, 16, 24,
                                                         kP2PMaxPlayers };

static void OnRestartPromptAnswer( ePopupAnswer answer, void *, int32_t ) {
    if ( answer == ePopupAnswer::PA_Accept ) {
        TestDrive::RequestRestart();
    }
}


std::vector<OptionsTab>
OpenTDUGameplaySettings::buildTabs( FlashPlayer *pPlayer ) {
    std::vector<OptionsTab> tabs( 1 );
    OptionsTab &tab = tabs[0];

    char label[64] = {};
    pPlayer->getVariableAsString( "/:m_GameSettings", label );
    tab.Label = label;

    OptionsRow row;
    row.Type = eOptionsRowType::ORT_Checkbox;

    row.GetLabel = []() {
        return std::string( GetPortString( PS_AlwaysWalkInInteriors ) );
    };
    row.IsChecked = []() { return FirstPersonMode::bAlwaysWalk; };
    row.Step = []( int32_t ) {
        FirstPersonMode::bAlwaysWalk = !FirstPersonMode::bAlwaysWalk;
    };
    tab.Rows.push_back( row );

    row.GetLabel = []() {
        return std::string( GetPortString( PS_CalibratedCustomPaint ) );
    };
    row.IsChecked = []() { return VehicleBase::bCalibratedDeluxePaint; };
    row.Step = []( int32_t ) {
        VehicleBase::bCalibratedDeluxePaint =
            !VehicleBase::bCalibratedDeluxePaint;
    };
    tab.Rows.push_back( row );

    row = OptionsRow();
    row.Type = eOptionsRowType::ORT_Arrows;
    row.GetLabel = []() {
        return std::string( GetPortString( PS_MaxVisiblePlayers ) );
    };
    row.GetValue = []() {
        const int32_t value = OpenTDUSettings::GetMaxVisiblePlayers();
        return ( value == 0 ) ? std::string( GetPortString( PS_Default ) )
                              : std::to_string( value );
    };
    row.Step = []( int32_t direction ) {
        constexpr int32_t kNumChoices =
            int32_t( std::size( kMaxVisiblePlayersChoices ) );
        const int32_t current = OpenTDUSettings::GetMaxVisiblePlayers();
        int32_t index = 0;
        for ( int32_t i = 0; i < kNumChoices; i++ ) {
            if ( kMaxVisiblePlayersChoices[i] <= current ) {
                index = i;
            }
        }
        index =
            ( index + ( direction < 0 ? kNumChoices - 1 : 1 ) ) % kNumChoices;
        OpenTDUSettings::SetMaxVisiblePlayers(
            kMaxVisiblePlayersChoices[index] );
    };
    // -max_visible_players wins over the profile value
    row.IsEnabled = []() { return !gbMaxVisiblePlayersFromCmdLine; };
    tab.Rows.push_back( row );

    return tabs;
}

void OpenTDUGameplaySettings::open( OptionsWidgetPage &page,
                                    FlashPlayer *pPlayer ) {
    openedSettings = CaptureSettings();
    page.open(
        buildTabs( pPlayer ), [this]() { confirm(); }, [this]() { cancel(); } );
}

void OpenTDUGameplaySettings::confirm() {
    if ( CaptureSettings() == openedSettings ) {
        return;
    }
    OpenTDUSettings::Save();

    // The pools are sized at boot
    if ( !gbMaxVisiblePlayersFromCmdLine &&
         OpenTDUSettings::GetMaxVisiblePlayers() != gMaxVisiblePlayers ) {
        TestDrive::DisplayModalPrompt(
            true, GetPortStringHashcode( PS_RestartRequiredPrompt ), 0,
            OnRestartPromptAnswer, nullptr, nullptr, 0,
            GetPortString( PS_RestartRequiredPrompt ), true, false, MPT_Warning,
            gpFlashMessageBox );
    }
}

void OpenTDUGameplaySettings::cancel() { RestoreSettings( openedSettings ); }
