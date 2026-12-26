#pragma once

#include "Shader.hpp"
#include <common.hpp>

class OverdrawView;

class PreDrawNode : public cocos2d::CCNode {
public:
    inline PreDrawNode(OverdrawView* view)
        : view(view) {}

    void draw() override;

    // The view could be gone before this node
    inline void removeView() { view = nullptr; }

private:
    OverdrawView* view;
};

class OverdrawView : public cocos2d::CCNode {
public:
    ~OverdrawView();

    inline void setEnabled(bool enabled) {
        this->enabled = enabled;
        if (!enabled)
            stencilBuffer.clear();
    }

    inline bool isEnabled() { return enabled; }

    inline cocos2d::CCNode* getPreDrawNode() const { return preDrawNode; }

    inline cocos2d::CCLabelBMFont* getText() const { return label; }

    bool init() override;

public:
    CREATE_FUNC(OverdrawView);

    static OverdrawView* get();

private:
    void predraw();

    void draw() override;

    friend class PreDrawNode;

private:
    bool enabled = false;

    PreDrawNode* preDrawNode = nullptr;
    cocos2d::CCLabelBMFont* label = nullptr;

    float overdrawRate = 0.0f;

    u32 stencilTexture = 0;

    std::vector<u8> stencilBuffer;

    UPtr<Shader> shader = nullptr;
};