#pragma once

#include "game/gs_base.h"

#include "2db.h"
#include "gs_render_helper.h"
#include "light.h"
#include "render_scene.h"
#include "world/world_listener.h"

#include "camera/camera_base.h"
#include "camera/camera_game.h"

class RenderTarget;
class RenderScene;
class PostFXNodeTexSample;
class PostFXNodeDownscale;
class PostFXNodeBlit;
class FrameGraph;
struct RenderBucket;
struct Primitive;
struct InstanceLOD;
struct GPUBuffer;
struct GPUVertexLayout;

struct RenderPass {
    RenderScene *pScene;
    Camera *pCamera;
    Viewport *pViewport;
    FramebufferAttachments *pFramebufferAttachments;
    LightSetupNode *pLightSetupNode;
    uint32_t Flags;
    int32_t ShaderIndex;
    std::string Name;
    RenderScene *pSceneCopy;
    uint8_t bIs3DScene : 1;
    uint8_t bEnabled : 1;
};

enum eRenderPass : uint32_t {
    RP_NoiseCompS = 0x0,
    RP_NoiseAssS = 0x1,
    RP_NoiseCompF = 0x2,
    RP_NoiseAssF = 0x3,
    RP_OceanNMap = 0x4,
    RP_AvtLRFront0 = 0x5,
    RP_AvtLRFront1 = 0x6,
    RP_AvtLRFront2 = 0x7,
    RP_AvtLRFront3 = 0x8,
    RP_AvtLRFront4 = 0x9,
    RP_AvtLRFront5 = 0xa,
    RP_AvtLRFront6 = 0xb,
    RP_AvtLRFront7 = 0xc,
    RP_AvtLRFront8 = 0xd,
    RP_AvtLRBack0 = 0xe,
    RP_AvtLRBack1 = 0xf,
    RP_AvtLRBack2 = 0x10,
    RP_AvtLRBack3 = 0x11,
    RP_AvtLRBack4 = 0x12,
    RP_AvtLRBack5 = 0x13,
    RP_AvtLRBack6 = 0x14,
    RP_AvtLRBack7 = 0x15,
    RP_AvtLRBack8 = 0x16,
    RP_HUDMap = 0x17,
    RP_ShadowClear = 0x18,
    RP_Shadow = 0x19,
    RP_ShadowCockpitClear = 0x1a,
    RP_ShadowCockpit = 0x1b,
    RP_EnvMapBack = 0x1c,
    RP_EnvMap = 0x1d,
    RP_EnvMapMini = 0x1e,
    RP_SunComputeEyeLum = 0x1f,
    RP_SunComputeDazzleCoeff = 0x20,
    RP_Occlusion = 0x21,
    RP_Back = 0x22,
    RP_Back2D = 0x23,
    RP_PreNear = 0x24,
    RP_ClearZStencil = 0x25,
    RP_ReflectPrePass = 0x26,
    RP_Reflect = 0x27,
    RP_NearOpaque = 0x28,
    RP_NearNoFog = 0x29,
    RP_VegetationPrePass = 0x2a,
    RP_Near = 0x2b,
    RP_NearOpaqueCarAlpha = 0x2c,
    RP_NearCarAlpha = 0x2d,
    RP_NearCompo = 0x2e,
    RP_NearAfterCarAlpha = 0x2f,
    RP_Sun = 0x30,
    RP_FakeDOFPrePass = 0x31,
    RP_FakeDOF = 0x32,
    RP_CarPlayerPrePass = 0x33,
    RP_CarPlayer = 0x34,
    RP_CarPlayerPrePassCarAlpha = 0x35,
    RP_CarPlayerCarAlpha = 0x36,
    RP_CarCompo = 0x37,
    RP_OcclusionCockpit = 0x38,
    RP_SunMarker = 0x39,
    RP_SunComputeRealLuminosity = 0x3a,
    RP_Particles = 0x3b,
    RP_Cockpit = 0x3c,
    RP_CockpitAvtPrePass = 0x3d,
    RP_CockpitAvatar = 0x3e,
    RP_PostCockpit = 0x3f,
    RP_Helmet = 0x40,
    RP_CockpitCarAlpha = 0x41,
    RP_CockpitAvtCarAlphaPrePass = 0x42,
    RP_CockpitAvatarCarAlpha = 0x43,
    RP_HelmetCarAlpha = 0x44,
    RP_CockpitCompo = 0x45,
    RP_SunHalo = 0x46,
    RP_SunDazzle = 0x47,
    RP_SpotMap2D = 0x48,
    RP_Before2D = 0x49,
    RP_2D = 0x4a,
    RP_After2D = 0x4b,
    RP_Invalid = 0x4c
};

