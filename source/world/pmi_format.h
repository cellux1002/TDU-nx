#pragma once

static constexpr uint32_t kPMIMagic = 0x494d502e;         // ".PMI"
static constexpr float kPMIScaleFactor = 1.0f / 16384.0f; // DAT_00f41ec0
static constexpr float kPMIPositionFactor = 1.0f / 64.0f; // DAT_00f41ebc
static constexpr float kPMIPositionOffset = 128.0f;       // DAT_00f4176c
