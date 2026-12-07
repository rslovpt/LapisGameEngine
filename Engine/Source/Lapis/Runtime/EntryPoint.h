#pragma once
// Include exactly once, in the game's main .cpp, after defining
// Lapis::CreateApplication().

#include <memory>

#include "Lapis/Runtime/Application.h"

int main(int argc, char** argv) {
    // Owned by a unique_ptr: destroyed on every exit path.
    const std::unique_ptr<Lapis::Application> app(Lapis::CreateApplication(argc, argv));
    return app ? app->Run() : 1;
}
