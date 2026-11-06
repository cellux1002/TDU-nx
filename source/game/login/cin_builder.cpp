#include "shared.h"
#include "cin_builder.h"

#include "game/cinematic/cinematic_format.h"
#include "core/binary_helpers.h"
#include "core/hash/crc32.h"
#include "filesystem/bank.h"
#include "filesystem/bank_writer.h"
#include "game/vehicle/car_state.h"
#include "physics/gs_physics.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

static constexpr const char *kCinematicEntryPath =
    "cinematics\\login_attract.cin";
static constexpr const char *kSceneEntryPath = "cinematics\\login_attract.sce";
static constexpr int32_t kCinematicEntrySubType = 0x10;
static constexpr int32_t kSceneEntrySubType = 0x11;

static constexpr float kMaxSampleRate = 30.0f;
static constexpr uint32_t kMaxTrackKeys = 4000u;

static constexpr uint32_t kPropPosition = 0xd7e2d8c4u;
static constexpr uint32_t kPropHeading = 0x64c8d3b1u;
static constexpr uint32_t kPropFov = 0x00766f46u;

// Property subtypes read by CinResCollection::tickCameraMedia
static constexpr int16_t kPositionAbsolute = 1;
static constexpr int16_t kHeadingQuaternion = 0;
static constexpr int16_t kFovScalar = 0;
static constexpr int16_t kPropFlags = 1;

static constexpr uint32_t kCameraId = 0x31305f63; // "c_01"
static constexpr const char *kCameraName = "c_01";
static constexpr int32_t kCameraNumProperties = 3;

static constexpr uint8_t kRefTypeSource = 3;
static constexpr uint8_t kRefHasName = 2;
static constexpr int32_t kSourceTypeScene = 1;
static constexpr uint16_t kControllerShot = 1;

static constexpr float kShowcaseCarGroundTolerance = 1.0f;
static constexpr const char *kCarLineTag = "car";

// Scene DATA header, followed by the media array
struct CinSceneHeader {
    float Duration;
    int32_t NumMedia;
    int32_t NumCameras;
    int32_t NumActors;
    int32_t Unknown0[3];
    int32_t NumRefs;
    int32_t Unknown1[2];
    float Matrix[16];
};
OTDU_SIZE_MUST_MATCH( CinSceneHeader, kCinSceneMediaArrayOffset );

struct CinCameraMediaHeader {
    CinSceneMediaHeader Media; // Unknown = property array offset
    int32_t NumProperties;
    char Name[0x20];
};
OTDU_SIZE_MUST_MATCH( CinCameraMediaHeader, 0x34 );

struct CinPropertyHeader {
    int16_t SubType;
    int16_t Flags;
    uint32_t Size; // header included
    uint32_t TypeHash;
};
OTDU_SIZE_MUST_MATCH( CinPropertyHeader, 0xc );

// Shot controller key (see CinResCollection::tickController/onShotEvaluated)
struct CinShotKey {
    float Duration;
    int32_t SourceIndex;
    uint32_t MediaId;
    float Start;
    float End;
    float Unknown;
    float FadeInDuration;
    float FadeInColor[4];
    float FadeOutDuration;
    float FadeOutColor[3];
};
OTDU_SIZE_MUST_MATCH( CinShotKey, 0x3c );

struct CinControllerHeader {
    uint16_t Type;
    uint16_t Unknown;
    uint32_t Size; // header included
    uint32_t Unknown2;
};
OTDU_SIZE_MUST_MATCH( CinControllerHeader, 0xc );

template <typename T>
static void AppendStruct( std::vector<uint8_t> &out, const T &value ) {
    const uint8_t *pBytes = reinterpret_cast<const uint8_t *>( &value );
    out.insert( out.end(), pBytes, pBytes + sizeof( T ) );
}

struct ChunkSpan {
    size_t Offset = 0; // payload
    uint32_t Size = 0;
};

