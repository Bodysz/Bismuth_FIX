/*
    Area triggers and custom enter effects change every object on its
    own, depending on how far away it is from something. Both of them
    work almost the same way, so they are described with the same struct.
*/

// The most effects that can be active at the same time
#define AREA_EFFECT_LIMIT 4096

/*
    Every object uses a couple of these in a row, starting from an index
    of its own. All the objects get a new one when the level restarts.
*/
#define AREA_VARIANCE_COUNT  2000
#define AREA_VARIANCE_STARTS 1901
#define AREA_VARIANCE_BITS   11
#define AREA_VARIANCE_MASK   0x7ffu

// Positions that are closer to each other than this are the same
#define AREA_CENTER_MARGIN 0.001

#define AREA_VARIANCE_LENGTH   0u
#define AREA_VARIANCE_OFFSET   1u
#define AREA_VARIANCE_OFFSET_Y 2u
#define AREA_VARIANCE_MOVE_X   8u
#define AREA_VARIANCE_MOVE_Y   9u
#define AREA_VARIANCE_DISTANCE 10u
#define AREA_VARIANCE_ANGLE    11u
#define AREA_VARIANCE_SCALE_X  12u
#define AREA_VARIANCE_SCALE_Y  13u
#define AREA_VARIANCE_ROTATION 18u

// The game applies them in this order
#define AREA_TYPE_SCALE  0u
#define AREA_TYPE_ROTATE 1u
#define AREA_TYPE_MOVE   2u
#define AREA_TYPE_FADE   3u
#define AREA_TYPE_TINT   4u
#define AREA_TYPE_COUNT  5

#define AREA_FLAGS_TYPE(F)        ((F) & 0x7u)
// Without one of these, the distance goes in every direction
#define AREA_FLAG_HORIZONTAL      (1u << 3)
#define AREA_FLAG_VERTICAL        (1u << 4)
#define AREA_FLAG_INBOUND         (1u << 5)
#define AREA_FLAG_XY_MODE         (1u << 6)
#define AREA_FLAG_RELATIVE        (1u << 7)
#define AREA_FLAG_HSV             (1u << 8)
#define AREA_FLAG_HSV_SAT_ADD     (1u << 9)
#define AREA_FLAG_HSV_VAL_ADD     (1u << 10)
#define AREA_FLAG_IS_BASE_ONLY    (1u << 11)
#define AREA_FLAG_IS_DETAIL_ONLY  (1u << 12)
#define AREA_FLAG_HAS_SECTIONS    (1u << 13)

struct AreaEffect {
    vec2 center;
    vec2 offsetVariance;

    float length;
    float lengthVariance;
    // What the distance is multiplied with on both sides of the center
    float modFront;
    float modBack;

    float deadzone;
    uint flags;
    // First value of the easing curve, or the color channel of a tint
    uint curve;
    // The curve has this many steps, or none if there is no easing
    float curveSteps;

    /*
        Scale:                 x, x variance, y, y variance
        Rotate:                angle, angle variance
        Move:                  distance, distance variance, angle, angle variance
        Move (XY mode):        x, x variance, y, y variance
        Move (relative mode):  distance, distance variance, relative fade
        Fade:                  opacity in the center, opacity on the outside
        Tint:                  amount
        Tint (HSV):            hue, saturation, brightness
    */
    vec4 values;

    // The first and the last section that are close enough to the center
    vec4 sections;
};

/*
    Objects can be linked together or have a parent. They act as one
    in this case, everything depends on where the parent is.
*/
struct AreaCluster {
    vec2 parentPosition;
    vec2 centerPosition;
    uint parentCombination;
    uint centerCombination;
    uint parentVariance;
    // Index of the parent as an object, or one of the values below if the game draws it
    uint parentInstance;
};

// Whether the parent was on the screen in the previous frame
#define AREA_PARENT_NOT_SHOWN 0xfffffffeu
#define AREA_PARENT_SHOWN     0xffffffffu

/*
    The lists tell which effects have to be applied to an object. The
    first part of it says where the lists start (or 0 if there is none).

    A list starts with the number of effects, the number of effects before
    the first tint and how far it can move an object (negative if unknown).
*/
#define AREA_LIST_OF_CHANNEL(Channel_, IsEntering_) ((Channel_) * 2u + ((IsEntering_) ? 0u : 1u))
#define AREA_LIST_OF_CLASS(Class_)                  (ENTER_CHANNEL_LIMIT * 2u + (Class_))
#define AREA_LIST_HEADER_SIZE 3u

// The object acts as one with everything it is linked to
#define AREA_ENTRY_IS_LINKED 0x80000000u
#define AREA_ENTRY_EFFECT_MASK 0xffffu

STORAGE_BUFFER(AREA_EFFECT_BUFFER_BINDING) AreaEffectBuffer {
    AreaEffect u_areaEffects[AREA_EFFECT_LIMIT];
    uint u_areaLists[FIXED_OR_UNSIZED(1)];
};

STORAGE_BUFFER(AREA_CURVE_BUFFER_BINDING) AreaCurveBuffer {
    float u_varianceValues[AREA_VARIANCE_COUNT];
    float u_easingCurves[FIXED_OR_UNSIZED(1)];
};

STORAGE_BUFFER(AREA_CLUSTER_BUFFER_BINDING) AreaClusterBuffer {
    AreaCluster u_areaClusters[FIXED_OR_UNSIZED(1)];
};

#ifdef GLSL

uint getVarianceStart(uint variance) {
    return ((variance & AREA_VARIANCE_MASK) + u_varianceShift) % uint(AREA_VARIANCE_STARTS);
}

float getVariance(uint variance, uint offset) {
    return u_varianceValues[variance + offset];
}

