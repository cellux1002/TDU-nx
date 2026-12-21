#include "shared.h"
#include "pipeline_spatial.h"

#include "ed_audio.h"

#include "core/arg_parser.h"

#include <chrono>
#include <cmath>

static constexpr float kLog10Of2 = 0.30102999566398120f;

static bool gbSpatialLog2 = false;
static CmdLineArg CmdLineArgAudioLog2( "audio_log2", []( const char *pArg ) {
    gbSpatialLog2 = true;
} );

bool IsSpatialLog2Enabled() { return gbSpatialLog2; }

void SpatialPosition::set( const Eigen::Vector3f &position ) {
    // FUN_0040e040
    Position =
        Eigen::Vector4f( position.x(), position.y(), position.z(), 0.0f );

    Distance = position.norm();

    if ( Distance > 0.0f ) {
        InvDistance = 1.0f / Distance;
        Direction = Position * InvDistance;
        Direction.w() = 0.0f;
    } else {
        InvDistance = 0.0f;
        Direction = Eigen::Vector4f::Zero();
    }
}

float ClusterInfo::distanceTo( const SpatialSource &source ) const {
    // FUN_00614e50
    const float ratio = Placement.InvDistance * source.Placement.Distance;

    float levelTerm = 0.0f;
    if ( ratio > 0.0f ) {
        const float logRatio =
            gbSpatialLog2 ? log2f( ratio ) * kLog10Of2 : log10f( ratio );
        levelTerm = fabsf( logRatio ) * SpatialClustering::kMetricScale;
    }

    const float cosAngle = source.Placement.Direction.head<3>().dot(
        Placement.Direction.head<3>() );

    const float angleTerm =
        ( 1.0f - cosAngle ) * SpatialClustering::kMetricScale * 2.0f;

    return ( levelTerm + angleTerm ) * source.Weight;
}

void ClusterInfo::updateCentroid() {
    // FUN_00614f30
    Eigen::Vector3f weighted = Eigen::Vector3f::Zero();
    float weightSum = 0.0f;

    const SpatialSource *pMember = pFirstMember;
    for ( int32_t n = 0; n < MemberCount && pMember != nullptr; n++ ) {
        weighted += pMember->Placement.Position.head<3>() * pMember->Weight;
        weightSum += pMember->Weight;

        pMember = pMember->pNextMember;
    }

    TotalWeight = weightSum;

    if ( weightSum > 0.0f ) {
        Placement.set( weighted * ( 1.0f / weightSum ) );
    }
}

SpatialClustering::SpatialClustering()
    : Sources{},
      Clusters{},
      pSourceObjects{},
      pFlatMembers{},
      SourceCount( 0 ),
      ClusterCount( 0 ),
      MaxClusterCount( 0 ) {}

bool SpatialClustering::addSource(
    const Eigen::Vector3f &listenerRelativePosition,
    float weight,
    edAudioObject *pSourceModule ) {
    if ( SourceCount >= kMaxSources || pSourceModule == nullptr ) {
        return false;
    }

    const int32_t index = SourceCount;

    SpatialSource &source = Sources[index];
    source.Placement.set( listenerRelativePosition );
    source.Weight = weight;
    source.SourceIndex = index;
    source.pNextMember = nullptr;

    pSourceObjects[index] = pSourceModule;

    SourceCount++;

    return true;
}

void SpatialClustering::reset() {
    // FUN_0040c600
    SourceCount = 0;
    resetClusters();
}

void SpatialClustering::resetClusters() {
    ClusterCount = 0;

    for ( ClusterInfo &cluster : Clusters ) {
        cluster.pFirstMember = nullptr;
        cluster.MemberCount = 0;
    }
}

