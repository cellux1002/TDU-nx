// Nintendo Switch (Horizon) entry point for OpenTDU.
// libnx provides main() and expects the NRO to return to hbmenu on exit.
#include "shared.h"
#include "tdu_instance.h"

#ifdef OTDU_SWITCH

extern "C" void userAppInit(void) {
    // No init needed; SDL and libnx services are started by the engine.
}

extern "C" void userAppExit(void) {
}

int main(int argc, char *argv[]) {
    return TestDrive::InitAndRun((const char **)argv, argc);
}

#endif // OTDU_SWITCH
