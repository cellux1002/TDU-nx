#pragma once

static const Eigen::Vector4f kWorldUpVector(
    0.0f, 1.0f, 0.0f, 0.0f ); // DAT_00fac290 (static init at FUN_009e5060)

#define EIGEN_TWO_PI ( EIGEN_PI * 2.0 )
#define EIGEN_HALF_PI ( EIGEN_PI / 2.0 )

static constexpr float kPI = static_cast<float>( EIGEN_PI ); // DAT_00f41940
static constexpr float kNegPI = -kPI;                        // DAT_00f41944
static constexpr float kTwoPI = kPI * 2.0f;                  // DAT_00f416f8
static constexpr float kHalfPI = kPI / 2.0f;                 // DAT_00f418a4
static constexpr float kNegHalfPi = -( kPI / 2.0f );         // DAT_00f41c8c
static constexpr float kOne = 1.0f;                          // FLOAT_00f4165c
static constexpr float kMinusOne = -1.0f;                    // FLOAT_00f41664
static constexpr float kDegToRad =
    static_cast<float>( EIGEN_PI / 180.0 );                   // DAT_00f41864
static constexpr float kRadToDeg = 57.29578f;                 // DAT_00f41b0c
static constexpr float kHalf = 0.5f;                          // FLOAT_00f41674
static constexpr float kTwo = 2.0f;                           // DAT_00f416b0
static constexpr float kThree = 3.0f;                         // DAT_00f416b4
static constexpr float kMinusTwo = -2.0f;                     // DAT_00f417d0
static constexpr float kQuaternionEpsilon = 1.0e-4f;          // DAT_00f41760
constexpr float kOrientThreshold = 0.001f;                    // FLOAT_00f4167c
const Eigen::Vector4f kUnitXVector( 1.0f, 0.0f, 0.0f, 0.0f ); // DAT_00fac280
static constexpr float kGPSQuaternionEpsilon = 1e-6f;         // DAT_00f41888

struct TDUPlane {
    Eigen::Vector4f Normal = kWorldUpVector;
    float DistanceFromOrigin = 0.0f;
};

struct EigenTransform {
    Eigen::Vector3f Translation;
    Eigen::Vector3f Scale;
    Eigen::Quaternionf Rotation;

    EigenTransform()
        : Translation( Eigen::Vector3f::Zero() ),
          Scale( Eigen::Vector3f::Ones() ),
          Rotation( Eigen::Quaternionf::Identity() ) {}
};

inline Eigen::Vector3f Lerp( const Eigen::Vector3f &vec1,
                             const Eigen::Vector3f &vec2,
                             const float param_4 ) {
    // FUN_00413a60
    Eigen::Vector3f local_30 = vec2 * param_4;
    Eigen::Vector3f local_20 = vec1 * ( 1.0f - param_4 );
    Eigen::Vector3f local_40 = local_30 + local_20;
    return local_40;
}

inline Eigen::Vector4f Vector4DLerp( const Eigen::Vector4f &param_2,
                                     const Eigen::Vector4f &param_3,
                                     const float t ) {

    // FUN_00412520
    return param_2 * t + param_3 * ( 1.0f - t );
}

inline Eigen::Vector4f &Vector4DSaturate( Eigen::Vector4f &vec1 ) {
    for ( int32_t i = 0; i < 4; i++ ) {
        if ( 1.0f <= vec1[i] ) {
            vec1[i] = 1.0f;
        }
        if ( 0.0 > vec1[i] ) {
            vec1[i] = 0.0f;
        }
    }

    return vec1;
}

