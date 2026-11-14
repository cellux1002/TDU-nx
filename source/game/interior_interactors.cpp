#include "shared.h"
#include "interior_interactors.h"

#include "core/maths_helper.h"
#include "debug/ed_debug_text.h"
#include "filesystem/gs_file.h"
#include "flash/mng_flash.h"
#include "game/gm_base.h"
#include "game/scene_interior.h"
#include "render/camera/camera_game.h"
#include "render/gs_render.h"
#include "render/text_renderer.h"
#include "tdu_instance.h"

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

#include <algorithm>
#include <fstream>
#include <map>

static constexpr const char *kDatabasePath =
    "opentdu_data/interior_interactors.txt";

// TODO: PLACEHOLDER (labels should be localized and replaced by icons)
static constexpr float kLabelMaxDistance = 8.0f;
static constexpr float kLabelNearPlane = 0.1f;
static constexpr float kDefaultRadius = 0.5f;
static constexpr float kSpawnLabelHeight = 1.0f;

static bool gbShowSpawnPoint = false;

struct InteractorPreset {
    eGameMode GameMode;
    const char *pMessage;
    const char *pLabel;
};

// Messages sent by the interior movies menus (see the game modes onMessage)
static constexpr InteractorPreset kPresets[] = {
    {GM_Living,  "gofr", "Go driving" },
    {GM_Living,  "gain", "Garage"     },
    {GM_Living,  "avin", "Wardrobe"   },
    {GM_Living,  "liou", "Exit house" },
    {GM_Garage,  "gofr", "Go driving" },
    {GM_Garage,  "liin", "Living room"},
    {GM_Garage,  "gaou", "Exit garage"},
    {GM_Shop,    "gofr", "Go driving" },
    {GM_Invalid, "goma", "Map"        },
    {GM_Invalid, "spwn", "Spawn point"},
};

static std::map<std::string, std::vector<InteriorInteractor>> gInteractors;
static bool gbDatabaseLoaded = false;

static std::string MessageToString( const FlashMessage message ) {
    std::string string( message.pAsChar, 4 );
    string.erase( string.find_last_not_of( '\0' ) + 1 );
    return string;
}

static FlashMessage StringToMessage( const char *pString ) {
    char message[4] = { '\0', '\0', '\0', '\0' };
    strncpy( message, pString, sizeof( message ) );
    return FlashMessage( message );
}

static void LoadDatabase() {
    gInteractors.clear();
    gbDatabaseLoaded = true;

    std::ifstream stream( kDatabasePath );
    if ( !stream.is_open() ) {
        return;
    }

    uint32_t numEntries = 0u;
    std::string line;
    while ( std::getline( stream, line ) ) {
        if ( line.empty() || line[0] == '#' ) {
            continue;
        }

        char bank[32];
        char message[8];
        InteriorInteractor entry;
        entry.Yaw = 0.0f;
        int32_t labelOffset = 0;
        const int32_t numFields = sscanf(
            line.c_str(), "%31s %7s %f %f %f %f %f %n", bank, message,
            &entry.LocalPosition.x(), &entry.LocalPosition.y(),
            &entry.LocalPosition.z(), &entry.Radius, &entry.Yaw, &labelOffset );
        if ( numFields < 7 ) {
            // Previous format (no yaw column)
            entry.Yaw = 0.0f;
            if ( sscanf( line.c_str(), "%31s %7s %f %f %f %f %n", bank, message,
                         &entry.LocalPosition.x(), &entry.LocalPosition.y(),
                         &entry.LocalPosition.z(), &entry.Radius,
                         &labelOffset ) < 6 ) {
                OTDU_LOG_WARN( "%s: malformed line '%s'\n", kDatabasePath,
                               line.c_str() );
                continue;
            }
        }

        entry.Message = StringToMessage( message );
        entry.Label = line.substr( labelOffset );
        entry.Label.erase( entry.Label.find_last_not_of( " \t\r" ) + 1 );
        gInteractors[bank].push_back( entry );
        numEntries++;
    }

    OTDU_LOG_INFO( "Loaded %u interior interactor(s) from '%s'\n", numEntries,
                   kDatabasePath );
}