static bool FindChunk( const std::vector<uint8_t> &blob,
                       const uint32_t magic,
                       ChunkSpan &outSpan ) {
    size_t cursor = 0;
    while ( cursor + sizeof( CinematicChunk ) <= blob.size() ) {
        CinematicChunk chunk;
        std::memcpy( &chunk, blob.data() + cursor, sizeof( chunk ) );
        if ( chunk.Magic == magic ) {
            outSpan.Offset = cursor + sizeof( CinematicChunk );
            outSpan.Size = chunk.Size;
            return outSpan.Offset + chunk.Size <= blob.size();
        }
        cursor += sizeof( CinematicChunk ) + chunk.Size;
    }
    return false;
}

static void AppendChunk( std::vector<uint8_t> &blob,
                         const uint32_t magic,
                         const uint8_t *pPayload,
                         const size_t size ) {
    Append<uint32_t>( blob, magic );
    Append<uint32_t>( blob, uint32_t( size ) );
    blob.insert( blob.end(), pPayload, pPayload + size );
}

static bool HasSuffixI( const std::string &string, const char *pSuffix ) {
    const size_t suffixLength = strlen( pSuffix );
    return string.size() >= suffixLength &&
           StringCmpI( string.c_str() + string.size() - suffixLength,
                       pSuffix ) == 0;
}

static void SamplePathRelative( const std::vector<CinCameraKey> &keys,
                                const double time,
                                const bool bBeforeCut,
                                Eigen::Vector3d &outPosition,
                                Eigen::Vector3d &outTarget,
                                double &outFovDegrees ) {
    const Eigen::Vector3d origin = keys.front().Position.cast<double>();
    auto position = [&]( const CinCameraKey &key ) -> Eigen::Vector3d {
        return key.Position.cast<double>() - origin;
    };
    auto target = [&]( const CinCameraKey &key ) -> Eigen::Vector3d {
        return key.Target.cast<double>() - origin;
    };

    // Shot [first, last]
    size_t first = 0;
    for ( size_t k = 1; k < keys.size(); k++ ) {
        const double cutTime = keys[k].Time;
        if ( keys[k].bCut &&
             ( cutTime < time || ( cutTime == time && !bBeforeCut ) ) ) {
            first = k;
        }
    }
    size_t last = first;
    while ( last + 1 < keys.size() && !keys[last + 1].bCut ) {
        last++;
    }

    auto setKey = [&]( const CinCameraKey &key ) {
        outPosition = position( key );
        outTarget = target( key );
        outFovDegrees = key.FovDegrees;
    };
    if ( first == last || time <= keys[first].Time ) {
        setKey( keys[first] );
        return;
    }
    if ( time >= keys[last].Time ) {
        setKey( keys[last] );
        return;
    }

    size_t i = first;
    while ( i + 1 < last && keys[i + 1].Time <= time ) {
        i++;
    }
    const CinCameraKey &k0 = keys[i];
    const CinCameraKey &k1 = keys[i + 1];
    const double span = std::max( double( k1.Time - k0.Time ), 1e-4 );
    const double t = ( time - k0.Time ) / span;

    auto tangent = [&]( const size_t index, auto getter ) {
        const size_t previous = ( index > first ) ? index - 1 : index;
        const size_t next = ( index < last ) ? index + 1 : index;
        const double dt =
            std::max( double( keys[next].Time - keys[previous].Time ), 1e-4 );
        return Eigen::Vector3d(
            ( getter( keys[next] ) - getter( keys[previous] ) ) / dt * span );
    };
    auto hermite = [&]( auto getter ) {
        const Eigen::Vector3d m0 = tangent( i, getter );
        const Eigen::Vector3d m1 = tangent( i + 1, getter );
        const double t2 = t * t;
        const double t3 = t2 * t;
        return Eigen::Vector3d( ( 2.0 * t3 - 3.0 * t2 + 1.0 ) * getter( k0 ) +
                                ( t3 - 2.0 * t2 + t ) * m0 +
                                ( -2.0 * t3 + 3.0 * t2 ) * getter( k1 ) +
                                ( t3 - t2 ) * m1 );
    };

    outPosition = hermite( position );
    outTarget = hermite( target );
    outFovDegrees = k0.FovDegrees + ( k1.FovDegrees - k0.FovDegrees ) * t;
}

