#include <Geode/Geode.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/LazySprite.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>

#include <chrono>

#include "EndWall.hpp"
#include "Gif.hpp"
#include "LevelSpace.hpp"
#include "Placement.hpp"

using namespace geode::prelude;

// How the end of a level is framed (read from GD 2.2091's GJBaseGameLayer::updateCamera):
//
//     maxCameraX = m_levelLength - winWidth / zoom - cameraOffset.x
//
// The end wall sits at x = m_levelLength, so vanilla pins it to the right edge of the
// *window*. The player and the end menu are both placed relative to the window's *center*,
// so on an ultrawide monitor the wall ends up far to the right of where a 16:9 viewer
// would see it.
//
// For the centered crop to look like a real 16:9 monitor, the wall has to sit on the right
// edge of the crop instead:
//
//     maxCameraX = m_levelLength - (winWidth + cropWidth) / 2 / zoom - cameraOffset.x
//
// which is the vanilla limit moved right by (winWidth - cropWidth) / 2 / zoom.
//
// That leaves a gap past the wall. It is outside the crop, so whatever is shown there never
// ends up in the recording.
//
// When the level ends, the camera glides to the height of the wall. That decides how the end of the
// level is framed, so the wall has to be exactly as high as on a real 16:9 monitor. The game puts it
// at the height of the camera when it comes near the screen and then leaves it there. An ultrawide
// monitor sees it much earlier, which is too low or too high when the player flies up or down.
// UltrawidePlayLayer does this again at the moment when the crop comes near the wall.

namespace {
    // Cached because updateCamera runs on every physics step.
    bool s_enabled = true;
    float s_aspectRatio = 16.f / 9.f;
    float s_nudge = 0.f;
    bool s_black = false;
    asp::fs::Path s_image;
    // Goes up whenever another image is chosen.
    int s_imageVersion = 0;
    float s_imageSize = 1.f;
    bool s_imageCentered = false;

    // The wall is one 30 unit block wide and centered on m_levelLength.
    constexpr float HALF_WALL = 15.f;
    // In front of the level, its ground and shaders (-1 to 2), behind the "Level Complete" text
    // (9), the buttons (101) and the end screen (1001).
    constexpr int Z_ORDER = 3;
    // Drawn before the level (-1).
    constexpr int BEFORE_LEVEL = -2;
    constexpr float FADE_TIME = 1.f;

    float parseAspectRatio(std::string_view name) {
        if (name == "21:9") return 21.f / 9.f;
        if (name == "16:10") return 16.f / 10.f;
        if (name == "4:3") return 4.f / 3.f;
        return 16.f / 9.f;
    }

    // Calls the function with the current value now and again whenever it changes.
    template <class T, class F>
    void onSetting(char const* key, F callback) {
        callback(Mod::get()->getSettingValue<T>(key));
        listenForSettingChanges<T>(key, F(callback));
    }

    // How much of the window's width is not part of the crop, or 0 if there is nothing to do.
    float getHiddenWidth(GJBaseGameLayer* layer) {
        // The camera limit only exists when there is an end wall, which rules out
        // platformer levels and the editor.
        if (!s_enabled || !layer->m_endPortal || layer->m_gameState.m_cameraZoom <= 0.f) return 0.f;

        // The window can already be as narrow as the target. Then vanilla framing is correct.
        auto const winSize = CCDirector::get()->getWinSize();
        return std::max(0.f, winSize.width - winSize.height * s_aspectRatio);
    }

    float getCameraLimitShift(GJBaseGameLayer* layer) {
        float const hiddenWidth = getHiddenWidth(layer);
        if (hiddenWidth <= 0.f) return 0.f;
        return (hiddenWidth / 2.f + s_nudge) / layer->m_gameState.m_cameraZoom;
    }
}

$on_mod(Loaded) {
    onSetting<bool>("enabled", [](bool value) { s_enabled = value; });
    onSetting<std::string>("aspect-ratio", [](std::string const& value) { s_aspectRatio = parseAspectRatio(value); });
    onSetting<double>("nudge", [](double value) { s_nudge = static_cast<float>(value); });
    onSetting<bool>("black", [](bool value) { s_black = value; });
    onSetting<asp::fs::Path>("image", [](asp::fs::Path const& value) {
        s_image = value;
        s_imageVersion++;
    });
    onSetting<double>("image-size", [](double value) { s_imageSize = static_cast<float>(value); });
    onSetting<std::string>("image-position", [](std::string const& value) { s_imageCentered = value == "Center"; });
}

