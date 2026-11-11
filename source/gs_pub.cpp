#include "shared.h"
#include "gs_pub.h"

#include "core/arg_parser.h"

static bool gNoPub = false; // DAT_0143f636
static CmdLineArg CmdLineArgNoPub( "nopub",
                                   []( const char *pArg ) { gNoPub = true; } );
int32_t gPubBandwidth = 0;             // DAT_0140ab3c
int32_t gPubVisibilityMax = 0;         // DAT_0140ab40
float gPubVisibilityMaxSquared = 0.0f; // DAT_0140ab44

GSPub *gpPub = nullptr;

GSPub::GSPub() : GameSystem() { gpPub = this; }

GSPub::~GSPub() {}

bool GSPub::initialize( TestDriveGameInstance * ) { return true; }

void GSPub::terminate() {}