static constexpr int32_t kNumAvtScenes = 9;

class GSRender : public GameSystem, public WorldListener {
public:
    const char *getName() const override { return "Service : Render"; }

    inline float getDefaultNearPlane() const { return nearPlane; }
    inline float getDefaultFarPlane() const { return lodFarPlane; }
    inline float getDefaultInteriorNearPlane() const {
        return interiorNearPlane;
    }
    inline float getDefaultInteriorFarPlane() const { return interiorFarPlane; }

    template <eRenderPass TPass> inline RenderPass &getRenderPass() {
        return renderPasses.at( TPass );
    }

    template <eRenderPass TPass>
    inline void setRenderPassEnabled( const bool bState ) {
        RenderScene *pScene = getRenderPass<TPass>().pScene;

        if ( pScene != nullptr ) {
            pScene->setEnabled( bState );
        }
    }
    inline float getFovVsLodFactor() const { return fovVsLodFactor; }
    inline void setFovVsLodFactor( const float value ) {
        fovVsLodFactor = value;
    }
    inline float getImpostorFarDistanceScale() const {
        return impostorFarDistanceScale;
    }
    inline void setImpostorFarDistanceScale( const float scale ) {
        impostorFarDistanceScale = scale;
    }

    inline RenderPass &getRenderPassAtIndex( uint32_t index ) {
        return renderPasses.at( index );
    }

    inline const Viewport &getViewport2D() const { return viewport2D; }

    inline uint32_t getWidth() const { return renderWidth; }
    inline uint32_t getHeight() const { return renderHeight; }

    // 3D scene render scale (1.0 = native). UI passes stay at native size.
    inline float getRenderScale() const { return sceneScale; }
    void setRenderScale( const float scale );
    inline uint32_t getSceneWidth() const { return sceneWidth; }
    inline uint32_t getSceneHeight() const { return sceneHeight; }
    inline RenderTarget *getMainRT() const { return pMainRT; }

    inline eAntiAliasingMethod getAAMethod() const { return activeAA; }

    inline bool isHDREnabled() const { return bHDREnabled; }
    inline void setVSyncMode( const eVSyncMode mode ) { vsyncMode = mode; }
    inline eVSyncMode getVSyncMode() const { return vsyncMode; }

    inline bool wasHDRToggled() const { return bHDREnabled != bWasHDREnabled; }

    inline Eigen::Vector4f &getShaderUniformWrite( const int32_t index ) {
        return shaderUniforms[index];
    }
    inline void setShaderUniform( int32_t index, Eigen::Vector4f &uniform ) {
        OTDU_ASSERT( index < 8 && index >= 0 );
        shaderUniforms[index] = uniform;
    }

    inline RenderTarget *getScnDown4RT() { return pScnDown4RT; }

    inline DirectionalLight &getDefaultDirectionalLight() {
        return defaultDirectionalLight;
    }

    // Releases a single stencil layer allocated with getFreeStencilMask
    inline void releaseStencilLayer( uint32_t layerIndex ) {
        layerBits &= ~( 1u << ( layerIndex & 0x1f ) );
    }

public:
    GSRender();
    ~GSRender();

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float totalTime, float deltaTime ) override;
    void draw( float deltaTime ) override;
    void terminate() override;

    void setLODQuality( const uint32_t qualityIndex );
    inline uint32_t getLODQuality() const { return activeLODQuality; }
    inline bool isInitialized() const { return bInitialized; }

    void setGammaRamp( const uint32_t gammaLevel );
    inline void setGamma( const float gamma ) {
        setGammaRamp( uint32_t( Saturate( gamma ) * 10.0f ) );
    }

    virtual void onWeatherConfigChange( WeatherConfig *param_1 ) override;

    uint32_t getFreeStencilMask();
    void releaseStencilBits( uint32_t mask );

    void registerConfigListener( RenderConfigurationChangeListener *callback );
    void
    unregisterConfigListener( RenderConfigurationChangeListener *callback );
    void registerLODListener( RenderConfigurationChangeListener *callback );
    void unregisterLODListener( RenderConfigurationChangeListener *callback );

    void registerDeviceResetListener( RenderDeviceResetListener *callback );
    void unregisterDeviceResetListener( RenderDeviceResetListener *callback );
    void notifyDeviceResetListeners();

    bool resize( uint32_t width,
                 uint32_t height,
                 uint32_t refreshRate,
                 eAntiAliasingMethod antiAliasing,
                 bool bEnableHDR );
    bool resizeToWindow( uint32_t width, uint32_t height );