inline void DecomposeMatrix( const Matrix4x4f_t &transform,
                             Eigen::Vector3f &translation,
                             Eigen::Vector3f &scale,
                             Eigen::Quaternionf &rotation ) {
    // FUN_006d0cd0
    translation = transform.row( 3 ).head<3>();

    scale( 0 ) = transform.row( 0 ).head<3>().norm();
    scale( 1 ) = transform.row( 1 ).head<3>().norm();
    scale( 2 ) = transform.row( 2 ).head<3>().norm();

    Eigen::Matrix3f rotationMat;
    rotationMat.row( 0 ) = transform.row( 0 ).head<3>() / scale( 0 );
    rotationMat.row( 1 ) = transform.row( 1 ).head<3>() / scale( 1 );
    rotationMat.row( 2 ) = transform.row( 2 ).head<3>() / scale( 2 );

    rotation = Eigen::Quaternionf( rotationMat );
}

inline EigenTransform DecomposeMatrix( const Matrix4x4f_t &transform ) {
    EigenTransform transformComponents;
    DecomposeMatrix( transform, transformComponents.Translation,
                     transformComponents.Scale, transformComponents.Rotation );
    return transformComponents;
}

inline Matrix4x4f_t MakeRotationMatX( float param_2 ) {
    // FUN_00503330
    Matrix4x4f_t param_1_00 = Matrix4x4f_t::Identity();

    float fVar1 = cosf( param_2 );
    float fVar2 = sinf( param_2 );

    param_1_00.row( 1 )[1] = fVar1;
    param_1_00.row( 1 )[2] = fVar2;

    param_1_00.row( 2 )[1] = -fVar2;
    param_1_00.row( 2 )[2] = fVar1;

    return param_1_00;
}

inline Matrix4x4f_t MakeRotationMatY( float param_2 ) {
    // FUN_005033a0
    Matrix4x4f_t param_1_00 = Matrix4x4f_t::Identity();

    float fVar1 = cosf( param_2 );
    float fVar2 = sinf( param_2 );

    param_1_00.row( 0 )[0] = fVar1;
    param_1_00.row( 0 )[2] = -fVar2;

    param_1_00.row( 2 )[0] = fVar2;
    param_1_00.row( 2 )[2] = fVar1;

    return param_1_00;
}

inline Matrix4x4f_t MakeRotationMatZ( float param_2 ) {
    // FUN_00503410
    Matrix4x4f_t param_1_00 = Matrix4x4f_t::Identity();

    float fVar1 = cosf( param_2 );
    float fVar2 = sinf( param_2 );

    param_1_00.row( 0 )[0] = fVar1;
    param_1_00.row( 0 )[1] = fVar2;

    param_1_00.row( 1 )[0] = -fVar2;
    param_1_00.row( 1 )[1] = fVar1;

    return param_1_00;
}

inline Matrix4x4f_t &MatrixRotateX( Matrix4x4f_t &param_1,
                                    const float param_2 ) {
    // FUN_00405180
    Matrix4x4f_t local_50 = MakeRotationMatX( param_2 );
    param_1 = param_1 * local_50;
    return param_1;
}

inline Matrix4x4f_t &MatrixRotateY( Matrix4x4f_t &param_1,
                                    const float param_2 ) {
    // FUN_00405130
    Matrix4x4f_t local_50 = MakeRotationMatY( param_2 );
    param_1 = param_1 * local_50;
    return param_1;
}

inline Matrix4x4f_t &MatrixPreRotateY( Matrix4x4f_t &param_1,
                                       const float param_2 ) {
    // FUN_00412af0
    Matrix4x4f_t local_50 = MakeRotationMatY( param_2 );
    param_1 = local_50 * param_1;
    return param_1;
}

inline Matrix4x4f_t &MatrixRotateZ( Matrix4x4f_t &param_1,
                                    const float param_2 ) {
    // FUN_004050e0
    Matrix4x4f_t local_50 = MakeRotationMatZ( param_2 );
    param_1 = param_1 * local_50;
    return param_1;
}