void CinBuilder::SamplePath( const std::vector<CinCameraKey> &keys,
                             const float time,
                             Eigen::Vector3f &outPosition,
                             Eigen::Vector3f &outTarget,
                             float &outFovDegrees ) {
    if ( keys.empty() ) {
        return;
    }

    Eigen::Vector3d position, target;
    double fov = 0.0;
    SamplePathRelative( keys, time, false, position, target, fov );

    const Eigen::Vector3d origin = keys.front().Position.cast<double>();
    outPosition = ( position + origin ).cast<float>();
    outTarget = ( target + origin ).cast<float>();
    outFovDegrees = float( fov );
}

std::string CinBuilder::GetAnchorPath( const char *pBankPath ) {
    return std::string( pBankPath ) + ".anchor";
}

bool CinBuilder::LoadAnchor( const char *pBankPath,
                             Eigen::Vector3f &outAnchor ) {
    std::ifstream file( GetAnchorPath( pBankPath ) );
    file >> outAnchor.x() >> outAnchor.y() >> outAnchor.z();
    return bool( file );
}

static uint32_t HashKeys( const std::vector<CinCameraKey> &keys ) {
    std::vector<uint8_t> bytes;
    for ( const CinCameraKey &key : keys ) {
        Append<float>( bytes, key.Time );
        for ( int32_t i = 0; i < 3; i++ ) {
            Append<float>( bytes, key.Position[i] );
            Append<float>( bytes, key.Target[i] );
        }
        Append<float>( bytes, key.FovDegrees );
        Append<uint8_t>( bytes, key.bCut ? 1 : 0 );
    }
    return TestDriveCRC32Unfolded( bytes.data(), bytes.size() );
}

bool CinBuilder::IsBankOutdated( const std::vector<CinCameraKey> &keys,
                                 const char *pBankPath ) {
    std::error_code errorCode;
    if ( !std::filesystem::exists( pBankPath, errorCode ) ) {
        return true;
    }
    std::ifstream file( GetAnchorPath( pBankPath ) );
    Eigen::Vector3f anchor;
    uint32_t keysHash = 0;
    file >> anchor.x() >> anchor.y() >> anchor.z() >> keysHash;
    return !file || keysHash != HashKeys( keys );
}

ShowcaseCarInstance::ShowcaseCarInstance() : bPending( false ) {}

ShowcaseCarInstance::~ShowcaseCarInstance() { destroy(); }

void ShowcaseCarInstance::spawn( const CinShowcaseCar &car ) {
    destroy();
    showcaseCar = car;
    const int32_t carID = car.CarID;
    if ( carID < 0 ) {
        return;
    }

    bPending = true;
}

void ShowcaseCarInstance::destroy() {
    brandCar.destroy();
    bPending = false;
}

void ShowcaseCarInstance::tick() {
    if ( bPending && gpPhysics != nullptr ) {
        const Eigen::Vector3f &position = showcaseCar.Position;
        const float groundHeight =
            gpPhysics->getGroundHeight( position.x(), position.z() );
        if ( std::abs( groundHeight - position.y() ) <=
             kShowcaseCarGroundTolerance ) {
            bPending = false;
            brandCar.load( nullptr, showcaseCar.CarID, 0,
                           showcaseCar.getSpawnMatrix() );
        }
    }

    brandCar.tickInstanciation();
}

CarState *ShowcaseCarInstance::getCarState() const {
    return brandCar.getCarState();
}