#ifdef OTDU_USE_IMGUI
    void drawDebug( float deltaTime ) override;
#endif

    void setupScenes( float nearZ, float farZ );
    void setupInteriorScenes( float nearZ, float farZ );
    void setSceneViewports( const float x,
                            const float y,
                            const float width,
                            const float height );
    void updateViewportDimScalars( const float x,
                                   const float y,
                                   const float width,
                                   const float height );
    void updateFovVsLOD( float param_2 );

    bool notifyConfigListeners( RenderConfigurationChangeListener *param_1,
                                const int32_t eventCode );

private:
    static constexpr int32_t kConfigListenersEventCode = 0; // +0xa694
    static constexpr int32_t kLODListenersEventCode = 3;    // +0xa69c
    static constexpr int32_t kNumSunRT = 8;
    static constexpr int32_t kNumSunDownscaleRT = 3;

private:
    std::vector<RenderPass> renderPasses;

    eAntiAliasingMethod activeAA;
    eVSyncMode vsyncMode;
    uint32_t activeLODQuality;

    Viewport defaultViewport;
    Viewport clearColorViewport;
    Viewport clearViewport;
    Viewport clearColorDepthViewport;
    Viewport clearColorStencilViewport;
    Viewport clearDepthViewport;
    Viewport viewportBack;
    Viewport viewportHUDMap;
    Viewport viewportNoise;
    Viewport viewportShadowClear;
    Viewport viewportShadow;
    Viewport viewportEnvmapBack;
    Viewport viewportEnvmapNear;
    Viewport viewportNear;
    Viewport viewportParticles;
    Viewport viewportSun;
    Viewport viewportInterior;
    Viewport viewportAvatar;
    Viewport viewportHelmet;
    Viewport viewport2D;
    Viewport viewportAfter2D;
    Viewport viewportLRFront;
    Viewport viewportLRBack;
    Viewport viewportCockpitAvatar;

    uint32_t layerBits;
    uint32_t renderWidth;
    uint32_t renderHeight;
    // 3D scene render targets (mainRT/postfx chain) size; renderWidth/Height
    // stay native for UI/cameras.
    uint32_t sceneWidth;
    uint32_t sceneHeight;
    float sceneScale;
    uint32_t frameIndex;
    uint32_t activeRenderLayers;

    float aspectRatio;
    float invAspectRatio;

    uint8_t bHDREnabled : 1;
    uint8_t bWasHDREnabled : 1;
    uint8_t bFovVsLodOn : 1;
    uint8_t bInitialized : 1;
    // OTDU_ADDITION: render targets allocated for HDR output (FP16 bloom)
    uint8_t bTargetsForHDROutput : 1;

    RuntimeRender2DB mainRTwM;
    RuntimeRender2DB scnDown4;
    RuntimeRender2DB mainRT;
    RuntimeRender2DB noiseComposite;
    RuntimeRender2DB noiseAssembleF;
    RuntimeRender2DB noiseAssembleS;
    RuntimeRender2DB oceanNMap;

    RenderTarget *pMainRTwM;
    RenderTarget *pMainRT;
    RenderTarget *pScnDown4RT;

    // Backbuffer sized RTs; no idea what they're used for (yet)
    RenderTarget *pUnknownRT;
    RenderTarget *pUnknownRT2;

    RuntimeRender2DB sun2DBs[kNumSunRT];
    RenderTarget *pSunRTs[kNumSunRT];

    RenderTarget *pNoiseCompositeRT;
    RenderTarget *pNoiseAssembleFRT;
    RenderTarget *pNoiseAssembleSRT;

    RenderTarget *pOceanNMapRT;

    FramebufferAttachments mainRTFramebuffer;
    FramebufferAttachments mainRTwMFramebuffer;
    FramebufferAttachments backbufferFramebuffer;
    FramebufferAttachments carPlayerFramebuffer;

    FramebufferAttachments sunFramebuffer;
    FramebufferAttachments sunRealLumFramebuffer;
    FramebufferAttachments sunEyeLumFramebuffer;
    FramebufferAttachments sunDazzleCoeffFramebuffer;

    FramebufferAttachments noiseCompositeFramebuffer;
    FramebufferAttachments noiseAssembleFFramebuffer;
    FramebufferAttachments noiseAssembleSFramebuffer;

    FramebufferAttachments oceanNMapFramebuffer;

    FramebufferAttachments rtArrayAVTLRFront[kNumAvtScenes];
    FramebufferAttachments rtArrayAVTLRBack[kNumAvtScenes];

    FramebufferAttachments hudMapFramebuffer;
    FramebufferAttachments shadowFramebuffer;
    FramebufferAttachments shadowCockpitFramebuffer;
    FramebufferAttachments envmapBackFramebuffer;
    FramebufferAttachments envmapMiniFramebuffer;

    FramebufferAttachments carFramebuffer;

    PostFXNodeTexSample *pPostFXMainHDR;
    PostFXNodeDownscale *pPostFXMainHDRDownscale;

    PostFXNodeTexSample *pSunAvgLum;
    PostFXNodeBlit *pSunAvgLumCopy;
    PostFXNodeTexSample *pSunDazzleLUT;
    PostFXNodeBlit *pSunDazzleLUTCopy;
    PostFXNodeTexSample *pSunBillboard;
    PostFXNodeDownscale *pSunDownscaleChain[kNumSunDownscaleRT];

    Camera camera2D;
    Camera cameraMain;

    CameraGame cameraLRFront;
    CameraGame cameraLRBack;

    CameraGame cameraShadow;
    CameraGame cameraShadowCockpit;
    Camera cameraEnvMapBack;
    Camera cameraEnvMap;

    Camera cameraReflection;
    Camera cameraHelmet;

    // 0 - Wind Params
    // 1 - Terrain Params
    // 2 - Terrain Shadow Projection Params
    // 3 - Windshield Dirtiness
    // 4 - Sun Direction
    // 5 - InstanceLOD Alpha fading (TODO: Verify)
    // 6 - ???
    // 7 - ???
    Eigen::Vector4f shaderUniforms[8];

    AmbientLight defaultAmbientLight;
    DirectionalLight defaultDirectionalLight;
    LightSetupNode lightsDefault;

    RenderScene sceneNear;
    RenderScene scenePreNear;
    RenderScene sceneNearOpaque;
    RenderScene sceneCarPlayerPrepass;
    RenderScene sceneNearPrePassVegetation;
    RenderScene sceneParticles;
    RenderScene sceneCarPlayer;
    RenderScene sceneNearOpaqueCarAlpha;
    RenderScene sceneCarPlayerCarAlpha;
    RenderScene sceneNearAfterCarAlpha;
    RenderScene sceneCarPlayerPPCarAlpha;
    RenderScene sceneNoiseComposeSlow;
    RenderScene sceneNearNoFog;
    RenderScene sceneOcclusionDOFPrepass;
    RenderScene sceneOcclusionDOF;
    RenderScene sceneNearCarAlpha;
    RenderScene sceneNoiseAssembleSlow;
    RenderScene sceneNoiseComposeFast;
    RenderScene sceneNoiseAssembleFast;
    RenderScene sceneOceanNmap;
    RenderScene sceneAVTLRFront[kNumAvtScenes];
    RenderScene sceneAVTLRBack[kNumAvtScenes];
    RenderScene sceneHUDMap;
    RenderScene sceneShadowClear;
    RenderScene sceneShadow;
    RenderScene sceneShadowCockpitClear;
    RenderScene sceneShadowCockpit;
    RenderScene sceneEnvMapBack;
    RenderScene sceneEnvMap;
    RenderScene sceneBack;
    RenderScene sceneEnvMapMini;
    RenderScene sceneSunComputeEyeLum;
    RenderScene sceneSunComputeDazzleCoeff;
    RenderScene sceneOcclusion;
    RenderScene sceneBack2D;
    RenderScene sceneClearDepth;
    RenderScene sceneReflectPrepass;
    RenderScene sceneReflect;
    RenderScene sceneNearCompositing;
    RenderScene sceneSunCore;
    RenderScene sceneCarPlayerCompositing;
    RenderScene sceneCockpit;
    RenderScene sceneOcclusionCockpit;
    RenderScene sceneCockpitAvatarPrepassCarAlpha;
    RenderScene sceneCockpitAvatarPrepass;
    RenderScene sceneCockpitCarAlpha;
    RenderScene scenePostCockpit;
    RenderScene sceneCockpitAvatar;
    RenderScene sceneCockpitAvatarCarAlpha;
    RenderScene sceneSunHalo;
    RenderScene sceneSunMarker;
    RenderScene sceneHelmet;
    RenderScene sceneHelmetCarAlpha;
    RenderScene sceneSunExtractMarker;
    RenderScene sceneCockpitCompositing;
    RenderScene sceneSunDazzle;
    RenderScene sceneSpotMap2D;
    RenderScene sceneBefore2D;
    RenderScene scene2D;
    RenderScene sceneAfter2D;

    AmbientLight ambientLightBack;
    DirectionalLight directionalLightBack;
    LightSetupNode lightsBack;

    AmbientLight default2DAmbientLight;
    DirectionalLight default2DDirectionalLight;
    LightSetupNode lights2DDefault;

    Eigen::Vector4f lightLRAmbient;
    Eigen::Vector4f lightLRDiffuse;
    Eigen::Vector3f lightLRDirectionFront;
    Eigen::Vector3f lightLRDirectionBack;

    DirectionalLight lightLRFront;
    DirectionalLight lightLRBack;
    LightSetupNode lightsLRFront;
    LightSetupNode lightsLRBack;

    LightSetupNode lightsEnvmap;

    float globalLODFactor;
    float fovVsLodFactor;
    float fovVsLodFactorStart;
    float fovVsLodFactorEnd;
    float impostorFarDistanceScale;
    float lineMipBias;

    float vegetationUVAFactor;
    float vegetationFactor;
    float vegetationPeriod;
    float treeWindSpeedLimit;
    float vegetationWindSpeedLimit;

    float hmapBeginFadeDist;
    float hmapFadeLength;

    float nearPlane;
    float farPlane;
    float lodFarPlane;
    float interiorNearPlane;
    float interiorFarPlane;

    Eigen::Vector3f sunDirection;

    RenderScene *pActiveScene;
    Camera *pActiveCamera;

    RenderConfigurationChangeListener *pListeners;
    RenderConfigurationChangeListener *pLODListeners;

    int32_t deviceResetReason;
    RenderDeviceResetListener *pDeviceResetListeners;