inline Matrix4x4f_t OrthoInvert( const Matrix4x4f_t &param_1 ) {
    // FUN_005026f0
    Matrix4x4f_t param_2 = param_1;

    float fVar1 = param_2( 1, 0 );
    param_2( 1, 0 ) = param_2( 0, 1 );
    param_2( 0, 1 ) = fVar1;
    fVar1 = param_2( 2, 0 );
    param_2( 2, 0 ) = param_2( 0, 2 );
    param_2( 0, 2 ) = fVar1;
    fVar1 = param_2( 2, 1 );
    param_2( 2, 1 ) = param_2( 1, 2 );
    param_2( 1, 2 ) = fVar1;

    for ( int32_t i = 0; i < 3; i++ ) {
        param_2( 3, i ) = -( param_1( i, 0 ) * param_1( 3, 0 ) +
                             param_1( i, 1 ) * param_1( 3, 1 ) +
                             param_1( i, 2 ) * param_1( 3, 2 ) +
                             param_1( i, 3 ) * param_1( 3, 3 ) );
    }
    return param_2;
}

static inline Eigen::Vector4f TDUMat4x4MulVec( const Matrix4x4f_t &M,
                                               const Eigen::Vector4f &v ) {
    // FUN_00404a80
    return M.transpose() * v;
}

static inline Eigen::Vector3f TDUMat4x4MulVec( const Matrix4x4f_t &M,
                                               const Eigen::Vector3f &v ) {
    return TDUMat4x4MulVec( M, Eigen::Vector4f( v.x(), v.y(), v.z(), 1.0f ) )
        .head<3>();
}

inline Matrix4x4f_t &MatrixRotateZ( Matrix4x4f_t &param_1,
                                    Eigen::Vector4f &param_2,
                                    const float param_3 ) {
    // FUN_00503ab0
    float fVar4 = cosf( param_3 );
    float fVar1 = param_2.y();
    float fVar2 = param_2.z();
    float fVar3 = fVar4;
    fVar4 = sinf( param_3 );
    float fVar5 = 1.0f - fVar3;
    float fVar8 = param_2.z() * fVar5 * param_2.y();
    float fVar7 = param_2.x() * fVar5 * param_2.y();
    float fVar6 = fVar2 * param_2.x() * fVar5;
    float fVar10 = fVar4;
    float fVar9 = param_2.x() * fVar10;
    float fVar11 = param_2.z() * fVar10;
    fVar10 = fVar10 * param_2.y();

    Eigen::Vector4f local_20 =
        Eigen::Vector4f( param_2.x() * param_2.x() * fVar5 + fVar3,
                         fVar11 + fVar7, fVar6 - fVar10, 0.0f );
    param_1.row( 0 ) = local_20;

    local_20.x() = fVar7 - fVar11;
    local_20.y() = fVar1 * fVar1 * fVar5 + fVar3;
    local_20.z() = fVar9 + fVar8;
    param_1.row( 1 ) = local_20;

    local_20.x() = fVar10 + fVar6;
    local_20.y() = fVar8 - fVar9;
    local_20.z() = fVar2 * fVar2 * fVar5 + fVar3;
    param_1.row( 2 ) = local_20;

    param_1.row( 3 ) = Eigen::Vector4f( 0, 0, 0, 1 );

    return param_1;
}

inline Matrix4x4f_t MakeScaleMatrix( Eigen::Vector3f &scale ) {
    Matrix4x4f_t matrix = Matrix4x4f_t::Identity();
    matrix( 0, 0 ) = scale.x();
    matrix( 1, 1 ) = scale.y();
    matrix( 2, 2 ) = scale.z();
    return matrix;
}

inline Eigen::Vector4f RotateByMatrix( const Matrix4x4f_t &param_1_00,
                                       const Eigen::Vector3f &param_3 )

{
    // FUN_004134a0
    return ( param_1_00.row( 0 ) * param_3.x() +
             param_1_00.row( 1 ) * param_3.y() +
             param_1_00.row( 2 ) * param_3.z() )
        .transpose();
}

inline Eigen::Vector4f FUN_004134a0( Matrix4x4f_t &param_1_00,
                                     Eigen::Vector4f &param_3 )

{
    // FUN_004134a0
    return RotateByMatrix( param_1_00, param_3.head<3>() );
}

