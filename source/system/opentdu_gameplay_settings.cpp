#include "shared.h"
#include "opentdu_gameplay_settings.h"

#include "database/port_strings.h"
#include "flash/implementation/flash_player.h"
#include "game/first_person_mode.h"
#include "game/vehicle/vehicle_base.h"
#include "player_data/opentdu_settings.h"

bool OpenTDUGameplaySettings::Settings::operator==(
    const Settings &other ) const {
    return bAlwaysWalk == other.bAlwaysWalk &&
           bCalibratedCustomPaint == other.bCalibratedCustomPaint;
}

OpenTDUGameplaySettings::Settings OpenTDUGameplaySettings::CaptureSettings() {
    Settings settings;
    settings.bAlwaysWalk = FirstPersonMode::bAlwaysWalk;
    settings.bCalibratedCustomPaint = VehicleBase::bCalibratedDeluxePaint;
    return settings;
}

void OpenTDUGameplaySettings::RestoreSettings( const Settings &settings ) {
    FirstPersonMode::bAlwaysWalk = settings.bAlwaysWalk;
    VehicleBase::bCalibratedDeluxePaint = settings.bCalibratedCustomPaint;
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
}

void OpenTDUGameplaySettings::cancel() { RestoreSettings( openedSettings ); }
