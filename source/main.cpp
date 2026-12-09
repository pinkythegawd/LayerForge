// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// main.cpp - Entry point: system services, Citro2D frame and the run loop.

#include <3ds.h>
#include <citro2d.h>

#include "app.hpp"

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    {
        forge::App app;
        if (R_SUCCEEDED(app.init()))
            app.run();
        app.shutdown();
    }

    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
