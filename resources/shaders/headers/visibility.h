/*
    Tells whether something can be seen. All of these take the center
    of a box together with the distance from there to its sides, which
    is zero for something that is only a point.
*/

bool isOnScreen(vec2 position, vec2 extent, float radius) {
    vec2 offset = position - u_cameraPosition;
    vec2 screenPosition = vec2(dot(u_cameraRight, offset), dot(u_cameraUp, offset));
    vec2 reach = vec2(dot(abs(u_cameraRight), extent), dot(abs(u_cameraUp), extent)) + radius;

    return all(greaterThanEqual(screenPosition, -reach)) &&
           all(lessThanEqual(screenPosition, u_cameraSize + reach));
}

// The game only shows objects that are in one of these sections
bool isInActiveSection(vec2 position, vec2 extent) {
    vec2 low  = max(floor((position - extent) * u_sectionFactor), vec2(0.0));
    vec2 high = max(floor((position + extent) * u_sectionFactor), vec2(0.0));

    return all(greaterThanEqual(high, u_activeSections.xy)) &&
           all(lessThanEqual(low, u_activeSections.zw));
}

// The box is always around the position of an object, even if its image is somewhere else
bool isInActiveArea(vec2 position, vec2 size) {
    return all(greaterThanEqual(position + size * 0.5, u_activeArea.xy)) &&
           all(lessThanEqual(position - size * 0.5, u_activeArea.zw));
}