private:
    static void AppendListener( RenderConfigurationChangeListener *&pHead,
                                RenderConfigurationChangeListener *callback );
    static void RemoveListener( RenderConfigurationChangeListener *&pHead,
                                RenderConfigurationChangeListener *callback );

private:
    bool allocateDeviceResources();

    bool setupSunPostFXStack();

    bool allocateRenderTargets();
    bool allocateAtmosphereResources();

    void setupRenderPasses();

    void updateWind();
    void destroyDeviceResources();
    void FUN_00990290();
    void FUN_00993df0();
    void FUN_00994330();

    bool linkPostFXNodes();

    void updateSceneDimensions();
    bool allocateUpscalePass();
    void drawUpscalePass();
};

extern GSRender *gpRender;

// OTDU_ADDITION: draw distance setting (Options > Video > Quality,
// OpenTDU.ini): impostor far distance scale (far impostor field) and lamp glow
// quality.
enum eDrawDistance : int32_t {
    DD_Low = 0, // Retail impostor distance
    DD_Default,
    DD_High,
    DD_Ultra,

    DD_Count
};

void SetDrawDistance( eDrawDistance level );
eDrawDistance GetDrawDistance();
// Radius (in areas, around the current one) of the terrain area ring drawn
// instead of the coarse level heightmap. 0 = retail.
int32_t GetDrawDistanceAreaRadius();
// Scale of the area terrain LOD coefficient (smaller = finer tiles further).
float GetDrawDistanceAreaLODCoefScale();
static constexpr int32_t kMaxDrawDistanceAreaRadius = 3;