static std::string SerializeDatabase() {
    std::string content =
        "# bank message localX localY localZ radius yaw label\n";
    char line[256];
    for ( const auto &bank : gInteractors ) {
        for ( const InteriorInteractor &entry : bank.second ) {
            snprintf( line, sizeof( line ),
                      "%s %s %.3f %.3f %.3f %.2f %.1f %s\n", bank.first.c_str(),
                      MessageToString( entry.Message ).c_str(),
                      entry.LocalPosition.x(), entry.LocalPosition.y(),
                      entry.LocalPosition.z(), entry.Radius, entry.Yaw,
                      entry.Label.c_str() );
            content += line;
        }
    }
    return content;
}

static const char *GetPresetLabel( const FlashMessage message ) {
    const eGameMode activeGM = ( gpTestDriveInstance != nullptr )
                                   ? gpTestDriveInstance->getActiveGameMode()
                                   : GM_Invalid;
    const char *pFallback = nullptr;
    for ( const InteractorPreset &preset : kPresets ) {
        if ( FlashMessage( preset.pMessage ) != message ) {
            continue;
        }
        if ( preset.GameMode == activeGM ) {
            return preset.pLabel;
        }
        pFallback = preset.pLabel;
    }
    return pFallback;
}

static const char *GetDisplayLabel( const InteriorInteractor &entry ) {
    if ( !entry.Label.empty() ) {
        return entry.Label.c_str();
    }
    const char *pPresetLabel = GetPresetLabel( entry.Message );
    return ( pPresetLabel != nullptr ) ? pPresetLabel : "???";
}

InteriorInteractors::InteriorInteractors()
    : bankName(),
      interiorTransform( Matrix4x4f_t::Identity() ),
      invInteriorTransform( Matrix4x4f_t::Identity() ),
      hovered( -1 ) {}

void InteriorInteractors::bind( SceneInterior *pScene ) {
    unbind();
    if ( pScene == nullptr ) {
        return;
    }

    char bankPath[260];
    if ( !BuildInteriorBankPath( pScene->getPlacementGameMode(), bankPath ) ) {
        return;
    }

    std::string path = bankPath;
    const size_t separator = path.find_last_of( "/\\" );
    if ( separator != std::string::npos ) {
        path.erase( 0, separator + 1 );
    }
    const size_t extension = path.find_last_of( '.' );
    if ( extension != std::string::npos ) {
        path.erase( extension );
    }
    bankName = path;

    interiorTransform = pScene->getInteriorTransform();
    invInteriorTransform = interiorTransform.inverse();

    if ( !gbDatabaseLoaded ) {
        LoadDatabase();
    }

    std::vector<InteriorInteractor> *pEntries = getEntries();
    OTDU_LOG_DEBUG( "Interior interactors: bound to '%s' (%zu entries)\n",
                    bankName.c_str(),
                    ( pEntries != nullptr ) ? pEntries->size() : 0 );
}

void InteriorInteractors::unbind() {
    bankName.clear();
    hovered = -1;
}

std::vector<InteriorInteractor> *InteriorInteractors::getEntries() const {
    auto it = gInteractors.find( bankName );
    return ( it != gInteractors.end() ) ? &it->second : nullptr;
}

Eigen::Vector3f
InteriorInteractors::toWorld( const Eigen::Vector3f &localPosition ) const {
    return TDUMat4x4MulVec( interiorTransform, localPosition );
}

Eigen::Vector3f
InteriorInteractors::toLocal( const Eigen::Vector3f &worldPosition ) const {
    return TDUMat4x4MulVec( invInteriorTransform, worldPosition );
}

Eigen::Vector3f
InteriorInteractors::yawToWorldDirection( const float localYaw ) const {
    // Same convention as CameraFirstPerson (yaw 0 = looking down -Z)
    const float yaw = localYaw * kDegToRad;
    const Eigen::Vector3f localDirection( sinf( yaw ), 0.0f, -cosf( yaw ) );
    return interiorTransform.topLeftCorner<3, 3>().transpose() * localDirection;
}

float InteriorInteractors::worldDirectionToYaw(
    const Eigen::Vector3f &worldDirection ) const {
    const Eigen::Vector3f localDirection =
        invInteriorTransform.topLeftCorner<3, 3>().transpose() * worldDirection;
    if ( localDirection.x() * localDirection.x() +
             localDirection.z() * localDirection.z() <
         1.0e-6f ) {
        return 0.0f;
    }
    return atan2f( localDirection.x(), -localDirection.z() ) * kRadToDeg;
}

