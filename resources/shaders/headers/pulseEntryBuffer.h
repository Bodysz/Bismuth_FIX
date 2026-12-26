#define PULSE_FLAG_IS_BASE_ONLY   (1u << 27)
#define PULSE_FLAG_IS_DETAIL_ONLY (1u << 28)
#define PULSE_FLAG_IS_HSV         (1u << 29)
#define PULSE_FLAG_IS_DYNAMIC_HSV (1u << 30)
#define PULSE_FLAG_IS_ACTIVE      (1u << 31)
#define PULSE_FLAG_GET_COLOR_CHANNEL(F) ((F) & 0x7ffu)

struct PulseEntry {
    uint flags;
    float value;
    uint color;
    PackedHSV hsv;
};

STORAGE_BUFFER(PULSE_ENTRY_BUFFER_BINDING) PulseEntryBuffer {
    PulseEntry u_pulseEntries[FIXED_OR_UNSIZED(1)];
};

#ifdef GLSL

vec3 applyPulseEntry(vec3 color, PulseEntry entry) {
    if (entry.value <= 0.0)
        return color;

    vec3 target;

    if ((entry.flags & PULSE_FLAG_IS_HSV) == 0u)
        target = unpackColor(entry.color);
    else {
        uint colorChannel = PULSE_FLAG_GET_COLOR_CHANNEL(entry.flags);
        PackedHSV hsv     = entry.hsv;

        if ((entry.flags & PULSE_FLAG_IS_DYNAMIC_HSV) != 0u && entry.value != 1.0)
            hsv = getMultipliedHSV(hsv, entry.value);

        target = applyHSV(hsv, colorChannel != 0u ? getColorOfChannel(colorChannel) : color);
    }

    return entry.value >= 1.0 ? target : mixColors(color, target, entry.value);
}

vec3 applyPulseEntries(vec3 color, uint pulseIndex, bool isBaseColor) {
    // The first entry is always empty
    if (pulseIndex == 0u)
        return color;

    uint skipFlag = isBaseColor ? PULSE_FLAG_IS_DETAIL_ONLY : PULSE_FLAG_IS_BASE_ONLY;

    for (;; pulseIndex++) {
        PulseEntry entry = u_pulseEntries[pulseIndex];
        if (entry.flags == 0u)
            return color;

        if ((entry.flags & skipFlag) == 0u)
            color = applyPulseEntry(color, entry);
    }
}

#endif // GLSL