static inline Eigen::Vector4f
Mat4x4fTransform( const Matrix4x4f_t &param_1,
                  const Eigen::Vector4f &param_3 ) {
    // FUN_00405050
    float fVar1;
    float fVar2;
    float fVar3;
    float fVar4;
    float fVar5;
    float fVar6;
    float fVar7;
    float fVar8;
    float fVar9;
    float fVar10;
    float fVar11;
    float fVar12;
    float fVar13;
    float fVar14;
    float fVar15;

    fVar1 = param_1( 2, 1 );
    fVar2 = param_1( 2, 2 );
    fVar3 = param_1( 2, 3 );
    fVar4 = param_3.x();
    fVar5 = param_3.y();
    fVar6 = param_3.z();
    fVar7 = param_1( 3, 1 );
    fVar8 = param_1( 3, 2 );
    fVar9 = param_1( 3, 3 );
    fVar10 = param_1( 1, 1 );
    fVar11 = param_1( 1, 2 );
    fVar12 = param_1( 1, 3 );
    fVar13 = param_1( 0, 1 );
    fVar14 = param_1( 0, 2 );
    fVar15 = param_1( 0, 3 );

    Eigen::Vector4f param_2;
    param_2.x() = fVar4 * param_1( 0, 0 ) + fVar5 * param_1( 1, 0 ) +
                  fVar6 * param_1( 2, 0 ) + param_1( 3, 0 );
    param_2.y() = fVar4 * fVar13 + fVar5 * fVar10 + fVar6 * fVar1 + fVar7;
    param_2.z() = fVar4 * fVar14 + fVar5 * fVar11 + fVar6 * fVar2 + fVar8;
    param_2.w() = fVar4 * fVar15 + fVar5 * fVar12 + fVar6 * fVar3 + fVar9;
    return param_2;
}

inline Eigen::Matrix4f
BuildRotationMatrix( const Eigen::Quaternionf &param_1 ) {
    // FUN_00501df0
    Matrix4x4f_t param_2 = Matrix4x4f_t::Identity();

    float fVar1 = param_1.x();
    float fVar2 = param_1.y();
    float fVar3 = param_1.w();
    float fVar5 = param_1.z() * 2.0f;
    float fVar7 = fVar2 * 2.0f;
    float fVar9 = fVar1 * 2.0f * fVar3;
    float fVar8 = fVar1 * 2.0f * fVar1;
    float fVar6 = fVar5 * param_1.z();

    Eigen::Vector4f local_20 = Eigen::Vector4f::Zero();
    local_20.x() = 1.0f - ( fVar6 + fVar7 * fVar2 );
    local_20.y() = fVar7 * fVar1 - fVar5 * fVar3;
    local_20.z() = fVar5 * fVar1 + fVar7 * fVar3;
    local_20.w() = 0.0f;
    param_2.row( 0 ) = local_20;

    local_20.x() = fVar7 * fVar1 + fVar5 * fVar3;
    local_20.y() = 1.0f - ( fVar6 + fVar8 );
    local_20.z() = fVar5 * fVar2 - fVar9;
    param_2.row( 1 ) = local_20;

    local_20.x() = fVar5 * fVar1 - fVar7 * fVar3;
    local_20.y() = fVar5 * fVar2 + fVar9;
    local_20.z() = 1.0f - ( fVar7 * fVar2 + fVar8 );
    param_2.row( 2 ) = local_20;

    return param_2;
}