void InteriorInteractors::updateHovered( const Eigen::Vector3f &eyePosition,
                                         const Eigen::Vector3f &viewDirection,
                                         const float maxDistance ) {
    hovered = -1;

    std::vector<InteriorInteractor> *pEntries = getEntries();
    if ( pEntries == nullptr || viewDirection.squaredNorm() < 1.0e-6f ) {
        return;
    }

    const Eigen::Vector3f direction = viewDirection.normalized();
    float nearestDistance = std::numeric_limits<float>::max();
    for ( size_t i = 0; i < pEntries->size(); i++ ) {
        const InteriorInteractor &entry = ( *pEntries )[i];
        if ( entry.isSpawnPoint() ) {
            continue;
        }

        const Eigen::Vector3f toEntry =
            toWorld( entry.LocalPosition ) - eyePosition;

        const float alongRay = toEntry.dot( direction );
        if ( alongRay < 0.0f || alongRay > maxDistance + entry.Radius ) {
            continue;
        }

        const float rayDistanceSquared =
            toEntry.squaredNorm() - alongRay * alongRay;
        if ( rayDistanceSquared > entry.Radius * entry.Radius ) {
            continue;
        }

        if ( alongRay < nearestDistance ) {
            nearestDistance = alongRay;
            hovered = (int32_t)i;
        }
    }
}

bool InteriorInteractors::getHoveredMessage( FlashMessage &outMessage ) const {
    std::vector<InteriorInteractor> *pEntries = getEntries();
    if ( hovered == -1 || pEntries == nullptr ||
         hovered >= (int32_t)pEntries->size() ) {
        return false;
    }

    outMessage = ( *pEntries )[hovered].Message;
    return true;
}

bool InteriorInteractors::getSpawnPoint(
    Eigen::Vector4f &outPosition, Eigen::Vector3f &outViewDirection ) const {
    std::vector<InteriorInteractor> *pEntries = getEntries();
    if ( pEntries == nullptr ) {
        return false;
    }

    for ( const InteriorInteractor &entry : *pEntries ) {
        if ( !entry.isSpawnPoint() ) {
            continue;
        }

        const Eigen::Vector3f position = toWorld( entry.LocalPosition );
        outPosition =
            Eigen::Vector4f( position.x(), position.y(), position.z(), 1.0f );
        outViewDirection = yawToWorldDirection( entry.Yaw );
        return true;
    }
    return false;
}

void InteriorInteractors::drawLabels( CameraGame *pCamera ) {
    std::vector<InteriorInteractor> *pEntries = getEntries();
    if ( pEntries == nullptr || pCamera == nullptr || gpRender == nullptr ) {
        return;
    }

    const float renderWidth = (float)gpRender->getWidth();
    const float renderHeight = (float)gpRender->getHeight();
    if ( renderWidth <= 0.0f || renderHeight <= 0.0f ) {
        return;
    }

    const Eigen::Vector3f eyePosition = pCamera->getWorldPosition();
    const Eigen::Vector3f viewDirection = pCamera->getTarget() - eyePosition;
    if ( viewDirection.squaredNorm() < 1.0e-6f ) {
        return;
    }

    const Eigen::Vector3f forward = viewDirection.normalized();
    const Eigen::Vector3f right =
        forward.cross( Eigen::Vector3f::UnitY() ).normalized();
    const Eigen::Vector3f up = right.cross( forward );

    const float tanHalfFov = pCamera->getTanHalfFov();
    const float aspectRatio = pCamera->getAspectRatio();
    const float lineHeight = (float)gTextRenderer.getLineHeight();

    for ( size_t i = 0; i < pEntries->size(); i++ ) {
        const InteriorInteractor &entry = ( *pEntries )[i];
        if ( entry.isSpawnPoint() && !gbShowSpawnPoint ) {
            continue;
        }

        Eigen::Vector3f toEntry = toWorld( entry.LocalPosition ) - eyePosition;
        if ( entry.isSpawnPoint() ) {
            toEntry.y() += kSpawnLabelHeight;
        }

        const float depth = toEntry.dot( forward );
        if ( depth < kLabelNearPlane ||
             toEntry.squaredNorm() > kLabelMaxDistance * kLabelMaxDistance ) {
            continue;
        }

        const float ndcX =
            toEntry.dot( right ) / ( depth * tanHalfFov * aspectRatio );
        const float ndcY = toEntry.dot( up ) / ( depth * tanHalfFov );
        if ( std::abs( ndcX ) > 1.0f || std::abs( ndcY ) > 1.0f ) {
            continue;
        }

        const char *pLabel = GetDisplayLabel( entry );
        const float x = ( ndcX * 0.5f + 0.5f ) * renderWidth -
                        gTextRenderer.measureTextWidth( pLabel ) * 0.5f;
        const float y =
            ( 0.5f - ndcY * 0.5f ) * renderHeight - lineHeight * 0.5f;

        gTextRenderer.setColor( RetrieveDebugTextColor(
            ( (int32_t)i == hovered ) ? DDC_Yellow : DDC_White ) );
        DrawDebugText( (uint32_t)Max( x, 0.0f ), (uint32_t)Max( y, 0.0f ),
                       pLabel );
    }
}

