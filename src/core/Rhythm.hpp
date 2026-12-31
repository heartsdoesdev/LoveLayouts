#pragma once
#include "Types.hpp"
namespace love {
// Finds tempo, first beat, note onsets and loudness from mono samples.
Analysis analyze(std::vector<float> const& mono, int sampleRate);
}