void SpatialClustering::build( float minSeparation ) {
    // FUN_0040c630
    if ( SourceCount == 0 ) {
        return;
    }

    bool bIsSeed[kMaxSources] = {};

    bIsSeed[0] = true;
    Clusters[0].Placement.set( Sources[0].Placement.Position.head<3>() );

    if ( MaxClusterCount < 1 ) {
        MaxClusterCount = kMaxClusters;
    }

    const int32_t clusterLimit = Min( MaxClusterCount, kMaxClusters );

    int32_t clusterCount = 1;
    while ( clusterCount < clusterLimit ) {
        int32_t bestSource = -1;
        float bestDistance = minSeparation;

        for ( int32_t i = 0; i < SourceCount; i++ ) {
            if ( bIsSeed[i] ) {
                continue;
            }

            float nearest = kInfiniteDistance;
            for ( int32_t c = 0; c < clusterCount; c++ ) {
                nearest = Min( nearest, Clusters[c].distanceTo( Sources[i] ) );
            }

            if ( bestDistance < nearest ) {
                bestSource = i;
                bestDistance = nearest;
            }
        }

        if ( bestSource < 0 ) {
            break;
        }

        bIsSeed[bestSource] = true;

        Clusters[clusterCount].pFirstMember = nullptr;
        Clusters[clusterCount].MemberCount = 0;
        Clusters[clusterCount].Placement.set(
            Sources[bestSource].Placement.Position.head<3>() );

        clusterCount++;
    }

    ClusterCount = clusterCount;

    if ( clusterCount < 2 ) {
        for ( int32_t i = 0; i < SourceCount; i++ ) {
            Sources[i].pNextMember = Clusters[0].pFirstMember;
            Clusters[0].pFirstMember = &Sources[i];
            Clusters[0].MemberCount++;
        }
    } else {
        for ( int32_t i = 0; i < SourceCount; i++ ) {
            int32_t bestCluster = -1;
            float bestDistance = kInfiniteDistance;

            for ( int32_t c = 0; c < ClusterCount; c++ ) {
                const float distance = Clusters[c].distanceTo( Sources[i] );
                if ( distance < bestDistance ) {
                    bestCluster = c;
                    bestDistance = distance;
                }
            }

            if ( bestCluster < 0 ) {
                bestCluster = 0;
            }

            Sources[i].pNextMember = Clusters[bestCluster].pFirstMember;
            Clusters[bestCluster].pFirstMember = &Sources[i];
            Clusters[bestCluster].MemberCount++;
        }
    }

    for ( int32_t c = 0; c < ClusterCount; c++ ) {
        Clusters[c].updateCentroid();
    }
}

void SpatialClustering::flattenMembers() {
    // FUN_0040c900
    int32_t writeCursor = 0;

    for ( int32_t c = 0; c < ClusterCount; c++ ) {
        ClusterInfo &cluster = Clusters[c];
        cluster.ppMembers = &pFlatMembers[writeCursor];

        SpatialSource *pMember = cluster.pFirstMember;
        for ( int32_t n = 0; n < cluster.MemberCount && pMember != nullptr;
              n++ ) {
            const int32_t index = pMember->SourceIndex;
            pFlatMembers[writeCursor++] = ( index >= 0 && index < kMaxSources )
                                              ? pSourceObjects[index]
                                              : nullptr;

            pMember = pMember->pNextMember;
        }
    }
}

void BenchmarkSpatialMaths() {
    static constexpr int32_t kIterations = 20000;

    float inputs[64];
    for ( int32_t i = 0; i < 64; i++ ) {
        inputs[i] = 0.05f + float( i ) * 0.37f;
    }

    volatile float sink = 0.0f;
    auto measure = [&]( auto &&op ) {
        const auto start = std::chrono::steady_clock::now();
        float acc = 0.0f;
        for ( int32_t i = 0; i < kIterations; i++ ) {
            acc += op( inputs[i & 63] );
        }
        sink = sink + acc;
        const std::chrono::duration<double, std::nano> elapsed =
            std::chrono::steady_clock::now() - start;
        return elapsed.count() / double( kIterations );
    };

    const double log10fNs = measure( []( float x ) { return log10f( x ); } );
    const double log2fNs = measure( []( float x ) { return log2f( x ); } );
    const double log10Ns =
        measure( []( float x ) { return float( log10( double( x ) ) ); } );
    const double logfNs = measure( []( float x ) { return logf( x ); } );

    ClusterInfo cluster = {};
    cluster.Placement.set( Eigen::Vector3f( 3.0f, 0.5f, 4.0f ) );
    SpatialSource sources[64] = {};
    for ( int32_t i = 0; i < 64; i++ ) {
        sources[i].Placement.set(
            Eigen::Vector3f( inputs[i], 1.0f, 2.0f - inputs[i] ) );
        sources[i].Weight = 1.0f;
    }
    int32_t index = 0;
    auto distance = [&]( float ) {
        return cluster.distanceTo( sources[( index++ ) & 63] );
    };
    const bool bLog2 = gbSpatialLog2;
    gbSpatialLog2 = false;
    const double distanceLog10Ns = measure( distance );
    gbSpatialLog2 = true;
    const double distanceLog2Ns = measure( distance );
    gbSpatialLog2 = bLog2;

    OTDU_LOG_INFO( "Audio maths: log10f %.1f ns, log2f %.1f ns, log10 %.1f ns, "
                   "logf %.1f ns, distance (log10f) %.1f ns, distance (log2f) "
                   "%.1f ns, -audio_log2 %s\n",
                   log10fNs, log2fNs, log10Ns, logfNs, distanceLog10Ns,
                   distanceLog2Ns, bLog2 ? "on" : "off" );
}