VehicleBase *ShowcaseCarInstance::getVehicle() const {
    CarState *pCarState = brandCar.getCarState();
    return ( pCarState != nullptr ) ? pCarState->getVehicleInstance() : nullptr;
}

bool CinBuilder::SaveKeys( const char *pPath,
                           const std::vector<CinCameraKey> &keys,
                           const CinShowcaseCar &car ) {
    std::error_code errorCode;
    std::filesystem::create_directories(
        std::filesystem::path( pPath ).parent_path(), errorCode );

    std::ofstream file( pPath );
    if ( !file ) {
        return false;
    }
    file << std::setprecision( 9 );
    file << "# time posX posY posZ targetX targetY targetZ fovDegrees cut\n";
    file << "# " << kCarLineTag << " carID posX posY posZ yawDegrees\n";
    if ( car.CarID >= 0 ) {
        file << kCarLineTag << ' ' << car.CarID << ' ' << car.Position.x()
             << ' ' << car.Position.y() << ' ' << car.Position.z() << ' '
             << car.YawDegrees << '\n';
    }
    for ( const CinCameraKey &key : keys ) {
        file << key.Time << ' ' << key.Position.x() << ' ' << key.Position.y()
             << ' ' << key.Position.z() << ' ' << key.Target.x() << ' '
             << key.Target.y() << ' ' << key.Target.z() << ' ' << key.FovDegrees
             << ' ' << int32_t( key.bCut ) << '\n';
    }
    return bool( file );
}

bool CinBuilder::LoadKeys( const char *pPath,
                           std::vector<CinCameraKey> &outKeys,
                           CinShowcaseCar &outCar ) {
    std::ifstream file( pPath );
    if ( !file ) {
        return false;
    }

    outKeys.clear();
    outCar = CinShowcaseCar();
    std::string line;
    while ( std::getline( file, line ) ) {
        if ( line.empty() || line[0] == '#' ) {
            continue;
        }
        std::istringstream stream( line );
        if ( line.rfind( kCarLineTag, 0 ) == 0 ) {
            std::string tag;
            CinShowcaseCar car;
            stream >> tag >> car.CarID >> car.Position.x() >>
                car.Position.y() >> car.Position.z() >> car.YawDegrees;
            if ( !stream ) {
                continue;
            }
            outCar = car;
            continue;
        }
        CinCameraKey key;
        stream >> key.Time >> key.Position.x() >> key.Position.y() >>
            key.Position.z() >> key.Target.x() >> key.Target.y() >>
            key.Target.z() >> key.FovDegrees;
        if ( stream ) {
            // Optional (older files)
            int32_t cut = 0;
            key.bCut = ( stream >> cut ) && cut != 0;
            outKeys.push_back( key );
        }
    }
    std::stable_sort( outKeys.begin(), outKeys.end(),
                      []( const CinCameraKey &a, const CinCameraKey &b ) {
                          return a.Time < b.Time;
                      } );
    return true;
}

static Eigen::Quaternionf ComputeHeading( const Eigen::Vector3d &position,
                                          const Eigen::Vector3d &target ) {
    // BuildRotationMatrix rows: right, up, forward (the cinematic camera looks
    // down row 2)
    Eigen::Vector3d forward = target - position;
    if ( forward.squaredNorm() < 1e-12 ) {
        forward = Eigen::Vector3d::UnitZ();
    }
    forward.normalize();

    Eigen::Vector3d right = Eigen::Vector3d::UnitY().cross( forward );
    if ( right.squaredNorm() < 1e-12 ) {
        right = Eigen::Vector3d::UnitX();
    }
    right.normalize();
    const Eigen::Vector3d up = forward.cross( right );

    Eigen::Matrix3d rotation;
    rotation.row( 0 ) = right;
    rotation.row( 1 ) = up;
    rotation.row( 2 ) = forward;
    return Eigen::Quaterniond( rotation ).normalized().cast<float>();
}

