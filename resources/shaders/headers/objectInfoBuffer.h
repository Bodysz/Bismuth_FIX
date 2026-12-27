#define OBJECT_FLAG_USES_AUDIO_SCALE      (1u << 0)
#define OBJECT_FLAG_CUSTOM_AUDIO_SCALE    (1u << 1)
#define OBJECT_FLAG_SPECIAL_GLOW_COLOR    (1u << 2)
#define OBJECT_FLAG_IS_GLOW_COLOR_LBG     (1u << 3)
#define OBJECT_FLAG_HAS_STATIC_GLOW_COLOR (1u << 4)
#define OBJECT_FLAG_HAS_BASE_HSV          (1u << 5)
#define OBJECT_FLAG_HAS_DETAIL_HSV        (1u << 6)
#define OBJECT_FLAG_CANT_ROTATE           (1u << 7)
#define OBJECT_FLAG_IS_BLACK              (1u << 8)
#define OBJECT_FLAG_PULSES_AS_DETAIL      (1u << 9)
#define OBJECT_FLAG_IGNORE_FADE           (1u << 10)
#define OBJECT_FLAG_IGNORE_ENTER          (1u << 11)
#define OBJECT_FLAG_NO_IDLE_FADE          (1u << 12)
// These bring the fade back when the color is blending
#define OBJECT_FLAG_BASE_BLENDING_FADES   (1u << 13)
#define OBJECT_FLAG_DETAIL_BLENDING_FADES (1u << 14)
#define OBJECT_FLAG_HAS_DETAIL            (1u << 15)
// Most objects stop doing this while they are transparent
#define OBJECT_FLAG_ALWAYS_ANIMATES       (1u << 16)
// These don't care about the blending option of a color channel
#define OBJECT_FLAG_NEVER_BLENDS          (1u << 17)
// The size isn't the one of its image, this is for objects that are made of multiple parts
#define OBJECT_FLAG_HAS_OWN_BOX           (1u << 18)
// The way the object is flipped at the start of the level
#define OBJECT_FLAG_STARTS_FLIPPED_X      (1u << 19)
#define OBJECT_FLAG_STARTS_FLIPPED_Y      (1u << 20)

// Tells from which one of the angles below an object starts, 0 if it's none of them
#define OBJECT_FLAGS_START_ANGLE_SHIFT 21
#define OBJECT_FLAGS_START_ANGLE(F)    (((F) >> OBJECT_FLAGS_START_ANGLE_SHIFT) & 15u)
// From -315 to 315 degrees
#define START_ANGLE_COUNT 15
#define START_ANGLE_STEP  45.0f

// Objects that share their color with the back of a portal have the number of that color in here
#define OBJECT_FLAGS_PORTAL_COLOR_SHIFT 27
#define OBJECT_FLAGS_PORTAL_COLOR(F)    ((F) >> OBJECT_FLAGS_PORTAL_COLOR_SHIFT)
#define PORTAL_COLOR_LIMIT              32

/*
    Rendering info of an object that never changes.
    Objects that look the same share the same info.
*/
struct ObjectInfo {
    uint flags;
    // In radians per second
    float rotationSpeed;
    // Size of the object without any scaling, 0 if it's not known
    float width;
    float height;
    // How far the center of that is from the position of the object
    float boxOffsetX;
    float boxOffsetY;
    // Object, child and glow opacity
    float objectOpacity;
    float childOpacity;
    float glowOpacity;
    float audioScaleMin;
    float audioScaleMax;
    // Base color channel in the low 16 bits, detail color channel in the high 16 bits
    uint colorChannels;
    uint enterChannel;
    PackedHSV baseHSV;
    PackedHSV detailHSV;

#ifdef __cplusplus
    auto operator<=>(const ObjectInfo&) const = default;
#endif
};

STORAGE_BUFFER(OBJECT_INFO_BUFFER_BINDING) ObjectInfoBuffer {
    ObjectInfo u_objectInfos[FIXED_OR_UNSIZED(1)];
};

struct ObjectInstance {
    // Rotation and scale of the object at the start of the level
    mat2 startTransform;
    uint info;
    // Variance index in the low 11 bits, followed by the index of
    // the area cluster or 0 if the object is not linked to anything
    uint area;
};

/*
    Things about an object that depend on what happened to it in the
    previous frames. Most of these have the frame in the high 16 bits.
*/
struct ObjectState {
    /*
        The effect the object is currently entering or leaving the screen with.
        The game decides on this once when the object gets close to the edge
        of the screen and sticks with it until the effect is over.
    */
    uint enter;
    // Which image of its animation the object is showing
    uint image;
    // If the object is black
    uint color;
    // How far off the screen the object already starts to fade, there is no frame in this one
    float fadeMargin;
    /*
        Replaces the start transform after the object has been through a mirror portal.
        There are two of them so that the sprites of an object, which are all handled at
        once, can still see how it was before this frame.
    */
    vec4 mirroredStarts[2];
    // The attempt those belong to, the axes that are flipped and which slot is the latest
    uint mirrors[2];
    // The opacity that the glow got from its object the last time it has changed
    uint glow;
    // If the object was close enough to the screen to be shown, only for objects with area effects
    uint visibility;
    // The rotation left behind by a custom enter effect, with the same two slots as above
    float enterRotations[2];
    uint enterRotationStates[2];
};

// Objects this close to the edge of the screen are still entering or leaving
#define ENTER_EDGE 70.0

// This effect lets every object come from another direction
#define ENTER_CHAOTIC           11
#define CHAOTIC_ENTER_LAST_STEP 511u
#define CHAOTIC_ENTER_ANGLE(S)  (float(S) / float(CHAOTIC_ENTER_LAST_STEP) * 360.0 - 180.0)

#ifdef __cplusplus
inline
#endif
uint getChaoticEnterStep(uint instance, uint frame) {
    uint value = instance * 31u + (frame >> 6);
    value = (value ^ (value >> 16)) * 0x45d9f3bu;
    value = (value ^ (value >> 16)) * 0x45d9f3bu;
    return (value ^ (value >> 16)) & CHAOTIC_ENTER_LAST_STEP;
}
