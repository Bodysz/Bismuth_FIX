/*
    When an object gets close to the edge of the screen, the game only sees it as upright
    or lying on its side if its angle is exactly right. A couple of small rotations rarely
    add up to a whole number of degrees again, so this has to be known for every direction
    an object can start with.
*/
#define DIRECTION_UNKNOWN 0u
#define DIRECTION_UPRIGHT 1u
#define DIRECTION_LYING   2u
#define DIRECTION_SLANTED 3u

#define DIRECTION_BITS 2
#define DIRECTION_MASK 3u

/*
    The current state of a group combination.
    This info can change every frame.
*/
struct GroupCombinationState {
    // Applied to the position of an object, see 'getGroupedPosition'
    mat2 positionalTransform;
    // Applied to the object itself
    mat2 localTransform;
    // Same as above but without rotate triggers, for objects that can't be rotated
    mat2 scaleTransform;
    vec2 offset;
    // Scale without a center, this one is applied before the rotation of the object
    vec2 objectScale;
    // Negative if a group of this combination is disabled
    float opacity;
    uint pulseIndex;
    // How much bigger an object can get because of the transforms above
    float cullScale;
    // Tells which area effects have to be applied, 0 if there are none
    uint areaClass;
    // The point the positional transform is applied around
    vec2 origin;
    // What got lost by rounding the offset
    vec2 offsetRest;
    // One for every start angle, see OBJECT_FLAGS_START_ANGLE
    uint directions;
    // In degrees, keeps on counting after a full turn
    float rotation;
};

STORAGE_BUFFER(GROUP_STATE_BUFFER_BINDING) GroupStateBuffer {
    GroupCombinationState u_groupCombinationStates[FIXED_OR_UNSIZED(1)];
};

#ifdef GLSL

// The game works out the angles again when a group gets scaled around another one
bool hasNewAngle(GroupCombinationState state) {
    return state.directions == 0u;
}

uint getDirection(GroupCombinationState state, uint startAngle) {
    return (state.directions >> (startAngle * uint(DIRECTION_BITS))) & DIRECTION_MASK;
}

/*
    The game keeps track of positions with a lot more precision than what
    there is in here. Adding the rounding error of the sum back to it is
    enough to end up at the same place.
*/
vec2 getGroupedPosition(GroupCombinationState state, vec2 startPosition) {
    precise vec2 position = state.positionalTransform * (startPosition - state.origin);
    precise vec2 sum      = position + state.offset;
    precise vec2 added    = sum - position;
    precise vec2 rest     = (position - (sum - added)) + (state.offset - added);
    precise vec2 result   = sum + (rest + state.offsetRest);
    return result;
}

#endif