// Property header, then the track: {u16 key count, u16 track size (bit 0
// clear: float key times)}, key times, key values
static void AppendProperty( std::vector<uint8_t> &out,
                            const int16_t subType,
                            const uint32_t typeHash,
                            const std::vector<float> &times,
                            const std::vector<float> &values ) {
    const uint32_t trackSize =
        uint32_t( 4 + ( times.size() + values.size() ) * sizeof( float ) );
    CinPropertyHeader header{};
    header.SubType = subType;
    header.Flags = kPropFlags;
    header.Size = uint32_t( sizeof( CinPropertyHeader ) + trackSize );
    header.TypeHash = typeHash;
    AppendStruct( out, header );
    Append<uint16_t>( out, uint16_t( times.size() ) );
    Append<uint16_t>( out, uint16_t( trackSize ) );
    for ( const float time : times ) {
        Append<float>( out, time );
    }
    for ( const float value : values ) {
        Append<float>( out, value );
    }
}

// REFS payload: {i32 count, refs}; ref = {u8 type, u8 flags, u16 size, name},
// 4 bytes aligned
static std::vector<uint8_t> BuildSourceRefs( const char *pSceneName ) {
    const size_t nameSize = strlen( pSceneName ) + 1;
    const uint16_t refSize = uint16_t( Align( 4 + nameSize, size_t( 4 ) ) );

    std::vector<uint8_t> refs;
    Append<int32_t>( refs, 1 );
    Append<uint8_t>( refs, kRefTypeSource );
    Append<uint8_t>( refs, kRefHasName );
    Append<uint16_t>( refs, refSize );
    refs.insert( refs.end(), pSceneName, pSceneName + nameSize );
    refs.resize( Align( refs.size(), size_t( 4 ) ), 0 );
    return refs;
}

