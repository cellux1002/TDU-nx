#pragma once

// BCPL linear congruential generator used by TDU1
class RandomGen {
public:
    uint32_t getRandomUint32() {
        state = state * 0x7ff8a3ed + 0x2aa01d31;
        return state;
    }

    inline void setSeed( uint32_t seed ) { state = seed; }
    inline uint32_t getSeed() const { return state; }

private:
    uint32_t state = 0u;
};

// floor( rand01 * range ), matching the original's
// FloatToUint( (rng / 2^32) * range ).
inline uint32_t RandomBelow( RandomGen &randomGen, const uint32_t range ) {
    const uint64_t r = randomGen.getRandomUint32();
    return static_cast<uint32_t>( ( r * range ) >> 32 );
}

// rng / 2^32 in [0, 1).
inline float RandomUnit( RandomGen &randomGen ) {
    return static_cast<float>(
        static_cast<double>( randomGen.getRandomUint32() ) / 4294967296.0 );
}

static constexpr float kRandomToUnit = 2.3283064e-10f; // DAT_00f418e4
