#define ENTER_CHANNEL_LIMIT 256

// Counts the attempts, but only the ones that went through a mirror portal
#define MIRROR_STATE_ATTEMPT(S)   ((S) & 0x3fu)
#define MIRROR_ATTEMPT_LIMIT      64
// More than half of the animation is over
#define MIRROR_STATE_IS_FLIPPED   0x40u
// The same portal has been taken back before the animation was over
#define MIRROR_STATE_IS_RETURNING 0x80u
// The level is going back to how it was before the first portal
#define MIRROR_STATE_IS_LEAVING   0x100u
// The animation is over, every object on the screen gets its first rotation back
#define MIRROR_STATE_IS_FINISHED  0x200u

#define ATTEMPT_LIMIT 64

#define MOVEMENT_NONE     0
#define MOVEMENT_ANY      1
// Only the objects that are still busy with an enter effect
#define MOVEMENT_LEFTOVER 2

/*
    This is the uniform buffer used to store
    game state uniforms.
*/
UNIFORM_BUFFER(GAME_STATE_BUFFER_BINDING) GameStateBuffer {
    // The part of the level that gets drawn, this can be more than what fits on the screen
    vec2  u_cameraPosition;
    vec2  u_cameraRight;
    vec2  u_cameraUp;
    vec2  u_cameraSize;

    // Used for the fade and enter effects at the edges of the screen
    vec2  u_enterCamera;
    float u_enterCameraWidth;
    float u_enterCameraHalfWidth;
    float u_enterCenterY;

    float u_timer;
    // How long the level has been going on, unlike the timer above this starts over
    float u_levelTime;
    float u_audioScale;
    float u_cullScale;

    // Used for mirror portal effect
    float u_flipCameraX;
    float u_flipWidth;
    float u_flipProgress;

    // Goes up every frame and skips some frames when the level restarts
    uint  u_frame;

    RGBA  u_lightBGColor;

    // Changes the random values used by every object
    uint  u_varianceShift;

    // Whether something is able to move objects back onto the screen, one of the values below
    uint  u_canObjectsMove;

    // The game only shows objects that are in these sections (left, bottom, right, top)
    vec2  u_sectionFactor;
    vec4  u_activeSections;

    // And they have to be touching this part of the level (left, bottom, right, top)
    vec4  u_activeArea;

    // Every bit is a portal color that is white right now
    uint  u_whitePortals;

    // What mirror portals do to the objects, 0 if there hasn't been one in this attempt
    uint  u_mirrorState;

    // Counts from 1 to ATTEMPT_LIMIT - 1 and then starts over
    uint  u_attempt;

    // Whether something looks at the opacity of the image afterwards, only the shader triggers do that
    uint  u_isOpacityUsed;

    // Active effect per channel, entering in the low 16 bits and leaving in the high 16 bits
    uvec4 u_enterEffects[ENTER_CHANNEL_LIMIT / 4];
};