/*
    The game only goes through the objects that are in the sections around the center,
    and through the ones that are on the screen already. The offset of the effect doesn't
    move these sections, it only changes how many of them there are.
*/
bool isInAreaSections(AreaEffect effect, vec2 position, bool wasShown) {
    if (wasShown || (effect.flags & AREA_FLAG_HAS_SECTIONS) == 0u)
        return true;

    vec2 section = max(floor(position * u_sectionFactor), vec2(0.0));
    return all(greaterThanEqual(section, effect.sections.xy)) &&
           all(lessThanEqual(section, effect.sections.zw));
}

/*
    Tells how far away something is from the center of an effect. The
    effect is the strongest at 0 and doesn't do anything anymore at 1.
*/
float getAreaValue(AreaEffect effect, vec2 position, uint variance) {
    float value;

    if ((effect.flags & (AREA_FLAG_HORIZONTAL | AREA_FLAG_VERTICAL)) != 0u) {
        value = (effect.flags & AREA_FLAG_HORIZONTAL) != 0u
            ? position.x - effect.center.x
            : position.y - effect.center.y;
        value += effect.offsetVariance.x * getVariance(variance, AREA_VARIANCE_OFFSET);
        value *= value < 0.0 ? effect.modFront : effect.modBack;
    } else {
        value = distance(position, effect.center + effect.offsetVariance * vec2(
            getVariance(variance, AREA_VARIANCE_OFFSET),
            getVariance(variance, AREA_VARIANCE_OFFSET_Y)
        ));
    }

    float effectLength = trunc(effect.length + effect.lengthVariance * getVariance(variance, AREA_VARIANCE_LENGTH));

    if (effectLength != 0.0)
        value /= effectLength;
    else
        value = value < 0.0 ? 0.0 : 1.0;

    if (effect.deadzone != 0.0)
        value = effect.deadzone != 1.0
            ? (value - effect.deadzone) / (1.0 - effect.deadzone)
            : (value < 1.0 ? 0.0 : 1.0);

    value = clamp(value, 0.0, 1.0);
    return (effect.flags & AREA_FLAG_INBOUND) != 0u ? 1.0 - value : value;
}

float getEasedAreaValue(AreaEffect effect, float value) {
    if (effect.curveSteps == 0.0)
        return value;

    float position = value * effect.curveSteps;
    float first    = clamp(floor(position), 0.0, effect.curveSteps - 1.0);
    uint index     = effect.curve + uint(first);

    return mix(u_easingCurves[index], u_easingCurves[index + 1u], position - first);
}

vec2 getAreaScale(AreaEffect effect, float value, uint variance) {
    vec2 scale = effect.values.xz + effect.values.yw * vec2(
        getVariance(variance, AREA_VARIANCE_SCALE_X),
        getVariance(variance, AREA_VARIANCE_SCALE_Y)
    );

    // The game thinks that nothing has been set in this case
    if (scale == vec2(0.0))
        return vec2(1.0);

    return (scale - 1.0) * (1.0 - getEasedAreaValue(effect, value)) + 1.0;
}

// Effects that don't rotate this object at all are skipped by the game
bool hasAreaRotation(AreaEffect effect, uint variance) {
    return effect.values.x + effect.values.y * getVariance(variance, AREA_VARIANCE_ROTATION) != 0.0;
}

// In radians and counterclockwise
float getAreaRotation(AreaEffect effect, float value, uint variance) {
    float angle = effect.values.x + effect.values.y * getVariance(variance, AREA_VARIANCE_ROTATION);
    return -radians(angle * (1.0 - getEasedAreaValue(effect, value)));
}

vec2 getAreaMovement(AreaEffect effect, float value, vec2 position, uint variance) {
    float strength = 1.0 - getEasedAreaValue(effect, value);

    if ((effect.flags & AREA_FLAG_XY_MODE) != 0u) {
        return strength * (effect.values.xz + effect.values.yw * vec2(
            getVariance(variance, AREA_VARIANCE_MOVE_X),
            getVariance(variance, AREA_VARIANCE_MOVE_Y)
        ));
    }

    strength *= effect.values.x + effect.values.y * getVariance(variance, AREA_VARIANCE_DISTANCE);

    if ((effect.flags & AREA_FLAG_RELATIVE) != 0u) {
        vec2 offset = position - effect.center;
        float offsetLength = length(offset);

        // The object itself could be the center
        if (offsetLength <= AREA_CENTER_MARGIN)
            return vec2(0.0);
        // The movement slowly fades away close to the center
        if (offsetLength < effect.values.z)
            strength *= offsetLength / effect.values.z;
        return offset / offsetLength * strength;
    }

    float angle = effect.values.z + effect.values.w * getVariance(variance, AREA_VARIANCE_ANGLE);
    angle = radians(angle - 90.0);
    return vec2(cos(angle), sin(angle)) * strength;
}

vec3 getAreaTint(AreaEffect effect, float value, vec3 color) {
    if ((effect.flags & AREA_FLAG_HSV) != 0u) {
        uint flags = ((effect.flags & AREA_FLAG_HSV_SAT_ADD) != 0u ? HSV_SAT_ADD : 0u) |
                     ((effect.flags & AREA_FLAG_HSV_VAL_ADD) != 0u ? HSV_VAL_ADD : 0u);

        PackedHSV hsv = PackedHSV(effect.values.x, effect.values.y, effect.values.z, flags);
        return applyHSV(getMultipliedHSV(hsv, 1.0 - value), color);
    }

    vec3 target = getColorOfChannel(effect.curve);
    precise float rest = effect.values.x * value + (1.0 - effect.values.x);

    if (rest <= 0.0)
        return target;
    if (rest >= 1.0)
        return color;

    return mixColors(target, color, rest);
}

#endif // GLSL