inline Eigen::Quaternionf
BuildQuaternionFromMatrix( const Matrix4x4f_t &matrix ) {
    // FUN_00501ac0
    Eigen::Quaternionf quat;
    const float trace = matrix( 0, 0 ) + matrix( 2, 2 ) + matrix( 1, 1 );
    if ( 0.0f < trace ) {
        const float root = sqrtf( trace + 1.0f );
        const float scale = 0.5f / root;
        quat.w() = root * 0.5f;
        quat.x() = ( matrix( 2, 1 ) - matrix( 1, 2 ) ) * scale;
        quat.y() = ( matrix( 0, 2 ) - matrix( 2, 0 ) ) * scale;
        quat.z() = ( matrix( 1, 0 ) - matrix( 0, 1 ) ) * scale;
        return quat;
    }

    int32_t i = 2;
    int32_t j = 0;
    int32_t k = 1;
    if ( matrix( 0, 0 ) <= matrix( 1, 1 ) ) {
        if ( matrix( 2, 2 ) < matrix( 1, 1 ) ) {
            i = 1;
            j = 2;
            k = 0;
        }
    } else if ( matrix( 2, 2 ) < matrix( 0, 0 ) ) {
        i = 0;
        j = 1;
        k = 2;
    }

    const float root =
        sqrtf( matrix( i, i ) - matrix( j, j ) - matrix( k, k ) + 1.0f );
    const float scale = 0.5f / root;
    quat.coeffs()[i] = root * 0.5f;
    quat.w() = ( matrix( k, j ) - matrix( j, k ) ) * scale;
    quat.coeffs()[j] = ( matrix( j, i ) + matrix( i, j ) ) * scale;
    quat.coeffs()[k] = ( matrix( k, i ) + matrix( i, k ) ) * scale;
    return quat;
}

inline bool IntersectSegmentWithPlane( const Eigen::Vector4f &pointA,
                                       const TDUPlane &plane,
                                       Eigen::Vector4f &outPoint,
                                       const Eigen::Vector4f &pointB ) {
    // FUN_00430890
    const float distanceA =
        plane.Normal.dot( pointA ) - plane.DistanceFromOrigin;
    const float distanceB =
        plane.Normal.dot( pointB ) - plane.DistanceFromOrigin;
    if ( distanceA * distanceB >= 0.0f ) {
        return false;
    }
    outPoint = pointB +
               ( pointA - pointB ) * ( distanceB / ( distanceB - distanceA ) );
    return true;
}

inline Eigen::Vector4f ProjectPointOntoPlane( const Eigen::Vector4f &point,
                                              const TDUPlane &plane ) {
    // FUN_004306f0
    const float distance = plane.Normal.dot( point ) - plane.DistanceFromOrigin;
    return point - plane.Normal * distance;
}

inline bool IntersectRayWithPlane( const Eigen::Vector4f &origin,
                                   const Eigen::Vector4f &direction,
                                   const TDUPlane &plane,
                                   Eigen::Vector4f &outPoint ) {
    // FUN_00430790
    const float denominator = -plane.Normal.dot( direction );
    float absDenominator = denominator;
    if ( absDenominator < 0.0f ) {
        absDenominator = -absDenominator;
    }
    if ( absDenominator <= 0.0001f /* DAT_00f41760 */ ) {
        return false;
    }
    const float t =
        ( plane.Normal.dot( origin ) - plane.DistanceFromOrigin ) / denominator;
    outPoint = origin + direction * t;
    return true;
}

inline float RowDot( const Matrix4x4f_t &m, int r, const Eigen::Vector4f &v ) {
    return m( r, 0 ) * v[0] + m( r, 1 ) * v[1] + m( r, 2 ) * v[2] +
           m( r, 3 ) * v[3];
}

inline float WrapAngle( float angle ) {
    // Angle normalisation to [-pi, pi].
    while ( angle < -kPI )
        angle += kTwoPI;
    while ( kPI < angle )
        angle -= kTwoPI;
    return angle;
}

inline bool AreVectorsNearlyEqual( const Eigen::Vector4f &left,
                                   const Eigen::Vector4f &right,
                                   const float epsilon ) {
    // FUN_00407080
    const float epsilonSquared = epsilon * epsilon;
    for ( int32_t i = 0; i < 4; i++ ) {
        const float delta = left[i] - right[i];
        if ( delta * delta > epsilonSquared ) {
            return false;
        }
    }
    return true;
}