// The player's own picture or GIF in the gap. Its parent has to use level coordinates.
class WallImage final : public CCNode {
public:
    static WallImage* create(GJBaseGameLayer* layer) {
        auto node = new WallImage();
        if (node->init()) {
            node->autorelease();
            node->m_layer = layer;
            node->setID("image"_spr);
            node->load();
            return node;
        }
        delete node;
        return nullptr;
    }

    // How far the camera can see past the middle of the wall, in level units.
    void setSpace(float space) { m_space = space; }

    void visit() override {
        if (this->prepare()) CCNode::visit();
    }

private:
    using Clock = std::chrono::steady_clock;

    GJBaseGameLayer* m_layer = nullptr;
    float m_space = 0.f;
    int m_version = 0;

    CCSprite* m_sprite = nullptr;
    // Set for pictures, which are ready a little later than their sprite.
    LazySprite* m_picture = nullptr;
    std::unique_ptr<wall::GifPlayer> m_gif;
    std::vector<uint8_t> m_pixels;
    Clock::time_point m_nextFrame;

    bool m_seen = false;
    Clock::time_point m_seenSince;

    // Everything slow happens in the background, so the level doesn't stutter.
    void load() {
        m_version = s_imageVersion;
        m_gif.reset();
        if (m_sprite) m_sprite->removeFromParent();
        m_sprite = nullptr;
        m_picture = nullptr;
        // Without an image the setting contains a text instead of a path.
        if (!s_image.isFile()) return;

        async::runtime().spawnBlocking<void>([self = WeakRef(this), version = m_version, path = s_image]() mutable {
            auto file = file::readBinary(path);
            std::string error;
            std::vector<uint8_t> data;
            std::optional<wall::Gif> gif;
            if (file.isErr()) {
                error = fmt::format("{}", file.unwrapErr());
            }
            else {
                data = std::move(file).unwrap();
                if (wall::Gif::matches(data)) {
                    gif = wall::Gif::open(std::move(data));
                    if (!gif) error = "the GIF is damaged or too big";
                }
            }
            queueInMainThread([self = std::move(self), version, error = std::move(error), data = std::move(data), gif = std::move(gif)]() mutable {
                auto image = self.lock();
                if (!image || image->m_version != version) return;
                if (!error.empty()) image->onError(error);
                else if (gif) image->m_gif = std::make_unique<wall::GifPlayer>(std::move(*gif));
                else image->loadPicture(std::move(data));
            });
        });
    }

    void loadPicture(std::vector<uint8_t> data) {
        auto sprite = LazySprite::create({ 1.f, 1.f }, false);
        if (!sprite) return;
        this->addChild(sprite);
        m_sprite = sprite;
        m_picture = sprite;
        sprite->setLoadCallback([this](Result<> result) {
            if (result.isErr()) this->onError(result.unwrapErr());
        });
        sprite->loadFromData(std::move(data));
    }

    void onError(std::string const& error) {
        log::warn("Unable to open the image {}: {}", s_image, error);
        Notification::create("Ultrawide Endscreen can't open your image", NotificationIcon::Error)->show();
    }

    // Shows the next frame of the GIF if it is time for it.
    void updateGif(bool inView) {
        // The first frame is prepared right away, the rest only plays while it can be seen.
        if (m_sprite && (!inView || !m_gif->isAnimated())) return;
        auto const now = Clock::now();
        if (m_sprite && now < m_nextFrame) return;

        float delay = 0.f;
        if (!m_gif->take(m_pixels, delay)) return;
        auto const duration = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(delay));
        // Keeps the pace, except after a break.
        m_nextFrame = now - m_nextFrame > std::chrono::milliseconds(100) ? now + duration : m_nextFrame + duration;

