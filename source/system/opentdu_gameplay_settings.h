#pragma once

#include "options_widget_page.h"

class FlashPlayer;

class OpenTDUGameplaySettings {
public:
    void open( OptionsWidgetPage &page, FlashPlayer *pPlayer );

private:
    struct Settings {
        bool bAlwaysWalk = false;
        bool bCalibratedCustomPaint = false;
        int32_t MaxVisiblePlayers = 0;

        bool operator==( const Settings &other ) const;
    };

private:
    std::vector<OptionsTab> buildTabs( FlashPlayer *pPlayer );
    static Settings CaptureSettings();
    static void RestoreSettings( const Settings &settings );

    void confirm();
    void cancel();

private:
    Settings openedSettings;
};