inline Eigen::Vector4f Vector4DCross( const Eigen::Vector4f &left,
                                      const Eigen::Vector4f &right ) {
    // FUN_00406fa0
    return Eigen::Vector4f( left.y() * right.z() - left.z() * right.y(),
                            left.z() * right.x() - left.x() * right.z(),
                            left.x() * right.y() - left.y() * right.x(), 0.0f );
}

inline Eigen::Vector4f Normalize( const Eigen::Vector4f &param_1 ) {
    const float length = param_1.norm();
    if ( length <= 0.0f ) {
        return Eigen::Vector4f::Zero();
    }
    return param_1 / length;
}

inline Eigen::Quaternionf SlerpNoFlip( const Eigen::Quaternionf &q0,
                                       const Eigen::Quaternionf &q1,
                                       float frac ) {
    // FUN_00501fc0
    float dot =
        q0.x() * q1.x() + q0.y() * q1.y() + q0.z() * q1.z() + q0.w() * q1.w();
    dot = std::max( -1.0f, std::min( 1.0f, dot ) );
    const float theta = acosf( dot );
    const float s = sinf( theta );
    if ( s < kQuaternionEpsilon ) {
        return q1;
    }
    const float a = sinf( ( 1.0f - frac ) * theta ) / s;
    const float b = sinf( frac * theta ) / s;
    return Eigen::Quaternionf( a * q0.w() + b * q1.w(), a * q0.x() + b * q1.x(),
                               a * q0.y() + b * q1.y(),
                               a * q0.z() + b * q1.z() );
}

inline Eigen::Quaternionf QuaternionSlerpShortest(
    const Eigen::Quaternionf &from, const Eigen::Quaternionf &to, float frac ) {
    // FUN_00502100
    float dot = from.x() * to.x() + from.y() * to.y() + from.z() * to.z() +
                from.w() * to.w();

    Eigen::Quaternionf target = to;
    if ( dot < 0.0f ) {
        target = Eigen::Quaternionf( -to.w(), -to.x(), -to.y(), -to.z() );
        dot = -dot;
    }

    dot = std::max( -1.0f, std::min( 1.0f, dot ) );
    const float theta = acosf( dot );
    const float s = sinf( theta );
    if ( s < kQuaternionEpsilon ) {
        return target;
    }

    const float a = sinf( ( 1.0f - frac ) * theta ) / s;
    const float b = sinf( frac * theta ) / s;
    return Eigen::Quaternionf(
        a * from.w() + b * target.w(), a * from.x() + b * target.x(),
        a * from.y() + b * target.y(), a * from.z() + b * target.z() );
}

// Translation lerp + rotation slerp; both matrices must be rigid (no scale).
inline Matrix4x4f_t InterpolateRigidTransform( const Matrix4x4f_t &from,
                                               const Matrix4x4f_t &to,
                                               float alpha ) {
    const Eigen::Quaternionf rotationFrom(
        Eigen::Matrix3f( from.block<3, 3>( 0, 0 ) ) );
    const Eigen::Quaternionf rotationTo(
        Eigen::Matrix3f( to.block<3, 3>( 0, 0 ) ) );

    Matrix4x4f_t blended = Matrix4x4f_t::Identity();
    blended.block<3, 3>( 0, 0 ) =
        rotationFrom.slerp( alpha, rotationTo ).normalized().toRotationMatrix();
    blended.row( 3 ).head<3>() =
        from.row( 3 ).head<3>() +
        ( to.row( 3 ).head<3>() - from.row( 3 ).head<3>() ) * alpha;
    return blended;
}

inline Eigen::Vector4f QuaternionLog( const Eigen::Quaternionf &param_2 ) {
    // FUN_00502260
    if ( fabsf( param_2.w() ) < kOne ) {
        const float theta = acosf( param_2.w() );
        const float sinTheta = sinf( theta );

        if ( kQuaternionEpsilon <= fabsf( sinTheta ) ) {
            const float scale = theta / sinTheta;
            return Eigen::Vector4f( param_2.x() * scale, param_2.y() * scale,
                                    param_2.z() * scale, 0.0f );
        }
    }
    return Eigen::Vector4f( param_2.x(), param_2.y(), param_2.z(), 0.0f );
}