static bool BuildScene( const std::vector<CinCameraKey> &keys,
                        const float duration,
                        std::vector<uint8_t> &outScene,
                        std::string &outError ) {
    // Each cut is a pair of keys at the cut time (the shot it ends, then the
    // one it starts): the reader interpolates from the last key at or before
    // the time, so the camera jumps with no in-between frame
    std::vector<float> cutTimes;
    for ( size_t k = 1; k < keys.size(); k++ ) {
        if ( keys[k].bCut && keys[k].Time > 0.0f && keys[k].Time < duration ) {
            cutTimes.push_back( keys[k].Time );
        }
    }
    cutTimes.erase( std::unique( cutTimes.begin(), cutTimes.end() ),
                    cutTimes.end() );
    const uint32_t numCutKeys = uint32_t( cutTimes.size() ) * 2u;
    if ( numCutKeys + 2u >= kMaxTrackKeys ) {
        outError = "too many cuts";
        return false;
    }

    struct Sample {
        float Time;
        bool bBeforeCut;
    };
    std::vector<Sample> samples;
    const float sampleRate = std::min(
        kMaxSampleRate, float( kMaxTrackKeys - 1 - numCutKeys ) / duration );
    const uint32_t numUniformSamples = uint32_t( duration * sampleRate ) + 2;
    // Uniform samples closer than this to a cut are dropped (key times must
    // increase)
    const float cutMargin = 0.25f / sampleRate;
    size_t nextCut = 0;
    for ( uint32_t i = 0; i < numUniformSamples; i++ ) {
        const float time = std::min( duration, float( i ) * duration /
                                                   ( numUniformSamples - 1 ) );
        while ( nextCut < cutTimes.size() && cutTimes[nextCut] <= time ) {
            samples.push_back( { cutTimes[nextCut], true } );
            samples.push_back( { cutTimes[nextCut], false } );
            nextCut++;
        }
        const bool bNearCut =
            ( nextCut > 0 && time - cutTimes[nextCut - 1] < cutMargin ) ||
            ( nextCut < cutTimes.size() &&
              cutTimes[nextCut] - time < cutMargin );
        if ( !bNearCut && ( samples.empty() || time > samples.back().Time ) ) {
            samples.push_back( { time, false } );
        }
    }

    std::vector<float> times, positions, headings, fovs;
    Eigen::Quaternionf previousHeading = Eigen::Quaternionf::Identity();
    for ( size_t i = 0; i < samples.size(); i++ ) {
        const Sample &sample = samples[i];
        Eigen::Vector3d relativePosition, relativeTarget;
        double fov = 0.0;
        SamplePathRelative( keys, sample.Time, sample.bBeforeCut,
                            relativePosition, relativeTarget, fov );
        // Small values: the reader's linear interpolation of world space
        // coordinates (~60 km) rounds to a different float from frame to frame
        const Eigen::Vector3f position = relativePosition.cast<float>();

        Eigen::Quaternionf heading =
            ComputeHeading( relativePosition, relativeTarget );
        if ( i > 0 && heading.dot( previousHeading ) < 0.0f ) {
            heading.coeffs() = -heading.coeffs();
        }
        previousHeading = heading;

        times.push_back( sample.Time );
        positions.insert( positions.end(),
                          { position.x(), position.y(), position.z() } );
        headings.insert( headings.end(), { heading.x(), heading.y(),
                                           heading.z(), heading.w() } );
        fovs.push_back( float( fov ) );
    }

    std::vector<uint8_t> properties;
    AppendProperty( properties, kPositionAbsolute, kPropPosition, times,
                    positions );
    AppendProperty( properties, kHeadingQuaternion, kPropHeading, times,
                    headings );
    AppendProperty( properties, kFovScalar, kPropFov, times, fovs );

    CinSceneHeader header{};
    header.Duration = duration;
    header.NumMedia = 1;
    header.NumCameras = 1;
    Eigen::Map<Eigen::Matrix4f>( header.Matrix ).setIdentity();

    CinCameraMediaHeader camera{};
    camera.Media.Size =
        uint32_t( sizeof( CinCameraMediaHeader ) + properties.size() );
    camera.Media.Unknown = sizeof( CinCameraMediaHeader );
    camera.Media.TypeHash = kCinMediaCamera;
    camera.Media.Id = kCameraId;
    camera.NumProperties = kCameraNumProperties;
    strncpy( camera.Name, kCameraName, sizeof( camera.Name ) - 1 );

    std::vector<uint8_t> sceneData;
    AppendStruct( sceneData, header );
    AppendStruct( sceneData, camera );
    sceneData.insert( sceneData.end(), properties.begin(), properties.end() );

    const uint32_t version[4] = { kCinematicSceneVersion, 0, 0, 0 };
    const int32_t numRefs = 0;
    outScene.clear();
    AppendChunk( outScene, kCinematicSceneMagic,
                 reinterpret_cast<const uint8_t *>( version ),
                 sizeof( version ) );
    AppendChunk( outScene, kCinematicDataMagic, sceneData.data(),
                 sceneData.size() );
    AppendChunk( outScene, kCinematicRefsMagic,
                 reinterpret_cast<const uint8_t *>( &numRefs ),
                 sizeof( numRefs ) );
    return true;
}

