#pragma once

namespace brunner::platform
{
    // The processor's vector extensions that the system also saves and restores, so that
    // code may use them; read once.
    struct CPUFeatures
    {
        bool AVX2 = false;
        bool AVX512F = false;
        // AVX-512's byte and word instructions, which need AVX512F.
        bool AVX512BW = false;
    };

    const CPUFeatures& cpuFeatures() noexcept;
}