#ifdef OTDU_USE_IMGUI
bool InteriorInteractors::drawEditor( const Eigen::Vector3f &eyePosition,
                                      const Eigen::Vector3f &viewDirection,
                                      const Eigen::Vector3f &feetPosition,
                                      FlashMessage &outTestMessage ) {
    static float sPlacementDistance = 1.5f;
    static std::string sStatus;

    ImGui::SeparatorText( "Interactors" );
    if ( !isBound() ) {
        ImGui::TextDisabled( "Enter walk mode to edit the interactors." );
        return false;
    }

    ImGui::Text( "Bank '%s'", bankName.c_str() );
    ImGui::SliderFloat( "Placement distance", &sPlacementDistance, 0.0f, 5.0f,
                        "%.2f m" );

    const Eigen::Vector3f direction = ( viewDirection.squaredNorm() > 1.0e-6f )
                                          ? viewDirection.normalized()
                                          : Eigen::Vector3f::Zero();
    const Eigen::Vector3f aimPosition =
        eyePosition + direction * sPlacementDistance;
    const float viewYaw = worldDirectionToYaw( direction );

    ImGui::Checkbox( "Show spawn point", &gbShowSpawnPoint );

    const eGameMode activeGM = gpTestDriveInstance->getActiveGameMode();
    for ( const InteractorPreset &preset : kPresets ) {
        if ( preset.GameMode != activeGM && preset.GameMode != GM_Invalid ) {
            continue;
        }

        char buttonLabel[64];
        snprintf( buttonLabel, sizeof( buttonLabel ), "+ %s (%s)",
                  preset.pLabel, preset.pMessage );
        if ( ImGui::Button( buttonLabel ) ) {
            InteriorInteractor entry;
            entry.Message = FlashMessage( preset.pMessage );
            entry.Radius = kDefaultRadius;
            entry.Yaw = 0.0f;

            std::vector<InteriorInteractor> &entries = gInteractors[bankName];
            if ( entry.isSpawnPoint() ) {
                // Only one spawn point per bank
                entries.erase(
                    std::remove_if( entries.begin(), entries.end(),
                                    []( const InteriorInteractor &other ) {
                                        return other.isSpawnPoint();
                                    } ),
                    entries.end() );
                entry.LocalPosition = toLocal( feetPosition );
                entry.Yaw = viewYaw;
            } else {
                entry.LocalPosition = toLocal( aimPosition );
            }
            entries.push_back( entry );
            hovered = -1;
        }
        ImGui::SameLine();
    }
    if ( ImGui::Button( "+ Custom" ) ) {
        InteriorInteractor entry;
        entry.Message = FlashMessage( "????" );
        entry.LocalPosition = toLocal( aimPosition );
        entry.Radius = kDefaultRadius;
        entry.Yaw = 0.0f;
        entry.Label = "Custom";
        gInteractors[bankName].push_back( entry );
    }

    bool bTestRequested = false;
    std::vector<InteriorInteractor> *pEntries = getEntries();
    if ( pEntries != nullptr && !pEntries->empty() &&
         ImGui::BeginTable( "Interactors", 5,
                            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingStretchProp ) ) {
        ImGui::TableSetupColumn( "Message" );
        ImGui::TableSetupColumn( "Label" );
        ImGui::TableSetupColumn( "Position (interior space)" );
        ImGui::TableSetupColumn( "Radius / Yaw" );
        ImGui::TableSetupColumn( "" );
        ImGui::TableHeadersRow();

        int32_t entryToRemove = -1;
        for ( size_t i = 0; i < pEntries->size(); i++ ) {
            InteriorInteractor &entry = ( *pEntries )[i];
            ImGui::PushID( (int32_t)i );
            ImGui::TableNextRow();
            if ( (int32_t)i == hovered ) {
                ImGui::TableSetBgColor( ImGuiTableBgTarget_RowBg0,
                                        IM_COL32( 96, 96, 0, 255 ) );
            }

            ImGui::TableNextColumn();
            char message[5];
            memcpy( message, entry.Message.pAsChar, 4 );
            message[4] = '\0';
            ImGui::SetNextItemWidth( -FLT_MIN );
            if ( ImGui::InputText( "##message", message, sizeof( message ) ) ) {
                entry.Message = StringToMessage( message );
            }

            ImGui::TableNextColumn();
            char label[128];
            snprintf( label, sizeof( label ), "%s", entry.Label.c_str() );
            ImGui::SetNextItemWidth( -FLT_MIN );
            const char *pHint = GetPresetLabel( entry.Message );
            if ( ImGui::InputTextWithHint( "##label",
                                           ( pHint != nullptr ) ? pHint : "",
                                           label, sizeof( label ) ) ) {
                entry.Label = label;
            }

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );
            ImGui::DragFloat3( "##position", entry.LocalPosition.data(), 0.01f,
                               0.0f, 0.0f, "%.3f" );

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );
            if ( entry.isSpawnPoint() ) {
                ImGui::DragFloat( "##yaw", &entry.Yaw, 0.5f, -180.0f, 180.0f,
                                  "%.1f deg" );
            } else {
                ImGui::DragFloat( "##radius", &entry.Radius, 0.01f, 0.05f, 5.0f,
                                  "%.2f m" );
            }

            ImGui::TableNextColumn();
            if ( entry.isSpawnPoint() ) {
                if ( ImGui::SmallButton( "Move here" ) ) {
                    entry.LocalPosition = toLocal( feetPosition );
                    entry.Yaw = viewYaw;
                }
            } else {
                if ( ImGui::SmallButton( "Move to aim" ) ) {
                    entry.LocalPosition = toLocal( aimPosition );
                }
                ImGui::SameLine();
                if ( ImGui::SmallButton( "Test" ) ) {
                    outTestMessage = entry.Message;
                    bTestRequested = true;
                }
            }
            ImGui::SameLine();
            if ( ImGui::SmallButton( "Delete" ) ) {
                entryToRemove = (int32_t)i;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();

        if ( entryToRemove != -1 ) {
            pEntries->erase( pEntries->begin() + entryToRemove );
            hovered = -1;
        }
    }

    if ( ImGui::Button( "Save" ) ) {
        const std::string content = SerializeDatabase();
        const bool bSaved = GSFile::SaveFile( kDatabasePath, content.data(),
                                              (uint32_t)content.size() );
        sStatus = bSaved ? std::string( "Saved to " ) + kDatabasePath
                         : std::string( "Failed to write " ) + kDatabasePath;
        OTDU_LOG_ALWAYS( "%s\n", sStatus.c_str() );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Reload" ) ) {
        LoadDatabase();
        hovered = -1;
        sStatus = std::string( "Reloaded " ) + kDatabasePath;
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Dump to log" ) ) {
        OTDU_LOG_ALWAYS( "Interior interactors:\n%s",
                         SerializeDatabase().c_str() );
        sStatus = "Dumped to the log";
    }
    if ( !sStatus.empty() ) {
        ImGui::TextWrapped( "%s", sStatus.c_str() );
    }

    return bTestRequested;
}
#endif

void DispatchInteriorMessage( MngFlash &mngFlash,
                              const FlashMessage message,
                              FlashPlayer *pPlayer ) {
    OTDU_LOG_DEBUG( "Interior interactor: sending '%s'\n",
                    MessageToString( message ).c_str() );

    FlashMessage messages[2] = { message, FlashMessage() };
    mngFlash.onMessage( messages, pPlayer );
}