inline Eigen::Quaternionf QuaternionExp( const Eigen::Vector4f &param_2 ) {
    // FUN_00502360
    const float theta =
        sqrtf( param_2.z() * param_2.z() + param_2.y() * param_2.y() +
               param_2.x() * param_2.x() );
    const float sinTheta = sinf( theta );
    const float cosTheta = cosf( theta );

    Eigen::Vector3f axis = param_2.head<3>();
    if ( kQuaternionEpsilon <= fabsf( sinTheta ) ) {
        axis *= sinTheta / theta;
    }
    return Eigen::Quaternionf( cosTheta, axis.x(), axis.y(), axis.z() );
}

inline Matrix4x4f_t &Orthonormalize( Matrix4x4f_t &param_1 ) {
    // FUN_00503e60
    // Gram-Schmidt over the three leading columns; the fourth one is cleared.
    Eigen::Vector3f axisX = param_1.col( 0 ).head<3>();
    axisX *= kOne / sqrtf( axisX.dot( axisX ) );

    Eigen::Vector3f axisY = param_1.col( 1 ).head<3>();
    axisY -= axisY.dot( axisX ) * axisX;
    axisY *= kOne / sqrtf( axisY.dot( axisY ) );

    Eigen::Vector3f axisZ = param_1.col( 2 ).head<3>();
    axisZ -= axisZ.dot( axisY ) * axisY + axisZ.dot( axisX ) * axisX;
    axisZ *= kOne / sqrtf( axisZ.dot( axisZ ) );

    param_1.col( 0 ).head<3>() = axisX;
    param_1.col( 1 ).head<3>() = axisY;
    param_1.col( 2 ).head<3>() = axisZ;
    param_1.col( 3 ) = Eigen::Vector4f::Zero();

    return param_1;
}

static inline float
Lerp2Clamped( float x, float x0, float x1, float y0, float y1 ) {
    // FUN_0041f030
    const float span = x1 - x0;
    const float r = ( std::fabs( span ) > 1.0e-6f )
                        ? ( ( x - x0 ) * ( y1 - y0 ) / span + y0 )
                        : y0;
    return Clamp( r, Min( y0, y1 ), Max( y0, y1 ) );
}

static inline float
CosineEaseLerp( const float t, const float from, const float to ) {
    // FUN_004125a0
    const float p = powf( 1.0f - t, 4.0f );
    const float ease =
        1.0f - ( cosf( ( 1.0f - p ) * kPI + p * kTwoPI ) + 1.0f ) * 0.5f;
    return ( 1.0f - ease ) * from + ease * to;
}

static inline Eigen::Vector4f
NormalizeVector4( const Eigen::Vector4f &vector ) {
    // FUN_00404b00
    return vector / vector.norm();
}

static inline Eigen::Vector4f CrossVector4( const Eigen::Vector4f &a,
                                            const Eigen::Vector4f &b ) {
    // FUN_004021e0
    return Eigen::Vector4f( a.y() * b.z() - a.z() * b.y(),
                            a.z() * b.x() - a.x() * b.z(),
                            a.x() * b.y() - a.y() * b.x(), 0.0f );
}

inline Matrix4x4f_t BuildBasisAlongZ( const Eigen::Vector4f &direction ) {
    // FUN_0045a8e0
    const Eigen::Vector4f axisZ = NormalizeVector4( direction );
    const Eigen::Vector4f axisY =
        NormalizeVector4( CrossVector4( axisZ, kUnitXVector ) );
    const Eigen::Vector4f axisX =
        NormalizeVector4( CrossVector4( axisY, axisZ ) );

    Matrix4x4f_t basis = Matrix4x4f_t::Zero();
    basis.row( 0 ).head<3>() = axisX.head<3>();
    basis.row( 1 ).head<3>() = axisY.head<3>();
    basis.row( 2 ).head<3>() = axisZ.head<3>();
    return basis;
}