// A single shot of the scene's camera
static void BuildCinematic( const float duration,
                            std::vector<uint8_t> &outCin ) {
    CinematicHeader header{};
    header.TotalLength[0] = duration;
    header.TotalLength[1] = duration;
    header.NumSources = 1;
    header.NumMediaControllers = 1;
    header.NumEntities = 1;
    header.NumCameras = 1;
    header.NumRefs = 1;

    CinShotKey shot{};
    shot.Duration = duration;
    shot.MediaId = kCameraId;
    shot.End = duration;

    CinControllerHeader controller{};
    controller.Type = kControllerShot;
    controller.Size = uint32_t( sizeof( CinControllerHeader ) + 4 +
                                sizeof( float ) + sizeof( CinShotKey ) );

    std::vector<uint8_t> data;
    AppendStruct( data, header );
    AppendStruct( data, CinSourceEntry{ kSourceTypeScene, 0 } );
    AppendStruct( data, controller );
    Append<uint16_t>( data, 1 );
    Append<uint16_t>( data, 0 );
    Append<float>( data, 0.0f );
    AppendStruct( data, shot );

    const std::vector<uint8_t> refs = BuildSourceRefs( kSceneEntryPath );
    const uint32_t version[2] = {
        kCinematicVersion, uint32_t( 3 * sizeof( CinematicChunk ) +
                                     2 * sizeof( uint32_t ) + refs.size() ) };
    outCin.clear();
    AppendChunk( outCin, kCinematicMagic,
                 reinterpret_cast<const uint8_t *>( version ),
                 sizeof( version ) );
    AppendChunk( outCin, kCinematicRefsMagic, refs.data(), refs.size() );
    AppendChunk( outCin, kCinematicDataMagic, data.data(), data.size() );
}

bool CinBuilder::BuildCameraBank( const std::vector<CinCameraKey> &keys,
                                  const char *pOutputPath,
                                  std::string &outError ) {
    if ( keys.size() < 2 || keys.back().Time <= keys.front().Time ) {
        outError = "at least two keys with increasing times are needed";
        return false;
    }
    if ( keys.front().Time != 0.0f ) {
        outError = "the first key must be at time 0";
        return false;
    }
    const float duration = keys.back().Time;

    std::vector<BankWriterEntry> entries( 2 );
    entries[0].Path = kCinematicEntryPath;
    entries[0].SubType = kCinematicEntrySubType;
    BuildCinematic( duration, entries[0].Content );
    entries[1].Path = kSceneEntryPath;
    entries[1].SubType = kSceneEntrySubType;
    if ( !BuildScene( keys, duration, entries[1].Content, outError ) ) {
        return false;
    }

    std::vector<uint8_t> bankData;
    if ( !WriteBank( entries, bankData, outError ) ) {
        return false;
    }

    // As LoginAttractCinematic and the cinematic player look them up
    BankInstance check;
    ParsedBankEntry checkCin, checkScene;
    const std::vector<uint8_t> &cin = entries[0].Content;
    const std::vector<uint8_t> &scene = entries[1].Content;
    if ( check.load( bankData.data(), uint32_t( bankData.size() ), true ) !=
             0 ||
         check.getEntry( 0, checkCin ) != 0 ||
         !HasSuffixI( checkCin.Filename, kCinematicSuffix ) ||
         size_t( checkCin.Size ) != cin.size() ||
         std::memcmp( checkCin.pData, cin.data(), cin.size() ) != 0 ||
         check.getEntry( const_cast<char *>( kSceneEntryPath ), checkScene ) !=
             0 ||
         size_t( checkScene.Size ) != scene.size() ||
         std::memcmp( checkScene.pData, scene.data(), scene.size() ) != 0 ) {
        outError = "the generated bank does not read back";
        return false;
    }

    std::error_code errorCode;
    std::filesystem::create_directories(
        std::filesystem::path( pOutputPath ).parent_path(), errorCode );
    std::ofstream file( pOutputPath, std::ios::binary );
    file.write( (const char *)bankData.data(), bankData.size() );
    std::ofstream anchorFile( GetAnchorPath( pOutputPath ) );
    anchorFile << std::setprecision( 9 ) << keys.front().Position.x() << ' '
               << keys.front().Position.y() << ' ' << keys.front().Position.z()
               << ' ' << HashKeys( keys ) << '\n';
    if ( !file || !anchorFile ) {
        outError = std::string( "cannot write " ) + pOutputPath;
        return false;
    }

    OTDU_LOG_INFO( "Built camera cinematic '%s' (%.1f s, %zu keys)\n",
                   pOutputPath, duration, keys.size() );
    return true;
}
