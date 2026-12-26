struct PackedHSV {
    // From -180 to 180
    float hue;
    float saturation;
    float brightness;
    uint flags;

#ifdef __cplusplus
    auto operator<=>(const PackedHSV&) const = default;
#endif
};

#define HSV_SAT_ADD 0x1u
#define HSV_VAL_ADD 0x2u

#ifdef GLSL

/*
    Colors go from 0 to 255 in here and never have anything after the decimal
    point. The game rounds them down after every single step, so the only way to
    end up with the same color is to do the same calculations in the same order.
*/

// The game uses doubles for some of it
#ifdef GL_ARB_gpu_shader_fp64
#define real double
#else
#define real float
#endif

// The game stores this one as a float
const float SECTORS_PER_DEGREE = 0.01666666753590107;
// Saturation and brightness never get lower than this
const float MIN_HSV_VALUE = 0.0001;

vec3 unpackColor(uint color) {
    return vec3(color & 0xffu, (color >> 8) & 0xffu, (color >> 16) & 0xffu);
}

uint packColor(vec3 color, float opacity) {
    uvec4 values = uvec4(color, opacity);
    return values.r | (values.g << 8) | (values.b << 16) | (values.a << 24);
}

// Moves the first color towards the second one
vec3 mixColors(vec3 first, vec3 second, float amount) {
    precise vec3 difference = (second - first) * amount;
    precise vec3 result     = difference + first;
    return trunc(result);
}

real limitHSVValue(real value) {
    value = min(value, real(1.0));
    return value < real(MIN_HSV_VALUE) ? real(MIN_HSV_VALUE) : value;
}

vec3 applyHSV(PackedHSV hsv, vec3 color) {
    if (hsv.hue == 0.0 && hsv.saturation == 1.0 && hsv.brightness == 1.0 && hsv.flags == 0u)
        return color;

    precise vec3 scaled = color * 0.0039215689;
    real red   = scaled.r;
    real green = scaled.g;
    real blue  = scaled.b;

    //// FROM RGB TO HSV ////
    precise real brightness = max(max(red, green), blue);
    precise real range      = brightness - min(min(red, green), blue);
    precise real saturation = 0.0;
    precise real hue        = -1.0;

    if (brightness > 0.0) {
        saturation = range / brightness;

        if (range == 0.0)
            hue = 0.0;
        else if (red >= brightness)
            hue = (green - blue) / range;
        else if (green >= brightness)
            hue = (blue - red) / range + 2.0;
        else
            hue = (red - green) / range + 4.0;

        hue = hue * 60.0;
        if (hue < 0.0)
            hue = hue + 360.0;
    }

    //// APPLY THE CHANGES ////
    if (hsv.hue != 0.0) {
        hue = hue + hsv.hue;
        if (hue < 0.0)
            hue = hue + 360.0;
        else if (hue > 360.0)
            hue = real(int(hue) % 360);
    }

    saturation = (hsv.flags & HSV_SAT_ADD) != 0u ? saturation + hsv.saturation : saturation * hsv.saturation;
    brightness = (hsv.flags & HSV_VAL_ADD) != 0u ? brightness + hsv.brightness : brightness * hsv.brightness;
    saturation = limitHSVValue(saturation);
    brightness = limitHSVValue(brightness);

    //// FROM HSV TO RGB ////
    if (hue >= 360.0)
        hue = 0.0;
    hue = hue * SECTORS_PER_DEGREE;

    int sector = int(hue);
    precise real rest    = hue - real(sector);
    precise real lowest  = (1.0 - saturation) * brightness;
    precise real falling = (1.0 - rest * saturation) * brightness;
    precise real rising  = (1.0 - (1.0 - rest) * saturation) * brightness;

    switch (sector) {
    case 0:  red = brightness; green = rising;     blue = lowest;     break;
    case 1:  red = falling;    green = brightness; blue = lowest;     break;
    case 2:  red = lowest;     green = brightness; blue = rising;     break;
    case 3:  red = lowest;     green = falling;    blue = brightness; break;
    case 4:  red = rising;     green = lowest;     blue = brightness; break;
    default: red = brightness; green = lowest;     blue = falling;    break;
    }

    // Colors that end up out of range overflow
    return vec3(ivec3(int(red * 255.0), int(green * 255.0), int(blue * 255.0)) & 0xff);
}

PackedHSV getMultipliedHSV(PackedHSV hsv, float factor) {
    precise float rest       = 1.0 - factor;
    precise float saturation = hsv.saturation * factor;
    precise float brightness = hsv.brightness * factor;

    if ((hsv.flags & HSV_SAT_ADD) == 0u)
        saturation = saturation + rest;
    if ((hsv.flags & HSV_VAL_ADD) == 0u)
        brightness = brightness + rest;

    return PackedHSV(hsv.hue * factor, saturation, brightness, hsv.flags);
}

// What the 'lighter' color channel does to a color
vec3 getLighterColor(vec3 color) {
    return applyHSV(PackedHSV(0.0, 0.65, 0.15, HSV_VAL_ADD), color);
}

/*
    The opacity is already a part of the color when it gets drawn. This has
    to be the closest possible number to the opacity divided by 255, which
    a graphics card doesn't guarantee for a regular division.
*/
vec3 premultiplyColor(vec3 color, float opacity) {
    const float INVERSE = 1.0 / 255.0;

    precise float factor = opacity * INVERSE;
    precise float error  = fma(-factor, 255.0, opacity);
    factor = fma(error, INVERSE, factor);

    precise vec3 result = color * factor;
    return trunc(result);
}

#endif
