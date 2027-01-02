#pragma once

#include <cstddef>

// Conservation & solver diagnostics (tracked in voxel volume units).
struct WaterDiagnostics {
    double initialVolume   = 0.0;
    double currentVolume   = 0.0;
    double injectedVolume  = 0.0;
    double drainedVolume   = 0.0;
    double displacedVolume = 0.0;
    double numericalError  = 0.0;

    size_t activeCells     = 0;
    double lastStepFlux    = 0.0;

    void recomputeError() {
        const double expected = initialVolume + injectedVolume - drainedVolume;
        numericalError = currentVolume - expected;
    }
};
