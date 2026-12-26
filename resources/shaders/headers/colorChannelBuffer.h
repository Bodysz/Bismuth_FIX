#define COLOR_CHANNEL_COUNT 1101
#define COLOR_CHANNEL_WORDS 35

#define COLOR_CHANNEL_BG      1000
#define COLOR_CHANNEL_G1      1001
#define COLOR_CHANNEL_LINE    1002
#define COLOR_CHANNEL_3DL     1003
#define COLOR_CHANNEL_OBJ     1004
#define COLOR_CHANNEL_P1      1005
#define COLOR_CHANNEL_P2      1006
#define COLOR_CHANNEL_LBG     1007
#define COLOR_CHANNEL_G2      1009
#define COLOR_CHANNEL_BLACK   1010
#define COLOR_CHANNEL_WHITE   1011
#define COLOR_CHANNEL_LIGHTER 1012
#define COLOR_CHANNEL_MG      1013
#define COLOR_CHANNEL_MG2     1014

STORAGE_BUFFER(COLOR_CHANNEL_BUFFER_BINDING) ColorChannelBuffer {
    RGBA u_channelColors[COLOR_CHANNEL_COUNT];
    // One bit per channel
    uint u_channelBlending[COLOR_CHANNEL_WORDS];
};

#ifdef GLSL

// From 0 to 255
vec3 getColorOfChannel(uint colorChannel) {
    return unpackColor(u_channelColors[colorChannel]);
}

float getOpacityOfChannel(uint colorChannel) {
    return float(u_channelColors[colorChannel] >> 24);
}

bool isColorChannelBlending(uint colorChannel) {
    return ((u_channelBlending[colorChannel >> 5] >> (colorChannel & 31u)) & 1u) != 0u;
}

#endif // GLSL
