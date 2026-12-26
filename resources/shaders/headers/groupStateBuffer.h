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
};

STORAGE_BUFFER(GROUP_STATE_BUFFER_BINDING) GroupStateBuffer {
    GroupCombinationState u_groupCombinationStates[FIXED_OR_UNSIZED(1)];
};

#ifdef GLSL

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