        auto const width = m_gif->getWidth();
        auto const height = m_gif->getHeight();
        if (m_sprite) {
            ccGLBindTexture2D(m_sprite->getTexture()->getName());
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, m_pixels.data());
            return;
        }

        auto texture = new CCTexture2D();
        CCSize const size(static_cast<float>(width), static_cast<float>(height));
        if (texture->initWithData(m_pixels.data(), kCCTexture2DPixelFormat_RGBA8888, width, height, size)) {
            m_sprite = CCSprite::createWithTexture(texture);
        }
        texture->release();
        if (!m_sprite) {
            m_gif.reset();
            this->onError("unable to create a texture");
            return;
        }
        // Empty pixels are black, so colors count as already multiplied by their alpha.
        m_sprite->setBlendFunc({ GL_ONE, GL_ONE_MINUS_SRC_ALPHA });
        m_sprite->setOpacityModifyRGB(true);
        this->addChild(m_sprite);
    }

    // Returns whether there is something to draw.
    bool prepare() {
        if (m_version != s_imageVersion) this->load();

        auto const winSize = CCDirector::get()->getWinSize();
        auto const& state = m_layer->m_gameState;
        float const zoom = state.m_cameraZoom;
        if (zoom <= 0.f) return false;

        wall::Gap const gap {
            m_layer->m_levelLength + HALF_WALL,
            m_space - HALF_WALL,
            state.m_cameraPosition.y,
            winSize.height / zoom,
        };
        bool const inView = gap.width > 0.f && state.m_cameraPosition.x + winSize.width / zoom > gap.left;
        if (m_gif) this->updateGif(inView);

        if (!inView || !m_sprite || (m_picture && !m_picture->isLoaded())) {
            m_seen = false;
            return false;
        }

        auto const now = Clock::now();
        if (!std::exchange(m_seen, true)) m_seenSince = now;
        float const seen = std::chrono::duration<float>(now - m_seenSince).count();
        m_sprite->setOpacity(static_cast<GLubyte>(255.f * std::min(1.f, seen / FADE_TIME)));

        // The image keeps the same size on screen at any zoom.
        auto const size = m_sprite->getContentSize();
        auto const place = wall::placeImage(gap, size.width, size.height, s_imageSize, s_imageCentered, !s_black);
        m_sprite->setAnchorPoint({ 0.5f, 0.f });
        m_sprite->setScale(place.scale);
        m_sprite->setPosition({ place.x, place.y });
        return true;
    }
};

// Everything past the wall in black. It uses level coordinates like the object layer, but it is
// in front of the whole level, including the ground.
class WallBlackout final : public LevelSpace {
public:
    static WallBlackout* create(GJBaseGameLayer* layer) {
        auto node = new WallBlackout();
        if (node->init(layer)) {
            node->autorelease();
            return node;
        }
        delete node;
        return nullptr;
    }

    void visit() override {
        float const zoom = m_layer->m_gameState.m_cameraZoom;
        if (zoom <= 0.f) return;

        // Big enough to cover the rest of the screen at any rotation.
        auto const winSize = CCDirector::get()->getWinSize();
        auto const area = wall::blackArea(
            m_layer->m_levelLength + HALF_WALL, m_layer->m_gameState.m_cameraPosition.y,
            winSize.width / zoom, winSize.height / zoom
        );
        m_black->setPosition({ area.left, area.bottom });
        m_black->setContentSize({ area.width, area.height });
        LevelSpace::visit();
    }

private:
    GJBaseGameLayer* m_layer = nullptr;
    CCLayerColor* m_black = nullptr;

    bool init(GJBaseGameLayer* layer) {
        if (!LevelSpace::init(layer->m_objectLayer, layer)) return false;
        m_layer = layer;
        m_black = CCLayerColor::create({ 0, 0, 0, 255 });
        if (!m_black) return false;
        this->addChild(m_black);
        this->setID("blackout"_spr);
        return true;
    }
};

// Normally nobody can see where the icon goes at the end of a level, so the game only fades out
// the icon there and leaves its trail behind. This removes the trail together with the icon,
// which is completely past the wall by then.
class TrailCleaner final : public CCNode {
public:
    static TrailCleaner* create(GJBaseGameLayer* layer) {
        auto node = new TrailCleaner();
        if (node->init()) {
            node->autorelease();
            node->m_layer = layer;
            node->setID("trail-cleaner"_spr);
            return node;
        }
        delete node;
        return nullptr;
    }

    // Runs right before the level is drawn.
    void visit() override {
        this->clean(m_layer->m_player1, m_cleaned[0]);
        this->clean(m_layer->m_player2, m_cleaned[1]);
    }

private:
    GJBaseGameLayer* m_layer = nullptr;
    bool m_cleaned[2] = {};

    void clean(PlayerObject* player, bool& cleaned) {
        // The game resets this as soon as the level starts again, and rebuilds the trail itself.
        if (!s_enabled || !player || !m_layer->m_levelEndAnimationStarted || player->getOpacity() > 0) {
            cleaned = false;
            return;
        }
        // This only removes what is there. It has to be repeated, because a trail starts again
        // when it is empty.
        if (player->m_regularTrail) player->m_regularTrail->reset();
        if (player->m_shipStreak) player->m_shipStreak->reset();
        if (!std::exchange(cleaned, true)) player->resetAllParticles();
    }
};

class $modify(UltrawideGameLayer, GJBaseGameLayer) {
    struct Fields {
        WallBlackout* m_blackout = nullptr;
        WallImage* m_image = nullptr;
        bool m_created = false;
    };

