#pragma once

// Only needs the engine and nothing from the game, so it can be checked outside of Geometry Dash.
// The engine's headers have to be included before this one.

// Draws its children in the coordinates of another node, no matter where that node is in the
// scene. That makes it possible to put something at a place in the level, but in front of
// everything else.
class LevelSpace : public cocos2d::CCNode {
public:
    cocos2d::CCAffineTransform const nodeToParentTransform() override {
        auto transform = m_space->nodeToParentTransform();
        // The camera's rotation and mirror portals can affect the parents instead.
        for (auto node = m_space->getParent(); node && node != m_root; node = node->getParent()) {
            transform = cocos2d::CCAffineTransformConcat(transform, node->nodeToParentTransform());
        }
        // The engine ignores what this returns when it draws the node. It uses the member.
        m_sTransform = transform;
        return transform;
    }

protected:
    // `space` is the node whose coordinates are used. `root` contains both of them.
    bool init(cocos2d::CCNode* space, cocos2d::CCNode* root) {
        if (!space || !CCNode::init()) return false;
        m_space = space;
        m_root = root;
        return true;
    }

private:
    cocos2d::CCNode* m_space = nullptr;
    cocos2d::CCNode* m_root = nullptr;
};