inline void ExtractEulerAnglesXYZ( const Matrix4x4f_t &matrix,
                                   float &x,
                                   float &y,
                                   float &z ) {
    // FUN_005035a0 ("XYZ")
    const float cosY = std::sqrt( matrix( 0, 1 ) * matrix( 0, 1 ) +
                                  matrix( 0, 0 ) * matrix( 0, 0 ) );
    if ( kOrientThreshold < cosY ) {
        x = std::atan2( matrix( 1, 2 ), matrix( 2, 2 ) );
        y = std::atan2( -matrix( 0, 2 ), cosY );
        z = std::atan2( matrix( 0, 1 ), matrix( 0, 0 ) );
        return;
    }

    x = std::atan2( -matrix( 2, 1 ), matrix( 1, 1 ) );
    y = ( 0.0f - matrix( 0, 2 ) >= 0.0f ) ? kHalfPI : kNegHalfPi;
    z = 0.0f;
}

static inline Eigen::Vector4f ToDirection( const Eigen::Vector4f &vector ) {
    // FUN_00408070
    return Eigen::Vector4f( vector.x(), vector.y(), vector.z(), 0.0f );
}

static inline Eigen::Vector4f Cross3( const Eigen::Vector4f &a,
                                      const Eigen::Vector4f &b ) {
    return Eigen::Vector4f( a.y() * b.z() - a.z() * b.y(),
                            a.z() * b.x() - a.x() * b.z(),
                            a.x() * b.y() - a.y() * b.x(), 0.0f );
}

static inline Eigen::Vector4f Normalize3( const Eigen::Vector4f &v ) {
    const float length = v.head<3>().norm();
    return ( length > 1.0e-6f ) ? Eigen::Vector4f( v / length ) : v;
}

static inline float Length3( const Eigen::Vector4f &vector ) {
    return vector.head<3>().norm();
}

inline Eigen::Quaternionf MakeAxisAngleQuaternion( const Eigen::Vector4f &axis,
                                                   const float angle ) {
    // FUN_00501d50
    const float axisLength = Length3( axis );
    if ( axisLength < kGPSQuaternionEpsilon ) {
        return Eigen::Quaternionf::Identity();
    }

    const float halfAngle = angle * 0.5f;
    const Eigen::Vector3f v =
        axis.head<3>() * ( sinf( halfAngle ) / axisLength );
    return Eigen::Quaternionf( cosf( halfAngle ), v.x(), v.y(), v.z() );
}

inline float LengthSq4( const Eigen::Vector4f &vector ) {
    // FUN_00406390
    return vector.squaredNorm();
}

inline float Dot4( const Eigen::Vector4f &a, const Eigen::Vector4f &b ) {
    return a.dot( b );
}

inline float Project( const Eigen::Vector4f &point,
                      const Eigen::Vector4f &a,
                      const Eigen::Vector4f &b ) {
    // FUN_00909890
    const Eigen::Vector4f ab = b - a;
    return Dot4( point - a, ab ) / Dot4( ab, ab );
}

static inline float ProjectedAngle( const Eigen::Vector4f &axis,
                                    const Eigen::Vector4f &vector,
                                    const Eigen::Vector4f &readout ) {
    // FUN_008d2380 / FUN_008d8180 (inlined)
    const Eigen::Vector4f normalizedAxis = axis / std::sqrt( axis.dot( axis ) );
    const float cosine = vector.dot( normalizedAxis );
    const Eigen::Vector4f projected = vector - normalizedAxis * cosine;

    const float angle = std::asin( projected.dot( readout ) );
    if ( cosine < 0.0f ) {
        return ( ( angle > 0.0f ) ? kPI : kNegPI ) - angle;
    }
    return angle;
}