    void updateCamera(float dt) {
        float const shift = getCameraLimitShift(this);
        if (shift == 0.f) {
            GJBaseGameLayer::updateCamera(dt);
            this->updateGap(0.f);
            return;
        }

        // m_levelLength is also used for the level percentage, so it is only changed while
        // the camera reads it, and the exact original value is put back afterwards.
        float const levelLength = m_levelLength;
        m_levelLength = levelLength + shift;
        GJBaseGameLayer::updateCamera(dt);
        m_levelLength = levelLength;

        this->updateGap(shift);
    }

    // `space` is how far the camera can see past the middle of the wall, in level units.
    void updateGap(float space) {
        auto fields = m_fields.self();
        bool const gap = space > HALF_WALL;
        if (!fields->m_created) {
            if (!gap || !m_objectLayer) return;
            fields->m_created = true;
            fields->m_blackout = WallBlackout::create(this);
            fields->m_image = WallImage::create(this);
            if (fields->m_blackout) this->addChild(fields->m_blackout, Z_ORDER);
            if (auto cleaner = TrailCleaner::create(this)) this->addChild(cleaner, BEFORE_LEVEL);
        }

        auto const blackout = fields->m_blackout;
        auto const image = fields->m_image;
        bool const black = blackout && gap && s_black;
        if (blackout && blackout->isVisible() != black) blackout->setVisible(black);
        if (!image) return;

        // On black the image has to be in front of it. Otherwise it stands behind the ground.
        image->setSpace(gap ? space : 0.f);
        CCNode* const parent = black ? static_cast<CCNode*>(blackout) : m_objectLayer;
        if (image->getParent() == parent) return;
        Ref<CCNode> const keep = image;
        image->removeFromParentAndCleanup(false);
        parent->addChild(image);
    }
};

class $modify(UltrawidePlayLayer, PlayLayer) {
    struct Fields {
        // Whether the wall is shown on a monitor with the shape of the crop, and how high it is there.
        bool m_settled = false;
        float m_height = wall::START_Y;
    };

    void resetLevel() {
        *m_fields.self() = {};
        PlayLayer::resetLevel();
    }

    void updateVisibility(float dt) {
        // Once the level is beaten, everything flies to where the wall is.
        if (getHiddenWidth(this) <= 0.f || m_levelEndAnimationStarted) {
            PlayLayer::updateVisibility(dt);
            return;
        }
        bool const wasVisible = m_endPortal->isVisible();
        PlayLayer::updateVisibility(dt);
        this->placeWall(wasVisible);
    }

    // The camera glides to this position. If the level ends before the crop came near the wall, the
    // wall only follows the camera so far.
    void playEndAnimationToPos(CCPoint position) {
        auto fields = m_fields.self();
        // Tall levels move the wall themselves, and the end trigger uses another position.
        if (getHiddenWidth(this) > 0.f && !fields->m_settled && !m_levelEndAnimationStarted && m_sectionYFactor == 0.f
            && !m_endPortal->m_startPosHeightRelated && position == m_endPortal->getStartPos()) {
            position.y = fields->m_height;
            m_endPortal->setStartPos(position);
        }
        PlayLayer::playEndAnimationToPos(position);
    }

    // What a monitor with the shape of the crop would show. The game uses the same camera position
    // to decide whether the wall is near.
    wall::View getCrop() {
        auto const& state = m_gameState;
        auto const size = CCDirector::get()->getWinSize() / state.m_cameraZoom;
        float const hidden = getHiddenWidth(this) / state.m_cameraZoom;
        wall::View const view {
            state.m_cameraLastPosition.x + hidden / 2.f, state.m_cameraLastPosition.y, size.width - hidden, size.height,
        };
        return wall::rotated(view, state.m_cameraAngle);
    }

    void placeWall(bool wasVisible) {
        auto fields = m_fields.self();
        if (!m_endPortal->isVisible()) {
            fields->m_settled = false;
            return;
        }

        auto const crop = this->getCrop();
        bool const inCrop = wall::isNear(crop.x, crop.width, m_sectionXFactor, m_endPortal->m_outerSectionIndex)
            && wall::isNear(crop.y, crop.height, m_sectionYFactor, m_endPortal->m_middleSectionIndex);
        bool const wasSettled = std::exchange(fields->m_settled, inCrop);

        // Until then it moves along with the camera, so that it already looks right on the screen.
        if (!inCrop) return m_endPortal->updateEndPos(false);
        // This is what the game does when the wall appears.
        if (!wasSettled && wasVisible) m_endPortal->updateEndPos(true);
        fields->m_height = m_endPortal->getStartPos().y;
    }
};
